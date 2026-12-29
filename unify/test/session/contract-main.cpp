/**
 * @file contract-main.cpp
 *
 * Runs the session contract suite against every available subject.
 *
 * Today that is FakeSession under three policies and LocalSession over a real
 * in-process engine. Adding a subject is one registration call, which is the
 * point of parameterising the suite over a driver rather than over a
 * Session.
 *
 * Why the fake is run TWICE: the second run reorders every independent
 * reply. Ordering must not change outcomes, so every case must pass
 * identically under both -- and a case that quietly depends on replies
 * arriving in request order fails in the second run only. Running one
 * policy would leave that dependence undetected, which is exactly the
 * in-process assumption the whole exercise exists to catch.
 */

#include "contract-suite.hpp"
#include "fake-session.hpp"

#include "vault-unify-local-session.hpp"
#include "vault-unify-remote.hpp"

#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>

namespace {

using namespace unify_test;

/** Build a value nested `depth` levels deep, for truncation and inspect. */
us::Value deepValue( std::uint32_t depth )
{
    us::Value leaf;
    leaf.kind = us::Value::Kind::Atom;
    leaf.name = "bottom";

    us::Value current = leaf;
    for ( std::uint32_t i = 0; i < depth; ++i ) {
        us::Value node;
        node.kind = us::Value::Kind::Cons;
        node.name = "layer";

        us::Value tag;
        tag.kind = us::Value::Kind::Int;
        tag.i = static_cast<std::int64_t>( i );

        node.args.push_back( current );
        node.args.push_back( tag );
        current = node;
    }
    return current;
}

/**
 * Wrap a FakeSession as a SessionDriver.
 *
 * Everything implementation-specific about the fake is confined to this
 * function; the suite itself never names FakeSession.
 */
SessionDriver makeFakeDriver( FakeSession::Policy policy )
{
    auto fake = std::make_shared<FakeSession>( policy );

    /* A small builtin catalogue, so listing has something to filter out. */
    us::Origin builtinOrigin;
    builtinOrigin.kind = us::Origin::Kind::Builtin;
    for ( const char* n : { "print", "emit", "assert", "retract" } ) {
        us::PredicateKey key;
        key.name = n;
        key.arity = 1;
        fake->addPredicate( key, builtinOrigin, 1, std::string() );
    }

    /* And one synthesized clause, to prove the filter is not a name test. */
    us::Origin synthOrigin;
    synthOrigin.kind = us::Origin::Kind::Synthesized;
    us::PredicateKey synthKey;
    synthKey.name = "__fe__0";
    synthKey.arity = 2;
    fake->addPredicate( synthKey, synthOrigin, 1, "synthesized" );

    SessionDriver d;
    d.session = fake;

    d.settle = [ fake ]() {
        /*
         * Pump to quiescence. Bounded rather than `while(pump())` so a bug
         * that makes the fake generate work forever fails the case instead
         * of hanging the suite.
         */
        for ( int i = 0; i < 100000; ++i ) {
            if ( fake->pump( 1 ) == 0 ) {
                return;
            }
        }
        UT_FAIL( "the fake never went quiet: settle() pumped 100000 actions" );
    };

    d.scriptCountingGoal = [ fake ]( const std::string& goal,
                                     std::uint32_t count ) {
        fake->scriptCountingGoal( goal, count );
    };

    d.scriptNoisyGoal = [ fake ]( const std::string& goal,
                                  std::uint32_t count,
                                  std::uint32_t outputs,
                                  std::uint32_t diagnostics ) {
        ScriptedGoal g;
        for ( std::uint32_t i = 0; i < count; ++i ) {
            us::Value v;
            v.kind = us::Value::Kind::Int;
            v.i = static_cast<std::int64_t>( i );
            g.solutions.push_back( { { "$n", v } } );
        }
        for ( std::uint32_t i = 0; i < outputs; ++i ) {
            us::Output o;
            o.stream = "stdout";
            o.text = "print: noise\n";
            g.outputs.push_back( o );
        }
        for ( std::uint32_t i = 0; i < diagnostics; ++i ) {
            us::Diagnostic diag;
            diag.sev = us::Severity::Warning;
            diag.file = "<goal>";
            diag.line = 1;
            diag.column = 1;
            diag.message = "unknown predicate";
            diag.sourceLine = goal;
            g.diagnostics.push_back( diag );
        }
        fake->scriptGoal( goal, g );
    };

    d.scriptDeepGoal = [ fake ]( const std::string& goal,
                                 std::uint32_t depth ) {
        ScriptedGoal g;
        g.solutions.push_back( { { "$deep", deepValue( depth ) } } );
        fake->scriptGoal( goal, g );
    };

    d.scriptUnboundGoal = [ fake ]( const std::string& goal ) {
        /*
         * The fake has no solver, so "left unbound" is simply what it is
         * told to say. That is the point of running the same case against
         * both subjects: here it pins the WIRE shape -- a Var leaf carrying
         * a name is a thing the value model can express and a front end can
         * be handed -- while the local driver below pins that a real engine
         * actually produces one.
         */
        us::Value bound;
        bound.kind = us::Value::Kind::Atom;
        bound.name = "red";

        us::Value open;
        open.kind = us::Value::Kind::Var;
        open.name = "$open";

        ScriptedGoal g;
        g.solutions.push_back( { { "$bound", bound }, { "$open", open } } );
        fake->scriptGoal( goal, g );
    };

    /*
     * The fake produces two diagnostics for this text, so the suite's
     * "errorCount matches the diagnostics emitted" assertion is checked
     * against a number greater than one -- which is where an implementation
     * that reports a boolean dressed up as a count would slip through.
     */
    d.badDefineText = "this is not a program";
    {
        std::vector<us::Diagnostic> diags;
        for ( int i = 0; i < 2; ++i ) {
            us::Diagnostic diag;
            diag.sev = us::Severity::Error;
            diag.file = "<transcript>";
            diag.line = static_cast<std::uint32_t>( i + 1 );
            diag.column = 1;
            diag.message = "syntax error";
            diag.sourceLine = d.badDefineText;
            diags.push_back( diag );
        }
        fake->scriptDefineError( d.badDefineText, diags );
    }

    d.goodDefineText = "colour( red ).";
    d.queryDefineText = "colour( red ). query { colour( $x ) }";
    d.goodDefineKey.name = "colour";
    d.goodDefineKey.arity = 0;   /* the fake does not parse arity; see define() */
    d.goodDefineKey.module = us::kNoModule;

    d.forceDisconnect = [ fake ]() { fake->forceDisconnect(); };
    d.injectFailure   = [ fake ]() { fake->failNextRequest(); };

    d.settleSlowly = [ fake ]( unsigned ms ) {
        /*
         * Real wall-clock delivery, for the one obligation that is about
         * time rather than order. One millisecond per action with a floor on
         * total elapsed time, so the case measures a genuinely slow reply
         * without the suite paying 500 ms for every test.
         */
        const auto started = std::chrono::steady_clock::now();
        fake->startBackgroundPump( std::chrono::milliseconds( 1 ) );
        for ( ;; ) {
            std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started ).count();
            if ( fake->idle() && elapsed >= ms ) {
                break;
            }
            if ( elapsed > ms + 5000 ) {
                fake->stopBackgroundPump();
                UT_FAIL( "settleSlowly timed out after " << elapsed << " ms" );
            }
        }
        fake->stopBackgroundPump();
    };

