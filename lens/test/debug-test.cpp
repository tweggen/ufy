/**
 * @file debug-test.cpp
 *
 * Gate G6 -- Debug -- lens's side, asserted on the model.
 *
 * Two halves. The first folds hand-built events, for what is easiest to
 * state as events: a core with no debugger (G6.3), a trace far past what
 * lens keeps (G6.4), a halt from a query the panel is not showing. The
 * second drives a real engine through the bridge, as `--script` does: a
 * breakpoint halting a query with its goal stack (G6.1), stepping one goal
 * at a time with Source marking it (G6.2), F9 reading a runaway trace a
 * batch at a time (G6.4), and the help topic (H).
 */

#include "session-rig.hpp"
#include "value-builders.hpp"

#include "../src/model/view.hpp"
#include "vault-unify-local-session.hpp"

#include <algorithm>

namespace {

using namespace lens_test;

// -- the model alone --------------------------------------------------------

Model makeModel( const char* layout = "debug", int w = 120, int h = 40 )
{
    Model model;
    model.setGeometry( w, h );
    registerShellCommands( model );
    model.keymap() = defaultKeymap();
    applyStockLayout( model, layout );
    model.rebuildHelp();
    return model;
}

/** What describe() says of a core that debugs, or of one that does not. */
us::Capabilities caps( bool debug )
{
    us::Capabilities c;
    c.coreName = "test-core";
    c.debug = debug;
    return c;
}

std::vector<CommandRequest> keys( Model& model, const char* text )
{
    std::vector<CommandRequest> all;
    KeySeq seq;
    if ( !parseKeySeq( text, seq ) ) {
        UT_FAIL( "the test itself has a bad key sequence: '" << text << "'" );
    }
    for ( const Key& key : seq ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = key;
        const std::vector<CommandRequest> some = fold( model, event );
        all.insert( all.end(), some.begin(), some.end() );
    }
    return all;
}

std::size_t countKind( const std::vector<CommandRequest>& requests,
                       const std::string& kind )
{
    return (std::size_t) std::count_if(
        requests.begin(), requests.end(),
        [ & ]( const CommandRequest& r ) { return r.kind == kind; } );
}

void focusPanel( Model& model, PanelKind kind )
{
    for ( int i = 0; i < 24; ++i ) {
        const Buffer* focused = model.focusedBuffer();
        if ( focused && focused->kind == kind ) {
            return;
        }
        keys( model, "C-x o" );
    }
    UT_FAIL( "could not focus the panel" );
}

us::Event queryEvent( us::QueryId q, us::EventBody body )
{
    us::Event event;
    event.header.query = q;
    event.body = std::move( body );
    return event;
}

us::PredicateKey pk( const char* name, std::uint32_t arity )
{
    us::PredicateKey k;
    k.name = name;
    k.arity = arity;
    return k;
}

us::TraceEvent step( us::TraceEvent::Kind kind, std::uint32_t depth,
                     const char* name, us::Value goal )
{
    us::TraceEvent e;
    e.kind = kind;
    e.depth = depth;
    e.key = pk( name, (std::uint32_t) goal.args.size() );
    e.goal = goal;
    return e;
}

us::StackFrame frame( std::uint32_t depth, const char* name, us::Value goal,
                      const char* file, std::uint32_t line )
{
    us::StackFrame f;
    f.depth = depth;
    f.key = pk( name, (std::uint32_t) goal.args.size() );
    f.goal = goal;
    f.file = file;
    f.line = line;
    return f;
}

/** The halt at p( $x ), called from q, called from the query r( $y ). */
us::TraceEvent haltAtP()
{
    us::TraceEvent e = step( us::TraceEvent::Kind::BreakpointHit, 2, "p",
                             vCons( "p", { vVar( "$x" ) } ) );
    e.halted = true;
    e.stack.push_back( frame( 2, "p", vCons( "p", { vVar( "$x" ) } ), "lib.ufy", 4 ) );
    e.stack.push_back( frame( 1, "q", vCons( "q", { vVar( "$x" ) } ), "lib.ufy", 7 ) );
    e.stack.push_back( frame( 0, "r", vCons( "r", { vVar( "$y" ) } ), "<session>", 2 ) );
    return e;
}

/** The text of every row of one kind, joined with `|`. */
std::string rowsOf( const Model& model, TraceRow::Kind kind )
{
    std::string out;
    for ( const TraceRow& row : traceRows( model.debugger() ) ) {
        if ( row.kind == kind ) {
            out += ( out.empty() ? "" : "|" ) + row.text;
        }
    }
    return out;
}

std::string screenOf( const Model& model ) { return view( model ).toText(); }

std::string hintLine( const Model& model )
{
    const std::string screen = screenOf( model );
    std::string::size_type end = screen.find_last_not_of( "\n" );
    std::string::size_type start = screen.rfind( '\n', end );
    return screen.substr( start + 1, end - start );
}

// -- a real engine ----------------------------------------------------------

/*
 * Lines as the parser counts them: q's body goal is on line 4 of lib.ufy,
 * r's on line 7. Given as a module's text rather than typed, so a
 * definition spans lines and the Source mark has more than one to choose.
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
    "loop( $n ) {\n"
    "    loop( $n );\n"
    "}\n";

void program( Rig& rig )
{
    us::Origin origin;
    origin.kind = us::Origin::Kind::Module;
    origin.file = "lib.ufy";
    rig.bridge().session().define( kProgram, origin, us::OverwritePolicy::Append );
    rig.settle();
}

/** M-x debug.breakpoint, the offer cleared, `name` typed, Enter. */
void breakpoint( Rig& rig, const char* name )
{
    rig.press( "M-x" );
    rig.type( "debug.breakpoint" );
    rig.press( "Enter" );
    rig.press( "C-u" );
    rig.type( name );
    rig.press( "Enter" );
}

std::size_t stoppedJobs( Rig& rig )
{
    return dynamic_cast<vault::unify::session::LocalSession&>(
               rig.bridge().session() ).stoppedJobs();
}

/** The Source panel's marked line, or "" when none is. */
std::string markedLine( Rig& rig )
{
    const SourceDefinition& d = rig.model().sourceDefinition();
    if ( d.highlight < 0 || d.dirty ) {
        return std::string();
    }
    return predicateName( d.key ) + ": " + d.editor.line( (std::size_t) d.highlight );
}

std::string stopLine( const DebugState& d )
{
    return traceKindName( d.stop.kind ) + " " + std::to_string( d.stop.depth ) + " "
         + renderValue( d.stop.goal );
}

} // namespace

