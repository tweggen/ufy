/**
 * @file trace-test.cpp
 *
 * Lens gate G6, step 1: the engine's half of a debugger. A query can be
 * given a trace hook (SolveJob::setTraceHook()) that hears each goal's
 * ports -- CALL, EXIT, REDO, FAIL -- and may pause the query at any of
 * them. A paused query is on no queue: only it waits, every other job goes
 * on, and it runs again, from the next port, when Engine::resumeJob() is
 * given it. The goal stack at a port is there to read while it is paused.
 *
 * These are the things the session's `debug` verb (step 2) is built on:
 * stepping is pausing at the next port, a breakpoint is pausing at a CALL,
 * and a trace nobody reads cannot outgrow memory because a query whose
 * reader is behind is paused.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>
#include <vault-unify-solvejob.hpp>
#include "vault-unify-term-value.hpp"
#include <vault-unify-session-value.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../session/test-harness.hpp"
#include "../../tools/unify-tool-support.hpp"

namespace {

using namespace unify_test;
using vault::unify::Job;
using vault::unify::SolveJob;
using vault::unify::TraceFrame;
using vault::unify::TracePort;

const char* const kUri = "trace.ufy";

std::string kindName( TracePort::Kind kind )
{
    switch( kind ) {
    case TracePort::CALL: return "call";
    case TracePort::EXIT: return "exit";
    case TracePort::REDO: return "redo";
    case TracePort::FAIL: return "fail";
    }
    return "?";
}

std::string goalText( const TraceFrame& frame )
{
    return vault::unify::session::toDisplayString(
        vault::unify::session::toSessionValue( frame.goal.get() ) );
}

/** `call 1 p( $x )` -- the kind, the depth, the goal as bound there. */
std::string portLine( const TracePort& port )
{
    return kindName( port.kind ) + " " + std::to_string( port.depth ) + " "
         + goalText( port );
}

/**
 * Records every port; pauses where `pauseAt` says, and keeps the goal
 * stack it was paused with.
 */
struct Recorder : public vault::unify::TraceHook {
    std::mutex                          mutex;
    std::vector<std::string>            lines;
    std::vector<TracePort>              ports;
    std::function<bool (const TracePort&)> pauseAt;
    std::vector<TraceFrame>             stack;

    bool onPort( SolveJob& job, const TracePort& port ) override
    {
        std::lock_guard<std::mutex> lock( mutex );
        lines.push_back( portLine( port ) );
        ports.push_back( port );
        const bool pause = pauseAt && pauseAt( port );
        if( pause ) {
            job.traceStack( stack );
        }
        return pause;
    }

    std::vector<std::string> taken()
    {
        std::lock_guard<std::mutex> lock( mutex );
        return lines;
    }
};

/**
 * Engine item E11: records each solution a job tells -- its index and the
 * solution read out with getGroundedSolutions() then and there -- and
 * pauses after those `pauseAfter` says.
 */
struct Answers : public vault::unify::SolutionHook {
    std::mutex                   mutex;
    std::vector<std::string>     lines;   //!< `0 $x=1`, `1 $x=2`
    std::function<bool (std::size_t)> pauseAfter;
    bool                         pastEndEmpty = true;

    bool onSolution( SolveJob& job, std::size_t index ) override
    {
        std::string line = std::to_string( index );
        SolveJob::GroundedSolutions one = job.getGroundedSolutions( index );
        if( one.size() == 1 ) {
            for( const auto& b : one.at( 0 ) ) {
                line += " " + b.first + "=" + b.second->toString();
            }
        } else {
            line += " (" + std::to_string( one.size() ) + " read)";
        }
        std::lock_guard<std::mutex> lock( mutex );
        pastEndEmpty = pastEndEmpty && job.getGroundedSolutions( index + 100 ).empty();
        lines.push_back( line );
        return pauseAfter && pauseAfter( index );
    }