    return d;
}

/**
 * A Session that rewrites goal text on its way to a real core.
 *
 * The suite says `scriptCountingGoal( "ten.", 10 )` and then
 * `solve( "ten." )`. Against a fake, "ten." is just a key. Against a real
 * engine there is no such goal until a program makes one, and the program's
 * predicate cannot be called "ten." So the driver defines a predicate and
 * records what the suite's name should become; this wrapper applies that
 * mapping, and nothing else, so the suite still calls a plain Session.
 *
 * Everything else forwards unchanged -- which is also a small proof that the
 * boundary is composable, since a proxy is the same shape.
 */
class ScriptedSession : public us::Session {
public:
    explicit ScriptedSession( std::shared_ptr<us::Session> inner )
        : m_inner( std::move( inner ) ) {}

    void mapGoal( const std::string& from, const std::string& to )
    {
        std::lock_guard<std::mutex> g( m_goalsMutex );
        m_goals[ from ] = to;
    }

    us::Capabilities describe() const override { return m_inner->describe(); }
    void close() override { m_inner->close(); }
    void subscribe( us::EventSink& sink, us::Seq resumeFrom ) override
    {
        m_inner->subscribe( sink, resumeFrom );
    }

    us::RequestId define( std::string text, us::Origin origin,
                          us::OverwritePolicy policy ) override
    {
        return m_inner->define( std::move( text ), origin, policy );
    }
    us::RequestId undefine( us::PredicateKey key, us::ModuleId scope ) override
    {
        return m_inner->undefine( key, scope );
    }
    us::RequestId listing( us::ListingFilter filter ) override
    {
        return m_inner->listing( filter );
    }
    us::RequestId source( us::PredicateKey key ) override
    {
        return m_inner->source( key );
    }

