/**
 * @file remote-test.cpp
 *
 * Gates G7.3 and G7.4 on the model: what lens does when its engine, across
 * a socket, goes out of reach -- and how it comes back.
 *
 *   G7.3  The daemon out of reach mid-query: the session is degraded in the
 *         status line, and lens goes on -- keys work, requests wait.
 *   G7.4  Back, the session either resumes where it was, or it does not:
 *         the daemon was restarted (another session), or what it said
 *         meanwhile is no longer kept. Either way what lens shows is
 *         consistent with the session as it now is.
 *
 * The engine is in this process, behind a SessionServer the test can hold
 * (out of reach, not replaced) or replace (a restarted daemon), and the
 * bridge connects to it as `unify-lens --connect` does. The real binaries
 * are driven in lens-pty-interaction; this asserts on the model, rule 6.
 */

#include "session-rig.hpp"

#include "../src/model/help-content.hpp"
#include "../src/model/view.hpp"

#include <boost/filesystem.hpp>

#include <chrono>
#include <thread>

namespace {

using namespace lens_test;
namespace fs = boost::filesystem;

bool mentions( const std::string& haystack, const std::string& needle )
{
    return haystack.find( needle ) != std::string::npos;
}

bool hasLine( Rig& rig, const std::string& needle )
{
    for ( const TranscriptEntry& e : rig.transcript().entries ) {
        if ( mentions( e.text, needle ) ) {
            return true;
        }
    }
    return false;
}

std::size_t solutionsOf( Rig& rig, us::QueryId q )
{
    return rig.count( TranscriptEntry::Kind::Solution, q );
}

bool listed( Rig& rig, const std::string& name )
{
    for ( const us::CatalogueEntry& e : rig.model().catalogue().entries ) {
        if ( e.key.name == name && e.clauseCount > 0 ) {
            return true;
        }
    }
    return false;
}

/** The status line, as drawn. */
std::string statusRow( Rig& rig )
{
    const std::string screen = view( rig.model() ).toText();
    std::vector<std::string> rows;
    std::string row;
    for ( char c : screen ) {
        if ( c == '\n' ) {
            rows.push_back( row );
            row.clear();
        } else {
            row += c;
        }
    }
    return rows.size() >= 2 ? rows[ rows.size() - 2 ] : std::string();
}

/** Pump until `pred`, a bounded time: the proxy reconnects on its own clock. */
template <typename Pred>
bool until( Rig& rig, Pred pred )
{
    for ( int i = 0; i < 1000; ++i ) {
        rig.pump();
        if ( pred() ) {
            return true;
        }
        std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
    }
    return false;
}

/** nat( 0 ) .. nat( 99 ): more answers than one batch. */
void defineNat( Rig& rig )
{
    std::string text;
    for ( int i = 0; i < 100; ++i ) {
        text += "nat( " + std::to_string( i ) + " );\n";
    }
    us::Origin origin;
    origin.kind = us::Origin::Kind::Transcript;
    rig.bridge().session().define( text, origin, us::OverwritePolicy::Append );
    rig.settle();
}

struct Scratch {
    fs::path dir;
    Scratch()
    {
        dir = fs::temp_directory_path() / fs::unique_path( "lens-remote-test-%%%%-%%%%" );
        fs::create_directories( dir );
    }
    ~Scratch()
    {
        boost::system::error_code ignored;
        fs::remove_all( dir, ignored );
    }
    std::string path( const char* name ) const { return ( dir / name ).string(); }
};

} // namespace

