/**
 * @file session-debug-test.cpp
 *
 * Lens gate G6, step 2: the session's `debug` verb over a real core. What
 * the contract suite cannot say, because it holds for a core that halts:
 * a breakpoint halting a query with its goal stack (G6.1), stepping one
 * step at a time (G6.2), a halted query waiting alone while other queries
 * and requests go on, a runaway trace held by its credit (G6.4), and what
 * `load` does with a query stopped in the debugger.
 */

#include "session-core.hpp"

#include <map>

namespace {

/*
 * Lines as the parser counts them: q's body goal is on line 4, r's on
 * line 7. A goal given to `solve` is on line 2 of `<session>`: the session
 * wraps it in `query {` on a line of its own before parsing it, the loose
 * end HANDOFF.md lists for parse errors (wrapGoal()).
 */
const char* const kProgram =
    "p( 1 );\n"
    "p( 2 );\n"
    "q( $x ) {\n"
    "    p( $x );\n"
    "}\n"
    "r( $x ) {\n"
    "    q( $x );\n"
    "}\n"
    "s( 7 );\n"
    "s( 8 );\n"
    "loop( $n ) {\n"
    "    loop( $n );\n"
    "}\n";

std::string kindName( us::TraceEvent::Kind kind )
{
    switch( kind ) {
    case us::TraceEvent::Kind::Call:          return "call";
    case us::TraceEvent::Kind::Exit:          return "exit";
    case us::TraceEvent::Kind::Redo:          return "redo";
    case us::TraceEvent::Kind::Fail:          return "fail";
    case us::TraceEvent::Kind::BreakpointHit: return "break";
    }
    return "?";
}

/** `call 1 q( $x )`, with `!` after the kind for a halt. */
std::string stepLine( const us::TraceEvent& e )
{
    return kindName( e.kind ) + ( e.halted ? "!" : "" ) + " "
         + std::to_string( e.depth ) + " " + us::toDisplayString( e.goal );
}

std::string stackLine( const std::vector<us::StackFrame>& stack )
{
    std::string out;
    for( const us::StackFrame& f : stack ) {
        out += ( out.empty() ? "" : " < " ) + std::to_string( f.depth ) + " "
             + us::toDisplayString( f.goal ) + " " + f.key.name + "/"
             + std::to_string( f.key.arity ) + "@" + f.file + ":"
             + std::to_string( f.line );
    }
    return out;
}

us::PredicateKey key( const std::string& name, std::uint32_t arity )
{
    us::PredicateKey k;
    k.name = name;
    k.arity = arity;
    return k;
}

struct Debugger : Core {
    Debugger() { transcript( kProgram ); }

    us::QueryId start( const std::string& goal, bool trace = false,
                       std::uint32_t credit = 0,
                       std::uint32_t initialDemand = 100000 )
    {
        us::QueryOptions options;
        options.initialDemand = initialDemand;
        options.trace = trace;
        options.initialTraceDemand = credit;
        const us::QueryId qid = session.solve( goal, options );
        session.waitUntilQuiet();
        return qid;
    }

    us::RequestId command( const us::DebugCommand& c )
    {
        const us::RequestId req = session.debug( c );
        session.waitUntilQuiet();
        return req;
    }

    bool failed( us::RequestId req ) { return !rec.forRequest<us::Failed>( req ).empty(); }

    std::vector<us::TraceEvent> events( us::QueryId qid )
    {
        std::vector<us::TraceEvent> out;
        for( const us::Event& e : rec.forQuery( qid ) ) {
            if( const us::TraceEvent* t = std::get_if<us::TraceEvent>( &e.body ) ) {
                out.push_back( *t );
            }
        }
        return out;
    }

    /** The query's steps, one line each. */
    std::string steps( us::QueryId qid )
    {
        std::string out;
        for( const us::TraceEvent& t : events( qid ) ) {
            out += stepLine( t ) + "\n";
        }
        return out;
    }

    std::string last( us::QueryId qid )
    {
        const std::vector<us::TraceEvent> all = events( qid );
        return all.empty() ? std::string() : stepLine( all.back() );
    }

