/**
 * @file session-test.cpp
 *
 * The transcript against a REAL engine, asserted on the model.
 *
 * Every other model test in lens runs with no engine at all, which is what
 * the boundary was drawn for -- and it means none of them can say what
 * happens when ten thousand solutions are actually on their way, or when a
 * `cancel` actually crosses to a core that cannot stop. Those are claims
 * about the pair, so this suite holds the pair: a Model and a SessionBridge
 * over a LocalSession, driven exactly the way `--script` drives them --
 * fold a key, issue what it asked for, let the engine settle, fold what came
 * back.
 *
 * Still rule 6: the assertions are on the model (which rows the transcript
 * holds, what the status line says), never on a rendered grid.
 */

#include "../../unify/test/session/test-harness.hpp"

#include "session-rig.hpp"
#include "../src/model/view.hpp"
#include "../src/modreg/profile.hpp"

#include <chrono>
#include <map>
#include <sstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace unify_test;
using namespace lens;
using lens_test::Rig;

/**
 * Ten thousand solutions from four digits, so the program is one line a
 * reader can check by eye rather than a generated file.
 */
void defineTenThousand( Rig& rig )
{
    rig.submit( "d( 0 ); d( 1 ); d( 2 ); d( 3 ); d( 4 ); "
                "d( 5 ); d( 6 ); d( 7 ); d( 8 ); d( 9 );" );
    rig.submit( "n( $a, $b, $c, $d ) { d( $a ); d( $b ); d( $c ); d( $d ); }" );
}

const char* const kTenThousandGoal = "n( $a, $b, $c, $d )";

/** The batch the bridge asks for -- SessionBridge::issue, "a screenful". */
const std::size_t kInitialDemand = 20;

/** Put the catalogue cursor on `label` and press Enter. */
void openDefinition( Rig& rig, const std::string& label )
{
    rig.focus( PanelKind::Catalogue );
    const std::vector<CatalogueRow> rows = rig.model().catalogueRows();
    int at = -1;
    for ( std::size_t i = 0; i < rows.size(); ++i ) {
        if ( rows[i].label == label ) { at = (int) i; }
    }
    UT_CHECK_MSG( at >= 0, "no catalogue row " << label );
    while ( rig.model().catalogue().selected < at ) { rig.press( "Down" ); }
    while ( rig.model().catalogue().selected > at ) { rig.press( "Up" ); }
    rig.press( "Enter" );
    UT_CHECK_MSG( rig.model().sourceDefinition().set, "the source never arrived" );
}

/** Live clauses of name/arity, over every module, as the catalogue has it. */
std::uint32_t clausesNamed( Rig& rig, const std::string& name, std::uint32_t arity )
{
    std::uint32_t n = 0;
    for ( const us::CatalogueEntry& e : rig.model().catalogue().entries ) {
        if ( e.key.name == name && e.key.arity == arity ) { n += e.clauseCount; }
    }
    return n;
}

/** The solutions the last query delivered, as the transcript shows them. */
std::vector<std::string> solutionTexts( Rig& rig )
{
    std::vector<std::string> out;
    for ( const TranscriptEntry& e : rig.transcript().entries ) {
        if ( e.kind == TranscriptEntry::Kind::Solution && e.query == rig.lastQuery() ) {
            out.push_back( e.text );
        }
    }
    return out;
}

/** Ask the engine, in the transcript: which colours, in trial order? */
std::vector<std::string> askColours( Rig& rig )
{
    rig.focus( PanelKind::Transcript );
    rig.submit( "colour( $x )" );
    return solutionTexts( rig );
}

bool mentions( const std::string& haystack, const std::string& needle )
{
    return haystack.find( needle ) != std::string::npos;
}

/** Three colours typed at the prompt, red first. */
void threeColours( Rig& rig )
{
    rig.submit( "colour( red );" );
    rig.submit( "colour( green );" );
    rig.submit( "colour( blue );" );
}

/** In the Source panel, delete line `n` (0-based) of the definition. */
void deleteSourceLine( Rig& rig, int n )
{
    rig.focus( PanelKind::Source );
    SourceDefinition& d = rig.model().sourceDefinition();
    while ( (int) d.editor.pointLine() > n ) { rig.press( "Up" ); }
    while ( (int) d.editor.pointLine() < n ) { rig.press( "Down" ); }
    rig.press( "End" );
    const std::size_t length = d.editor.line( (std::size_t) n ).size();
    for ( std::size_t i = 0; i <= length; ++i ) { rig.press( "Backspace" ); }
}

/** Put the catalogue cursor on `label`, and leave the keyboard there. */
void selectRule( Rig& rig, const std::string& label )
{
    rig.focus( PanelKind::Catalogue );
    const std::vector<CatalogueRow> rows = rig.model().catalogueRows();
    int at = -1;
    for ( std::size_t i = 0; i < rows.size(); ++i ) {
        if ( rows[i].label == label ) { at = (int) i; }
    }
    UT_CHECK_MSG( at >= 0, "no catalogue row " << label );
    while ( rig.model().catalogue().selected < at ) { rig.press( "Down" ); }
    while ( rig.model().catalogue().selected > at ) { rig.press( "Up" ); }
}

std::string selectedLabel( Rig& rig )
{
    const std::vector<CatalogueRow> rows = rig.model().catalogueRows();
    const int at = rig.model().catalogue().selected;
    return at >= 0 && at < (int) rows.size() ? rows[ (std::size_t) at ].label : "";
}

bool hasRow( Rig& rig, const std::string& label )
{
    for ( const CatalogueRow& row : rig.model().catalogueRows() ) {
        if ( row.label == label ) { return true; }
    }
    return false;
}

/** Rename rule... on the selected rule, answered with `name`. */
void renameTo( Rig& rig, const std::string& name )
{
    rig.press( "M-x" );
    rig.type( "rule.rename" );
    rig.press( "Enter" );
    UT_CHECK_MSG( rig.model().promptActive(), "no prompt: " << rig.model().message() );
    if ( rig.model().promptActive() ) {
        rig.press( "C-u" );
        rig.type( name );
        rig.press( "Enter" );
    }
}

/** Every solution of `goal`, asked at the prompt, comma-separated. */
std::string solutionsOf( Rig& rig, const std::string& goal )
{
    rig.focus( PanelKind::Transcript );
    rig.submit( goal );
    std::string all;
    for ( const std::string& one : solutionTexts( rig ) ) {
        all += ( all.empty() ? "" : ", " ) + one;
    }
    return all;
}

} // namespace