int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    // -- G6.3: a core with no debugger ----------------------------------------

    registry.add( "G6.3 the Trace panel says unavailable, and why", []() {
        Model model = makeModel();
        model.setCapabilities( caps( false ) );
        const std::string screen = screenOf( model );
        UT_CHECK( screen.find( "unavailable" ) != std::string::npos );
        UT_CHECK( screen.find( "the core reports debug: false" ) != std::string::npos );

        /* Without a session at all, it says that instead. */
        Model bare = makeModel();
        const std::string none = screenOf( bare );
        UT_CHECK( none.find( "unavailable" ) != std::string::npos );
        UT_CHECK( none.find( "no engine" ) != std::string::npos );
    } );

    registry.add( "G6.3 with debug false, the debug commands ask nothing and say so", []() {
        Model model = makeModel();
        model.setCapabilities( caps( false ) );
        (void) model.takeRequests();
        focusPanel( model, PanelKind::Transcript );
        keys( model, "r ( $ y )" );
        UT_CHECK_EQ( keys( model, "F9" ).size(), std::size_t( 0 ) );
        UT_CHECK_EQ( model.message(), std::string( "Trace is not available here" ) );
        UT_CHECK_EQ( keys( model, "F7" ).size(), std::size_t( 0 ) );
        UT_CHECK_EQ( model.message(), std::string( "Step is not available here" ) );
        /* Not on the hint line, either: nothing is halted. */
        UT_CHECK( hintLine( model ).find( "F7" ) == std::string::npos );
    } );

    registry.add( "G6.3 a debug command the core refuses is said, not crashed on", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        /* A breakpoint lens listed, which the core then refused. */
        model.debugger().breakpoints.push_back( pk( "p", 1 ) );
        model.noteDebugRequest( 41, "add", pk( "p", 1 ) );
        us::Failed refused;
        refused.req = 41;
        refused.reason = "debugging is not supported by this core";
        us::Event event;
        event.body = refused;
        model.foldSession( event );
        UT_CHECK( model.debugger().breakpoints.empty() );
        UT_CHECK( model.message().find( "debugging is not supported" ) != std::string::npos );

        /* A step refused: said, and nothing else moves. */
        model.noteDebugRequest( 42, "step" );
        refused.req = 42;
        refused.reason = "the query is not halted";
        event.body = refused;
        model.foldSession( event );
        UT_CHECK_EQ( model.message(), std::string( "step: the query is not halted" ) );

        /* One lens did not send is not the debugger's to answer. */
        model.setMessage( "" );
        refused.req = 43;
        event.body = refused;
        model.foldSession( event );
        UT_CHECK_EQ( model.message(), std::string() );
    } );

    // -- the model, from events --------------------------------------------------

    registry.add( "G6.1 a halt renders the goal stack, innermost first", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        model.beginQuery( 7 );
        model.foldSession( queryEvent( 7, haltAtP() ) );
        UT_CHECK( model.debugger().halted );
        UT_CHECK_EQ( rowsOf( model, TraceRow::Kind::Frame ),
                     std::string( "\xe2\x96\xb6 2 p( $x )  lib.ufy:4|  1 q( $x )  lib.ufy:7"
                                  "|  0 r( $y )  <session>:2" ) );
        const std::vector<TraceRow> rows = traceRows( model.debugger() );
        UT_CHECK( model.debugger().cursor >= 0
                  && model.debugger().cursor < (int) rows.size() );
        UT_CHECK( rows[ (std::size_t) model.debugger().cursor ].kind == TraceRow::Kind::Frame );
        const std::string screen = screenOf( model );
        UT_CHECK( screen.find( "query 7 \xc2\xb7 halted at break p( $x )" ) != std::string::npos );
        UT_CHECK( screen.find( "\xe2\x96\xb6 2 p( $x )" ) != std::string::npos );

        /* The step keys are on the hint line now, and first. */
        UT_CHECK_EQ( hintLine( model ).substr( 0, 34 ),
                     std::string( "F4 Continue  F7 Step  F8 Step over" ) );

        /* Down at the end of a query not traced: nothing to read, and said. */
        focusPanel( model, PanelKind::Trace );
        UT_CHECK_EQ( keys( model, "End Down" ).size(), std::size_t( 0 ) );
        UT_CHECK_EQ( model.message(), std::string( "no query is traced \xc2\xb7 F9 traces the line" ) );

        /* F7 asks for the step, and the panel says it runs on. */
        const std::vector<CommandRequest> asked = keys( model, "F7" );
        UT_CHECK_EQ( countKind( asked, "debug" ), std::size_t( 1 ) );
        UT_CHECK_EQ( asked[0].text, std::string( "step" ) );
        UT_CHECK_EQ( asked[0].handle, std::uint64_t( 7 ) );
        UT_CHECK( !model.debugger().halted );
        UT_CHECK_EQ( keys( model, "F7" ).size(), std::size_t( 0 ) );
    } );

    registry.add( "G6.4 a trace asks for one batch at a time, and holds a bounded number", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        model.beginQuery( 7, kTraceBatch );
        /* Started with its first batch asked for: not waiting, asks nothing. */
        UT_CHECK( !traceWaiting( model.debugger() ) );
        focusPanel( model, PanelKind::Trace );
        UT_CHECK_EQ( countKind( keys( model, "End Down" ), "demand-trace" ), std::size_t( 0 ) );
        UT_CHECK_EQ( model.message(), std::string( "more steps are already on their way" ) );
        for ( std::uint32_t i = 0; i < kTraceBatch; ++i ) {
            model.foldSession( queryEvent( 7, step( us::TraceEvent::Kind::Call, i, "loop",
                                                    vCons( "loop", { vInt( 1 ) } ) ) ) );
        }
        UT_CHECK( traceWaiting( model.debugger() ) );
        focusPanel( model, PanelKind::Trace );
        keys( model, "End" );
        /* Five Downs at the end, nothing answered: one demand. */
        std::vector<CommandRequest> asked;
        for ( int i = 0; i < 5; ++i ) {
            const std::vector<CommandRequest> some = keys( model, "Down" );
            asked.insert( asked.end(), some.begin(), some.end() );
        }
        UT_CHECK_EQ( countKind( asked, "demand-trace" ), std::size_t( 1 ) );
        UT_CHECK_EQ( model.message(), std::string( "more steps are already on their way" ) );
        UT_CHECK( !traceWaiting( model.debugger() ) );

        /* Read far enough, it keeps the newest and says what it let go. */
        model.debugger().credit = kTraceKept * 2;
        for ( std::size_t i = 0; i < kTraceKept + 10 - kTraceBatch; ++i ) {
            model.foldSession( queryEvent( 7, step( us::TraceEvent::Kind::Call, 3, "loop",
                                                    vCons( "loop", { vInt( 1 ) } ) ) ) );
        }
        UT_CHECK_EQ( model.debugger().steps.size(), kTraceKept );
        UT_CHECK_EQ( model.debugger().dropped, std::uint64_t( 10 ) );
        UT_CHECK( rowsOf( model, TraceRow::Kind::Note ).find( "\xe2\x80\xa6 10 earlier steps not kept" )
                  != std::string::npos );
    } );

    registry.add( "a halt puts the Trace panel on screen, and leaves the keyboard where it was", []() {
        Model model = makeModel( "run" );
        model.setCapabilities( caps( true ) );
        focusPanel( model, PanelKind::Transcript );
        bool traceShown = false;
        for ( TileId tile : model.layout().tiles() ) {
            const Buffer* b = model.buffer( model.layout().bufferOf( tile ) );
            traceShown = traceShown || ( b && b->kind == PanelKind::Trace );
        }
        UT_CHECK( !traceShown );
        model.beginQuery( 7 );
        model.foldSession( queryEvent( 7, haltAtP() ) );
        for ( TileId tile : model.layout().tiles() ) {
            const Buffer* b = model.buffer( model.layout().bufferOf( tile ) );
            traceShown = traceShown || ( b && b->kind == PanelKind::Trace );
        }
        UT_CHECK( traceShown );
        UT_CHECK( model.focusedBuffer() && model.focusedBuffer()->kind == PanelKind::Transcript );
    } );

    registry.add( "a definition shown that is not the halted goal's is not marked", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        us::CatalogueEntry q;
        q.key = pk( "q", 1 );
        q.clauseCount = 1;
        model.catalogue().entries.push_back( q );
        model.beginQuery( 7 );
        model.foldSession( queryEvent( 7, haltAtP() ) );
        UT_CHECK_EQ( countKind( model.takeRequests(), "source" ), std::size_t( 1 ) );

        /* The user picks s/1 meanwhile; its text spans the halted line too. */
        SourceDefinition& d = model.sourceDefinition();
        d.pending = true;
        d.pendingKey = pk( "s", 1 );
        us::SourceText text;
        text.key = pk( "s", 1 );
        text.text = "s( $x ) {\n    t( $x );\n    p( $x );\n    u( $x );\n}\n";
        us::ClauseSpan span;
        span.file = "lib.ufy";
        span.line = 1;
        text.clauses.push_back( span );
        us::Event event;
        event.body = text;
        model.foldSession( event );
        UT_CHECK( model.sourceDefinition().key == pk( "s", 1 ) );
        UT_CHECK_EQ( model.sourceDefinition().highlight, -1 );
    } );

    registry.add( "a halt from a query not shown is let go on while one is stopped here", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        model.beginQuery( 7 );
        model.foldSession( queryEvent( 7, haltAtP() ) );
        (void) model.takeRequests();
        model.foldSession( queryEvent( 9, haltAtP() ) );
        const std::vector<CommandRequest> asked = model.takeRequests();
        UT_CHECK_EQ( countKind( asked, "debug" ), std::size_t( 1 ) );
        if ( !asked.empty() ) {
            UT_CHECK_EQ( asked[0].text, std::string( "continue" ) );
            UT_CHECK_EQ( asked[0].handle, std::uint64_t( 9 ) );
        }
        UT_CHECK_EQ( model.debugger().query, us::QueryId( 7 ) );

        /* With nothing stopped here, the panel takes the one that halted. */
        us::QueryStatus done;
        done.state = us::QueryStatus::State::Exhausted;
        model.foldSession( queryEvent( 7, done ) );
        model.foldSession( queryEvent( 9, haltAtP() ) );
        UT_CHECK_EQ( model.debugger().query, us::QueryId( 9 ) );
        UT_CHECK( model.debugger().halted );
        UT_CHECK_EQ( countKind( model.takeRequests(), "debug" ), std::size_t( 0 ) );
    } );

    registry.add( "E11 a query stopped for its answers waits for them, not for its trace to be read", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        model.beginQuery( 7, 2 );
        us::QueryStatus running;
        running.state = us::QueryStatus::State::Running;
        const DebugState& d = model.debugger();

        /* Its two steps of credit spent, and then stopped for its answers:
         * it waits for those, and Down past the end of the trace knows it. */
        model.foldSession( queryEvent( 7, step( us::TraceEvent::Kind::Call, 0, "p",
                                                vCons( "p", { vVar( "$x" ) } ) ) ) );
        model.foldSession( queryEvent( 7, step( us::TraceEvent::Kind::Exit, 0, "p",
                                                vCons( "p", { vInt( 1 ) } ) ) ) );
        UT_CHECK( traceWaiting( d ) );
        model.foldSession( queryEvent( 7, running ) );
        UT_CHECK( d.waitingAnswers );
        UT_CHECK( !traceWaiting( d ) );
        UT_CHECK( model.sessionStatus().find( "waiting to be read" ) == std::string::npos );
        focusPanel( model, PanelKind::Trace );
        keys( model, "End" );
        keys( model, "Down" );
        UT_CHECK_EQ( countKind( model.takeRequests(), "demand-trace" ), std::size_t( 0 ) );

        /* While it waits, a halt from another query is let go on. */
        model.foldSession( queryEvent( 9, haltAtP() ) );
        UT_CHECK_EQ( countKind( model.takeRequests(), "debug" ), std::size_t( 1 ) );
        UT_CHECK_EQ( model.debugger().query, us::QueryId( 7 ) );

        /* An answer arriving says it goes on; so does a step. */
        us::Solution answer;
        model.foldSession( queryEvent( 7, answer ) );
        UT_CHECK( !d.waitingAnswers );
        model.foldSession( queryEvent( 7, running ) );
        UT_CHECK( d.waitingAnswers );
        model.foldSession( queryEvent( 7, step( us::TraceEvent::Kind::Redo, 0, "p",
                                                vCons( "p", { vVar( "$x" ) } ) ) ) );
        UT_CHECK( !d.waitingAnswers );

        /* And its end ends the wait. */
        model.foldSession( queryEvent( 7, running ) );
        us::QueryStatus done;
        done.state = us::QueryStatus::State::Exhausted;
        model.foldSession( queryEvent( 7, done ) );
        UT_CHECK( !d.waitingAnswers );
        UT_CHECK( d.finished );
    } );

    registry.add( "a halt does not throw away an edit in Source", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        us::CatalogueEntry q;
        q.key = pk( "q", 1 );
        q.key.module = 3;
        q.clauseCount = 1;
        model.catalogue().entries.push_back( q );
        SourceDefinition& d = model.sourceDefinition();
        d.set = true;
        d.key = pk( "s", 1 );
        d.editor.setText( "s( 7 );  // being edited" );
        d.dirty = true;
        model.setSourceShows( Model::SourceShows::Definition );
        model.beginQuery( 7 );
        (void) model.takeRequests();
        model.foldSession( queryEvent( 7, haltAtP() ) );
        UT_CHECK_EQ( countKind( model.takeRequests(), "source" ), std::size_t( 0 ) );
        UT_CHECK( model.sourceDefinition().dirty );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(),
                     std::string( "s( 7 );  // being edited" ) );
        UT_CHECK( model.message().find( "unsent edit" ) != std::string::npos );
    } );

    registry.add( "G6.2 a goal's line is found among its definition's clauses", []() {
        /* Two definitions typed at the prompt, both numbered from 1. */
        std::vector<us::ClauseSpan> spans( 3 );
        spans[0].textLine = 0; spans[0].file = "<session>"; spans[0].line = 1;
        spans[1].textLine = 3; spans[1].file = "<session>"; spans[1].line = 1;
        spans[2].textLine = 4; spans[2].file = "lib.ufy";   spans[2].line = 20;
        const std::vector<std::string> lines = {
            "q( $x ) {", "    s( $x );", "}", "q( $x ) { p( $x ); }",
            "q( $x ) {", "    p( $x );", "}"
        };
        UT_CHECK_EQ( locateSourceLine( spans, lines, "<session>", 2, "s" ), 1 );
        UT_CHECK_EQ( locateSourceLine( spans, lines, "<session>", 1, "p" ), 3 );
        UT_CHECK_EQ( locateSourceLine( spans, lines, "<session>", 1, "x" ), 0 );
        UT_CHECK_EQ( locateSourceLine( spans, lines, "lib.ufy", 21, "p" ), 5 );
        UT_CHECK_EQ( locateSourceLine( spans, lines, "lib.ufy", 24, "p" ), -1 );
        UT_CHECK_EQ( locateSourceLine( spans, lines, "other.ufy", 1, "p" ), -1 );
        UT_CHECK_EQ( locateSourceLine( std::vector<us::ClauseSpan>(), lines, "lib.ufy", 21, "p" ), -1 );
    } );

    // -- a real engine --------------------------------------------------------------

    registry.add( "G6.1 a breakpoint halts the query and its goal stack renders", []() {
        Rig rig( "debug" );
        program( rig );
        breakpoint( rig, "p/1" );
        UT_CHECK_EQ( rig.asked( "breakpoint" ), std::size_t( 1 ) );
        UT_CHECK_EQ( rowsOf( rig.model(), TraceRow::Kind::Breakpoint ),
                     std::string( "\xe2\x97\x8f p/1" ) );

        rig.submit( "r( $y )" );
        const DebugState& d = rig.model().debugger();
        UT_CHECK_MSG( d.halted, "not halted:" << rig.dump() );
        UT_CHECK_EQ( stopLine( d ), std::string( "break 2 p( $x )" ) );
        UT_CHECK_EQ( rowsOf( rig.model(), TraceRow::Kind::Frame ),
                     std::string( "\xe2\x96\xb6 2 p( $x )  lib.ufy:4|  1 q( $x )  lib.ufy:7"
                                  "|  0 r( $y )  <session>:2" ) );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 1 ) );
        UT_CHECK( rig.model().sessionStatus().find( "halted" ) != std::string::npos );

        bool said = false;
        for ( const TranscriptEntry& e : rig.transcript().entries ) {
            said = said || e.text == "-- halted at p( $x ) \xc2\xb7 F7 step \xc2\xb7 F8 over \xc2\xb7 F4 continue";
        }
        UT_CHECK_MSG( said, "the transcript does not say where it halted:" << rig.dump() );

        /* F4 runs it on: p is called once, so to the end and its answers. */
        rig.press( "F4" );
        UT_CHECK( d.finished );
        UT_CHECK( !d.halted );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 2 ) );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 0 ) );

        /* d on the breakpoint clears it, in the core too. */
        rig.focus( PanelKind::Trace );
        rig.press( "Home" );
        while ( traceRows( d )[ (std::size_t) d.cursor ].kind != TraceRow::Kind::Breakpoint ) {
            rig.press( "Down" );
        }
        rig.press( "d" );
        UT_CHECK( d.breakpoints.empty() );
        rig.focus( PanelKind::Transcript );
        rig.submit( "r( $y )" );
        UT_CHECK( !d.halted );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 2 ) );
    } );

    registry.add( "G6.2 stepping advances one goal; Source marks the goal it is at", []() {
        Rig rig( "debug" );
        program( rig );
        breakpoint( rig, "p/1" );
        rig.submit( "r( $y )" );
        const DebugState& d = rig.model().debugger();
        UT_CHECK( d.halted );
        UT_CHECK_EQ( markedLine( rig ), std::string( "q/1:     p( $x );" ) );
        UT_CHECK( screenOf( rig.model() ).find( "\xe2\x96\xb6     p( $x );" ) != std::string::npos );

        /* Each F7 is one step, and Source follows the goal it is at. */
        const char* const expected[][2] = {
            { "exit 2 p( 1 )", "q/1:     p( $x );" },
            { "exit 1 q( 1 )", "r/1:     q( $x );" },
            { "exit 0 r( 1 )", "" },   /* the query's own goal: no definition */
            { "redo 2 p( $x )", "q/1:     p( $x );" },
        };
        for ( const auto& want : expected ) {
            const std::size_t before = d.steps.size();
            rig.press( "F7" );
            UT_CHECK_EQ( d.steps.size(), before + 1 );
            UT_CHECK( d.halted );
            UT_CHECK_EQ( stopLine( d ), std::string( want[0] ) );
            UT_CHECK_EQ( markedLine( rig ), std::string( want[1] ) );
        }

        /* Enter on a frame shows where that one is written. */
        rig.focus( PanelKind::Trace );
        rig.press( "Down" );   /* from the current goal to its caller */
        rig.press( "Enter" );
        UT_CHECK_EQ( markedLine( rig ), std::string( "r/1:     q( $x );" ) );

        /* An edit in Source takes the mark away: its lines may have moved. */
        rig.focus( PanelKind::Source );
        rig.press( "End" );
        rig.type( " " );
        UT_CHECK( rig.model().sourceDefinition().dirty );
        UT_CHECK( screenOf( rig.model() ).find( "halted at line" ) == std::string::npos );
        UT_CHECK( screenOf( rig.model() ).find( "\xe2\x96\xb6     q( $x );" ) == std::string::npos );
        rig.press( "C-z" );
        UT_CHECK( !rig.model().sourceDefinition().dirty );
        UT_CHECK( screenOf( rig.model() ).find( "halted at line" ) != std::string::npos );

        rig.press( "F4" );
        UT_CHECK( d.finished );
        UT_CHECK_EQ( markedLine( rig ), std::string() );
    } );

    registry.add( "C-c stops a halted query, and Source's mark goes with it", []() {
        Rig rig( "debug" );
        program( rig );
        breakpoint( rig, "p/1" );
        rig.submit( "r( $y )" );
        const DebugState& d = rig.model().debugger();
        UT_CHECK( d.halted );
        UT_CHECK_EQ( markedLine( rig ), std::string( "q/1:     p( $x );" ) );
        rig.press( "C-c" );
        UT_CHECK( d.finished );
        UT_CHECK( !d.halted );
        UT_CHECK_EQ( markedLine( rig ), std::string() );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 0 ) );
    } );

    registry.add( "a debug command the real core refuses is put down to it", []() {
        Rig rig( "debug" );
        CommandRequest nameless;
        nameless.kind = "breakpoint";
        nameless.handle = 1;
        rig.issue( nameless );
        UT_CHECK_MSG( rig.model().message().find( "a breakpoint needs a predicate name" )
                          != std::string::npos,
                      "message: " << rig.model().message() );
        CommandRequest step;
        step.kind = "debug";
        step.text = "step";
        step.handle = 12345;
        rig.issue( step );
        UT_CHECK_EQ( rig.model().message(), std::string( "step: no such query" ) );
    } );

    registry.add( "G6.2 F8 steps over the goals the halted one calls", []() {
        Rig rig( "debug" );
        program( rig );
        breakpoint( rig, "q/1" );
        rig.submit( "r( $y )" );
        const DebugState& d = rig.model().debugger();
        UT_CHECK_EQ( stopLine( d ), std::string( "break 1 q( $x )" ) );
        const std::size_t before = d.steps.size();
        rig.press( "F8" );
        UT_CHECK_EQ( stopLine( d ), std::string( "exit 1 q( 1 )" ) );
        UT_CHECK_EQ( d.steps.size(), before + 1 );
        rig.press( "F4" );
        UT_CHECK( d.finished );
    } );

    registry.add( "G6.4 F9 traces the line; a runaway is read a batch at a time", []() {
        Rig rig( "debug" );
        program( rig );

        /* A short trace: all of it, then the answers. */
        rig.type( "r( $y )" );
        rig.press( "F9" );
        const DebugState& d = rig.model().debugger();
        UT_CHECK( d.traced );
        UT_CHECK( d.finished );
        UT_CHECK_EQ( d.steps.size(), std::size_t( 13 ) );
        UT_CHECK_EQ( rowsOf( rig.model(), TraceRow::Kind::Step ).substr( 0, 47 ),
                     std::string( "  call r( $y )|   call q( $x )|    call p( $x )" ) );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 2 ) );

        /* A runaway: held at what was asked for, and waiting to be read. */
        rig.type( "loop( 1 )" );
        rig.press( "F9" );
        UT_CHECK_EQ( d.steps.size(), std::size_t( kTraceBatch ) );
        UT_CHECK( traceWaiting( d ) );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 1 ) );
        UT_CHECK( rig.model().sessionStatus().find( "waiting to be read" ) != std::string::npos );

        /* Down at the end reads the next batch; Down after that scrolls
         * into it, so End first, each time. */
        rig.focus( PanelKind::Trace );
        for ( int i = 0; i < 3; ++i ) {
            rig.press( "End" );
            rig.press( "Down" );
        }
        UT_CHECK_EQ( rig.asked( "demand-trace" ), std::size_t( 3 ) );
        UT_CHECK_EQ( d.steps.size(), std::size_t( 4 * kTraceBatch ) );
        UT_CHECK( traceWaiting( d ) );

        /* C-c stops it for real. */
        rig.press( "C-c" );
        UT_CHECK( d.finished );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 0 ) );
    } );

    registry.add( "a query left halted is cancelled when the next line runs", []() {
        Rig rig( "debug" );
        program( rig );
        breakpoint( rig, "p/1" );
        rig.submit( "r( $y )" );
        const us::QueryId first = rig.lastQuery();
        UT_CHECK( rig.model().debugger().halted );
        rig.submit( "s( $z )" );
        UT_CHECK_EQ( rig.asked( "cancel" ), std::size_t( 1 ) );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 0 ) );
        UT_CHECK( rig.model().debugger().query != first );
        UT_CHECK( !rig.model().debugger().halted );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 1 ) );
    } );

    // -- E11: real demand, as lens shows it --------------------------------------

    registry.add( "E11 an endless generator answers a batch and waits, and the next line lets it go", []() {
        Rig rig( "run" );
        rig.bridge().session().define(
            "nat( 0 );\nnat( $n ) { nat( $m ); $n = $m + 1; }\n",
            us::Origin(), us::OverwritePolicy::Append );
        rig.settle();

        rig.submit( "nat( $n )" );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 20 ) );
        UT_CHECK( rig.model().results().more );
        UT_CHECK( rig.model().sessionStatus().find( "waiting \xc2\xb7 20 so far \xc2\xb7 demand" )
                  != std::string::npos );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 1 ) );

        rig.press( "M-x" );
        rig.type( "query.more" );
        rig.press( "Enter" );
        rig.settle();
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 40 ) );
        UT_CHECK( rig.model().sessionStatus().find( "waiting \xc2\xb7 40 so far" )
                  != std::string::npos );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 1 ) );

        /* The panels move on, and the core lets the old query go. (Not
         * to `nat( 3 )`: after its one answer it searches for ever and
         * finds none, and a goal that finds nothing cannot be stopped --
         * E8, still to do.) */
        rig.submit( "s( $z )" );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 0 ) );
        UT_CHECK( rig.model().sessionStatus().find( "idle" ) != std::string::npos );
    } );

    registry.add( "E11 C-c stops a query waiting to be asked, for real", []() {
        Rig rig( "run" );
        rig.bridge().session().define(
            "nat( 0 );\nnat( $n ) { nat( $m ); $n = $m + 1; }\n",
            us::Origin(), us::OverwritePolicy::Append );
        rig.settle();
        rig.submit( "nat( $n )" );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 1 ) );
        rig.press( "C-c" );
        rig.settle();
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 0 ) );
        UT_CHECK( !rig.model().results().more );
        UT_CHECK( rig.model().sessionStatus().find( "idle" ) != std::string::npos );
    } );

    registry.add( "E11 a traced query stopped for its answers says so, and Down does not pretend", []() {
        Rig rig( "debug" );
        std::string facts;
        for ( int i = 1; i <= 30; ++i ) {
            facts += "f( " + std::to_string( i ) + " );\n";
        }
        rig.bridge().session().define( facts, us::Origin(), us::OverwritePolicy::Append );
        rig.settle();

        /* Two steps an answer: the 21st, not asked for, is found within the
         * first batch of steps, and stops the query with credit to spare. */
        rig.type( "f( $x )" );
        rig.press( "F9" );
        const DebugState& d = rig.model().debugger();
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 20 ) );
        UT_CHECK( d.waitingAnswers );
        UT_CHECK( d.credit > 0 );
        UT_CHECK( !traceWaiting( d ) );
        UT_CHECK( !d.finished );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 1 ) );
        UT_CHECK( rowsOf( rig.model(), TraceRow::Kind::Note )
                      .find( "waiting for its answers to be asked for" ) != std::string::npos );
        UT_CHECK( rowsOf( rig.model(), TraceRow::Kind::Note )
                      .find( "M-x query.more for its next answers" ) != std::string::npos );

        rig.focus( PanelKind::Trace );
        rig.press( "End" );
        rig.press( "Down" );
        UT_CHECK_EQ( rig.asked( "demand-trace" ), std::size_t( 0 ) );
        UT_CHECK( rig.model().message().find( "waits for its answers" ) != std::string::npos );

        /* Asked for its answers, it goes on -- and its trace with it. */
        const std::size_t before = d.steps.size();
        rig.press( "M-x" );
        rig.type( "query.more" );
        rig.press( "Enter" );
        rig.settle();
        UT_CHECK( !d.waitingAnswers );
        UT_CHECK_EQ( d.steps.size(), std::size_t( kTraceBatch ) );
        UT_CHECK( d.steps.size() > before );
        /* ... until the steps asked for are spent, a few answers on. */
        UT_CHECK( traceWaiting( d ) );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 25 ) );

        rig.press( "End" );
        rig.press( "Down" );
        rig.settle();
        UT_CHECK_EQ( rig.asked( "demand-trace" ), std::size_t( 1 ) );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 30 ) );
        UT_CHECK( d.finished );
        UT_CHECK_EQ( stoppedJobs( rig ), std::size_t( 0 ) );
    } );

    // -- H ------------------------------------------------------------------------

    registry.add( "G6 H F1 in the Trace panel opens the debugging topic", []() {
        Model model = makeModel();
        model.setCapabilities( caps( true ) );
        focusPanel( model, PanelKind::Trace );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "debugging" ) );
        keys( model, "F1" );
        const Buffer* help = model.focusedBuffer();
        UT_CHECK( help && help->kind == PanelKind::Help );
        if ( help ) {
            UT_CHECK_EQ( help->help.topicId, std::string( "debugging" ) );
        }
        const HelpTopic* topic = model.helpBook()->topic( "debugging" );
        UT_CHECK( topic != NULL );
        if ( topic ) {
            std::string text;
            for ( const std::string& line : topic->lines ) { text += line + "\n"; }
            for ( const char* must : { "Breakpoints", "F7", "F8", "F4", "F9",
                                       "unavailable", "debug: false" } ) {
                UT_CHECK_MSG( text.find( must ) != std::string::npos,
                              "the topic does not mention " << must );
            }
        }
    } );

    return registry.run( "lens's debugger (G6 step 3)" ) == 0 ? 0 : 1;
}