    us::QueryId solve( std::string goalText, us::QueryOptions o ) override
    {
        std::string goal = goalText;
        {
            // Under a lock: behind a SessionServer this runs on the
            // server's thread, and the mapping was made on the test's.
            std::lock_guard<std::mutex> g( m_goalsMutex );
            const auto it = m_goals.find( goalText );
            if ( it != m_goals.end() ) {
                goal = it->second;
            }
        }
        return m_inner->solve( goal, o );
    }
    us::RequestId demand( us::QueryId q, us::Stream s, std::uint32_t n ) override
    {
        return m_inner->demand( q, s, n );
    }
    us::RequestId cancel( us::QueryId q ) override { return m_inner->cancel( q ); }
    us::RequestId release( us::QueryId q ) override { return m_inner->release( q ); }
    us::RequestId inspect( us::QueryId q, std::uint64_t i, us::ValuePath p,
                           us::ValueBudget b ) override
    {
        return m_inner->inspect( q, i, std::move( p ), b );
    }

    us::RequestId save( std::string path, us::SaveOptions o ) override
    {
        return m_inner->save( std::move( path ), o );
    }
    us::RequestId load( std::string path ) override
    {
        return m_inner->load( std::move( path ) );
    }
    us::RequestId insert( std::string path, us::OverwritePolicy p ) override
    {
        return m_inner->insert( std::move( path ), p );
    }
    us::RequestId journal( std::string path, us::FoundJournal f ) override
    {
        return m_inner->journal( std::move( path ), f );
    }
    us::RequestId startup( std::string goal ) override
    {
        return m_inner->startup( std::move( goal ) );
    }
    us::RequestId history( us::HistoryFilter f ) override
    {
        return m_inner->history( f );
    }
    us::RequestId debug( us::DebugCommand c ) override
    {
        return m_inner->debug( std::move( c ) );
    }

private:
    std::shared_ptr<us::Session> m_inner;
    std::mutex m_goalsMutex;
    std::map<std::string, std::string> m_goals;
};


/**
 * Wrap a real in-process engine as a SessionDriver.
 *
 * The subject differences live here, not in the suite. Two are worth naming:
 *
 *  - "Scripting a goal" means DEFINING one. The fake is told what a goal
 *    answers; a real engine has to be given a program that makes it true, so
 *    scriptCountingGoal( g, 10 ) writes ten facts and points the goal at
 *    them. That is a stronger test of the same criterion -- the ten
 *    solutions have to be produced by resolution rather than handed over.
 *
 *  - settle() is LocalSession::waitUntilQuiet(), which drains the request
 *    queue, puts a barrier job behind everything already submitted, and then
 *    drains the event queue. Crucially it never satisfies demand the suite
 *    did not ask for, which is the property the "delivers exactly 3, then
 *    stops" cases rest on and which a settle() that merely slept would
 *    silently break.
 */