int main( int argc, char** argv )
{
    lens_test::chooseSubject( argc, argv );
    Registry registry;

    // -- G2.4: ten thousand solutions do not freeze the UI ------------------

    registry.add( "G2.4 a 10,000-solution goal delivers one batch, and keys "
                  "are still serviced", []() {
        Rig rig;
        defineTenThousand( rig );

        const auto started = std::chrono::steady_clock::now();
        rig.submit( kTenThousandGoal );
        const us::QueryId query = rig.lastQuery();
        UT_CHECK_MSG( query != us::kNoQuery, "the solve was never issued" );

        /*
         * The transcript holds initialDemand rows, not ten thousand: the core
         * buffers (E11 is outstanding), and the front end asks for a
         * screenful. A transcript that held every row is the frozen UI this
         * criterion exists to prevent -- it is also the one that takes
         * seconds to render each frame.
         */
        UT_CHECK_MSG( rig.count( TranscriptEntry::Kind::Solution, query )
                          == kInitialDemand,
                      "expected " << kInitialDemand << " solution rows, found "
                          << rig.count( TranscriptEntry::Kind::Solution, query )
                          << rig.dump() );

        /* Still live: the other 9,980 are waiting for demand, not lost. */
        UT_CHECK( !rig.transcript().finished );
        UT_CHECK_MSG( rig.model().sessionStatus().find( "20 so far" )
                          != std::string::npos,
                      "status line: " << rig.model().sessionStatus() );

        /* And the keyboard still works while the query is live. */
        for ( int i = 0; i < 50; ++i ) {
            rig.press( "x" );
        }
        UT_CHECK_EQ( rig.transcript().input.size(), (std::size_t) 50 );

        /*
         * The wall-clock bound. Generous, because a sanitizer build is ten
         * times slower than this one -- the failure it is for is not "slow",
         * it is "rendered or folded ten thousand rows", which costs minutes.
         */
        const auto elapsed = std::chrono::steady_clock::now() - started;
        UT_CHECK_MSG( elapsed < std::chrono::seconds( 30 ),
                      "took "
                          << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 elapsed ).count()
                          << " ms" );
    } );

    registry.add( "G2.4 query.more asks for exactly one more batch", []() {
        Rig rig;
        defineTenThousand( rig );
        rig.submit( kTenThousandGoal );
        const us::QueryId query = rig.lastQuery();

        rig.model().setMessage( "" );
        const Command* more = rig.model().commands().find( "query.more" );
        UT_CHECK( more != NULL );
        UT_CHECK( more->enabled( rig.model() ) );
        const std::vector<CommandRequest> requests = more->run( rig.model() );
        UT_CHECK_EQ( requests.size(), (std::size_t) 1 );
        UT_CHECK_EQ( requests[0].kind, std::string( "demand" ) );
        UT_CHECK_EQ( requests[0].handle, (std::uint64_t) query );
    } );

    // -- G2.6: cancel always reaches Aborted, and the UI detaches -----------

    registry.add( "G2.6 C-c on a live query reaches Aborted and detaches", []() {
        Rig rig;
        defineTenThousand( rig );
        rig.submit( kTenThousandGoal );
        const us::QueryId query = rig.lastQuery();
        UT_CHECK( !rig.transcript().finished );

        rig.press( "C-c" );

        UT_CHECK_EQ( rig.issued().size(), (std::size_t) 1 );
        UT_CHECK_EQ( rig.issued()[0].kind, std::string( "cancel" ) );
        UT_CHECK_EQ( rig.issued()[0].handle, (std::uint64_t) query );

        /* Detached: nothing is live any more ... */
        UT_CHECK( rig.transcript().finished );
        UT_CHECK_EQ( rig.transcript().liveQuery, us::kNoQuery );

        /* ... and the core's terminal answer is in the transcript. */
        bool aborted = false;
        for ( const TranscriptEntry& entry : rig.transcript().entries ) {
            if ( entry.kind == TranscriptEntry::Kind::Status
                 && entry.query == query
                 && entry.text.find( "aborted" ) != std::string::npos ) {
                aborted = true;
            }
        }
        UT_CHECK_MSG( aborted, "no Aborted status for the query" << rig.dump() );

        /*
         * Engine item E8: this core stops a running goal, so the status
         * line no longer says cancel only detaches, and the message says
         * what happened. (Before E8 both stated the limitation, plan
         * section 6; that is now G2.6's other half, below.)
         */
        UT_CHECK( rig.model().capabilities().realCancel );
        UT_CHECK_MSG( rig.model().sessionStatus().find( "cancel detaches only" )
                          == std::string::npos,
                      "status line: " << rig.model().sessionStatus() );
        UT_CHECK_MSG( rig.model().message().find( "cancelled" )
                          != std::string::npos,
                      "message: " << rig.model().message() );
    } );

    registry.add( "E8 C-c stops a goal that finds nothing, and the engine is free again", []() {
        Rig rig;
        /*
         * A goal that runs for seconds and finds nothing: a counting loop
         * (superlinear in this engine, 1,000 rounds a second or so) and a
         * goal that fails after it. Before E8 a cancel only detached from
         * it, and every query after it waited behind it.
         */
        rig.submit( "spin( $n ) { for ( $i = 0; $i < $n; $i = $i + 1 ) "
                    "{ if( $i == $n ) { print( \"never\" ); } } 1 == 2; }" );
        rig.setAutoSettle( false );
        rig.submit( "spin( 6000 )" );   // some 25 s, were it not stopped
        const us::QueryId spinning = rig.lastQuery();
        std::this_thread::sleep_for( std::chrono::milliseconds( 300 ) );

        const auto pressed = std::chrono::steady_clock::now();
        rig.press( "C-c" );
        rig.setAutoSettle( true );
        rig.settle();   // waits for the engine: until the goal has stopped
        const auto stopped = std::chrono::steady_clock::now() - pressed;
        UT_CHECK_MSG( stopped < std::chrono::seconds( 5 ),
                      "the goal took "
                          << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 stopped ).count()
                          << " ms to stop" );

        bool aborted = false;
        for ( const TranscriptEntry& entry : rig.transcript().entries ) {
            if ( entry.query == spinning && entry.text == "-- aborted (stopped)" ) {
                aborted = true;
            }
        }
        UT_CHECK_MSG( aborted, "not stopped by the cancel:" << rig.dump() );

        // And the one worker is free: the next query is answered.
        rig.submit( "colour( red );" );
        rig.submit( "colour( $x )" );
        UT_CHECK_EQ( rig.count( TranscriptEntry::Kind::Solution, rig.lastQuery() ),
                     std::size_t( 1 ) );
    } );

    registry.add( "G2.6 C-g aborts the live query too", []() {
        Rig rig;
        defineTenThousand( rig );
        rig.submit( kTenThousandGoal );
        rig.press( "C-g" );
        UT_CHECK( rig.transcript().finished );
        UT_CHECK_EQ( rig.issued().size(), (std::size_t) 1 );
        UT_CHECK_EQ( rig.issued()[0].kind, std::string( "cancel" ) );
    } );

    registry.add( "G2.6 a detached query adds no rows afterwards", []() {
        Rig rig;
        defineTenThousand( rig );
        rig.submit( kTenThousandGoal );
        const us::QueryId query = rig.lastQuery();
        const std::size_t before =
            rig.count( TranscriptEntry::Kind::Solution, query );

        /*
         * Cancel and ask for more in the same breath: the demand is queued
         * behind the cancel, so the core must refuse it -- and even if a
         * core raced and sent rows anyway, the front end has detached and
         * must not show them under a query the user stopped.
         */
        rig.press( "C-c" );
        CommandRequest more;
        more.kind = "demand";
        more.handle = (std::uint64_t) query;
        rig.issue( more );

        UT_CHECK_EQ( rig.count( TranscriptEntry::Kind::Solution, query ), before );
    } );

    registry.add( "G2.6 with nothing running, cancel says so and asks nothing",
                  []() {
        Rig rig;
        rig.press( "C-c" );
        UT_CHECK( rig.issued().empty() );
        UT_CHECK_MSG( !rig.model().message().empty(),
                      "C-c with nothing running said nothing" );
    } );

    registry.add( "G2.6 a finished query does not hold the status line", []() {
        Rig rig;
        rig.submit( "c( 1 );" );
        rig.submit( "c( $x )" );
        UT_CHECK( rig.transcript().finished );
        UT_CHECK_MSG( rig.model().sessionStatus().find( "idle" )
                          != std::string::npos,
                      "status line: " << rig.model().sessionStatus() );
    } );

    // -- H: help that cannot fall behind the engine --------------------------

    registry.add( "G2 H every builtin the core reports has a help topic", []() {
        /*
         * UI.md section 5.3's test: the extractor proves PRESENCE, not
         * correctness, and presence is checked against the one list that
         * cannot be wrong about what exists -- the engine's own describe().
         * A builtin added to the engine and not to SPEC.md section 9 fails
         * here, which is the point.
         */
        Rig rig;
        const std::vector<us::PredicateKey>& builtins =
            rig.model().capabilities().builtins;
        UT_CHECK_MSG( !builtins.empty(), "the core reports no builtins at all" );
        for ( const us::PredicateKey& key : builtins ) {
            UT_CHECK_MSG( rig.model().helpBook()->topic( "builtin." + key.name )
                              != NULL,
                          "builtin '" << key.name << "/" << key.arity
                              << "' has no help topic -- document it in "
                                 "unify/SPEC.md section 9" );
        }
    } );

    // -- G5: the results panels against the real engine ----------------------

    registry.add( "G5.1 Down past the end of the table fetches one batch", []() {
        /*
         * End to end: the key reaches the engine and the batch comes back
         * into the table. That holding Down asks only ONCE is a property of
         * the gap between asking and being answered, and this rig settles
         * the engine after every key that asked for anything -- so it
         * cannot see that gap, and the model test (lens-inspect, "exactly
         * one demand") is where it is pinned.
         */
        Rig rig( "full", 160, 50 );
        defineTenThousand( rig );
        rig.submit( kTenThousandGoal );
        UT_CHECK_EQ( rig.model().results().solutions.size(), kInitialDemand );

        rig.focus( PanelKind::Solutions );
        rig.press( "End" );
        rig.press( "Down Down Down Down Down" );
        UT_CHECK_EQ( rig.asked( "demand" ), std::size_t( 1 ) );
        UT_CHECK_EQ( rig.model().results().solutions.size(), 2 * kInitialDemand );
        UT_CHECK( rig.model().results().more );
    } );

    registry.add( "G5.2 a term deeper than the budget is cut by the core and "
                  "opened with inspect, not by solving again", []() {
        Rig rig( "full", 160, 50 );
        /* Eleven levels: three past the core's default maxDepth of 8. */
        rig.submit( "deep( f( f( f( f( f( f( f( f( f( f( f( bottom ) ) ) ) ) ) ) ) ) ) ) );" );
        rig.submit( "deep( $t )" );
        UT_CHECK_EQ( rig.asked( "solve" ), std::size_t( 1 ) );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 1 ) );
        UT_CHECK_MSG( rig.model().results().solutions[0].bindings[0].second.args.size() == 1,
                      "the core did not send the term as a tree" );

        /* Open every node, top to bottom, the way a user would. */
        rig.focus( PanelKind::Inspector );
        bool sawCut = false;
        for ( int step = 0; step < 80; ++step ) {
            const std::vector<InspectorRow> rows = rig.model().inspectorRows();
            const int at = rig.model().inspector().cursor;
            if ( at < 0 || at >= (int) rows.size() ) {
                break;
            }
            const InspectorRow& row = rows[ (std::size_t) at ];
            sawCut = sawCut || row.truncated;
            if ( row.expandable && !row.open ) {
                rig.press( "Right" );
            } else if ( at + 1 < (int) rows.size() ) {
                rig.press( "Down" );
            } else {
                break;
            }
        }

        UT_CHECK_MSG( sawCut, "the core's budget never cut the term -- the case "
                              "proves nothing" );
        UT_CHECK_MSG( rig.asked( "inspect" ) >= 1, "nothing asked inspect" );
        UT_CHECK_EQ( rig.asked( "solve" ), std::size_t( 1 ) );

        bool bottom = false;
        for ( const InspectorRow& row : rig.model().inspectorRows() ) {
            UT_CHECK_MSG( !row.truncated, "a cut node is left: " << row.text );
            bottom = bottom || row.text == "bottom";
        }
        UT_CHECK_MSG( bottom, "the innermost term never arrived" );
    } );

    registry.add( "G0.10 lens keeps exactly the query it shows retained", []() {
        Rig rig;
        rig.submit( "colour( red ); colour( green );" );
        for ( int i = 0; i < 6; ++i ) {
            rig.submit( "colour( $c )" );
            UT_CHECK_MSG( rig.bridge().describeNow().retainedQueries <= 1,
                          "after query " << ( i + 1 ) << " the core holds "
                              << rig.bridge().describeNow().retainedQueries
                              << " retained queries" );
        }
        UT_CHECK_EQ( rig.bridge().describeNow().retainedQueries, std::uint64_t( 1 ) );
    } );

    // -- G3: the browser against the real engine ------------------------------

    registry.add( "G3.4 each definition refreshes the catalogue; idle keys ask "
                  "nothing", []() {
        Rig rig( "browse", 120, 40 );
        UT_CHECK_MSG( rig.model().catalogue().loaded,
                      "the first listing never arrived" );
        const std::size_t before = rig.asked( "listing" );

        rig.submit( "colour( red );" );
        rig.submit( "colour( green );" );
        rig.submit( "warm( $c ) { colour( $c ); $c = red; }" );
        const std::size_t afterDefines = rig.asked( "listing" );
        UT_CHECK_MSG( afterDefines - before >= 1 && afterDefines - before <= 3,
                      "three definitions asked for " << ( afterDefines - before )
                          << " listings" );

        bool colour = false;
        for ( const us::CatalogueEntry& e : rig.model().catalogue().entries ) {
            if ( e.key.name == "colour" && e.key.arity == 1 ) {
                colour = true;
                UT_CHECK_EQ( e.clauseCount, std::uint32_t( 2 ) );
            }
        }
        UT_CHECK_MSG( colour, "colour/1 is not in the catalogue" );

        /* Walking the catalogue is not a reason to ask the engine anything. */
        rig.focus( PanelKind::Catalogue );
        for ( int i = 0; i < 20; ++i ) {
            rig.press( "Down" );
            rig.press( "Up" );
        }
        UT_CHECK_EQ( rig.asked( "listing" ), afterDefines );
    } );

    registry.add( "G3.2 Enter on a predicate shows the engine's own source", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "colour( green );" );
        rig.focus( PanelKind::Catalogue );

        const std::vector<CatalogueRow> rows = rig.model().catalogueRows();
        int at = -1;
        for ( std::size_t i = 0; i < rows.size(); ++i ) {
            if ( rows[i].label == "colour/1" ) { at = (int) i; }
        }
        UT_CHECK( at >= 0 );
        while ( rig.model().catalogue().selected < at ) { rig.press( "Down" ); }
        rig.press( "Enter" );

        /* Once for moving onto it, once for Enter: it may have changed since. */
        UT_CHECK_EQ( rig.asked( "source" ), std::size_t( 2 ) );
        const SourceDefinition& d = rig.model().sourceDefinition();
        UT_CHECK_MSG( d.set, "the source never arrived" );
        UT_CHECK_EQ( d.lines().size(), std::size_t( 2 ) );
        UT_CHECK_MSG( !d.lines().empty() && d.lines()[0].find( "red" ) != std::string::npos,
                      "first line: " << ( d.lines().empty() ? "" : d.lines()[0] ) );
        UT_CHECK_EQ( d.clauses, std::uint32_t( 2 ) );
    } );

    registry.add( "G3.3 edit a definition and F3: replaced, and nothing else "
                  "touched", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "colour( green );" );
        rig.submit( "warm( $c ) { colour( $c ); $c = red; }" );
        openDefinition( rig, "colour/1" );

        /*
         * Named, not temporaries in the comparison: GCC 15 at -O2 reports
         * a bogus -Wfree-nonheap-object for a braced vector<string>
         * temporary destroyed inside this lambda.
         */
        const std::vector<std::string> asTyped = { "colour( red );",
                                                   "colour( green );" };
        const std::vector<std::string> edited = { "colour( red );" };

        const SourceDefinition& d = rig.model().sourceDefinition();
        UT_CHECK_MSG( d.lines() == asTyped,
                      "the source is not the text as typed (E5)" );

        /* Delete the second clause: end of it, sixteen characters, join. */
        rig.focus( PanelKind::Source );
        rig.press( "Down End" );
        for ( int i = 0; i < 17; ++i ) { rig.press( "Backspace" ); }
        UT_CHECK( d.lines() == edited );
        rig.press( "F3" );

        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        UT_CHECK_EQ( clausesNamed( rig, "warm", 1 ), std::uint32_t( 1 ) );
        UT_CHECK( !d.dirty );

        bool reported = false;
        for ( const TranscriptEntry& e : rig.transcript().entries ) {
            reported = reported || e.text == "-- colour/1 replaced (1 clause)";
        }
        UT_CHECK_MSG( reported, "the transcript did not report the replacement"
                                    << rig.dump() );

        /* And the engine answers accordingly. */
        rig.focus( PanelKind::Transcript );
        rig.submit( "colour( $x )" );
        UT_CHECK_EQ( rig.count( TranscriptEntry::Kind::Solution, rig.lastQuery() ),
                     std::size_t( 1 ) );
        rig.submit( "warm( $c )" );
        UT_CHECK_EQ( rig.count( TranscriptEntry::Kind::Solution, rig.lastQuery() ),
                     std::size_t( 1 ) );
    } );

    registry.add( "C-k r reads a file in at the cursor, as the block, in one step", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        UT_CHECK_EQ( applyKeyProfile( "borland", rig.model().commands(), rig.model().keymap() ),
                     std::string() );
        const EditBuffer& editor = rig.model().sourceDefinition().editor;
        const std::string before = editor.text();
        rig.press( "C-Home" );
        rig.press( "C-k r" );
        rig.type( "more.ufy" );
        rig.press( "Enter" );
        UT_CHECK_EQ( rig.issued().size(), std::size_t( 1 ) );
        UT_CHECK_EQ( rig.issued()[0].kind, std::string( "file.read" ) );
        UT_CHECK_EQ( rig.issued()[0].path, std::string( "more.ufy" ) );

        LocalAnswer answer;
        answer.kind = "file.read";
        answer.module = rig.issued()[0].module;
        answer.path = "more.ufy";
        answer.why = "cannot read more.ufy";
        rig.model().foldLocal( answer );
        UT_CHECK_EQ( editor.text(), before );
        UT_CHECK_EQ( rig.model().message(), answer.why );

        answer.ok = true;
        answer.text = std::string( "a\0b", 3 );
        rig.model().foldLocal( answer );
        UT_CHECK_EQ( editor.text(), before );

        answer.text = "colour( tan );\r\ncolour( grey );\r\n";
        rig.model().foldLocal( answer );
        UT_CHECK_EQ( editor.text(), "colour( tan );\ncolour( grey );\n" + before );
        UT_CHECK_EQ( editor.blockText(), std::string( "colour( tan );\ncolour( grey );\n" ) );
        UT_CHECK( rig.model().sourceDefinition().dirty );
        rig.press( "C-z" );
        UT_CHECK_EQ( editor.text(), before );
        UT_CHECK( !rig.model().sourceDefinition().dirty );
    } );

    registry.add( "Borland keys: a block marked, moved, and one replace; F3 sends the result", []() {
        Rig rig( "browse", 120, 40 );
        for ( const char* fact : { "colour( red );", "colour( green );", "colour( blue );" } ) {
            rig.submit( fact );
        }
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        /* From here on: the rig itself changes tiles with C-x o. */
        UT_CHECK_EQ( applyKeyProfile( "borland", rig.model().commands(), rig.model().keymap() ),
                     std::string() );
        const auto text = [ &rig ]() { return rig.model().sourceDefinition().editor.text(); };
        const auto press = [ &rig ]( std::initializer_list<const char*> keys ) {
            for ( const char* key : keys ) { rig.press( key ); }
        };
        const std::string before = text();

        /* The first line, to after the second -- the second chord with Ctrl
         * still down. */
        press( { "C-k b", "Down", "C-k C-k" } );
        UT_CHECK_EQ( rig.model().sourceDefinition().editor.blockText(),
                     std::string( "colour( red );\n" ) );
        /* Reversed on the screen, all of it and nothing after it; the cursor
         * is on the next line, so none of these cells is the cursor's. */
        {
            const CellGrid grid = view( rig.model() );
            const Rect inner = rig.model().innerRectOf( rig.model().layout().focused() );
            for ( int x = 0; x < 20; ++x ) {
                UT_CHECK_MSG( grid.at( inner.x + x, inner.y + 2 ).attr.reverse == ( x < 14 ),
                              "column " << x );
            }
            UT_CHECK( !grid.at( inner.x + 3, inner.y + 3 ).attr.reverse );
        }
        press( { "Down", "C-k v" } );
        UT_CHECK_MSG( text().find( "colour( green );\ncolour( red );" ) == 0, text() );
        UT_CHECK( rig.model().sourceDefinition().dirty );
        press( { "C-z" } );
        UT_CHECK_EQ( text(), before );
        UT_CHECK( !rig.model().sourceDefinition().dirty );

        /* Find goes to the text; the prompt gives the tile back. */
        press( { "C-Home", "C-q f" } );
        rig.type( "blue" );
        press( { "Enter" } );
        UT_CHECK_EQ( rig.model().sourceDefinition().editor.pointLine(), std::size_t( 2 ) );
        press( { "C-l" } );
        UT_CHECK_MSG( mentions( rig.model().message(), "from the top" ), rig.model().message() );

        press( { "C-q a" } );
        rig.type( "colour" );
        press( { "Enter" } );
        rig.type( "shade" );
        press( { "Enter" } );
        UT_CHECK_MSG( mentions( rig.model().message(), "replaced 3 places in this text" ),
                      rig.model().message() );
        press( { "C-Home", "C-y" } );
        UT_CHECK_MSG( text().find( "colour" ) == std::string::npos
                          && text().find( "red" ) == std::string::npos
                          && text().find( "shade( blue );" ) != std::string::npos, text() );
        press( { "C-z", "C-z" } );
        UT_CHECK_EQ( text(), before );

        press( { "C-Home", "C-y", "F3" } );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );

        /* Elsewhere they edit nothing, and say so. */
        press( { "F6" } );
        UT_CHECK( rig.model().focusedBuffer()->kind != PanelKind::Source );
        const std::string after = text();
        press( { "C-y" } );
        UT_CHECK_EQ( text(), after );
        UT_CHECK_MSG( mentions( rig.model().message(), "Source panel" ), rig.model().message() );
    } );

    registry.add( "the stock keys still kill, yank and find", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        const auto text = [ &rig ]() { return rig.model().sourceDefinition().editor.text(); };
        const std::string before = text();
        rig.press( "C-Home" );
        rig.press( "C-k" );
        UT_CHECK( text() != before );
        rig.press( "C-y" );
        UT_CHECK_EQ( text(), before );
        rig.press( "C-s" );
        rig.type( "red" );
        rig.press( "Enter" );
        UT_CHECK_EQ( rig.model().sourceDefinition().editor.point(), std::size_t( 0 )
                         + before.find( "red" ) + 3 );
    } );

    registry.add( "leaving with an edit never sent asks, on a remote engine too", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        rig.press( "End" );
        rig.press( "x" );
        rig.press( "C-x C-c" );
        UT_CHECK( !rig.model().quitting() && rig.model().confirmActive() );
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( screen.find( "Lost unless sent first (F3)" ) != std::string::npos
                          && screen.find( "your edit of colour/1" ) != std::string::npos, screen );
        rig.press( "n" );
        UT_CHECK( !rig.model().quitting() && rig.model().sourceDefinition().dirty );
    } );

    registry.add( "a goal that does not parse is reported where the user typed it", []() {
        Rig rig;
        const auto shown = [ &rig ]( const std::string& line ) {
            for ( const TranscriptEntry& e : rig.transcript().entries ) {
                if ( e.text.find( line ) != std::string::npos ) { return true; }
            }
            return false;
        };
        rig.submit( "colour( $x" );
        UT_CHECK_MSG( shown( "<session>:1:1: parse error" ), rig.dump() );
        UT_CHECK_MSG( shown( "colour( $x" ) && !shown( "query {" ), rig.dump() );
        rig.submit( "   shape( ), , $y" );
        UT_CHECK_MSG( shown( "<session>:1:4: parse error" ), rig.dump() );
        UT_CHECK_MSG( !shown( "query {" ), rig.dump() );
    } );

    registry.add( "G3.3 an edit that does not parse leaves the old definition", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "colour( green );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        rig.press( "End" );
        rig.press( "(" );
        rig.press( "F3" );

        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );
        UT_CHECK( rig.model().sourceDefinition().dirty );

        UT_CHECK_MSG( rig.model().message().find( "old definition stands" )
                          != std::string::npos,
                      "message: " << rig.model().message() );

        /*
         * Asked of the ENGINE, not only of lens's catalogue: the parser
         * appended `colour( red );` before it reached the error, and a
         * catalogue that never refreshed would still say 2 whatever the
         * engine now holds.
         */
        rig.focus( PanelKind::Transcript );
        rig.submit( "colour( $x )" );
        UT_CHECK_EQ( rig.count( TranscriptEntry::Kind::Solution, rig.lastQuery() ),
                     std::size_t( 2 ) );
    } );

    registry.add( "G3.4 a define that fails halfway still refreshes the catalogue",
                  []() {
        /*
         * The parser appends as it parses: `colour( red );` is in the world
         * before the parser reaches the broken second clause. The core used
         * to announce a change only for a clean define, which left the
         * catalogue saying colour/1 did not exist while the engine answered
         * for it.
         */
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red ); colour( ;" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
    } );

    // -- G3.8: world undo ----------------------------------------------------

    registry.add( "G3.8 C-z after a redefinition restores the clauses in their "
                  "trial order", []() {
        Rig rig( "browse", 120, 40 );
        threeColours( rig );
        openDefinition( rig, "colour/1" );
        const std::vector<std::string> before = rig.model().sourceDefinition().lines();
        deleteSourceLine( rig, 1 );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );

        rig.press( "C-x C-z" );
        UT_CHECK_MSG( mentions( rig.model().message(), "undone" ),
                      "message: " << rig.model().message() );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 3 ) );

        /* Asked of the engine: the order a query tries them in. */
        const std::vector<std::string> rows = askColours( rig );
        UT_CHECK_EQ( rows.size(), std::size_t( 3 ) );
        if ( rows.size() == 3 ) {
            UT_CHECK_MSG( mentions( rows[0], "red" ) && mentions( rows[1], "green" )
                              && mentions( rows[2], "blue" ),
                          "trial order: " << rows[0] << " | " << rows[1] << " | " << rows[2] );
        }
        /* And the Source panel shows the definition that is back. */
        UT_CHECK_MSG( rig.model().sourceDefinition().lines() == before,
                      "the Source panel still shows the undone edit" );
        UT_CHECK( rig.model().worldUndo().entries.empty() );
    } );

    registry.add( "G3.8 a module's predicate comes back to its module", []() {
        Rig rig( "browse", 120, 40 );
        us::Origin module;
        module.kind = us::Origin::Kind::Module;
        module.file = "lib/colours.ufy";
        module.line = 3;
        rig.bridge().session().define( "colour( red );\ncolour( green );\n", module,
                                       us::OverwritePolicy::Append );
        rig.settle();
        rig.model().refreshCatalogue();
        rig.settle();
        openDefinition( rig, "colour/1" );
        deleteSourceLine( rig, 1 );
        rig.press( "F3" );
        rig.press( "C-x C-z" );

        std::uint32_t inModule = 0, elsewhere = 0;
        for ( const us::CatalogueEntry& e : rig.model().catalogue().entries ) {
            if ( e.key.name != "colour" || e.key.arity != 1 ) { continue; }
            if ( e.origin.kind == us::Origin::Kind::Module
                 && e.origin.file == "lib/colours.ufy" ) {
                inModule += e.clauseCount;
                UT_CHECK_EQ( e.origin.line, std::uint32_t( 3 ) );
            } else {
                elsewhere += e.clauseCount;
            }
        }
        UT_CHECK_EQ( inModule, std::uint32_t( 2 ) );
        UT_CHECK_EQ( elsewhere, std::uint32_t( 0 ) );
    } );

    registry.add( "G3.8 two redefinitions, two undos, back where it started", []() {
        Rig rig( "browse", 120, 40 );
        threeColours( rig );
        openDefinition( rig, "colour/1" );
        deleteSourceLine( rig, 2 );
        rig.press( "F3" );
        deleteSourceLine( rig, 1 );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        UT_CHECK_EQ( rig.model().worldUndo().entries.size(), std::size_t( 2 ) );

        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( askColours( rig ).size(), std::size_t( 3 ) );

        rig.press( "C-x C-z" );
        UT_CHECK_MSG( mentions( rig.model().message(), "nothing to undo" ),
                      "message: " << rig.model().message() );
    } );

    registry.add( "G3.8 a predicate the edit added is taken away again", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        rig.press( "End" );
        rig.press( "Enter" );
        rig.type( "shade( dark );" );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 1 ) );

        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 0 ) );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
    } );

    registry.add( "a world undo keeps what was typed since the F3", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.press( "End" );
        rig.press( "Enter" );
        rig.type( "colour( green );" );
        rig.press( "F3" );
        rig.press( "Enter" );
        rig.type( "colour( blue );" );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        const SourceDefinition& d = rig.model().sourceDefinition();
        UT_CHECK( d.lines() == ( std::vector<std::string>{
                      "colour( red );", "colour( green );", "colour( blue );" } ) );
        UT_CHECK( d.dirty );
        UT_CHECK_EQ( d.baseline, std::string( "colour( red );" ) );

        /* And F3 still sends it, to be undone in its turn. */
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 3 ) );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
    } );

    registry.add( "select, look, Enter, edit, F3, Esc, next: against the engine", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "warm( $c ) { colour( $c ); }" );
        openDefinition( rig, "colour/1" );
        UT_CHECK( rig.model().focusedBuffer()->kind == PanelKind::Source );
        rig.press( "End" );
        rig.press( "Enter" );
        rig.type( "colour( green );" );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );
        rig.press( "Esc" );
        UT_CHECK( rig.model().focusedBuffer()->kind == PanelKind::Catalogue );
        rig.press( "Down" );
        UT_CHECK_EQ( rig.model().sourceDefinition().key.name, std::string( "warm" ) );
        UT_CHECK( rig.model().focusedBuffer()->kind == PanelKind::Catalogue );
    } );

    // -- source.new: a predicate begun in the Source panel -------------------

    registry.add( "source.new: typed in Source, F3 defines it, and Source then "
                  "holds it", []() {
        Rig rig( "browse", 120, 40 );
        rig.press( "M-x" );
        rig.type( "source.new" );
        rig.press( "Enter" );
        const Buffer* focused = rig.model().focusedBuffer();
        UT_CHECK( focused && focused->kind == PanelKind::Source );
        UT_CHECK( rig.model().sourceDefinition().fresh );

        rig.type( "shade( dark );" );
        rig.press( "Enter" );
        rig.type( "shade( light );" );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 2 ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "defined shade/1" ),
                      "message: " << rig.model().message() );

        /* Fetched back: an ordinary definition now, as Enter would open it. */
        const SourceDefinition& d = rig.model().sourceDefinition();
        UT_CHECK( !d.fresh );
        UT_CHECK( !d.dirty );
        UT_CHECK_EQ( d.key.name, std::string( "shade" ) );
        UT_CHECK_EQ( d.key.arity, std::uint32_t( 1 ) );
        UT_CHECK( d.lines() == ( std::vector<std::string>{ "shade( dark );",
                                                           "shade( light );" } ) );

        /* And C-x C-z takes it away again, under its own name. */
        rig.press( "C-x C-z" );
        UT_CHECK_MSG( mentions( rig.model().message(), "undone: shade/1 defined" ),
                      "message: " << rig.model().message() );
        UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 0 ) );
    } );

    registry.add( "source.new: a name that exists is replaced only on a second F3",
                  []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.press( "M-x" );
        rig.type( "source.new" );
        rig.press( "Enter" );
        rig.type( "colour( blue );" );
        rig.press( "F3" );
        UT_CHECK_MSG( mentions( rig.model().message(), "already defined: colour/1" ),
                      "message: " << rig.model().message() );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );

        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "its definition now" )
                          && mentions( rig.model().message(), "cannot be undone" ),
                      "message: " << rig.model().message() );
        UT_CHECK( rig.model().sourceDefinition().lines()
                  == ( std::vector<std::string>{ "colour( blue );" } ) );
    } );

    registry.add( "source.new: append keeps a name's clauses, and says so", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.press( "M-x" );
        rig.type( "source.new" );
        rig.press( "Enter" );
        rig.type( "colour( blue );" );
        rig.press( "Up" );
        rig.press( "Left" );
        rig.press( "Down" );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "already existed" ),
                      "message: " << rig.model().message() );
        /* Source shows all of it now, not only what was typed: a replace
         * from here must not lose colour( red ). */
        UT_CHECK_MSG( rig.model().sourceDefinition().lines()
                          == ( std::vector<std::string>{ "colour( red );",
                                                         "colour( blue );" } ),
                      "Source shows only the typed clause" );
    } );

    registry.add( "source.new: text that does not parse defines nothing and stays",
                  []() {
        Rig rig( "browse", 120, 40 );
        rig.press( "M-x" );
        rig.type( "source.new" );
        rig.press( "Enter" );
        rig.type( "shade( dark ); shade( ;" );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 0 ) );
        const SourceDefinition& d = rig.model().sourceDefinition();
        UT_CHECK( d.fresh );
        UT_CHECK( d.dirty );
        UT_CHECK_MSG( mentions( rig.model().message(), "not defined" ),
                      "message: " << rig.model().message() );
    } );

    // -- New, Rename and Delete rule -------------------------------------------

    registry.add( "rule.rename: the rule, its calls to itself, and who still calls it", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "near( a, b );" );
        rig.submit( "near( $x, $y ) { print( near ); print( \"near( 1, 2 )\" ); near( $y, $x ); }" );
        rig.submit( "path( $x ) { near( $x, b ); }" );
        rig.submit( "other( $x ) { path( $x ); }" );
        selectRule( rig, "near/2" );
        renameTo( rig, "close" );

        UT_CHECK_EQ( clausesNamed( rig, "near", 2 ), std::uint32_t( 0 ) );
        UT_CHECK_EQ( clausesNamed( rig, "close", 2 ), std::uint32_t( 2 ) );
        UT_CHECK_EQ( selectedLabel( rig ), std::string( "close/2" ) );
        UT_CHECK_MSG( !hasRow( rig, "near/2" ), "the old name is still listed" );
        const SourceDefinition& d = rig.model().sourceDefinition();
        UT_CHECK_EQ( d.key.name, std::string( "close" ) );
        /* The call moved; the atom and the string only look like the name. */
        UT_CHECK_EQ( d.editor.text(),
                     std::string( "close( a, b );\nclose( $x, $y ) { print( near ); "
                                  "print( \"near( 1, 2 )\" ); close( $y, $x ); }" ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "near/2 renamed to close/2" ),
                      rig.model().message() );
        const std::string said = rig.dump();
        UT_CHECK_MSG( mentions( said, "near/2 is still called by" ), said );
        UT_CHECK_MSG( mentions( said, "--   path/1" ), said );
        UT_CHECK_MSG( !mentions( said, "--   other/1" ), said );

        /* One undo, both halves. */
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "near", 2 ), std::uint32_t( 2 ) );
        UT_CHECK_EQ( clausesNamed( rig, "close", 2 ), std::uint32_t( 0 ) );
        UT_CHECK_MSG( !hasRow( rig, "close/2" ), "a name with no clauses is listed" );
        UT_CHECK_EQ( selectedLabel( rig ), std::string( "near/2" ) );
        UT_CHECK_EQ( rig.model().sourceDefinition().key.name, std::string( "near" ) );
        UT_CHECK( rig.model().worldUndo().entries.empty() );
    } );

    registry.add( "rule.rename: a module's rule stays in its module, and undo keeps it there", []() {
        Rig rig( "browse", 120, 40 );
        us::Origin module;
        module.kind = us::Origin::Kind::Module;
        module.file = "lib/colours.ufy";
        rig.bridge().session().define( "colour( red );\ncolour( green );\n", module,
                                       us::OverwritePolicy::Append );
        rig.settle();
        for ( const char* name : { "shade", "colour" } ) {
            if ( std::string( name ) == "shade" ) {
                selectRule( rig, "colour/1" );
                renameTo( rig, "shade" );
            } else {
                rig.press( "C-x C-z" );
            }
            std::uint32_t inModule = 0;
            for ( const us::CatalogueEntry& e : rig.model().catalogue().entries ) {
                if ( e.key.name == name && e.origin.kind == us::Origin::Kind::Module ) {
                    inModule += e.clauseCount;
                }
            }
            UT_CHECK_EQ( inModule, std::uint32_t( 2 ) );
            UT_CHECK_EQ( clausesNamed( rig, name, 1 ), std::uint32_t( 2 ) );
        }
    } );

    registry.add( "rule.rename refuses a name that is taken, or is none", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "shade( dark );" );
        const struct { const char* name; const char* why; } kBad[] = {
            { "shade",    "shade/1 already exists" },
            { "print",    "print/1 is a builtin" },
            { "2nd",      "not a name" },
            { "two words", "not a name" },
            { "$x",       "not a name" },
            { "findall",  "a word of the language" },
            { "",         "not renamed" },
            { "colour",   "not renamed" },
        };
        for ( const auto& c : kBad ) {
            selectRule( rig, "colour/1" );
            renameTo( rig, c.name );
            UT_CHECK_MSG( mentions( rig.model().message(), c.why ),
                          "'" << c.name << "': " << rig.model().message() );
            UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
            UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 1 ) );
        }
        UT_CHECK( rig.model().worldUndo().entries.empty() );
    } );

    registry.add( "Delete in the Catalogue asks, and C-x C-z brings the rule back", []() {
        Rig rig( "browse", 120, 40 );
        threeColours( rig );
        rig.submit( "warm( $c ) { colour( $c ); }" );
        selectRule( rig, "colour/1" );
        rig.press( "Delete" );
        UT_CHECK( rig.model().confirmActive() );
        rig.press( "Enter" );
        UT_CHECK_MSG( rig.model().confirmActive(), "Enter alone deleted, or closed the question" );
        rig.press( "n" );
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK( rig.model().focusedBuffer()->kind == PanelKind::Catalogue );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 3 ) );

        selectRule( rig, "colour/1" );
        rig.press( "Delete" );
        rig.press( "y" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 0 ) );
        UT_CHECK( !hasRow( rig, "colour/1" ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "colour/1 deleted" ),
                      rig.model().message() );
        UT_CHECK_MSG( mentions( rig.dump(), "--   warm/1" ), rig.dump() );
        UT_CHECK_MSG( !rig.model().sourceDefinition().set,
                      "Source still shows a rule that is gone" );

        rig.press( "C-x C-z" );
        UT_CHECK_EQ( selectedLabel( rig ), std::string( "colour/1" ) );
        UT_CHECK( askColours( rig )
                  == ( std::vector<std::string>{ "$x = red", "$x = green", "$x = blue" } ) );
    } );

    registry.add( "every caller is found, however many rules there are", []() {
        Rig rig( "browse", 120, 40 );
        std::string text = "colour( red );";
        for ( int i = 0; i < 100; ++i ) {
            const std::string n = std::to_string( 100 + i );
            text += " r" + n + "( $x ) { " + ( i % 3 ? "print( colour )" : "colour( $x )" ) + "; }";
        }
        rig.submit( text );
        selectRule( rig, "colour/1" );
        renameTo( rig, "shade" );
        std::size_t listed = 0;
        for ( const TranscriptEntry& e : rig.transcript().entries ) {
            if ( e.text.compare( 0, 6, "--   r" ) == 0 ) { ++listed; }
        }
        UT_CHECK_EQ( listed, std::size_t( 34 ) );
        UT_CHECK( !rig.model().ruleChange().busy() );
        UT_CHECK_MSG( mentions( rig.model().message(), "34 others" ), rig.model().message() );
    } );

    registry.add( "a delete that cannot be undone says so before, not after", []() {
        Rig rig( "browse", 120, 40 );
        us::Origin module;
        module.kind = us::Origin::Kind::Module;
        module.file = "lib/colours.ufy";
        rig.bridge().session().define( "colour( red );\n", module,
                                       us::OverwritePolicy::Append );
        rig.settle();
        rig.submit( "colour( green );" );
        selectRule( rig, "colour/1" );
        rig.press( "Delete" );
        UT_CHECK_MSG( mentions( view( rig.model() ).toText(), "cannot be undone" ),
                      view( rig.model() ).toText() );
        rig.press( "y" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 0 ) );
        UT_CHECK( !rig.model().worldUndo().entries.empty()
                  && !rig.model().worldUndo().entries.back().undoable );

        /* A clause a query asserted beside a typed one. */
        rig.focus( PanelKind::Transcript );
        rig.submit( "seen( a );" );
        rig.submit( "assert( seen( b ) )" );
        UT_CHECK_EQ( clausesNamed( rig, "seen", 1 ), std::uint32_t( 2 ) );
        selectRule( rig, "seen/1" );
        rig.press( "Delete" );
        UT_CHECK_MSG( mentions( view( rig.model() ).toText(), "cannot be undone" ),
                      view( rig.model() ).toText() );
        rig.press( "y" );
        UT_CHECK_EQ( clausesNamed( rig, "seen", 1 ), std::uint32_t( 0 ) );
        UT_CHECK( !rig.model().worldUndo().entries.back().undoable );
    } );

    registry.add( "F3 with the name changed asks: rename it, or add a second rule", []() {
        for ( const char* answer : { "r", "a", "n" } ) {
            Rig rig( "browse", 120, 40 );
            rig.submit( "colour( red );" );
            openDefinition( rig, "colour/1" );
            rig.press( "Home" );
            rig.type( "my" );
            rig.press( "F3" );
            UT_CHECK( rig.model().confirmActive() );
            UT_CHECK_EQ( clausesNamed( rig, "mycolour", 1 ), std::uint32_t( 0 ) );
            rig.press( answer );
            UT_CHECK( !rig.model().confirmActive() );
            const SourceDefinition& d = rig.model().sourceDefinition();
            UT_CHECK_EQ( d.editor.text(), std::string( "mycolour( red );" ) );
            if ( *answer == 'n' ) {
                UT_CHECK( d.dirty );
                UT_CHECK_EQ( d.key.name, std::string( "colour" ) );
                UT_CHECK_EQ( clausesNamed( rig, "mycolour", 1 ), std::uint32_t( 0 ) );
                continue;
            }
            const bool renamed = *answer == 'r';
            UT_CHECK_EQ( clausesNamed( rig, "mycolour", 1 ), std::uint32_t( 1 ) );
            UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( renamed ? 0 : 1 ) );
            UT_CHECK( !d.dirty );
            UT_CHECK_EQ( d.key.name, std::string( "mycolour" ) );
            UT_CHECK_MSG( mentions( rig.model().message(),
                                    renamed ? "colour/1 renamed to mycolour/1"
                                            : "defined mycolour/1" ),
                          rig.model().message() );
            rig.press( "C-x C-z" );
            UT_CHECK_EQ( clausesNamed( rig, "mycolour", 1 ), std::uint32_t( 0 ) );
            UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        }
    } );

    registry.add( "F3 with the name changed to one that exists warns first", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "mycolour( old );" );
        openDefinition( rig, "colour/1" );
        rig.press( "Home" );
        rig.type( "my" );
        rig.press( "F3" );
        UT_CHECK_MSG( mentions( rig.model().message(), "already defined: mycolour/1" ),
                      rig.model().message() );
        UT_CHECK( mentions( solutionsOf( rig, "mycolour( $x )" ), "old" ) );
        rig.focus( PanelKind::Source );
        rig.press( "F3" );
        UT_CHECK_EQ( solutionsOf( rig, "mycolour( $x )" ), std::string( "$x = red" ) );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
    } );

    registry.add( "a rename by F3 whose text does not parse changes nothing", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.press( "Home" );
        rig.type( "my" );
        rig.press( "End" );
        rig.type( " oops(" );
        rig.press( "F3" );
        rig.press( "r" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        UT_CHECK_EQ( clausesNamed( rig, "mycolour", 1 ), std::uint32_t( 0 ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "not renamed" ), rig.model().message() );
        UT_CHECK( rig.model().sourceDefinition().dirty );
        UT_CHECK( rig.model().worldUndo().entries.empty() );
    } );

    registry.add( "an edit, a rename and a delete are undone one by one", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.press( "End" );
        rig.press( "Enter" );
        rig.type( "colour( green );" );
        rig.press( "F3" );
        selectRule( rig, "colour/1" );
        renameTo( rig, "shade" );
        selectRule( rig, "shade/1" );
        rig.press( "Delete" );
        rig.press( "y" );
        UT_CHECK_EQ( rig.model().worldUndo().entries.size(), std::size_t( 3 ) );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 2 ) );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "shade", 1 ), std::uint32_t( 0 ) );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        UT_CHECK( rig.model().worldUndo().entries.empty() );
    } );

    registry.add( "Insert in the Catalogue begins a rule; F3 selects it there", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "zebra( 1 );" );
        rig.focus( PanelKind::Catalogue );
        rig.press( "Insert" );
        UT_CHECK( rig.model().sourceDefinition().fresh );
        UT_CHECK( rig.model().focusedBuffer()->kind == PanelKind::Source );
        rig.type( "shade( dark );" );
        rig.press( "F3" );
        rig.press( "Esc" );
        UT_CHECK_EQ( selectedLabel( rig ), std::string( "shade/1" ) );
    } );

    registry.add( "G3.8 an entry whose text ran a query is marked, and undo "
                  "stops at it", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "colour( green );" );
        openDefinition( rig, "colour/1" );
        deleteSourceLine( rig, 1 );
        rig.press( "End" );
        rig.type( " query { print( \"rung\" ); }" );
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "cannot be undone" ),
                      "F3 did not say so: " << rig.model().message() );

        const WorldUndoState& undo = rig.model().worldUndo();
        UT_CHECK_EQ( undo.entries.size(), std::size_t( 1 ) );
        if ( !undo.entries.empty() ) {
            UT_CHECK( !undo.entries.back().undoable );
            UT_CHECK_MSG( mentions( undo.entries.back().reason, "query" ),
                          "reason: " << undo.entries.back().reason );
        }
        rig.press( "C-x C-z" );
        UT_CHECK_MSG( mentions( rig.model().message(), "cannot undo" ),
                      "message: " << rig.model().message() );
        /* Not half-applied: the redefinition stands, whole. */
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        UT_CHECK_EQ( undo.entries.size(), std::size_t( 1 ) );
    } );

    registry.add( "G3.8 a query that changes the world marks what came before",
                  []() {
        Rig rig( "browse", 120, 40 );
        threeColours( rig );
        openDefinition( rig, "colour/1" );
        deleteSourceLine( rig, 1 );
        rig.press( "F3" );

        /* An undo now would silently retract the asserted fact as well. */
        rig.focus( PanelKind::Transcript );
        rig.submit( "assert( colour( pink ) )" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 3 ) );

        rig.press( "C-x C-z" );
        UT_CHECK_MSG( mentions( rig.model().message(), "cannot undo" ),
                      "message: " << rig.model().message() );
        UT_CHECK_EQ( askColours( rig ).size(), std::size_t( 3 ) );
    } );

    registry.add( "G3.8 a define at the prompt marks only the entries it touches",
                  []() {
        Rig rig( "browse", 120, 40 );
        threeColours( rig );
        openDefinition( rig, "colour/1" );
        deleteSourceLine( rig, 1 );
        rig.press( "F3" );

        /* Another predicate: the entry is still sound. */
        rig.focus( PanelKind::Transcript );
        rig.submit( "size( big );" );
        UT_CHECK( !rig.model().worldUndo().entries.empty()
                  && rig.model().worldUndo().entries.back().undoable );

        /* The same predicate: undo would wipe pink without a word. */
        rig.submit( "colour( pink );" );
        UT_CHECK( !rig.model().worldUndo().entries.empty()
                  && !rig.model().worldUndo().entries.back().undoable );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 3 ) );
        UT_CHECK_EQ( clausesNamed( rig, "size", 1 ), std::uint32_t( 1 ) );
    } );

    registry.add( "G3.8 a predicate with clauses in two places is marked", []() {
        /*
         * ReplacePredicates retires the key in EVERY module; the Source
         * panel showed only one module's text, so an undo could not put
         * the other module's clauses back.
         */
        Rig rig( "browse", 120, 40 );
        us::Origin module;
        module.kind = us::Origin::Kind::Module;
        module.file = "lib/colours.ufy";
        rig.bridge().session().define( "colour( red );\n", module,
                                       us::OverwritePolicy::Append );
        rig.settle();
        rig.submit( "colour( green );" );
        openDefinition( rig, "colour/1" );
        rig.press( "F3" );
        const WorldUndoState& undo = rig.model().worldUndo();
        UT_CHECK_EQ( undo.entries.size(), std::size_t( 1 ) );
        if ( !undo.entries.empty() ) {
            UT_CHECK( !undo.entries.back().undoable );
        }
    } );

    registry.add( "G3.8 the stack holds a hundred, and drops the oldest", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        for ( int i = 0; i < 101; ++i ) { rig.press( "F3" ); }
        UT_CHECK_EQ( rig.model().worldUndo().entries.size(), WorldUndoState::kDepth );
        for ( std::size_t i = 0; i < WorldUndoState::kDepth; ++i ) { rig.press( "C-x C-z" ); }
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 1 ) );
        rig.press( "C-x C-z" );
        UT_CHECK_MSG( mentions( rig.model().message(), "nothing to undo" ),
                      "message: " << rig.model().message() );
    } );

    // -- G3.6: the editor's keys in the Source panel --------------------------

    registry.add( "G3.6 in Source C-z undoes the text; C-x C-z, or C-z "
                  "elsewhere, the world", []() {
        Rig rig( "browse", 120, 40 );
        threeColours( rig );
        openDefinition( rig, "colour/1" );
        const std::vector<std::string> three = rig.model().sourceDefinition().lines();

        /* Text only: the engine is not asked anything. */
        deleteSourceLine( rig, 1 );
        UT_CHECK( rig.model().sourceDefinition().dirty );
        rig.press( "C-z" );
        UT_CHECK_MSG( rig.model().sourceDefinition().lines() == three,
                      "C-z did not put the line back" );
        UT_CHECK_MSG( !rig.model().sourceDefinition().dirty,
                      "back to what the engine holds, and still marked modified" );
        rig.press( "M-z" );
        UT_CHECK_EQ( rig.model().sourceDefinition().lines().size(), std::size_t( 2 ) );

        /* F3, then C-z in Source is still the TEXT: the world keeps two. */
        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );
        rig.press( "Home" );
        UT_CHECK_MSG( !rig.model().sourceDefinition().dirty,
                      "the text F3 sent is what the engine holds, yet marked modified" );
        rig.press( "C-z" );
        UT_CHECK_EQ( rig.model().sourceDefinition().lines().size(), std::size_t( 3 ) );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );

        /* C-z from the transcript is the world's. */
        rig.focus( PanelKind::Transcript );
        rig.press( "C-z" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 3 ) );
    } );

    registry.add( "G3.6 C-k and C-y move a clause, and F3 sends the new order",
                  []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "colour( green );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        rig.press( "C-Home" );
        rig.press( "C-k" );        // colour( red );
        rig.press( "C-k" );        // and its newline: one kill
        rig.press( "End" );
        rig.press( "Enter" );
        rig.press( "C-y" );
        const std::vector<std::string> moved = { "colour( green );",
                                                 "colour( red );", "" };
        UT_CHECK_MSG( rig.model().sourceDefinition().lines() == moved,
                      "the kill and yank did not move the clause" );
        rig.press( "F3" );
        const std::vector<std::string> rows = askColours( rig );
        UT_CHECK_EQ( rows.size(), std::size_t( 2 ) );
        if ( rows.size() == 2 ) {
            UT_CHECK_MSG( mentions( rows[0], "green" ) && mentions( rows[1], "red" ),
                          "trial order: " << rows[0] << " | " << rows[1] );
        }
    } );

    registry.add( "G3.6 Tab completes an engine builtin, a variable and a "
                  "catalogue predicate, and F3 takes the result", []() {
        Rig rig( "browse", 120, 40 );
        rig.submit( "colour( red );" );
        rig.submit( "colour_of( red, \"rose\" );" );
        openDefinition( rig, "colour/1" );
        rig.focus( PanelKind::Source );
        rig.press( "C-End" );
        rig.press( "Enter" );

        /* startswith/2 is in no module: only the engine's builtins say so. */
        rig.type( "colour( $hue ) { colour_of( $hue, $name ); starts" );
        rig.press( "Tab" );
        rig.type( "( $na" );
        rig.press( "Tab" );
        rig.type( ", \"r\" ); }" );
        const SourceDefinition& d = rig.model().sourceDefinition();
        UT_CHECK_EQ( d.editor.line( 1 ),
                     std::string( "colour( $hue ) { colour_of( $hue, $name ); "
                                  "startswith( $name, \"r\" ); }" ) );

        /* `col` is colour and colour_of: Tab goes as far as they agree. */
        rig.press( "C-End" );
        rig.press( "Enter" );
        rig.type( "col" );
        rig.press( "Tab" );
        UT_CHECK_EQ( d.editor.line( 2 ), std::string( "colour" ) );
        UT_CHECK_MSG( mentions( rig.model().message(), "colour/1" )
                          && mentions( rig.model().message(), "colour_of/2" ),
                      "message: " << rig.model().message() );
        rig.press( "C-z" );
        rig.press( "C-z" );
        rig.press( "Backspace" );

        rig.press( "F3" );
        UT_CHECK_EQ( clausesNamed( rig, "colour", 1 ), std::uint32_t( 2 ) );
    } );

    registry.add( "Tab at the prompt completes a name defined a moment ago, and "
                  "the goal runs", []() {
        Rig rig( "run", 120, 40 );
        rig.submit( "colour_of( red, \"rose\" );" );
        rig.focus( PanelKind::Transcript );
        rig.type( "colo" );
        rig.press( "Tab" );
        rig.type( "red, $what )" );
        const TranscriptState& t = rig.model().transcript()->transcript;
        UT_CHECK_EQ( t.input, std::string( "colour_of( red, $what )" ) );
        const std::size_t before = t.entries.size();
        rig.press( "Enter" );
        rig.settle();
        bool rose = false;
        for ( std::size_t i = before; i < t.entries.size(); ++i ) {
            rose = rose || mentions( t.entries[i].text, "rose" );
        }
        UT_CHECK( rose );
    } );

    return registry.run( "lens session: the transcript and results against a "
                         "real engine (G2, G3, G5)" ) == 0
               ? 0
               : 1;
}