int main( int argc, char** argv )
{
    ( void ) argc;
    ( void ) argv;
    remoteSubject() = true;
    std::cout << "subject: remote (over loopback)\n";
    Registry registry;

    registry.add( "G7.3 the daemon out of reach mid-query: degraded, and lens goes on", []() {
        Rig rig;
        defineNat( rig );
        rig.submit( "nat( $n )" );
        const us::QueryId q = rig.lastQuery();
        UT_CHECK_EQ( solutionsOf( rig, q ), std::size_t( 20 ) );
        UT_CHECK( !rig.model().sessionDegraded() );

        rig.setAutoSettle( false );
        rig.server().holdConnections( true );
        UT_CHECK( until( rig, [ & ]() { return rig.model().sessionDegraded(); } ) );
        UT_CHECK_MSG( hasLine( rig, "-- lost the engine (remote:127.0.0.1): " ), rig.dump() );
        UT_CHECK_MSG( mentions( statusRow( rig ), "lost the engine" ), statusRow( rig ) );

        // Interactive: keys do what they do, and the status line, once the
        // message has been read, says the session is degraded.
        rig.type( "colour( red );" );
        UT_CHECK_EQ( rig.transcript().input, std::string( "colour( red );" ) );
        rig.press( "Enter" );   // a define, which waits for the engine
        UT_CHECK_EQ( rig.transcript().input, std::string( "" ) );
        UT_CHECK_MSG( mentions( statusRow( rig ), "degraded" )
                          && mentions( statusRow( rig ), "remote:127.0.0.1 unreachable" ),
                      statusRow( rig ) );
        rig.press( "M-x" );
        rig.type( "query.more" );
        rig.press( "Enter" );   // and more answers, which wait too
        UT_CHECK( rig.model().sessionDegraded() );

        // Back, to the same session: nothing was missed, and what was asked
        // meanwhile is done.
        rig.server().holdConnections( false );
        UT_CHECK( until( rig, [ & ]() { return !rig.model().sessionDegraded(); } ) );
        rig.setAutoSettle( true );
        rig.settle();
        UT_CHECK_MSG( hasLine( rig, "-- the engine (remote:127.0.0.1) is back" ), rig.dump() );
        UT_CHECK_MSG( hasLine( rig, "-- defined colour/1" ), rig.dump() );
        UT_CHECK_EQ( solutionsOf( rig, q ), std::size_t( 40 ) );
        UT_CHECK_EQ( rig.transcript().liveQuery, q );
        UT_CHECK( !hasLine( rig, "lost with the engine" ) );
        UT_CHECK( !hasLine( rig, "is lost" ) );
        UT_CHECK( listed( rig, "colour" ) );
        UT_CHECK_MSG( !mentions( rig.model().sessionStatus(), "degraded" ),
                      rig.model().sessionStatus() );
    } );

    registry.add( "G7.4 the daemon restarted: its world is gone, and lens shows the new one", []() {
        Scratch scratch;
        const std::string image = scratch.path( "w.ufyimg" );
        const std::string journal = scratch.path( "w.ufyjournal" );

        Rig rig;
        // As `unify-lens --connect w.ufyimg` starts: journal, then the image.
        for ( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
            rig.issue( r );
        }
        UT_CHECK_EQ( rig.model().image().journal, journal );
        rig.submit( "colour( red );" );
        defineNat( rig );
        rig.submit( "nat( $n )" );
        const us::QueryId q = rig.lastQuery();
        UT_CHECK_EQ( solutionsOf( rig, q ), std::size_t( 20 ) );
        UT_CHECK( listed( rig, "nat" ) );
        UT_CHECK( fs::exists( journal ) );

        rig.setAutoSettle( false );
        rig.replaceEngine();
        UT_CHECK( until( rig, [ & ]() {
            return hasLine( rig, "is back, but a new one" ) && !rig.model().sessionDegraded();
        } ) );
        rig.setAutoSettle( true );
        rig.settle();

        // The query went with the engine, and everything that showed it.
        UT_CHECK_MSG( hasLine( rig, "-- aborted (lost with the engine)" ), rig.dump() );
        UT_CHECK_EQ( rig.transcript().liveQuery, us::kNoQuery );
        UT_CHECK( rig.transcript().finished );
        UT_CHECK( rig.model().results().solutions.empty() );
        UT_CHECK( rig.model().worldUndo().entries.empty() );
        // The new world is empty, and the catalogue says so.
        UT_CHECK( !listed( rig, "nat" ) );
        UT_CHECK( !listed( rig, "colour" ) );

        // The image session began again: the lost engine's journal is found,
        // and recovering it brings the world back.
        UT_CHECK( rig.model().confirmActive() );
        UT_CHECK( rig.model().confirmKind() == Model::ConfirmKind::Recover );
        rig.press( "y" );
        UT_CHECK_MSG( hasLine( rig, "-- recovered " + journal ), rig.dump() );
        UT_CHECK( listed( rig, "nat" ) );
        UT_CHECK( listed( rig, "colour" ) );
        rig.submit( "colour( $x )" );
        UT_CHECK_MSG( hasLine( rig, "$x = red" ), rig.dump() );
        UT_CHECK( !rig.model().sessionDegraded() );
    } );

    registry.add( "G7.4 a query asked while the daemon was down is answered by the new one", []() {
        Rig rig;
        rig.setAutoSettle( false );
        rig.stopEngine();
        UT_CHECK( until( rig, [ & ]() { return rig.model().sessionDegraded(); } ) );
        // Typed while it is down: a definition, then a query over it.
        rig.submit( "colour( red );" );
        rig.submit( "colour( $x )" );
        const us::QueryId q = rig.lastQuery();
        UT_CHECK( q != us::kNoQuery );

        rig.startEngine();
        UT_CHECK( until( rig, [ & ]() {
            return hasLine( rig, "is back, but a new one" ) && !rig.model().sessionDegraded();
        } ) );
        rig.setAutoSettle( true );
        rig.settle();

        // Not ended as lost: the new engine ran it, after the definition.
        UT_CHECK_MSG( !hasLine( rig, "lost with the engine" ), rig.dump() );
        UT_CHECK_MSG( hasLine( rig, "$x = red" ), rig.dump() );
        UT_CHECK_EQ( solutionsOf( rig, q ), std::size_t( 1 ) );
        UT_CHECK_EQ( rig.model().results().query, q );
        UT_CHECK_EQ( rig.model().results().solutions.size(), std::size_t( 1 ) );
    } );

    registry.add( "G7.4 a resume past what the daemon kept: the query ended, the rest asked again", []() {
        remoteResumeBuffer() = 3;
        Rig rig;
        remoteResumeBuffer() = 4096;
        defineNat( rig );
        rig.submit( "nat( $n )" );
        const us::QueryId q = rig.lastQuery();
        UT_CHECK_EQ( solutionsOf( rig, q ), std::size_t( 20 ) );
        const std::size_t listings = rig.asked( "listing" );

        rig.setAutoSettle( false );
        rig.server().holdConnections( true );
        UT_CHECK( until( rig, [ & ]() { return rig.model().sessionDegraded(); } ) );
        // More said meanwhile than the server keeps.
        for ( int i = 0; i < 5; ++i ) {
            rig.core().listing( us::ListingFilter() );
        }
        rig.core().waitUntilQuiet();
        rig.server().holdConnections( false );
        UT_CHECK( until( rig, [ & ]() { return hasLine( rig, "is lost: lens asks again" ); } ) );
        rig.setAutoSettle( true );
        rig.settle();

        UT_CHECK_MSG( hasLine( rig, "-- aborted (some answers were lost)" ), rig.dump() );
        UT_CHECK_EQ( rig.transcript().liveQuery, us::kNoQuery );
        UT_CHECK( rig.asked( "cancel" ) >= 1 );
        UT_CHECK( rig.asked( "listing" ) > listings );
        // The same world: still there, and listed again.
        UT_CHECK( listed( rig, "nat" ) );
        UT_CHECK( !rig.model().sessionDegraded() );
        rig.submit( "nat( $n )" );
        UT_CHECK_EQ( solutionsOf( rig, rig.lastQuery() ), std::size_t( 20 ) );
    } );

    registry.add( "G7 H F1 while the engine is out of reach opens the remote topic", []() {
        Rig rig;
        UT_CHECK_EQ( rig.model().contextualTopicId(), std::string( "transcript" ) );
        rig.setAutoSettle( false );
        rig.server().holdConnections( true );
        UT_CHECK( until( rig, [ & ]() { return rig.model().sessionDegraded(); } ) );

        rig.press( "F1" );
        const Buffer* help = rig.model().focusedBuffer();
        UT_CHECK( help && help->kind == PanelKind::Help );
        if ( help ) {
            UT_CHECK_EQ( help->help.topicId, std::string( "remote" ) );
        }
        const HelpTopic* topic = rig.model().helpBook()->topic( "remote" );
        UT_CHECK( topic != NULL );
        if ( topic ) {
            std::string text;
            for ( const std::string& line : topic->lines ) {
                text += line + "\n";
            }
            // Path resolution, the degraded state and the three returns,
            // and how to reach a daemon safely.
            for ( const char* must : { "paths are on remote:<host>", "relative to the",
                                       "degraded", "the same session", "but too late",
                                       "a new daemon", "journal", "--token-file",
                                       "UNIFY_LENSD_TOKEN", "TLS is not implemented",
                                       "ssh -N -L" } ) {
                UT_CHECK_MSG( text.find( must ) != std::string::npos,
                              "the topic does not mention " << must );
            }
        }
        rig.server().holdConnections( false );
        UT_CHECK( until( rig, [ & ]() { return !rig.model().sessionDegraded(); } ) );
    } );

    return registry.run( "lens remote: the daemon out of reach, and back (G7.3, G7.4, H)" );
}