SessionDriver makeLocalDriver(
        std::shared_ptr<vault::unify::session::LocalSession>* exposeLocal = nullptr,
        std::shared_ptr<ScriptedSession>* exposeScripted = nullptr )
{
    auto local = std::make_shared<vault::unify::session::LocalSession>();
    if ( local->start() != 0 ) {
        UT_FAIL( "LocalSession::start() failed" );
    }
    auto scripted = std::make_shared<ScriptedSession>( local );
    if ( exposeLocal ) {
        *exposeLocal = local;
    }
    if ( exposeScripted ) {
        *exposeScripted = scripted;
    }

    SessionDriver d;
    d.session = scripted;
    d.settle = [ local ]() { local->waitUntilQuiet(); };

    /* A fresh predicate per scripted goal, so cases cannot collide. */
    auto counter = std::make_shared<int>( 0 );

    auto definePredicate = [ local, counter ]( std::uint32_t count )
        -> std::string
    {
        const std::string pred = "g" + std::to_string( ++( *counter ) );
        std::ostringstream program;
        for ( std::uint32_t i = 0; i < count; ++i ) {
            program << pred << "( " << i << " );\n";
        }
        us::Origin origin;
        origin.kind = us::Origin::Kind::Transcript;
        local->define( program.str(), origin, us::OverwritePolicy::Append );
        local->waitUntilQuiet();
        return pred;
    };

    d.scriptCountingGoal = [ scripted, definePredicate ](
            const std::string& goal, std::uint32_t count ) {
        const std::string pred = definePredicate( count );
        scripted->mapGoal( goal, pred + "( $n );" );
    };

    d.scriptNoisyGoal = [ scripted, definePredicate ](
            const std::string& goal, std::uint32_t count,
            std::uint32_t outputs, std::uint32_t diagnostics ) {
        /*
         * canScriptQueryDiagnostics is false for this subject, so the suite
         * asks for none; if that ever changes, fail loudly rather than
         * quietly under-delivering and letting the attribution case pass
         * for the wrong reason.
         */
        if ( diagnostics != 0 ) {
            UT_FAIL( "the in-process subject cannot script query diagnostics" );
        }
        const std::string pred = definePredicate( count );

        /*
         * The prints come first and run once: `print` leaves no choice
         * point, so backtracking into the facts below it does not re-run
         * them. That gives exactly `outputs` Output events for the query,
         * followed by `count` solutions.
         */
        std::ostringstream body;
        for ( std::uint32_t i = 0; i < outputs; ++i ) {
            body << "print( \"noise\" ); ";
        }
        body << pred << "( $n );";
        scripted->mapGoal( goal, body.str() );
    };

    d.scriptDeepGoal = [ local, scripted, counter ](
            const std::string& goal, std::uint32_t depth ) {
        /*
         * One fact, one solution, one binding -- the suite reads
         * sols[ 0 ].bindings[ 0 ], so a second variable in the goal would
         * make the assertions depend on std::map's ordering of variable
         * names rather than on the value model.
         *
         * `depth` counts LEVELS INCLUDING THE LEAF, which is what
         * applyBudget()'s maxDepth counts: depth 1 is the bare atom
         * `bottom`, depth 3 is n( n( bottom ) ) -- a Cons whose only child
         * is a Cons whose only child is an Atom. A tight budget of
         * maxDepth 1 therefore marks the depth-5 term the truncation case
         * asks for, and maxDepth 32 leaves it alone, which is exactly the
         * pair that case compares.
         *
         * A CHAIN rather than a bush on purpose. maxNodes would otherwise
         * be the limit that fires first and the cases would be testing the
         * wrong rule; one child per level makes depth the only thing the
         * budget can run out of.
         */
        const std::string pred = "deep" + std::to_string( ++( *counter ) );

        std::string term = "bottom";
        for ( std::uint32_t i = 1; i < depth; ++i ) {
            term = "n( " + term + " )";
        }

        std::ostringstream program;
        program << pred << "( " << term << " );\n";

        us::Origin origin;
        origin.kind = us::Origin::Kind::Transcript;
        local->define( program.str(), origin, us::OverwritePolicy::Append );
        local->waitUntilQuiet();

        scripted->mapGoal( goal, pred + "( $deep );" );
    };

    d.scriptUnboundGoal = [ local, scripted, counter ](
            const std::string& goal ) {
        /*
         * A fact whose second argument is a VARIABLE OF ITS OWN is the
         * smallest program that leaves a caller's variable unbound.
         * `open1( $bound, $open )` succeeds, binds `$bound` to `red`, and
         * constrains `$open` to nothing at all -- so the solution has to say
         * something about `$open` without having a value for it. That is
         * exactly the row engine item E7.4 made the engine emit, and the
         * same shape `unify/test/engine/nested-binding-test.cpp` uses at the
         * engine level (`unconstrained( $ignored )`).
         *
         * Two things about it are load-bearing rather than incidental:
         *
         *  - The open variable must be ASKED ABOUT. A variable that merely
         *    appears nowhere in the goal is never collected as a binding
         *    (SolveJob::collectGoalVarNames()), so a goal carrying a spare
         *    unused variable would assert nothing at all -- which is how the
         *    old version of this case managed to be vacuous.
         *
         *  - It must be the GOAL side that stays open, not the clause's. The
         *    fact calls its argument `$ignored`; if the engine bound the
         *    caller's `$open` to that instead of the other way round, the
         *    row would arrive under a name the user never wrote. The case
         *    asserts the name for that reason.
         */
        const std::string pred = "open" + std::to_string( ++( *counter ) );

        std::ostringstream program;
        program << pred << "( red, $ignored );\n";

        us::Origin origin;
        origin.kind = us::Origin::Kind::Transcript;
        local->define( program.str(), origin, us::OverwritePolicy::Append );
        local->waitUntilQuiet();

        scripted->mapGoal( goal, pred + "( $bound, $open );" );
    };

    d.badDefineText = "this is not a program";
    d.goodDefineText = "colour( red );\n";
    d.queryDefineText = "colour( red );\nquery { colour( $x ); }\n";
    d.goodDefineKey.name = "colour";
    d.goodDefineKey.arity = 1;
    d.goodDefineKey.module = 1;   /* the session's own pseudo-module */

    /* A real UnifyError makes its goal fail, so a query cannot both report
     * a diagnostic and keep producing solutions. See the field's comment. */
    d.canScriptQueryDiagnostics = false;

    /* An in-process session has no connection to drop and no transport to
     * fail; the cases that need those skip rather than pretend. */
    d.forceDisconnect = nullptr;
    d.injectFailure = nullptr;
    d.settleSlowly = nullptr;

    return d;
}