    std::string taken()
    {
        std::lock_guard<std::mutex> lock( mutex );
        std::string text;
        for( size_t i = 0; i < lines.size(); ++i ) {
            text += lines[i] + "\n";
        }
        return text;
    }
};

struct Fixture {
    vault::unify::RuntimeContext rt;
    vault::unify::FileDebugInfo* pInfo;

    std::mutex                       mutex;
    boost::shared_ptr<Recorder>      recorder;   //!< the last traced load's
    bool                             traceNext;  //!< trace the queries parsed now
    boost::shared_ptr<Answers>       answers;    //!< told solutions, when set
    std::vector<boost::shared_ptr<Job> > paused;  //!< as onPaused gave them
    std::vector<std::string>         rows;       //!< solutions, as finished
    int                              finished;
    int                              errors;

    Fixture() : pInfo( NULL ), traceNext( false ), finished( 0 ), errors( 0 )
    {
        rt.setupDone();
        pInfo = new vault::unify::FileDebugInfo( kUri );
        rt.getWorld()->adoptFileDebugInfo( pInfo );
        rt.setQueryPreparer( [this]( SolveJob& job ) {
            if( traceNext ) {
                job.setTraceHook( recorder );
            }
            if( answers ) {
                job.setSolutionHook( answers );
            }
            if( traceNext || answers ) {
                job.onPaused( [this]( boost::shared_ptr<Job> spJob ) {
                    std::lock_guard<std::mutex> lock( mutex );
                    paused.push_back( spJob );
                } );
            }
        } );
    }

    ~Fixture()
    {
        // A query left paused is let go: freed, never finished.
        std::lock_guard<std::mutex> lock( mutex );
        paused.clear();
    }

    void onFinished( boost::shared_ptr<Job> spJob )
    {
        SolveJob* pJob = dynamic_cast<SolveJob*>( spJob.get() );
        std::lock_guard<std::mutex> lock( mutex );
        ++finished;
        if( !pJob ) { return; }
        SolveJob::SolutionListPtr spList = pJob->getSolutionList();
        if( !spList ) { return; }
        for( SolveJob::SolutionList::const_iterator it = spList->begin();
             it != spList->end(); ++it ) {
            std::string row;
            if( *it ) {
                for( SolveJob::SolutionMap::const_iterator v = ( *it )->begin();
                     v != ( *it )->end(); ++v ) {
                    row += v->first + "=" + v->second + " ";
                }
            }
            rows.push_back( row );
        }
    }

    /** Parse `text`; queries in it run, traced if `traced`. */
    void load( const std::string& text, bool traced = false,
               std::function<bool (const TracePort&)> pauseAt = nullptr )
    {
        traceNext = traced;
        if( traced ) {
            recorder.reset( new Recorder );
            recorder->pauseAt = pauseAt;
        }
        errors += rt.parseExecuteSegment(
            text.begin(), text.end(),
            [this]( boost::shared_ptr<Job> spJob ) { onFinished( spJob ); },
            pInfo );
        unifytool::waitForEngineIdle( rt );
    }

    size_t pausedCount()
    {
        std::lock_guard<std::mutex> lock( mutex );
        return paused.size();
    }

    /** Resume the one paused query, and wait until it pauses or ends. */
    bool resume()
    {
        boost::shared_ptr<Job> spJob;
        {
            std::lock_guard<std::mutex> lock( mutex );
            if( paused.empty() ) { return false; }
            spJob = paused.front();
            paused.erase( paused.begin() );
        }
        const bool resumed = rt.getEngine()->resumeJob( spJob );
        spJob.reset();
        unifytool::waitForEngineIdle( rt );
        return resumed;
    }

    std::vector<std::string> solutions()
    {
        std::lock_guard<std::mutex> lock( mutex );
        std::vector<std::string> sorted( rows );
        return sorted;
    }
};

std::string joined( const std::vector<std::string>& lines )
{
    std::string text;
    for( size_t i = 0; i < lines.size(); ++i ) {
        text += lines[i] + "\n";
    }
    return text;
}