    std::string answersOf( us::QueryId qid )
    {
        std::string out;
        for( const us::Event& e : rec.forQuery( qid ) ) {
            if( const us::Solution* s = std::get_if<us::Solution>( &e.body ) ) {
                for( const auto& b : s->bindings ) {
                    out += b.first + "=" + us::toDisplayString( b.second ) + " ";
                }
                out += "\n";
            }
        }
        return out;
    }

    /** The query's last status, `Exhausted` or `Aborted: why`; "" for none. */
    std::string status( us::QueryId qid )
    {
        std::string out;
        for( const us::Event& e : rec.forQuery( qid ) ) {
            if( const us::QueryStatus* s = std::get_if<us::QueryStatus>( &e.body ) ) {
                switch( s->state ) {
                case us::QueryStatus::State::Running:   out = "Running"; break;
                case us::QueryStatus::State::Exhausted: out = "Exhausted"; break;
                case us::QueryStatus::State::Complete:  out = "Complete"; break;
                case us::QueryStatus::State::Failed:    out = "Failed"; break;
                case us::QueryStatus::State::Aborted:   out = "Aborted"; break;
                case us::QueryStatus::State::Blocked:   out = "Blocked"; break;
                }
                if( !s->detail.empty() ) { out += ": " + s->detail; }
            }
        }
        return out;
    }

    /**
     * The key the catalogue lists for name/arity -- with its module, which
     * `source` needs and a stack frame does not carry (a goal is resolved
     * by name and arity), so a front end looks it up as lens does.
     */
    us::PredicateKey listed( const std::string& name, std::uint32_t arity )
    {
        us::ListingFilter filter;
        filter.limit = 100000;
        const us::RequestId req = session.listing( filter );
        session.waitUntilQuiet();
        for( const us::Listing& l : rec.forRequest<us::Listing>( req ) ) {
            for( const us::CatalogueEntry& e : l.entries ) {
                if( e.key.name == name && e.key.arity == arity ) { return e.key; }
            }
        }
        return key( name, arity );
    }

    /** Step from halt to halt until the query is done; every step's line. */
    std::string stepToTheEnd( us::QueryId qid )
    {
        for( int i = 0; i < 10000 && status( qid ).empty(); ++i ) {
            if( failed( command( us::Step{ qid } ) ) ) {
                return "a Step failed\n" + steps( qid );
            }
        }
        return steps( qid );
    }
};

/** A query traced and never stopped: its whole trace, then its answers. */
const char* const kRunTrace =
    "call 0 r( $y )\n"
    "call 1 q( $x )\n"
    "call 2 p( $x )\n"
    "exit 2 p( 1 )\n"
    "exit 1 q( 1 )\n"
    "exit 0 r( 1 )\n"
    "redo 2 p( $x )\n"
    "exit 2 p( 2 )\n"
    "exit 1 q( 2 )\n"
    "exit 0 r( 2 )\n"
    "fail 2 p( $x )\n"
    "fail 1 q( $x )\n"
    "fail 0 r( $y )\n";

const char* const kAnswers = "$y=1 \n$y=2 \n";

} // namespace