/**
 * A real core over a real socket: the local subject's LocalSession, served
 * by a SessionServer on a loopback port and reached through a
 * ProxySession (lens gate G7.1). The suite talks to the proxy only.
 *
 * The scripting is the local subject's, done on the core directly, as a
 * test fixture would be on the daemon's side; the proxy sees its effects
 * as events like any other. One thing is added before each: a sync point,
 * so the server has taken the suite's subscribe before the fixture's
 * define produces events -- otherwise they could be published to nobody.
 *
 * Here the transport-shaped cases run, which the in-process subject has to
 * skip: the connection is dropped for real, and the next request makes a
 * new one; the server refuses a request when told to; and settleSlowly is
 * a real settle with a floor on its duration.
 */
struct ProxyRig {
    std::shared_ptr<vault::unify::remote::SessionServer> server;
    std::shared_ptr<vault::unify::remote::ProxySession>  proxy;

    ~ProxyRig()
    {
        // The proxy first, then the server, which lets its session go.
        proxy.reset();
        server.reset();
    }
};

SessionDriver makeProxyDriver()
{
    std::shared_ptr<vault::unify::session::LocalSession> local;
    std::shared_ptr<ScriptedSession> scripted;
    SessionDriver d = makeLocalDriver( &local, &scripted );

    auto rig = std::make_shared<ProxyRig>();

    vault::unify::remote::SessionServer::Options serve;
    serve.quiet = [ local ]() { local->waitUntilQuiet(); };
    rig->server = std::make_shared<vault::unify::remote::SessionServer>( scripted, serve );
    if ( rig->server->start() != 0 ) {
        UT_FAIL( "SessionServer::start() failed: " << rig->server->lastError() );
    }

    rig->proxy = std::make_shared<vault::unify::remote::ProxySession>();
    vault::unify::remote::ProxySession::Options connect;
    connect.port = rig->server->port();
    // Far from the core's own ids, so an id the server failed to map back
    // cannot pass for the right one.
    connect.firstId = 1000000;
    if ( rig->proxy->connect( connect ) != 0 ) {
        UT_FAIL( "ProxySession::connect() failed: " << rig->proxy->lastError() );
    }

    // The session the suite sees is the proxy, keeping the whole rig alive.
    d.session = std::shared_ptr<us::Session>( rig, rig->proxy.get() );

    const auto settle = [ rig ]() {
        if ( !rig->proxy->waitUntilQuiet( std::chrono::seconds( 60 ) ) ) {
            UT_FAIL( "the proxy's sync point never came back: " << rig->proxy->lastError() );
        }
    };
    d.settle = settle;

    const auto counting = d.scriptCountingGoal;
    d.scriptCountingGoal = [ settle, counting ]( const std::string& g, std::uint32_t n ) {
        settle();
        counting( g, n );
    };
    const auto noisy = d.scriptNoisyGoal;
    d.scriptNoisyGoal = [ settle, noisy ]( const std::string& g, std::uint32_t n,
                                           std::uint32_t o, std::uint32_t diag ) {
        settle();
        noisy( g, n, o, diag );
    };
    const auto deep = d.scriptDeepGoal;
    d.scriptDeepGoal = [ settle, deep ]( const std::string& g, std::uint32_t depth ) {
        settle();
        deep( g, depth );
    };
    const auto unbound = d.scriptUnboundGoal;
    d.scriptUnboundGoal = [ settle, unbound ]( const std::string& g ) {
        settle();
        unbound( g );
    };

    d.forceDisconnect = [ rig ]() { rig->proxy->dropConnection(); };
    d.injectFailure = [ rig ]() { rig->server->failNextRequest(); };
    d.settleSlowly = [ settle ]( unsigned ms ) {
        const auto started = std::chrono::steady_clock::now();
        settle();
        std::this_thread::sleep_until( started + std::chrono::milliseconds( ms ) );
    };
    return d;
}

} // namespace