const char* const kTwo =
    "p( 1 );\n"
    "p( 2 );\n"
    "q( $x ) {\n"
    "    p( $x );\n"
    "}\n";

const char* const kDesugar =
    "n( 1 );\n"
    "n( 2 );\n"
    "n( 3 );\n"
    "big( $x ) {\n"
    "    n( $x );\n"
    "    $x > 1;\n"
    "}\n";

const char* const kDesugarQuery =
    "query {\n"
    "    $all = findall( $v, big( $v ) );\n"
    "    foreach( $i : $all ) {\n"
    "        print( $i );\n"
    "    }\n"
    "    if( $all == [] ) { print( \"none\" ); }\n"
    "}\n";

const char* const kCut =
    "c( 1 );\n"
    "c( 2 );\n"
    "first( $x ) {\n"
    "    c( $x );\n"
    "    cut;\n"
    "}\n";

/** What a query traced and never paused reports, and the solutions. */
std::string traceOf( const std::string& program, const std::string& query,
                     std::vector<std::string>* out_rows = NULL )
{
    Fixture f;
    f.load( program );
    const size_t before = f.solutions().size();
    f.load( query, true );
    if( out_rows ) {
        *out_rows = f.solutions();
        out_rows->erase( out_rows->begin(), out_rows->begin() + before );
    }
    return joined( f.recorder->taken() );
}

} // namespace

