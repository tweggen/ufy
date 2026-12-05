/**
 * @file session-demand-test.cpp
 *
 * Engine item E11: real demand, over a real core. A query's job tells each
 * solution as it finds it; the session sends it if it was asked for and
 * otherwise stops the job there, until a `demand`. So an endless generator
 * answers what it is asked and waits, the core is never more than one
 * solution ahead of what was asked, and a query waiting to be asked is
 * stopped by `cancel`, `release` or `load` -- its job freed -- rather than
 * holding a worker forever.
 *
 * The contract suite says what holds for any core with real demand; this
 * says what only a real engine shows: an endless search, the work it did
 * not do, and the jobs it let go.
 */

#include "session-core.hpp"

#include <chrono>
#include <thread>

namespace {

/*
 * nat/1 counts up for ever: each answer is one deeper than the last.
 * noisy/1 prints each number before answering it, so what it printed is
 * what the engine computed -- asked for or not. gen/1 calls tick/1 before
 * each answer, for a breakpoint to halt at.
 */
const char* const kProgram =
    "p( 1 );\n"
    "p( 2 );\n"
    "nat( 0 );\n"
    "nat( $n ) {\n"
    "    nat( $m );\n"
    "    $n = $m + 1;\n"
    "}\n"
    "noisy( $n ) {\n"
    "    nat( $n );\n"
    "    print( $n );\n"
    "}\n"
    "tick( $x ) {\n"
    "    $x = $x;\n"
    "}\n"
    "gen( $n ) {\n"
    "    nat( $n );\n"
    "    tick( $n );\n"
    "}\n"
    // Engine item E8: runs on and finds nothing -- for seconds, since this
    // engine's loops are superlinear (some 25 s for 6,000 rounds), and a
    // goal that fails after them.
    "spin( $n ) {\n"
    "    for ( $i = 0; $i < $n; $i = $i + 1 ) {\n"
    "        if( $i == $n ) { print( \"never\" ); }\n"
    "    }\n"
    "    1 == 2;\n"
    "}\n";

struct Demand : Core {
    Demand() { transcript( kProgram ); }

    us::QueryId start( const std::string& goal, std::uint32_t initialDemand,
                       bool retain = false )
    {
        us::QueryOptions options;
        options.initialDemand = initialDemand;
        options.retain = retain;
        const us::QueryId qid = session.solve( goal, options );
        session.waitUntilQuiet();
        return qid;
    }

    void more( us::QueryId qid, std::uint32_t n )
    {
        session.demand( qid, us::Stream::Solutions, n );
        session.waitUntilQuiet();
    }

    /** The query's answers, `$n=0 $n=1 ...`. */
    std::string answersOf( us::QueryId qid )
    {
        std::string out;
        for( const us::Event& e : rec.forQuery( qid ) ) {
            if( const us::Solution* s = std::get_if<us::Solution>( &e.body ) ) {
                for( const auto& b : s->bindings ) {
                    out += ( out.empty() ? "" : " " ) + b.first + "="
                         + us::toDisplayString( b.second );
                }
            }
        }
        return out;
    }

    /** Every status the query reported, `Running Exhausted`, detail after `:`. */
    std::string statusesOf( us::QueryId qid )
    {
        std::string out;
        for( const us::Event& e : rec.forQuery( qid ) ) {
            if( const us::QueryStatus* s = std::get_if<us::QueryStatus>( &e.body ) ) {
                std::string one;
                switch( s->state ) {
                case us::QueryStatus::State::Running:   one = "Running"; break;
                case us::QueryStatus::State::Exhausted: one = "Exhausted"; break;
                case us::QueryStatus::State::Complete:  one = "Complete"; break;
                case us::QueryStatus::State::Failed:    one = "Failed"; break;
                case us::QueryStatus::State::Aborted:   one = "Aborted"; break;
                case us::QueryStatus::State::Blocked:   one = "Blocked"; break;
                }
                if( !s->detail.empty() ) { one += ": " + s->detail; }
                out += ( out.empty() ? "" : " | " ) + one;
            }
        }
        return out;
    }

    /** What the query printed, all of it. */
    std::string printedBy( us::QueryId qid )
    {
        std::string out;
        for( const us::Event& e : rec.forQuery( qid ) ) {
            if( const us::Output* o = std::get_if<us::Output>( &e.body ) ) {
                out += o->text;
            }
        }
        return out;
    }