int main()
{
    /*
     * The engine's stderr trace is on by default and prints several lines
     * per resolution step. Useful when debugging the engine, and it buries
     * the suite's own output completely -- unify-run's REPL turns it off
     * for exactly the same reason.
     */
    vault::unify::setDebugTraceEnabled( false );

    Registry registry;

    {
        FakeSession::Policy benign;
        benign.seed = 20260906;
        registerContractSuite( registry, "fake", [ benign ]() {
            return makeFakeDriver( benign );
        } );
    }

    {
        FakeSession::Policy reordering;
        reordering.seed = 20260906;
        reordering.reorderWindow = 4;
        registerContractSuite( registry, "fake-reordered", [ reordering ]() {
            return makeFakeDriver( reordering );
        } );
    }

    {
        /*
         * Gate G6.3: a core without the debugger. Only the debug cases
         * differ, but the whole suite runs, since a missing capability must
         * not disturb anything else either.
         */
        FakeSession::Policy nodebug;
        nodebug.seed = 20261203;
        nodebug.debug = false;
        registerContractSuite( registry, "fake-nodebug", [ nodebug ]() {
            return makeFakeDriver( nodebug );
        } );
    }

    registerContractSuite( registry, "local", []() {
        return makeLocalDriver();
    } );

    registerContractSuite( registry, "proxy", []() {
        return makeProxyDriver();
    } );

    const int failures = registry.run( "session contract suite (G0)" );

    if ( failures != 0 ) {
        std::cout << "\n"
                  << "One or more session contract obligations are unmet.\n"
                  << "See plans/todo/lens/ACCEPTANCE.md gate G0 and\n"
                  << "plans/todo/lens/SESSION-API.md section 8.\n";
    }
    return failures == 0 ? 0 : 1;
}