int main()
{
    // The engine's own debug log would be most of the run, and the
    // runaway case below writes a great deal of it.
    vault::unify::setDebugTraceEnabled( false );

    Registry registry;

    registry.add( "the four ports of a rule and the fact it calls, with what is bound at each", []() {
        UT_CHECK_EQ( traceOf( kTwo, "query { q( $y ); }" ),
            std::string(
                "call 0 q( $y )\n"
                "call 1 p( $x )\n"
                "exit 1 p( 1 )\n"
                "exit 0 q( 1 )\n"
                "redo 1 p( $x )\n"
                "exit 1 p( 2 )\n"
                "exit 0 q( 2 )\n"
                "fail 1 p( $x )\n"
                "fail 0 q( $y )\n" ) );
    } );

    registry.add( "an `if`, a `foreach` and an expression are not goals; what the program wrote inside them is", []() {
        // findall's own search is a job of its own, run in one step: one goal.
        UT_CHECK_EQ( traceOf( kDesugar, kDesugarQuery ),
            std::string(
                "call 0 findall( $v, big( $v ), $all )\n"
                "exit 0 findall( $v, big( $v ), [ 2, 3 ] )\n"
                "call 0 print( 2 )\n"
                "exit 0 print( 2 )\n"
                "call 0 print( 3 )\n"
                "exit 0 print( 3 )\n"
                "fail 0 print( 3 )\n"
                "fail 0 print( 2 )\n"
                "fail 0 findall( $v, big( $v ), $all )\n" ) );
    } );

    registry.add( "cut is a goal, and a goal it cut off fails when the search comes back", []() {
        UT_CHECK_EQ( traceOf( kCut, "query { first( $x ); }" ),
            std::string(
                "call 0 first( $x )\n"
                "call 1 c( $x )\n"
                "exit 1 c( 1 )\n"
                "call 1 cut\n"
                "exit 1 cut\n"
                "exit 0 first( 1 )\n"
                "fail 1 cut\n"
                "fail 1 c( $x )\n"
                "fail 0 first( $x )\n" ) );
    } );

    registry.add( "a conjunction backtracks into the goal before it; no clause left is FAIL at once", []() {
        UT_CHECK_EQ( traceOf( kTwo, "query { p( $a ); q( $b ); }" ),
            std::string(
                "call 0 p( $a )\n"
                "exit 0 p( 1 )\n"
                "call 0 q( $b )\n"
                "call 1 p( $x )\n"
                "exit 1 p( 1 )\n"
                "exit 0 q( 1 )\n"
                "redo 1 p( $x )\n"
                "exit 1 p( 2 )\n"
                "exit 0 q( 2 )\n"
                "fail 1 p( $x )\n"
                "fail 0 q( $b )\n"
                "redo 0 p( $a )\n"
                "exit 0 p( 2 )\n"
                "call 0 q( $b )\n"
                "call 1 p( $x )\n"
                "exit 1 p( 1 )\n"
                "exit 0 q( 1 )\n"
                "redo 1 p( $x )\n"
                "exit 1 p( 2 )\n"
                "exit 0 q( 2 )\n"
                "fail 1 p( $x )\n"
                "fail 0 q( $b )\n"
                "fail 0 p( $a )\n" ) );
        UT_CHECK_EQ( traceOf( kTwo, "query { p( 3 ); }" ),
            std::string( "call 0 p( 3 )\nfail 0 p( 3 )\n" ) );
        UT_CHECK_EQ( traceOf( kTwo, "query { assert( p( 7 ) ); retract( p( 1 ) ); }" ),
            std::string(
                "call 0 assert( p( 7 ) )\n"
                "exit 0 assert( p( 7 ) )\n"
                "call 0 retract( p( 1 ) )\n"
                "exit 0 retract( p( 1 ) )\n"
                "fail 0 retract( p( 1 ) )\n"
                "fail 0 assert( p( 7 ) )\n" ) );
    } );

    registry.add( "REDO is for a goal that succeeded and has a clause of its own left; trying the next one after a failed body is not", []() {
        // w's first clause exits through its body, so w is redone; t's
        // second clause fails in its body, so t goes on to its third with
        // no port; p/2 is not p/1, so it leaves nothing to redo p with.
        const std::string program =
            "p( 1 );\n"
            "p( 2 );\n"
            "p( 1, 2 );\n"
            "w( $x ) {\n"
            "    p( $x );\n"
            "}\n"
            "w( 5 );\n"
            "t( 1 );\n"
            "t( $x ) {\n"
            "    p( 9 );\n"
            "}\n"
            "t( 2 );\n";
        UT_CHECK_EQ( traceOf( program, "query { w( $y ); }" ),
            std::string(
                "call 0 w( $y )\n"
                "call 1 p( $x )\n"
                "exit 1 p( 1 )\n"
                "exit 0 w( 1 )\n"
                "redo 1 p( $x )\n"
                "exit 1 p( 2 )\n"
                "exit 0 w( 2 )\n"
                "fail 1 p( $x )\n"
                "redo 0 w( $y )\n"
                "exit 0 w( 5 )\n"
                "fail 0 w( $y )\n" ) );
        UT_CHECK_EQ( traceOf( program, "query { t( $y ); }" ),
            std::string(
                "call 0 t( $y )\n"
                "exit 0 t( 1 )\n"
                "redo 0 t( $y )\n"
                "call 1 p( 9 )\n"
                "fail 1 p( 9 )\n"
                "exit 0 t( 2 )\n"
                "fail 0 t( $y )\n" ) );
    } );

    registry.add( "a port says where its goal is written, and its predicate", []() {
        Fixture f;
        f.load( kTwo );
        f.load( "\nquery {\n    q( $y );\n}\n", true );
        const std::vector<TracePort> ports = f.recorder->ports;
        UT_CHECK( ports.size() >= std::size_t( 2 ) );
        UT_CHECK_EQ( ports[0].name, std::string( "q" ) );
        UT_CHECK_EQ( ports[0].arity, 1 );
        UT_CHECK_EQ( ports[0].file, std::string( kUri ) );
        UT_CHECK_EQ( ports[0].line, std::uint32_t( 3 ) );
        UT_CHECK_EQ( ports[1].name, std::string( "p" ) );
        UT_CHECK_EQ( ports[1].line, std::uint32_t( 4 ) );
    } );

    registry.add( "G6.1's engine half: a query paused at a CALL waits alone; the others run; resumed, it ends as it would have", []() {
        std::vector<std::string> plainRows;
        const std::string plain = traceOf( kTwo, "query { q( $y ); }", &plainRows );

        Fixture f;
        f.load( kTwo );
        f.load( "query { q( $y ); }", true, []( const TracePort& port ) {
            return TracePort::CALL == port.kind && "p" == port.name;
        } );
        UT_CHECK_EQ( f.pausedCount(), std::size_t( 1 ) );
        UT_CHECK_EQ( f.finished, 0 );
        UT_CHECK_EQ( joined( f.recorder->taken() ),
                     std::string( "call 0 q( $y )\ncall 1 p( $x )\n" ) );

        // Another query, while that one waits: it runs, to the end.
        f.load( "query { p( $z ); }" );
        UT_CHECK_EQ( f.finished, 1 );
        UT_CHECK_EQ( f.solutions().size(), std::size_t( 2 ) );

        UT_CHECK( f.resume() );
        UT_CHECK_EQ( f.pausedCount(), std::size_t( 0 ) );
        UT_CHECK_EQ( f.finished, 2 );
        UT_CHECK_EQ( joined( f.recorder->taken() ), plain );
        std::vector<std::string> rows = f.solutions();
        rows.erase( rows.begin(), rows.begin() + 2 );
        UT_CHECK( rows == plainRows );
    } );

    registry.add( "the goal stack at a pause: the goal, then who called it, innermost first, as bound there", []() {
        Fixture f;
        f.load( kTwo );
        f.load( "query {\n    q( $y );\n}\n", true, []( const TracePort& port ) {
            return TracePort::CALL == port.kind && "p" == port.name;
        } );
        std::vector<TraceFrame> stack = f.recorder->stack;
        UT_CHECK_EQ( stack.size(), std::size_t( 2 ) );
        UT_CHECK_EQ( goalText( stack[0] ), std::string( "p( $x )" ) );
        UT_CHECK_EQ( stack[0].depth, std::uint32_t( 1 ) );
        UT_CHECK_EQ( stack[0].line, std::uint32_t( 4 ) );
        UT_CHECK_EQ( goalText( stack[1] ), std::string( "q( $y )" ) );
        UT_CHECK_EQ( stack[1].depth, std::uint32_t( 0 ) );
        UT_CHECK_EQ( stack[1].line, std::uint32_t( 2 ) );

        // At the EXIT of p, both are bound; at q's, q is all there is.
        Fixture g;
        g.load( kTwo );
        g.load( "query { q( $y ); }", true, []( const TracePort& port ) {
            return TracePort::EXIT == port.kind;
        } );
        stack = g.recorder->stack;
        UT_CHECK_EQ( stack.size(), std::size_t( 2 ) );
        UT_CHECK_EQ( goalText( stack[0] ), std::string( "p( 1 )" ) );
        UT_CHECK_EQ( goalText( stack[1] ), std::string( "q( 1 )" ) );
        UT_CHECK( g.resume() );
        stack = g.recorder->stack;
        UT_CHECK_EQ( stack.size(), std::size_t( 1 ) );
        UT_CHECK_EQ( goalText( stack[0] ), std::string( "q( 1 )" ) );
    } );

    registry.add( "G6.2's engine half: stepping, a pause at every port, traces and answers exactly as running does", []() {
        struct Case { std::string program; std::string query; };
        std::string mediaplayer;
        UT_CHECK( unifytool::readWholeFile( UNIFY_MEDIAPLAYER, mediaplayer ) );
        const Case cases[] = {
            { kTwo, "query { q( $y ); }" },
            { kTwo, "query { p( $a ); q( $b ); }" },
            { kCut, "query { first( $x ); }" },
            { kDesugar, kDesugarQuery },
            { kTwo, "query { assert( p( 7 ) ); p( $n ); retract( p( 1 ) ); }" },
            { mediaplayer, "query { default_zone( $d ); apply_event( $d, play ); playback( $z, $s ); }" },
        };
        for( const Case& c : cases ) {
            std::vector<std::string> plainRows;
            const std::string plain = traceOf( c.program, c.query, &plainRows );
            UT_CHECK( !plain.empty() );

            Fixture f;
            f.load( c.program );
            const std::vector<std::string> before = f.solutions();
            f.load( c.query, true, []( const TracePort& ) { return true; } );
            size_t steps = 0;
            while( f.pausedCount() ) {
                UT_CHECK( f.resume() );
                ++steps;
            }
            UT_CHECK_EQ( joined( f.recorder->taken() ), plain );
            UT_CHECK_EQ( steps, f.recorder->taken().size() );
            std::vector<std::string> rows = f.solutions();
            rows.erase( rows.begin(), rows.begin() + before.size() );
            UT_CHECK( rows == plainRows );
        }
    } );

    registry.add( "G6.4's engine half: a runaway query whose reader is behind is paused, and holds still", []() {
        Fixture f;
        f.load( "loop( $n ) {\n    $m = $n + 1;\n    loop( $m );\n}\n" );
        boost::shared_ptr<size_t> pCount( new size_t( 0 ) );
        f.load( "query { loop( 0 ); }", true, [pCount]( const TracePort& ) {
            // The reader takes 1000 at a time.
            return 0 == ++*pCount % 1000;
        } );
        UT_CHECK_EQ( f.pausedCount(), std::size_t( 1 ) );
        UT_CHECK_EQ( f.recorder->taken().size(), std::size_t( 1000 ) );
        f.load( "query { true_enough( 1 ); }" );   // the engine is not halted
        UT_CHECK_EQ( f.recorder->taken().size(), std::size_t( 1000 ) );
        UT_CHECK( f.resume() );
        UT_CHECK_EQ( f.pausedCount(), std::size_t( 1 ) );
        UT_CHECK_EQ( f.recorder->taken().size(), std::size_t( 2000 ) );
        UT_CHECK_EQ( f.finished, 1 );
        // Let go, it is freed, unfinished (ASan: nothing leaks).
        boost::weak_ptr<Job> wpJob;
        {
            std::lock_guard<std::mutex> lock( f.mutex );
            wpJob = f.paused.front();
            f.paused.clear();
        }
        UT_CHECK( wpJob.expired() );
        UT_CHECK_EQ( f.finished, 1 );
    } );

    registry.add( "a job that pauses with nobody to tell runs on; a job not paused is not resumed", []() {
        Fixture f;
        f.load( kTwo );
        boost::shared_ptr<Recorder> recorder( new Recorder );
        recorder->pauseAt = []( const TracePort& ) { return true; };
        f.rt.setQueryPreparer( [recorder]( SolveJob& job ) { job.setTraceHook( recorder ); } );
        f.load( "query { q( $y ); }" );
        UT_CHECK_EQ( f.finished, 1 );
        UT_CHECK_EQ( f.solutions().size(), std::size_t( 2 ) );
        UT_CHECK_EQ( recorder->taken().size(), std::size_t( 9 ) );

        Fixture g;
        g.load( kTwo );
        g.load( "query { q( $y ); }", true, []( const TracePort& port ) {
            return TracePort::CALL == port.kind && "p" == port.name;
        } );
        boost::shared_ptr<Job> spJob;
        {
            std::lock_guard<std::mutex> lock( g.mutex );
            spJob = g.paused.front();
        }
        UT_CHECK( g.resume() );
        UT_CHECK_EQ( g.finished, 1 );
        UT_CHECK( !g.rt.getEngine()->resumeJob( spJob ) );
        UT_CHECK( !g.rt.getEngine()->resumeJob( boost::shared_ptr<Job>() ) );
    } );

    registry.add( "a term freed takes its recorded place with it", []() {
        /*
         * Places are recorded by the term's address, and G6's trace reads
         * a recorded place as "the program wrote this goal". An entry left
         * behind by a freed term was inherited by whatever the allocator
         * put there next -- on Windows, now and then, a `cut` the `foreach`
         * desugaring made, which then showed in the trace. glibc's reuse
         * never happened to line them up, so this counts the entries
         * rather than waiting for a collision.
         */
        Fixture f;
        f.load( kDesugar );
        vault::unify::World& world = *f.rt.getWorld();
        const size_t kept = world.termDebugInfoCount();

        // A query's goal is freed with its job, and its places with it.
        f.load( "query { n( $x ); print( $x ); }" );
        UT_CHECK_EQ( world.termDebugInfoCount(), kept );

        // The scratch tree of an `if` body is freed once it is cloned into
        // the clause it becomes: the clones keep their places, and the
        // scratch nodes' go with them. Three places are what this
        // definition keeps; with the scratch nodes' left behind, it was
        // more.
        f.load( "w( $a ) {\n    if( $a == 1 ) { print( 1 ); }\n}\n" );
        UT_CHECK_EQ( f.errors, 0 );
        UT_CHECK_EQ( world.termDebugInfoCount(), kept + 3 );

        // And the World's own: an entry forgotten is gone.
        vault::unify::ConsTerm* pTerm = new vault::unify::ConsTerm( "t" );
        world.setTermDebugInfo( pTerm, new vault::unify::TermDebugInfo( pTerm, NULL, 1 ) );
        UT_CHECK( world.getTermDebugInfo( pTerm ) != NULL );
        world.forgetTermDebugInfo( pTerm );
        UT_CHECK( world.getTermDebugInfo( pTerm ) == NULL );
        UT_CHECK_EQ( world.termDebugInfoCount(), kept + 3 );
        delete pTerm;
    } );

    // -- engine item E11: solutions told as they are found -------------------

    registry.add( "E11 a solution hook is told each solution as it is found, and can read it", []() {
        Fixture f;
        f.load( kTwo );
        f.answers.reset( new Answers );
        f.load( "query { p( $x ); }" );
        f.load( "query { $y = 7; }" );
        f.load( "query { p( 3 ); }" );
        UT_CHECK_EQ( f.answers->taken(), std::string( "0 $x=1\n1 $x=2\n0 $y=7\n" ) );
        UT_CHECK( f.answers->pastEndEmpty );
        UT_CHECK_EQ( f.finished, 3 );
        UT_CHECK_EQ( f.pausedCount(), (size_t) 0 );
        // And they are all still there at the end, as they always were.
        UT_CHECK_EQ( f.solutions().size(), (size_t) 3 );
    } );

    registry.add( "E11 a job paused after a solution goes on when resumed, and ends after its last", []() {
        Fixture f;
        f.load( kTwo );
        f.answers.reset( new Answers );
        f.answers->pauseAfter = []( std::size_t ) { return true; };
        f.load( "query { q( $x ); }" );
        UT_CHECK_EQ( f.answers->taken(), std::string( "0 $x=1\n" ) );
        UT_CHECK_EQ( f.pausedCount(), (size_t) 1 );
        UT_CHECK_EQ( f.finished, 0 );

        UT_CHECK( f.resume() );
        UT_CHECK_EQ( f.answers->taken(), std::string( "0 $x=1\n1 $x=2\n" ) );
        UT_CHECK_EQ( f.pausedCount(), (size_t) 1 );
        UT_CHECK_EQ( f.finished, 0 );

        // Paused after its last, it finds no other when it goes on.
        UT_CHECK( f.resume() );
        UT_CHECK_EQ( f.answers->taken(), std::string( "0 $x=1\n1 $x=2\n" ) );
        UT_CHECK_EQ( f.pausedCount(), (size_t) 0 );
        UT_CHECK_EQ( f.finished, 1 );
        UT_CHECK_EQ( f.solutions().size(), (size_t) 2 );
    } );

    return registry.run( "lens gate G6, step 1: trace and pause" ) == 0 ? 0 : 1;
}