    std::size_t eventsOf( us::QueryId qid ) { return rec.forQuery( qid ).size(); }
};

} // namespace

int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    registry.add( "the core says demand is real", []() {
        Demand d;
        UT_CHECK( d.session.describe().realDemand );
    } );

    registry.add( "an endless generator answers what is asked, and waits", []() {
        Demand d;
        const us::QueryId qid = d.start( "nat( $n )", 3 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1 $n=2" ) );
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Running" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );

        d.more( qid, 2 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1 $n=2 $n=3 $n=4" ) );
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Running | Running" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );

        // A demand of nothing sends no answer and restates where it is,
        // as a demand always has.
        d.more( qid, 0 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1 $n=2 $n=3 $n=4" ) );
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Running | Running | Running" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );
    } );

    registry.add( "the engine is never more than one answer ahead of what was asked", []() {
        Demand d;
        const us::QueryId qid = d.start( "noisy( $n )", 3 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1 $n=2" ) );
        // 0..2 asked for, and 3 found -- which is how it knows to say Running.
        UT_CHECK_EQ( d.printedBy( qid ), std::string( "print: 0\nprint: 1\nprint: 2\nprint: 3\n" ) );

        d.more( qid, 1 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1 $n=2 $n=3" ) );
        UT_CHECK_EQ( d.printedBy( qid ),
                     std::string( "print: 0\nprint: 1\nprint: 2\nprint: 3\nprint: 4\n" ) );
    } );

    registry.add( "a goal with no more answers than were asked ends at once", []() {
        Demand d;
        const us::QueryId exact = d.start( "p( $x )", 2 );
        UT_CHECK_EQ( d.answersOf( exact ), std::string( "$x=1 $x=2" ) );
        UT_CHECK_EQ( d.statusesOf( exact ), std::string( "Exhausted" ) );

        const us::QueryId fewer = d.start( "p( $x )", 5 );
        UT_CHECK_EQ( d.statusesOf( fewer ), std::string( "Exhausted" ) );

        const us::QueryId none = d.start( "p( 3 )", 5 );
        UT_CHECK_EQ( d.answersOf( none ), std::string() );
        UT_CHECK_EQ( d.statusesOf( none ), std::string( "Exhausted" ) );

        // One short: the second answer is found and kept, so it says
        // Running; asked for, it is sent, and the search finds no third.
        const us::QueryId shorter = d.start( "p( $x )", 1 );
        UT_CHECK_EQ( d.answersOf( shorter ), std::string( "$x=1" ) );
        UT_CHECK_EQ( d.statusesOf( shorter ), std::string( "Running" ) );
        d.more( shorter, 1 );
        UT_CHECK_EQ( d.answersOf( shorter ), std::string( "$x=1 $x=2" ) );
        UT_CHECK_EQ( d.statusesOf( shorter ), std::string( "Running | Exhausted" ) );

        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
    } );

    registry.add( "asked for nothing, a query's first status is its only event", []() {
        Demand d;
        const us::QueryId qid = d.start( "noisy( $n )", 0 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string() );
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Running" ) );
        UT_CHECK_EQ( d.printedBy( qid ), std::string( "print: 0\n" ) );

        d.more( qid, 1 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0" ) );
    } );

    registry.add( "a demand made while the query runs is spent as it finds answers", []() {
        Demand d;
        us::QueryOptions options;
        options.initialDemand = 1;
        const us::QueryId qid = d.session.solve( "nat( $n )", options );
        d.session.demand( qid, us::Stream::Solutions, 2 );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1 $n=2" ) );
        // Whether the query had stopped at $n=1 before the demand came --
        // and said Running then too -- is the engine's timing; what it
        // sends, and where it ends up, are not.
        const std::string statuses = d.statusesOf( qid );
        UT_CHECK_MSG( statuses == "Running" || statuses == "Running | Running",
                      "stopped once at most before the demand, and once after" );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );
    } );

    registry.add( "cancel stops a query waiting to be asked, and frees its job", []() {
        Demand d;
        const us::QueryId qid = d.start( "noisy( $n )", 2 );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );
        d.session.cancel( qid );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Running | Aborted: stopped" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );

        // Nothing more comes of it.
        const size_t before = d.eventsOf( qid );
        d.more( qid, 5 );
        UT_CHECK_EQ( d.eventsOf( qid ), before );
        UT_CHECK_EQ( d.printedBy( qid ), std::string( "print: 0\nprint: 1\nprint: 2\n" ) );
    } );

    registry.add( "a cancelled query's answers are kept for inspect, if it was to keep them", []() {
        Demand d;
        const us::QueryId qid = d.start( "nat( $n )", 2, true );
        d.session.cancel( qid );
        d.session.waitUntilQuiet();
        bool retained = false;
        for( const us::Event& e : d.rec.forQuery( qid ) ) {
            if( const us::QueryStatus* st = std::get_if<us::QueryStatus>( &e.body ) ) {
                retained = st->retained;
            }
        }
        UT_CHECK( retained );
        const us::RequestId req = d.session.inspect( qid, 1, us::ValuePath{ 0 },
                                                     us::ValueBudget() );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.rec.forRequest<us::Expanded>( req ).size(), (size_t) 1 );
    } );

    registry.add( "a demand never lets a query halted in the debugger go on", []() {
        Demand d;
        us::PredicateKey tick;
        tick.name = "tick";
        tick.arity = 1;
        d.session.debug( us::AddBreakpoint{ tick } );
        d.session.waitUntilQuiet();

        // Halted at tick( 0 ); continued, it finds 0, not asked for, and waits.
        const us::QueryId qid = d.start( "gen( $n )", 0 );
        d.session.debug( us::Continue{ qid } );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Running" ) );

        // Asked for it: sent, and on to the next halt, at tick( 1 ).
        d.more( qid, 1 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0" ) );
        size_t halts = 0;
        for( const us::Event& e : d.rec.forQuery( qid ) ) {
            if( const us::TraceEvent* t = std::get_if<us::TraceEvent>( &e.body ) ) {
                if( t->halted ) { ++halts; }
            }
        }
        UT_CHECK_EQ( halts, (size_t) 2 );

        // A demand now is owed, not a Continue: the query stays halted.
        const size_t before = d.eventsOf( qid );
        d.more( qid, 1 );
        UT_CHECK_EQ( d.eventsOf( qid ), before );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );

        // Continued, it sends the answer the demand asked for.
        d.session.debug( us::Continue{ qid } );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1" ) );
        d.session.cancel( qid );
        d.session.waitUntilQuiet();
    } );

    registry.add( "release stops an endless generator while it runs", []() {
        Demand d;
        us::QueryOptions options;
        options.initialDemand = 0xffffffffu;
        const us::QueryId qid = d.session.solve( "nat( $n )", options );
        d.session.release( qid );
        // It would never be quiet if the job ran on.
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
        UT_CHECK_EQ( d.answers( "p( $x )" ), std::string( "$x=1\n$x=2\n" ) );
    } );

    registry.add( "cancel stops an endless generator while it runs, at its next answer", []() {
        Demand d;
        us::QueryOptions options;
        options.initialDemand = 0xffffffffu;
        const us::QueryId qid = d.session.solve( "nat( $n )", options );
        d.session.cancel( qid );
        // It would never be quiet if the job ran on.
        d.session.waitUntilQuiet();
        const std::string statuses = d.statusesOf( qid );
        UT_CHECK_EQ( statuses.substr( 0, 8 ), std::string( "Aborted:" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );

        // No answer follows the end, and the engine is free for the next.
        bool ended = false;
        for( const us::Event& e : d.rec.forQuery( qid ) ) {
            if( std::get_if<us::QueryStatus>( &e.body ) ) { ended = true; }
            UT_CHECK_MSG( !( ended && std::get_if<us::Solution>( &e.body ) ),
                          "an answer after the query ended" );
        }
        UT_CHECK_EQ( d.answers( "p( $x )" ), std::string( "$x=1\n$x=2\n" ) );
    } );

    registry.add( "release ends a query waiting to be asked, quietly, and frees its job", []() {
        Demand d;
        const us::QueryId qid = d.start( "nat( $n )", 1, true );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );
        const size_t before = d.eventsOf( qid );
        d.session.release( qid );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
        UT_CHECK_EQ( d.eventsOf( qid ), before );
        d.more( qid, 3 );
        UT_CHECK_EQ( d.eventsOf( qid ), before );
    } );

    registry.add( "a query waiting to be asked keeps its answers for inspect, and holds up nothing", []() {
        Demand d;
        const us::QueryId qid = d.start( "nat( $n )", 2, true );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );

        const us::RequestId req = d.session.inspect( qid, 1, us::ValuePath{ 0 },
                                                     us::ValueBudget() );
        d.session.waitUntilQuiet();
        const std::vector<us::Expanded> got = d.rec.forRequest<us::Expanded>( req );
        UT_CHECK_EQ( got.size(), (size_t) 1 );
        if( got.size() == 1 ) {
            UT_CHECK_EQ( us::toDisplayString( got[0].value ), std::string( "1" ) );
        }

        // Other queries and requests go on while it waits.
        UT_CHECK_EQ( d.answers( "p( $x )" ), std::string( "$x=1\n$x=2\n" ) );
        d.transcript( "p( 3 );\n" );
        UT_CHECK_EQ( d.answers( "p( $x )" ), std::string( "$x=1\n$x=2\n$x=3\n" ) );

        d.more( qid, 1 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$n=0 $n=1 $n=2" ) );
    } );

    registry.add( "load ends a query waiting to be asked, and does not wait for it", []() {
        Scratch scratch;
        Demand d;
        const std::string image = scratch.path( "w.ufyimg" );
        d.save( image );

        const us::QueryId qid = d.start( "nat( $n )", 1 );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );
        UT_CHECK( d.load( image ).ok );
        UT_CHECK_EQ( d.statusesOf( qid ),
                     std::string( "Running | Aborted: the world it ran in was replaced by load" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
    } );

    registry.add( "closing the session frees a query waiting to be asked", []() {
        Demand d;
        d.start( "nat( $n )", 1 );
        d.start( "nat( $n )", 1 );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 2 );
        d.session.close();
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
    } );

    // -- E8: honest cancel -------------------------------------------------------

    registry.add( "E8 the core says cancel is real", []() {
        Demand d;
        UT_CHECK( d.session.describe().realCancel );
    } );

    /* Started, and left to run a moment: running, not yet stopped. */
    const auto spinning = []( Demand& d, const std::string& goal ) {
        us::QueryOptions options;
        options.initialDemand = 20;
        const us::QueryId qid = d.session.solve( goal, options );
        std::this_thread::sleep_for( std::chrono::milliseconds( 200 ) );
        return qid;
    };
    /* How long until the engine is quiet: how long the goal took to stop. */
    const auto quietIn = []( Demand& d ) {
        const auto began = std::chrono::steady_clock::now();
        d.session.waitUntilQuiet();
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - began );
    };

    registry.add( "E8 cancel stops a goal that runs on without an answer", [spinning, quietIn]() {
        Demand d;
        const us::QueryId qid = spinning( d, "spin( 6000 )" );
        d.session.cancel( qid );
        const auto took = quietIn( d );
        UT_CHECK_MSG( took < std::chrono::seconds( 5 ), "stopped after " << took.count() << " ms" );
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Aborted: stopped" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
        // The one worker is free for the next.
        UT_CHECK_EQ( d.answers( "p( $x )" ), std::string( "$x=1\n$x=2\n" ) );
    } );

    registry.add( "E8 release stops it too, quietly", [spinning, quietIn]() {
        Demand d;
        const us::QueryId qid = spinning( d, "spin( 6000 )" );
        d.session.release( qid );
        const auto took = quietIn( d );
        UT_CHECK_MSG( took < std::chrono::seconds( 5 ), "stopped after " << took.count() << " ms" );
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "" ) );
        UT_CHECK_EQ( d.answers( "p( $x )" ), std::string( "$x=1\n$x=2\n" ) );
    } );

    registry.add( "E8 a findall around it is stopped, and builds nothing from half its search", [spinning, quietIn]() {
        Demand d;
        const us::QueryId qid = spinning( d, "$l = findall( $n, spin( 6000 ) ); print( \"built\" )" );
        d.session.cancel( qid );
        const auto took = quietIn( d );
        UT_CHECK_MSG( took < std::chrono::seconds( 5 ), "stopped after " << took.count() << " ms" );
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Aborted: stopped" ) );
        UT_CHECK_EQ( d.printedBy( qid ), std::string( "" ) );
        UT_CHECK_EQ( d.answers( "p( $x )" ), std::string( "$x=1\n$x=2\n" ) );
    } );

    registry.add( "E8 a query that ended is not touched by a late cancel", []() {
        Demand d;
        const us::QueryId qid = d.start( "p( $x )", 5 );
        d.session.cancel( qid );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.statusesOf( qid ), std::string( "Exhausted | Exhausted" ) );   // not "stopped"
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$x=1 $x=2" ) );
    } );

    return registry.run( "real demand (E11) and cancel (E8)" ) == 0 ? 0 : 1;
}