int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    registry.add( "a traced query with credit to spare reports every step, then answers", []() {
        Debugger d;
        const us::QueryId qid = d.start( "r( $y )", true, 1000 );
        UT_CHECK_EQ( d.steps( qid ), std::string( kRunTrace ) );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( kAnswers ) );
        UT_CHECK_EQ( d.status( qid ), std::string( "Exhausted" ) );
    } );

    registry.add( "G6.1 a breakpoint halts the query and the goal stack is reported", []() {
        Debugger d;
        UT_CHECK( d.failed( d.command( us::AddBreakpoint{ key( "", 1 ) } ) ) );
        UT_CHECK( !d.failed( d.command( us::AddBreakpoint{ key( "p", 1 ) } ) ) );

        // Not asked to trace: the breakpoint is what attaches the debugger.
        const us::QueryId qid = d.start( "r( $y )" );
        const std::vector<us::TraceEvent> halts = d.events( qid );
        UT_CHECK_EQ( halts.size(), (size_t) 1 );
        UT_CHECK_EQ( d.last( qid ), std::string( "break! 2 p( $x )" ) );
        if( halts.size() == 1 ) {
            UT_CHECK_EQ( halts[0].key.name, std::string( "p" ) );
            UT_CHECK_EQ( halts[0].key.arity, 1u );
            UT_CHECK_EQ( stackLine( halts[0].stack ),
                std::string( "2 p( $x ) p/1@<session>:4 < 1 q( $x ) q/1@<session>:7"
                             " < 0 r( $y ) r/1@<session>:2" ) );
        }
        // Halted, it has not finished, and its job is held.
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string() );
        UT_CHECK_EQ( d.status( qid ), std::string() );

        // StackAt says the same again.
        UT_CHECK( !d.failed( d.command( us::StackAt{ qid } ) ) );
        const std::vector<us::TraceEvent> again = d.events( qid );
        UT_CHECK_EQ( again.size(), (size_t) 2 );
        if( again.size() == 2 ) {
            UT_CHECK_EQ( stepLine( again[1] ), std::string( "break! 2 p( $x )" ) );
            UT_CHECK_EQ( stackLine( again[1].stack ), stackLine( again[0].stack ) );
        }

        // p is called once -- backtracking into it is a REDO -- so Continue
        // runs to the end.
        UT_CHECK( !d.failed( d.command( us::Continue{ qid } ) ) );
        UT_CHECK_EQ( d.events( qid ).size(), (size_t) 2 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( kAnswers ) );
        UT_CHECK_EQ( d.status( qid ), std::string( "Exhausted" ) );

        // Taken away, it halts nothing.
        UT_CHECK( !d.failed( d.command( us::RemoveBreakpoint{ key( "p", 1 ) } ) ) );
        UT_CHECK( d.failed( d.command( us::RemoveBreakpoint{ key( "p", 1 ) } ) ) );
        const us::QueryId free = d.start( "r( $y )" );
        UT_CHECK_EQ( d.events( free ).size(), (size_t) 0 );
        UT_CHECK_EQ( d.answersOf( free ), std::string( kAnswers ) );
    } );

    registry.add( "G6.2 Step goes on one step; StepOver goes over the goals it calls", []() {
        Debugger d;
        d.command( us::AddBreakpoint{ key( "q", 1 ) } );

        const us::QueryId into = d.start( "r( $y )" );
        UT_CHECK_EQ( d.last( into ), std::string( "break! 1 q( $x )" ) );
        d.command( us::Step{ into } );
        UT_CHECK_EQ( d.last( into ), std::string( "call! 2 p( $x )" ) );
        d.command( us::Step{ into } );
        UT_CHECK_EQ( d.last( into ), std::string( "exit! 2 p( 1 )" ) );
        // Every halt carries the stack it halted in.
        const std::vector<us::TraceEvent> halts = d.events( into );
        UT_CHECK_EQ( stackLine( halts.back().stack ),
            std::string( "2 p( 1 ) p/1@<session>:4 < 1 q( 1 ) q/1@<session>:7"
                         " < 0 r( 1 ) r/1@<session>:2" ) );
        d.command( us::Step{ into } );
        UT_CHECK_EQ( d.last( into ), std::string( "exit! 1 q( 1 )" ) );
        d.command( us::Continue{ into } );
        UT_CHECK_EQ( d.answersOf( into ), std::string( kAnswers ) );

        const us::QueryId over = d.start( "r( $y )" );
        UT_CHECK_EQ( d.last( over ), std::string( "break! 1 q( $x )" ) );
        d.command( us::StepOver{ over } );
        UT_CHECK_EQ( d.last( over ), std::string( "exit! 1 q( 1 )" ) );
        d.command( us::StepOver{ over } );
        UT_CHECK_EQ( d.last( over ), std::string( "exit! 0 r( 1 )" ) );
        // From depth 0, over everything deeper: p's REDO and q's EXIT.
        d.command( us::StepOver{ over } );
        UT_CHECK_EQ( d.last( over ), std::string( "exit! 0 r( 2 )" ) );
        d.command( us::Continue{ over } );
        UT_CHECK_EQ( d.steps( over ),
            std::string( "break! 1 q( $x )\nexit! 1 q( 1 )\nexit! 0 r( 1 )\nexit! 0 r( 2 )\n" ) );
        UT_CHECK_EQ( d.answersOf( over ), std::string( kAnswers ) );
        UT_CHECK_EQ( d.status( over ), std::string( "Exhausted" ) );
    } );

    registry.add( "G6.2 stepping from the first goal to the end is the trace, one halt at a time", []() {
        Debugger d;
        d.command( us::AddBreakpoint{ key( "r", 1 ) } );
        const us::QueryId qid = d.start( "r( $y )" );
        std::string expected = kRunTrace;
        expected.replace( 0, std::string( "call 0" ).size(), "break 0" );
        std::string halted;
        std::istringstream lines( expected );
        for( std::string line; std::getline( lines, line ); ) {
            halted += line.substr( 0, line.find( ' ' ) ) + "!" + line.substr( line.find( ' ' ) ) + "\n";
        }
        UT_CHECK_EQ( d.stepToTheEnd( qid ), halted );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( kAnswers ) );
        UT_CHECK_EQ( d.status( qid ), std::string( "Exhausted" ) );
    } );

    registry.add( "a halted query waits alone: queries, define, listing and save go on", []() {
        Scratch scratch;
        Debugger d;
        d.command( us::AddBreakpoint{ key( "p", 1 ) } );
        const us::QueryId halted = d.start( "r( $y )" );
        UT_CHECK_EQ( d.last( halted ), std::string( "break! 2 p( $x )" ) );

        // Another query, its output its own and not the halted one's.
        const us::QueryId other = d.start( "print( \"other\" ); s( $z )" );
        UT_CHECK_EQ( d.answersOf( other ), std::string( "$z=7 \n$z=8 \n" ) );
        UT_CHECK_EQ( d.status( other ), std::string( "Exhausted" ) );
        size_t otherOutput = 0;
        for( const us::Event& e : d.rec.forQuery( other ) ) {
            if( std::get_if<us::Output>( &e.body ) ) { ++otherOutput; }
        }
        UT_CHECK_EQ( otherOutput, (size_t) 1 );
        for( const us::Event& e : d.rec.forQuery( halted ) ) {
            UT_CHECK_MSG( !std::get_if<us::Output>( &e.body ),
                          "output was put down to the halted query" );
        }

        // define, listing, save.
        d.transcript( "t( 1 );\n" );
        UT_CHECK_EQ( d.answers( "t( $w )" ), std::string( "$w=1\n" ) );
        UT_CHECK( d.fingerprint().find( "t/1" ) != std::string::npos );
        d.save( scratch.path( "w.ufyimg" ) );

        // And it is where it was.
        UT_CHECK_EQ( d.status( halted ), std::string() );
        d.command( us::Continue{ halted } );
        UT_CHECK_EQ( d.answersOf( halted ), std::string( kAnswers ) );
    } );

    registry.add( "G6.4 a runaway trace is held at its credit, and cancel stops it", []() {
        Debugger d;
        const us::QueryId runaway = d.start( "loop( 1 )", true, 1000 );
        UT_CHECK_EQ( d.events( runaway ).size(), (size_t) 1000 );
        UT_CHECK_EQ( d.status( runaway ), std::string() );

        // Held, not hogging the engine.
        UT_CHECK_EQ( d.answers( "s( $z )" ), std::string( "$z=7\n$z=8\n" ) );

        // Its stack is as deep as it went.
        d.command( us::StackAt{ runaway } );
        const std::vector<us::TraceEvent> all = d.events( runaway );
        UT_CHECK_EQ( all.size(), (size_t) 1001 );
        UT_CHECK( !all.back().halted );
        UT_CHECK_EQ( all.back().stack.size(), (size_t) 1001 );

        d.session.demand( runaway, us::Stream::Trace, 500 );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.events( runaway ).size(), (size_t) 1501 );
        // A step of a trace is not a halt and carries no stack; only the
        // StackAt answer does. The first of the 500 is the one it stopped
        // before.
        const std::vector<us::TraceEvent> read = d.events( runaway );
        for( size_t i = 0; i < read.size(); ++i ) {
            UT_CHECK( !read[i].halted );
            UT_CHECK_EQ( read[i].stack.empty(), i != 1000 );
        }
        UT_CHECK_EQ( stepLine( read[1001] ), stepLine( read[1000] ) );

        d.session.cancel( runaway );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.status( runaway ), std::string( "Aborted: stopped" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
        d.session.demand( runaway, us::Stream::Trace, 500 );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.events( runaway ).size(), (size_t) 1501 );
        UT_CHECK( d.failed( d.command( us::StackAt{ runaway } ) ) );
    } );

    registry.add( "cancel stops a halted query, and a step needs a halt", []() {
        Debugger d;
        d.command( us::AddBreakpoint{ key( "p", 1 ) } );
        const us::QueryId qid = d.start( "r( $y )" );
        UT_CHECK_EQ( d.last( qid ), std::string( "break! 2 p( $x )" ) );
        d.session.cancel( qid );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.status( qid ), std::string( "Aborted: stopped" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
        UT_CHECK( d.failed( d.command( us::Continue{ qid } ) ) );
        UT_CHECK( d.failed( d.command( us::Step{ qid } ) ) );
        UT_CHECK_EQ( d.events( qid ).size(), (size_t) 1 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string() );

        // A query that is running on is not halted either.
        const us::QueryId traced = d.start( "s( $z )", true, 0 );
        UT_CHECK( d.failed( d.command( us::Step{ traced } ) ) );
        UT_CHECK( d.failed( d.command( us::Step{ 999 } ) ) );
    } );

    registry.add( "cancel stops a running query the debugger is attached to", []() {
        Debugger d;
        // A breakpoint that is never reached still attaches the debugger.
        d.command( us::AddBreakpoint{ key( "nowhere", 0 ) } );
        us::QueryOptions options;
        options.initialDemand = 1;
        const us::QueryId runaway = d.session.solve( "loop( 1 )", options );
        d.session.cancel( runaway );
        d.session.waitUntilQuiet();     // returns only if it stopped
        UT_CHECK_EQ( d.status( runaway ), std::string( "Aborted: stopped" ) );
        UT_CHECK_EQ( d.events( runaway ).size(), (size_t) 0 );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );   // freed, not kept
        UT_CHECK_EQ( d.answers( "s( $z )" ), std::string( "$z=7\n$z=8\n" ) );
    } );

    registry.add( "a query that goes on after a halt has its output put down to it", []() {
        Debugger d;
        d.transcript( "talk( $x ) {\n    p( $x );\n    print( \"said\" );\n}\n" );
        d.command( us::AddBreakpoint{ key( "p", 1 ) } );
        const us::QueryId qid = d.start( "talk( $y )" );
        UT_CHECK_EQ( d.last( qid ), std::string( "break! 1 p( $x )" ) );
        d.command( us::Continue{ qid } );
        size_t said = 0;
        for( const us::Event& e : d.rec.forQuery( qid ) ) {
            if( std::get_if<us::Output>( &e.body ) ) { ++said; }
        }
        UT_CHECK_EQ( said, (size_t) 2 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( kAnswers ) );
    } );

    registry.add( "SetTrace: a default for new queries, and off for one that waits", []() {
        Debugger d;
        // A query started without the debugger cannot be traced later.
        const us::QueryId plain = d.start( "s( $z )" );
        UT_CHECK( d.failed( d.command( us::SetTrace{ plain, true } ) ) );

        d.command( us::SetTrace{ us::kNoQuery, true } );
        const us::QueryId qid = d.start( "r( $y )", false, 0 );
        UT_CHECK_EQ( d.events( qid ).size(), (size_t) 0 );
        UT_CHECK_EQ( d.status( qid ), std::string() );

        // Solutions asked for while it waits are owed, not lost.
        d.session.demand( qid, us::Stream::Solutions, 5 );
        d.session.waitUntilQuiet();

        d.command( us::SetTrace{ qid, false } );
        UT_CHECK_EQ( d.events( qid ).size(), (size_t) 0 );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( kAnswers ) );
        UT_CHECK_EQ( d.status( qid ), std::string( "Exhausted" ) );

        d.command( us::SetTrace{ us::kNoQuery, false } );
        const us::QueryId after = d.start( "r( $y )", false, 0 );
        UT_CHECK_EQ( d.answersOf( after ), std::string( kAnswers ) );
    } );

    registry.add( "a demand made while a traced query waits is spent as its solutions are found", []() {
        /* Engine item E11: the solution asked for is sent when the trace
         * reaches it, and the next one, not asked for, stops the query --
         * trace credit or not -- until it is. */
        Debugger d;
        const us::QueryId qid = d.start( "r( $y )", true, 0, 0 );
        d.session.demand( qid, us::Stream::Solutions, 1 );
        d.session.waitUntilQuiet();
        d.session.demand( qid, us::Stream::Trace, 1000 );
        d.session.waitUntilQuiet();
        const std::string trace( kRunTrace );
        const std::string toSecond = trace.substr( 0, trace.find( "fail" ) );
        UT_CHECK_EQ( d.steps( qid ), toSecond );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( "$y=1 \n" ) );
        UT_CHECK_EQ( d.status( qid ), std::string( "Running" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 1 );

        d.session.demand( qid, us::Stream::Solutions, 1 );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.steps( qid ), trace );
        UT_CHECK_EQ( d.answersOf( qid ), std::string( kAnswers ) );
        UT_CHECK_EQ( d.status( qid ), std::string( "Exhausted" ) );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
    } );

    registry.add( "load ends the queries stopped in the debugger, and does not wait for them", []() {
        Scratch scratch;
        Debugger d;
        const std::string image = scratch.path( "w.ufyimg" );
        d.save( image );

        d.command( us::AddBreakpoint{ key( "p", 1 ) } );
        const us::QueryId halted = d.start( "r( $y )" );
        const us::QueryId waiting = d.start( "s( $z )", true, 1 );
        UT_CHECK_EQ( d.last( halted ), std::string( "break! 2 p( $x )" ) );
        UT_CHECK_EQ( d.events( waiting ).size(), (size_t) 1 );

        d.mustLoad( image );
        const std::string why = "Aborted: the world it ran in was replaced by load";
        UT_CHECK_EQ( d.status( halted ), why );
        UT_CHECK_EQ( d.status( waiting ), why );
        UT_CHECK_EQ( d.session.stoppedJobs(), (size_t) 0 );
        UT_CHECK( d.failed( d.command( us::Continue{ halted } ) ) );
        d.session.demand( waiting, us::Stream::Trace, 100 );
        d.session.waitUntilQuiet();
        UT_CHECK_EQ( d.events( waiting ).size(), (size_t) 1 );

        // The new world answers, and the breakpoint is still the session's.
        const us::QueryId again = d.start( "r( $y )" );
        UT_CHECK_EQ( d.last( again ), std::string( "break! 2 p( $x )" ) );
        d.command( us::Continue{ again } );
        UT_CHECK_EQ( d.answersOf( again ), std::string( kAnswers ) );

        // A load that fails leaves a stopped query as it was.
        const us::QueryId kept = d.start( "r( $y )" );
        UT_CHECK( !d.load( scratch.path( "missing.ufyimg" ) ).ok );
        UT_CHECK_EQ( d.status( kept ), std::string() );
        d.command( us::Continue{ kept } );
        UT_CHECK_EQ( d.answersOf( kept ), std::string( kAnswers ) );
    } );

    registry.add( "G6.2 a definition says where its clauses were written, so a halted goal is found in it", []() {
        Debugger d;
        /* Comments above a clause are kept with it (E5), so its text starts
         * before its head; the second clause is apart from the first. */
        const char* const lib =
            "// leads with\n"           // 1
            "// two comment lines\n"    // 2
            "t( $x ) {\n"               // 3
            "    /* a block\n"          // 4
            "       comment */\n"       // 5
            "    p( $x );\n"            // 6
            "}\n"                       // 7
            "\n"                        // 8
            "u( 1 );\n"                 // 9
            "t( $x ) { s( $x ); }\n";   // 10
        d.module( lib, "lib.ufy" );

        d.command( us::AddBreakpoint{ key( "p", 1 ) } );
        const us::QueryId qid = d.start( "t( $y )" );
        const std::vector<us::TraceEvent> halts = d.events( qid );
        UT_CHECK_EQ( halts.size(), (size_t) 1 );
        if( halts.size() != 1 || halts[0].stack.size() < 2 ) { return; }
        const us::StackFrame& at = halts[0].stack[0];
        UT_CHECK_EQ( at.file + ":" + std::to_string( at.line ), std::string( "lib.ufy:6" ) );

        // The definition the halted goal is written in: the caller's.
        d.session.source( d.listed( halts[0].stack[1].key.name,
                                   halts[0].stack[1].key.arity ) );
        d.session.waitUntilQuiet();
        const std::vector<us::SourceText> texts = d.rec.all<us::SourceText>();
        UT_CHECK_EQ( texts.size(), (size_t) 1 );
        if( texts.size() != 1 ) { return; }
        const us::SourceText& t = texts[0];
        std::string spans;
        for( const us::ClauseSpan& s : t.clauses ) {
            spans += std::to_string( s.textLine ) + "=" + s.file + ":"
                   + std::to_string( s.line ) + " ";
        }
        UT_CHECK_EQ( spans, std::string( "0=lib.ufy:1 7=lib.ufy:10 " ) );

        // So the goal's line is the text's line 5, and that is the goal.
        std::vector<std::string> lines;
        std::istringstream in( t.text );
        for( std::string line; std::getline( in, line ); ) { lines.push_back( line ); }
        UT_CHECK_EQ( lines.size(), (size_t) 8 );
        if( lines.size() == 8 ) {
            UT_CHECK_EQ( lines[ at.line - t.clauses[0].line + t.clauses[0].textLine ],
                         std::string( "    p( $x );" ) );
        }
        d.command( us::Continue{ qid } );

        // A predicate typed at the prompt is named as the trace names it.
        d.session.source( d.listed( "q", 1 ) );
        d.session.waitUntilQuiet();
        const std::vector<us::SourceText> typed = d.rec.all<us::SourceText>();
        UT_CHECK_EQ( typed.size(), (size_t) 2 );
        if( typed.size() == 2 ) {
            UT_CHECK_EQ( typed[1].clauses.size(), (size_t) 1 );
            if( typed[1].clauses.size() == 1 ) {
                UT_CHECK_EQ( typed[1].clauses[0].file + ":"
                                 + std::to_string( typed[1].clauses[0].line ),
                             std::string( "<session>:3" ) );
            }
        }

        // A fact a query asserted was written nowhere: line 0, no file.
        d.start( "assert( w( 5 ) )" );
        d.session.source( d.listed( "w", 1 ) );
        d.session.waitUntilQuiet();
        const std::vector<us::SourceText> asserted = d.rec.all<us::SourceText>();
        UT_CHECK_EQ( asserted.size(), (size_t) 3 );
        if( asserted.size() == 3 ) {
            UT_CHECK_EQ( asserted[2].clauses.size(), (size_t) 1 );
            if( asserted[2].clauses.size() == 1 ) {
                UT_CHECK_EQ( asserted[2].clauses[0].line, 0u );
                UT_CHECK_EQ( asserted[2].clauses[0].file, std::string() );
            }
        }
    } );

    return registry.run( "the session's debugger (G6 step 2)" ) == 0 ? 0 : 1;
}
