/**
 * @file image-test.cpp
 *
 * Gate G4 from lens's side: save, load and insert as a user reaches them --
 * F2, the Image menu, M-x, the Image panel's keys -- against a real engine,
 * asserted on the model (rule 6).
 *
 * The engine half of every criterion is `unify-engine-image-*` and
 * `unify-engine-insert`. What is claimed here is what only lens can get
 * wrong: that the startup goal's output reaches the transcript (G4.10),
 * that a load over unsaved changes asks first and that declining it leaves
 * everything as it was (G4.12), and that the help is where F1 says (H).
 */

#include "session-rig.hpp"

#include "../src/model/view.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace unify_test;
using namespace lens;
using lens_test::Rig;

namespace fs = std::filesystem;

/** A directory of its own, removed afterwards. */
struct Scratch {
    fs::path dir;
    Scratch()
    {
        static int serial = 0;
        std::ostringstream name;
        name << "lens-image-test-" << std::hash<std::string>()( fs::current_path().string() )
             << "-" << ++serial << "-" << (const void*) this;
        dir = fs::temp_directory_path() / name.str();
        fs::remove_all( dir );
        fs::create_directories( dir );
    }
    ~Scratch()
    {
        std::error_code ec;
        fs::remove_all( dir, ec );
    }
    std::string path( const std::string& name ) const { return ( dir / name ).string(); }
};

void writeFile( const std::string& path, const std::string& text )
{
    std::ofstream out( path.c_str(), std::ios::binary );
    out << text;
}

bool mentions( const std::string& haystack, const std::string& needle )
{
    return haystack.find( needle ) != std::string::npos;
}

/** Run a command the way a user without its key would: M-x, its id, Enter. */
void command( Rig& rig, const std::string& id )
{
    rig.press( "M-x" );
    rig.type( id );
    rig.press( "Enter" );
}

/** Answer the minibuffer's question, replacing what it offered. */
void answer( Rig& rig, const std::string& text )
{
    UT_CHECK_MSG( rig.model().promptActive(), "no prompt is asking" );
    rig.press( "C-u" );
    rig.type( text );
    rig.press( "Enter" );
}

void save( Rig& rig, const std::string& path )
{
    rig.press( "F2" );
    answer( rig, path );
}

void load( Rig& rig, const std::string& path )
{
    command( rig, "image.load" );
    answer( rig, path );
}

void setStartup( Rig& rig, const std::string& goal )
{
    command( rig, "image.startup" );
    answer( rig, goal );
}

/** The transcript lines of one kind, in order. */
std::vector<std::string> lines( Rig& rig, TranscriptEntry::Kind kind )
{
    std::vector<std::string> out;
    for( const TranscriptEntry& e : rig.transcript().entries ) {
        if( e.kind == kind ) { out.push_back( e.text ); }
    }
    return out;
}

bool hasLine( Rig& rig, const std::string& needle )
{
    for( const TranscriptEntry& e : rig.transcript().entries ) {
        if( mentions( e.text, needle ) ) { return true; }
    }
    return false;
}

/** name/arity -> clauses, every module, as the catalogue shows the world. */
std::map<std::string, std::uint32_t> catalogueOf( Rig& rig )
{
    std::map<std::string, std::uint32_t> out;
    for( const us::CatalogueEntry& e : rig.model().catalogue().entries ) {
        if( e.origin.kind == us::Origin::Kind::Builtin ) { continue; }
        std::ostringstream key;
        key << e.key.name << "/" << e.key.arity;
        out[ key.str() ] += e.clauseCount;
    }
    return out;
}

/** The answers to `goal`, as the transcript shows them. */
std::vector<std::string> answers( Rig& rig, const std::string& goal )
{
    rig.focus( PanelKind::Transcript );
    const std::size_t before = rig.transcript().entries.size();
    rig.submit( goal );
    std::vector<std::string> out;
    const std::vector<TranscriptEntry>& entries = rig.transcript().entries;
    for( std::size_t i = before; i < entries.size(); ++i ) {
        if( entries[i].kind == TranscriptEntry::Kind::Solution ) {
            out.push_back( entries[i].text );
        }
    }
    return out;
}

const Buffer* focused( Rig& rig ) { return rig.model().focusedBuffer(); }

std::string readText( const std::string& path )
{
    std::ifstream in( path.c_str(), std::ios::binary );
    std::ostringstream buf;
    buf << in.rdbuf();
    return buf.str();
}

/** A model with no engine behind it, for events built by hand. */
Model engineless()
{
    Model model;
    model.setGeometry( 120, 40 );
    installDefaults( model );
    applyStockLayout( model, "run" );
    model.rebuildHelp();
    us::Capabilities caps;
    caps.images = true;
    model.setCapabilities( caps );
    return model;
}

us::Event at( us::Gen generation, us::EventBody body )
{
    us::Event event;
    event.header.worldGeneration = generation;
    event.body = body;
    return event;
}

} // namespace


int main( int argc, char** argv )
{
    lens_test::chooseSubject( argc, argv );
    Registry registry;

    // -- the commands --------------------------------------------------------

    registry.add( "G4 the image commands are in the menus; F2 saves", []() {
        Rig rig;
        const std::vector<MenuHeading> headings = menuHeadings();
        const auto holds = [ & ]( const char* menu, const std::string& id ) {
            for( std::size_t i = 0; i < headings.size(); ++i ) {
                if( headings[i].name != menu ) { continue; }
                for( const Command* c : rig.model().menuItems( (int) i ) ) {
                    if( c->id() == id ) { return true; }
                }
            }
            return false;
        };
        const std::vector<std::string> expected = {
            "view.image", "image.save", "image.compact", "image.load", "image.insert",
            "image.startup", "image.policy", "image.check", "image.recover" };
        for( const std::string& id : expected ) {
            const char* menu = id == "view.image" ? "View" : id == "image.startup" ? "Run" : "File";
            UT_CHECK_MSG( holds( menu, id ), id << " is not in " << menu );
        }

        KeySeq f2;
        parseKeySeq( "F2", f2 );
        UT_CHECK_EQ( rig.model().keymap().lookup( f2 ), std::string( "image.save" ) );

        /* The core says it can, so they are enabled -- and each explains
         * itself in a topic that exists (G4 H). */
        UT_CHECK( rig.model().capabilities().images );
        for( const std::string& id : expected ) {
            const Command* c = rig.model().commands().find( id );
            UT_CHECK( c != NULL && c->enabled( rig.model() ) );
            UT_CHECK_MSG( rig.model().helpBook()->topic( c->helpTopic() ) != NULL,
                          id << " links help topic '" << c->helpTopic() << "'" );
        }
    } );

    registry.add( "G4 without an engine the three verbs are disabled, not hidden", []() {
        Model model = engineless();
        model.setCapabilities( us::Capabilities() );
        for( const char* id : { "image.save", "image.load", "image.insert" } ) {
            const Command* c = model.commands().find( id );
            UT_CHECK( c != NULL && !c->enabled( model ) );
        }
        /* Still in M-x: discovering a command does not need it to work. */
        bool listed = false;
        for( const Command* c : model.paletteMatches() ) {
            if( c->id() == "image.load" ) { listed = true; }
        }
        UT_CHECK( listed );
    } );

    // -- save ------------------------------------------------------------------

    registry.add( "G4 F2 saves to the file given; the world is then unchanged since", []() {
        Scratch scratch;
        Rig rig;
        UT_CHECK( !hasUnsavedChanges( rig.model().image() ) );
        rig.submit( "colour( red );" );
        UT_CHECK( hasUnsavedChanges( rig.model().image() ) );
        UT_CHECK_EQ( rig.model().image().changes, std::uint32_t( 1 ) );

        rig.press( "F2" );
        const Buffer* prompt = focused( rig );
        UT_CHECK( prompt != NULL && prompt->kind == PanelKind::Palette );
        UT_CHECK_EQ( prompt->palette.input, std::string( "world.ufyimg" ) );
        answer( rig, scratch.path( "a.ufyimg" ) );

        UT_CHECK( fs::exists( scratch.path( "a.ufyimg" ) ) );
        UT_CHECK_EQ( rig.model().image().path, scratch.path( "a.ufyimg" ) );
        UT_CHECK( !rig.model().image().pathLoaded );
        UT_CHECK( !hasUnsavedChanges( rig.model().image() ) );
        UT_CHECK_MSG( hasLine( rig, "-- saved " + scratch.path( "a.ufyimg" )
                                    + ": 0 modules, 1 change, " ),
                      rig.dump() );

        /* The next save offers where this world went last. */
        rig.press( "F2" );
        UT_CHECK_EQ( focused( rig )->palette.input, scratch.path( "a.ufyimg" ) );
        rig.press( "Esc" );
        UT_CHECK( !rig.model().paletteActive() );
    } );

    registry.add( "G4 a save that cannot be written says so and changes nothing", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        save( rig, scratch.path( "no/such/dir/a.ufyimg" ) );
        UT_CHECK( rig.model().image().lastFailed );
        UT_CHECK( rig.model().image().path.empty() );
        UT_CHECK( hasUnsavedChanges( rig.model().image() ) );
        UT_CHECK_MSG( hasLine( rig, "-- save " + scratch.path( "no/such/dir/a.ufyimg" )
                                    + " failed: " ),
                      rig.dump() );
    } );

    // -- compaction: G4.14 -------------------------------------------------------

    registry.add( "G4.14 image.compact saves the world folded: no change log, and it loads the same", []() {
        Scratch scratch;
        const std::string image = scratch.path( "c.ufyimg" );
        std::string before;
        {
            Rig rig;
            rig.submit( "colour( red ); colour( green );" );
            rig.submit( "assert( colour( blue ) )" );
            rig.submit( "retract( colour( green ) )" );
            command( rig, "image.compact" );
            const Buffer* prompt = focused( rig );
            UT_CHECK( prompt != NULL && prompt->kind == PanelKind::Palette );
            UT_CHECK_EQ( prompt->palette.input, std::string( "world.ufyimg" ) );
            answer( rig, image );
            UT_CHECK_EQ( rig.asked( "save" ), std::size_t( 1 ) );

            const std::string text = readText( image );
            UT_CHECK_MSG( mentions( text, "\ncolour( red );\ncolour( blue );\n@end-change\n" )
                              && !mentions( text, " assert keys " )
                              && !mentions( text, " retract keys " ), text );
            UT_CHECK_MSG( hasLine( rig, "-- saved " + image + ": 0 modules, 1 change, "
                                        + std::to_string( text.size() ) + " bytes, compacted" ),
                          rig.dump() );
            UT_CHECK( !hasUnsavedChanges( rig.model().image() ) );
            UT_CHECK_EQ( rig.model().image().path, image );
            UT_CHECK( !rig.model().image().lastFailed );
        }

        Rig rig;
        load( rig, image );
        rig.submit( "colour( $c )" );
        UT_CHECK_MSG( hasLine( rig, "-- 2 solutions" ), rig.dump() );
        UT_CHECK_MSG( hasLine( rig, "$c = red" ) && hasLine( rig, "$c = blue" ), rig.dump() );
    } );

    registry.add( "G4.14 c in the Image panel compacts; F2 still saves the whole log", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        rig.submit( "assert( colour( blue ) )" );
        command( rig, "view.image" );
        UT_CHECK( focused( rig )->kind == PanelKind::Image );
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "c Compact" ), screen );
        rig.press( "c" );
        UT_CHECK( rig.model().promptActive() );
        answer( rig, scratch.path( "c.ufyimg" ) );
        UT_CHECK( !mentions( readText( scratch.path( "c.ufyimg" ) ), " assert keys " ) );
        save( rig, scratch.path( "p.ufyimg" ) );
        UT_CHECK( mentions( readText( scratch.path( "p.ufyimg" ) ), " assert keys colour/1" ) );
        UT_CHECK_MSG( hasLine( rig, "-- saved " + scratch.path( "p.ufyimg" ) + ": 0 modules, 2 changes, " ),
                      rig.dump() );
        UT_CHECK_MSG( !mentions( rig.model().image().lastOutcome, "compacted" ),
                      rig.model().image().lastOutcome );
    } );

    registry.add( "G4.14 a core that cannot compact: image.compact is disabled, image.save is not", []() {
        Model model = engineless();
        us::Capabilities caps;
        caps.images = true;
        model.setCapabilities( caps );
        const Command* c = model.commands().find( "image.compact" );
        UT_CHECK( c != NULL && !c->enabled( model ) );
        UT_CHECK( model.commands().find( "image.save" )->enabled( model ) );
        caps.compact = true;
        model.setCapabilities( caps );
        UT_CHECK( c->enabled( model ) );
    } );

    // -- load and the startup goal: G4.10 -----------------------------------

    registry.add( "G4.10 a load runs the startup goal; its output reaches the transcript", []() {
        Scratch scratch;
        const std::string image = scratch.path( "greet.ufyimg" );
        {
            Rig rig;
            rig.submit( "greet( $who ) { print( \"hello\" ); print( $who ); }" );
            setStartup( rig, "greet( world )" );
            UT_CHECK_EQ( rig.model().image().startupGoal, std::string( "greet( world )" ) );
            save( rig, image );
            UT_CHECK( !rig.model().image().lastFailed );
        }

        Rig rig;
        load( rig, image );
        UT_CHECK_MSG( !focused( rig ) || focused( rig )->kind != PanelKind::Confirm,
                      "a fresh world has nothing to lose, so nothing to confirm" );
        UT_CHECK_MSG( hasLine( rig, "-- loaded " + image + ": 0 modules, 1 change" ),
                      rig.dump() );

        /* As if typed: an input line, re-runnable, and its query's rows. */
        const std::vector<TranscriptEntry>& entries = rig.transcript().entries;
        std::size_t at = entries.size();
        for( std::size_t i = 0; i < entries.size(); ++i ) {
            if( entries[i].kind == TranscriptEntry::Kind::Input
                && entries[i].source == "greet( world )" ) { at = i; }
        }
        UT_CHECK_MSG( at < entries.size(), "no startup line" << rig.dump() );
        const us::QueryId startup = entries[at].query;
        UT_CHECK( startup != us::kNoQuery );
        UT_CHECK_EQ( rig.count( TranscriptEntry::Kind::Output, startup ), std::size_t( 2 ) );
        UT_CHECK_MSG( hasLine( rig, "hello" ) && hasLine( rig, "world" ), rig.dump() );
        UT_CHECK_MSG( hasLine( rig, "-- 1 solution" ), rig.dump() );
        UT_CHECK_EQ( rig.model().results().query, startup );
        UT_CHECK( rig.transcript().finished );

        /* The image's goal is the world's now, so saving again keeps it. */
        UT_CHECK_EQ( rig.model().image().startupGoal, std::string( "greet( world )" ) );
        UT_CHECK( rig.model().image().pathLoaded );
        UT_CHECK_EQ( rig.model().image().path, image );
    } );

    registry.add( "G4.10 a failing startup goal reports, and the load stands", []() {
        Scratch scratch;
        for( const std::string& goal : { std::string( "never( 2 )" ),
                                        std::string( "nosuch( 1 )" ) } ) {
            const std::string image = scratch.path( "fail.ufyimg" );
            {
                Rig rig;
                rig.submit( "never( 1 );" );
                setStartup( rig, goal );
                save( rig, image );
            }
            Rig rig;
            load( rig, image );
            UT_CHECK_MSG( !rig.model().image().lastFailed, rig.model().image().lastOutcome );
            UT_CHECK_MSG( hasLine( rig, "-- loaded " + image ), rig.dump() );
            UT_CHECK_MSG( hasLine( rig, "?- " + goal ), rig.dump() );
            const std::vector<std::string> status = lines( rig, TranscriptEntry::Kind::Status );
            UT_CHECK_MSG( !status.empty()
                              && ( mentions( status.back(), "-- no solutions" )
                                   || mentions( status.back(), "-- failed" ) ),
                          goal << rig.dump() );
            /* Loaded all the same. */
            UT_CHECK_EQ( catalogueOf( rig )[ "never/1" ], std::uint32_t( 1 ) );
            UT_CHECK( answers( rig, "never( $x )" ) == std::vector<std::string>{ "$x = 1" } );
        }
    } );

    registry.add( "G4 a load that fails says why, and the world is as it was", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        save( rig, scratch.path( "a.ufyimg" ) );
        writeFile( scratch.path( "bad.ufyimg" ), "#!ufy-image 2\n" );
        load( rig, scratch.path( "bad.ufyimg" ) );
        UT_CHECK( rig.model().image().lastFailed );
        UT_CHECK_MSG( hasLine( rig, "-- load " + scratch.path( "bad.ufyimg" ) + " failed: " )
                          && hasLine( rig, "this world is as it was" ),
                      rig.dump() );
        /* Still the image it came from, and still answering. */
        UT_CHECK_EQ( rig.model().image().path, scratch.path( "a.ufyimg" ) );
        UT_CHECK( answers( rig, "colour( $x )" ) == std::vector<std::string>{ "$x = red" } );
    } );

    // -- the confirmation: G4.12 ---------------------------------------------

    registry.add( "G4.12 a load over unsaved changes asks first; n changes nothing", []() {
        Scratch scratch;
        const std::string image = scratch.path( "a.ufyimg" );
        for( const char* decline : { "n", "Esc", "C-g", "N" } ) {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, image );
            rig.submit( "colour( green );" );
            UT_CHECK( rig.model().loadWouldLose() );

            const std::size_t tiles = rig.model().layout().tileCount();
            const TileId before = rig.model().layout().focused();
            const std::map<std::string, std::uint32_t> world = catalogueOf( rig );
            const us::Gen generation = rig.model().image().generation;
            const std::size_t loadsAsked = rig.asked( "load" );

            load( rig, image );
            UT_CHECK_MSG( focused( rig ) && focused( rig )->kind == PanelKind::Confirm,
                          "no confirmation" );
            UT_CHECK( rig.model().confirmActive() );
            UT_CHECK_EQ( rig.asked( "load" ), loadsAsked );
            UT_CHECK_EQ( rig.model().image().confirmPath, image );
            const std::vector<std::string> losses = rig.model().loadLosses();
            UT_CHECK_MSG( !losses.empty() && losses[0] == "1 definition, insert or undefine",
                          ( losses.empty() ? std::string() : losses[0] ) );
            UT_CHECK( mentions( losses.back(), "when saved to " + image ) );
            /* And the dialog says it, not only the model. */
            const std::string screen = view( rig.model() ).toText();
            UT_CHECK_MSG( mentions( screen, "1 definition, insert or undefine" ),
                          "the dialog does not name what is lost" );

            rig.press( decline );
            UT_CHECK_MSG( !rig.model().confirmActive(), decline );
            UT_CHECK_EQ( rig.asked( "load" ), loadsAsked );
            UT_CHECK_EQ( rig.model().layout().tileCount(), tiles );
            UT_CHECK_EQ( rig.model().layout().focused(), before );
            UT_CHECK( catalogueOf( rig ) == world );
            UT_CHECK_EQ( rig.model().image().generation, generation );
            UT_CHECK( rig.model().image().confirmPath.empty() );
            UT_CHECK_MSG( mentions( rig.model().message(), "this world is as it was" ),
                          rig.model().message() );
            UT_CHECK( answers( rig, "colour( $x )" )
                      == ( std::vector<std::string>{ "$x = red", "$x = green" } ) );
        }
    } );

    registry.add( "G4.12 y loads, and what the dialog named is gone", []() {
        Scratch scratch;
        const std::string image = scratch.path( "a.ufyimg" );
        for( const char* accept : { "y", "Enter" } ) {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, image );
            rig.submit( "colour( green );" );
            load( rig, image );
            UT_CHECK( rig.model().confirmActive() );
            rig.press( accept );
            UT_CHECK( !rig.model().confirmActive() );
            UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 1 ) );
            UT_CHECK_MSG( hasLine( rig, "-- loaded " + image ), rig.dump() );
            UT_CHECK( !rig.model().loadWouldLose() );
            UT_CHECK( answers( rig, "colour( $x )" ) == std::vector<std::string>{ "$x = red" } );
        }
    } );

    registry.add( "G4.12 what a query asserted counts as unsaved, and is named", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "sensor( kitchen, on );" );
        save( rig, scratch.path( "a.ufyimg" ) );
        UT_CHECK( !rig.model().loadWouldLose() );
        rig.submit( "assert( sensor( hall, off ) )" );
        UT_CHECK( rig.model().loadWouldLose() );
        UT_CHECK( rig.model().image().queryChanges );
        UT_CHECK_EQ( rig.model().image().changes, std::uint32_t( 0 ) );
        bool named = false;
        for( const std::string& line : rig.model().loadLosses() ) {
            if( line == "facts that queries asserted or retracted" ) { named = true; }
        }
        UT_CHECK( named );

        /* Saved, it is in the image; the world is clean again -- and a
         * define after that is a definition, not a query's doing. */
        save( rig, scratch.path( "a.ufyimg" ) );
        UT_CHECK( !rig.model().loadWouldLose() );
        UT_CHECK( !rig.model().image().queryChanges );
        rig.submit( "colour( red );" );
        UT_CHECK_EQ( rig.model().loadLosses().size(), std::size_t( 2 ) );
        save( rig, scratch.path( "a.ufyimg" ) );
        load( rig, scratch.path( "a.ufyimg" ) );
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK_MSG( answers( rig, "sensor( $where, $state )" )
                          == ( std::vector<std::string>{ "$state = on, $where = kitchen",
                                                         "$state = off, $where = hall" } ),
                      rig.dump() );
    } );

    registry.add( "G4.12 the count is of what changed the world, and nothing else", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        save( rig, scratch.path( "a.ufyimg" ) );
        const ImageState& im = rig.model().image();
        UT_CHECK_EQ( im.changes, std::uint32_t( 0 ) );

        /* A redefinition that only replaces: one. */
        CommandRequest redefine;
        redefine.kind = "redefine";
        redefine.text = "colour( blue );";
        redefine.index = (std::uint64_t) kPolicyReplace;
        rig.issue( redefine );
        UT_CHECK_EQ( im.changes, std::uint32_t( 1 ) );
        UT_CHECK( !im.queryChanges );
        std::vector<std::string> losses = rig.model().loadLosses();
        UT_CHECK_MSG( losses.size() == 2 && losses[0] == "1 definition, insert or undefine",
                      losses.size() );

        /* An undefine: two. */
        us::PredicateKey colour;
        colour.name = "colour";
        colour.arity = 1;
        rig.bridge().session().undefine( colour, colour.module );
        rig.settle();
        UT_CHECK_EQ( im.changes, std::uint32_t( 2 ) );
        UT_CHECK( answers( rig, "colour( $x )" ).empty() );

        /* An undefine of nothing, and an insert the policy refuses: the
         * core answers both with a Defined, and neither changed a thing. */
        rig.bridge().session().undefine( colour, colour.module );
        rig.settle();
        const std::string file = scratch.path( "dup.ufy" );
        writeFile( file, "shape( round );\n" );
        rig.submit( "shape( square );" );
        UT_CHECK_EQ( im.changes, std::uint32_t( 3 ) );
        rig.model().image().policy = kPolicyFail;
        command( rig, "image.insert" );
        answer( rig, file );
        UT_CHECK_MSG( hasLine( rig, "-- " + file + " not inserted: " ), rig.dump() );
        UT_CHECK_EQ( im.changes, std::uint32_t( 3 ) );
        losses = rig.model().loadLosses();
        UT_CHECK_MSG( losses.size() == 2 && losses[0] == "3 definitions, inserts and undefines",
                      ( losses.empty() ? std::string() : losses[0] ) );
    } );

    registry.add( "G4.12 a load starts the count afresh, and the dialog says from where", []() {
        Scratch scratch;
        const std::string a = scratch.path( "a.ufyimg" );
        const std::string b = scratch.path( "b.ufyimg" );
        {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, a );
        }
        Rig rig;
        rig.submit( "sensor( kitchen, on );" );
        rig.submit( "assert( sensor( hall, off ) )" );
        UT_CHECK( rig.model().image().changes > 0 && rig.model().image().queryChanges );
        load( rig, a );
        rig.press( "y" );
        UT_CHECK_MSG( hasLine( rig, "-- loaded " + a ), rig.dump() );
        UT_CHECK_EQ( rig.model().image().changes, std::uint32_t( 0 ) );
        UT_CHECK( !rig.model().image().queryChanges );
        UT_CHECK( rig.model().image().pathLoaded );

        rig.submit( "colour( green );" );
        std::vector<std::string> losses = rig.model().loadLosses();
        UT_CHECK_MSG( losses.size() == 2 && losses[0] == "1 definition, insert or undefine"
                          && mentions( losses[1], "when loaded from " + a ),
                      ( losses.empty() ? std::string() : losses.back() ) );

        /* Saved elsewhere, it is that file the world matches now. */
        save( rig, b );
        UT_CHECK_EQ( rig.model().image().path, b );
        UT_CHECK( !rig.model().image().pathLoaded );
        rig.submit( "colour( blue );" );
        losses = rig.model().loadLosses();
        UT_CHECK_MSG( !losses.empty() && mentions( losses.back(), "when saved to " + b ),
                      ( losses.empty() ? std::string() : losses.back() ) );
    } );

    registry.add( "G4 an empty file name sends nothing; a startup goal is trimmed", []() {
        Rig rig;
        rig.submit( "colour( red );" );
        const std::size_t defines = rig.asked( "define" );
        save( rig, "   " );
        UT_CHECK_EQ( rig.model().message(), std::string( "no file name given; nothing saved" ) );
        load( rig, "" );
        UT_CHECK_EQ( rig.model().message(), std::string( "no file name given; nothing loaded" ) );
        UT_CHECK( !rig.model().confirmActive() );
        command( rig, "image.insert" );
        answer( rig, " " );
        UT_CHECK_EQ( rig.model().message(),
                     std::string( "no file name given; nothing inserted" ) );
        UT_CHECK_EQ( rig.asked( "save" ) + rig.asked( "load" ) + rig.asked( "insert" ),
                     std::size_t( 0 ) );
        UT_CHECK_EQ( rig.asked( "define" ), defines );

        setStartup( rig, "  colour( $x )\t" );
        UT_CHECK_EQ( rig.model().image().startupGoal, std::string( "colour( $x )" ) );
    } );

    registry.add( "G4.12 an unsent edit in the Source panel counts too", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        save( rig, scratch.path( "a.ufyimg" ) );
        UT_CHECK( !rig.model().loadWouldLose() );

        SourceDefinition& d = rig.model().sourceDefinition();
        d.set = true;
        d.key.name = "colour";
        d.key.arity = 1;
        d.dirty = true;
        rig.model().setSourceShows( Model::SourceShows::Definition );
        UT_CHECK( rig.model().loadWouldLose() );
        const std::vector<std::string> losses = rig.model().loadLosses();
        UT_CHECK( losses.size() == 1
                  && losses[0] == "your edit of colour/1 in the Source panel, never sent" );

        load( rig, scratch.path( "a.ufyimg" ) );
        UT_CHECK( rig.model().confirmActive() );
        rig.press( "y" );
        /* The panel showed the old world; a load clears it. */
        UT_CHECK( !rig.model().sourceDefinition().set );
        UT_CHECK( rig.model().sourceShows() == Model::SourceShows::Nothing );
    } );

    registry.add( "G4.12 the dialog is a tile: F1 explains it, C-x o leaves it open", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        load( rig, scratch.path( "missing.ufyimg" ) );   /* asks before it reads */
        UT_CHECK( rig.model().confirmActive() );

        UT_CHECK_EQ( rig.model().contextualTopicId(), std::string( "image.load" ) );
        rig.press( "F1" );
        const Buffer* help = focused( rig );
        UT_CHECK( help != NULL && help->kind == PanelKind::Help );
        UT_CHECK_EQ( help->help.topicId, std::string( "image.load" ) );
        UT_CHECK( rig.model().confirmActive() );

        /* Away and back: `n` in the transcript is text, not an answer. */
        rig.focus( PanelKind::Transcript );
        rig.type( "n" );
        UT_CHECK( rig.model().confirmActive() );
        UT_CHECK_EQ( rig.transcript().input, std::string( "n" ) );
        rig.press( "Backspace" );
        rig.focus( PanelKind::Confirm );
        rig.press( "n" );
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 0 ) );

        /* Closed by C-x 0 rather than answered: gone, and nothing sent. */
        load( rig, scratch.path( "missing.ufyimg" ) );
        rig.press( "C-x 0" );
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 0 ) );
    } );

    registry.add( "G4.12 100 confirmed loads through lens: no query left retained", []() {
        Scratch scratch;
        const std::string image = scratch.path( "loop.ufyimg" );
        Rig rig;
        rig.submit( "tick( 0 );" );
        rig.submit( "hello( $who ) { print( $who ); }" );
        setStartup( rig, "hello( up )" );
        save( rig, image );

        for( int i = 0; i < 100; ++i ) {
            std::ostringstream fact;
            fact << "tick( " << ( i + 1 ) << " );";
            rig.submit( fact.str() );
            load( rig, image );
            UT_CHECK( rig.model().confirmActive() );
            rig.press( "y" );
            if( !rig.transcript().finished ) { break; }
        }
        UT_CHECK( rig.transcript().finished );
        UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 100 ) );
        UT_CHECK_EQ( rig.asked( "release" ), std::size_t( 99 ) );
        /* One retained query: the last startup goal, which the panels show. */
        UT_CHECK_EQ( rig.bridge().describeNow().retainedQueries, std::uint64_t( 1 ) );
        UT_CHECK( rig.model().image().pending.empty() );
        UT_CHECK( answers( rig, "tick( $n )" ) == std::vector<std::string>{ "$n = 0" } );
        UT_CHECK_EQ( rig.count( TranscriptEntry::Kind::Output ), std::size_t( 100 ) );
    } );

    registry.add( "G4 world undo does not cross a load", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        save( rig, scratch.path( "a.ufyimg" ) );
        UndoEntry entry;
        entry.label = "colour/1 redefined";
        rig.model().worldUndo().entries.push_back( entry );
        load( rig, scratch.path( "a.ufyimg" ) );
        UT_CHECK( rig.model().worldUndo().entries.empty() );
        rig.press( "C-x C-z" );
        UT_CHECK_EQ( rig.model().message(), std::string( "nothing to undo" ) );
    } );

    registry.add( "G4 the panel says unsaved; a dialog too small says how much more", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        save( rig, scratch.path( "a.ufyimg" ) );
        rig.submit( "colour( green );" );
        rig.submit( "assert( colour( blue ) )" );
        SourceDefinition& d = rig.model().sourceDefinition();
        d.set = true;
        d.key.name = "colour";
        d.key.arity = 1;
        d.dirty = true;
        rig.model().setSourceShows( Model::SourceShows::Definition );
        const std::vector<std::string> losses = rig.model().loadLosses();
        UT_CHECK_EQ( losses.size(), std::size_t( 4 ) );

        command( rig, "view.image" );
        std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "unsaved \xc2\xb7 changed since generation" ), screen );

        /* At 80x24 the dialog's tile is too short for all four: what it
         * cannot show it counts, rather than dropping it unsaid. */
        rig.model().setGeometry( 80, 24 );
        load( rig, scratch.path( "a.ufyimg" ) );
        UT_CHECK( rig.model().confirmActive() );
        screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "more)" ), screen );
        UT_CHECK_MSG( mentions( screen, "y load it" ), screen );
    } );

    registry.add( "G4 a load's startup goal is running until its query ends", []() {
        Model model = engineless();
        model.foldSession( at( 2, us::WorldChanged() ) );
        TranscriptState& t = model.transcript()->transcript;
        UT_CHECK( t.finished );
        us::Loaded loaded;
        loaded.req = 9;
        loaded.path = "a.ufyimg";
        loaded.generation = 1;
        loaded.startupGoal = "go";
        loaded.startup = 4;
        model.foldSession( at( 1, loaded ) );
        UT_CHECK_MSG( !t.finished, "a startup goal still running shows as idle" );
        UT_CHECK_EQ( model.results().query, us::QueryId( 4 ) );
    } );

    registry.add( "G4 after a load, the undo stack trusts the new world's clock", []() {
        Model model = engineless();
        /* The old world had come a long way. */
        model.foldSession( at( 50, us::WorldChanged() ) );
        us::Loaded loaded;
        loaded.req = 9;
        loaded.path = "a.ufyimg";
        loaded.generation = 3;
        model.foldSession( at( 3, loaded ) );

        UndoEntry entry;
        entry.label = "colour/1 redefined";
        entry.key.name = "colour";
        entry.key.arity = 1;
        model.worldUndo().entries.push_back( entry );
        /* A query asserts in the new world: generation 4, which is lower
         * than anything the old one reached, and still a change. */
        model.foldSession( at( 4, us::WorldChanged() ) );
        UT_CHECK( !model.worldUndo().entries.back().undoable );
    } );

    registry.add( "G4 an image request's answer is not taken for F3's", []() {
        Model model = engineless();
        model.foldSession( at( 1, us::WorldChanged() ) );
        SourceDefinition& d = model.sourceDefinition();
        d.set = true;
        d.key.name = "colour";
        d.key.arity = 1;
        d.dirty = true;
        d.redefinePending = true;

        model.noteImageRequest( 21, "insert", "more.ufy" );
        us::Defined inserted;
        inserted.req = 21;
        us::PredicateKey size;
        size.name = "size";
        size.arity = 1;
        inserted.added.push_back( size );
        model.foldSession( at( 2, inserted ) );
        UT_CHECK( d.redefinePending );
        UT_CHECK( d.dirty );

        model.noteImageRequest( 22, "load", "a.ufyimg" );
        us::Failed failed;
        failed.req = 22;
        failed.reason = "no such file";
        model.foldSession( at( 2, failed ) );
        UT_CHECK( d.redefinePending );
        UT_CHECK_MSG( !mentions( model.message(), "not redefined" ), model.message() );
    } );

    // -- insert ----------------------------------------------------------------

    registry.add( "G4 an insert is lens's own change: undo beneath it still stands", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        UndoEntry entry;
        entry.label = "colour/1 redefined";
        entry.key.name = "colour";
        entry.key.arity = 1;
        rig.model().worldUndo().entries.push_back( entry );

        const std::string file = scratch.path( "size.ufy" );
        writeFile( file, "size( big );\n" );
        command( rig, "image.insert" );
        answer( rig, file );
        UT_CHECK_MSG( hasLine( rig, "-- inserted " + file ), rig.dump() );
        UT_CHECK_MSG( rig.model().worldUndo().entries.back().undoable,
                      rig.model().worldUndo().entries.back().reason );
    } );

    registry.add( "G4 insert under each policy, and a file that cannot go in", []() {
        Scratch scratch;
        Rig rig;
        rig.submit( "colour( red );" );
        const std::string file = scratch.path( "more.ufy" );
        writeFile( file, "colour( blue );\nsize( big );\n" );

        /* replace, the default */
        UT_CHECK_EQ( rig.model().image().policy, kPolicyReplace );
        command( rig, "image.insert" );
        answer( rig, file );
        UT_CHECK_MSG( hasLine( rig, "-- inserted " + file + ": defined size/1 \xc2\xb7 "
                                    "colour/1 replaced (1 clause)" ),
                      rig.dump() );
        UT_CHECK( answers( rig, "colour( $x )" ) == std::vector<std::string>{ "$x = blue" } );
        UT_CHECK_EQ( rig.model().image().insertPath, file );

        /* append, from the Image panel: Right steps the policy, i inserts,
         * and the prompt offers the file inserted last. */
        command( rig, "view.image" );
        UT_CHECK( focused( rig )->kind == PanelKind::Image );
        rig.press( "Right" );
        UT_CHECK_EQ( rig.model().image().policy, kPolicyAppend );
        rig.press( "i" );
        UT_CHECK_EQ( focused( rig )->palette.input, file );
        rig.press( "Enter" );
        UT_CHECK_MSG( answers( rig, "colour( $x )" )
                          == ( std::vector<std::string>{ "$x = blue", "$x = blue" } ),
                      rig.dump() );

        /* fail: refused, and the world is unchanged. */
        rig.focus( PanelKind::Image );
        rig.press( "p" );
        UT_CHECK_EQ( rig.model().image().policy, kPolicyFail );
        rig.press( "i" );
        rig.press( "Enter" );
        UT_CHECK_MSG( hasLine( rig, "-- " + file + " not inserted: " )
                          && hasLine( rig, "; the world is unchanged" ),
                      rig.dump() );
        UT_CHECK( rig.model().image().lastFailed );
        UT_CHECK( answers( rig, "colour( $x )" )
                  == ( std::vector<std::string>{ "$x = blue", "$x = blue" } ) );

        /* A query in the file: refused whatever the policy. */
        rig.focus( PanelKind::Image );
        rig.press( "p" );
        UT_CHECK_EQ( rig.model().image().policy, kPolicyReplace );
        writeFile( scratch.path( "q.ufy" ), "shape( round );\nquery { print( \"x\" ); }\n" );
        rig.press( "i" );
        answer( rig, scratch.path( "q.ufy" ) );
        UT_CHECK_MSG( hasLine( rig, "-- " + scratch.path( "q.ufy" ) + " not inserted: " ),
                      rig.dump() );
        UT_CHECK( catalogueOf( rig ).count( "shape/1" ) == 0 );

        /* A file that is not there. */
        rig.focus( PanelKind::Image );
        rig.press( "i" );
        answer( rig, scratch.path( "absent.ufy" ) );
        UT_CHECK_MSG( hasLine( rig, "-- insert " + scratch.path( "absent.ufy" ) + " failed: " ),
                      rig.dump() );
    } );

    registry.add( "G4 an inserted world saves, loads, and lists its modules", []() {
        Scratch scratch;
        const std::string file = scratch.path( "lib.ufy" );
        writeFile( file, "colour( blue );\n" );
        Rig rig;
        command( rig, "image.insert" );
        answer( rig, file );
        save( rig, scratch.path( "lib.ufyimg" ) );
        fs::remove( file );   /* the image holds the text (G4.9) */

        Rig other;
        load( other, scratch.path( "lib.ufyimg" ) );
        UT_CHECK( answers( other, "colour( $x )" ) == std::vector<std::string>{ "$x = blue" } );
        command( other, "view.image" );
        const std::string screen = view( other.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "lib.ufy  not on disk" )
                          && mentions( screen, "lib.ufy: 1 clause" )
                          && mentions( screen, "loaded from \xe2\x80\xa6" )
                          && mentions( screen, "lib.ufyimg" )
                          && mentions( screen, "unchanged since loaded" ),
                      screen );
    } );

    // -- the journal: G4.13 ---------------------------------------------------

    registry.add( "G4.13 lens starts by journaling beside the image it was given, then loads it", []() {
        Scratch scratch;
        const std::string image = scratch.path( "w.ufyimg" );
        const std::string journal = scratch.path( "w.ufyjournal" );
        {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, image );
        }
        Rig rig;
        for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
            rig.issue( r );
        }
        /* The load waited for the journal's answer, and came from it. */
        UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 1 ) );
        UT_CHECK_EQ( rig.model().image().journal, journal );
        UT_CHECK_MSG( hasLine( rig, "-- loaded " + image ), rig.dump() );
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK( !fs::exists( journal ) );
        rig.submit( "colour( green );" );
        UT_CHECK( fs::exists( journal ) );

        command( rig, "view.image" );
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "journal" ) && mentions( screen, "w.ufyjournal" ), screen );

        /* Saved, the world has no journal: there is nothing to recover. */
        save( rig, image );
        UT_CHECK( !fs::exists( journal ) );
    } );

    registry.add( "G4.13 a journal a session left is asked about; y recovers that world", []() {
        Scratch scratch;
        const std::string image = scratch.path( "w.ufyimg" );
        const std::string journal = scratch.path( "w.ufyjournal" );
        {
            Rig rig;
            rig.submit( "colour( red );" );
            setStartup( rig, "colour( $c )" );
            save( rig, image );
        }
        {
            /* A session that ends without saving: no save, and gone. */
            Rig rig;
            for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
                rig.issue( r );
            }
            rig.submit( "colour( green );" );
            rig.submit( "assert( colour( blue ) )" );
        }
        UT_CHECK( fs::exists( journal ) );

        Rig rig;
        for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
            rig.issue( r );
        }
        UT_CHECK( rig.model().confirmActive() );
        UT_CHECK( rig.model().confirmKind() == Model::ConfirmKind::Recover );
        UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 0 ) );
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "Recover the session that ended without saving?" )
                          && mentions( screen, "holds 0 modules, 3 changes" ),
                      screen );
        UT_CHECK_EQ( rig.model().contextualTopicId(), std::string( "image.journal" ) );

        rig.press( "y" );
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK_MSG( hasLine( rig, "-- recovered " + journal ), rig.dump() );
        /* The startup goal ran in that session; it does not run again. */
        UT_CHECK_EQ( lines( rig, TranscriptEntry::Kind::Input ).size(), std::size_t( 0 ) );
        UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 0 ) );
        UT_CHECK( answers( rig, "colour( $c )" )
                  == ( std::vector<std::string>{ "$c = red", "$c = green", "$c = blue" } ) );

        const ImageState& im = rig.model().image();
        UT_CHECK( im.recovered && hasUnsavedChanges( im ) );
        UT_CHECK_EQ( im.path, image );
        UT_CHECK_EQ( im.startupGoal, std::string( "colour( $c )" ) );
        const std::vector<std::string> losses = rig.model().loadLosses();
        UT_CHECK_MSG( !losses.empty()
                          && losses[0] == "the session recovered from " + journal
                                              + ", never saved since",
                      ( losses.empty() ? std::string() : losses[0] ) );

        /* F2 offers the image; saving it there ends the journal. */
        rig.press( "F2" );
        UT_CHECK_EQ( focused( rig )->palette.input, image );
        rig.press( "Enter" );
        UT_CHECK( !im.recovered && !hasUnsavedChanges( im ) );
        UT_CHECK( !fs::exists( journal ) );
        UT_CHECK_MSG( mentions( readText( image ), "@startup colour( $c )" ), readText( image ) );
    } );

    registry.add( "G4.13 a recovered world is not replaced by the image afterwards", []() {
        Scratch scratch;
        const std::string image = scratch.path( "w.ufyimg" );
        {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, image );
        }
        {
            Rig rig;
            for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
                rig.issue( r );
            }
            rig.submit( "colour( green );" );
        }
        Rig rig;
        for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
            rig.issue( r );
        }
        rig.press( "y" );
        command( rig, "image.recover" );
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK_EQ( rig.asked( "load" ), std::size_t( 0 ) );
        UT_CHECK( answers( rig, "colour( $c )" )
                  == ( std::vector<std::string>{ "$c = red", "$c = green" } ) );
    } );

    registry.add( "G4.13 a start image that is not there yet is the one F2 offers", []() {
        Scratch scratch;
        const std::string image = scratch.path( "new.ufyimg" );
        Rig rig;
        for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
            rig.issue( r );
        }
        UT_CHECK_MSG( hasLine( rig, "F2 saves this world there" ), rig.dump() );
        UT_CHECK( rig.model().image().pathNew );
        UT_CHECK( !hasUnsavedChanges( rig.model().image() ) );
        rig.press( "F2" );
        UT_CHECK_EQ( focused( rig )->palette.input, image );
        rig.press( "Esc" );
        command( rig, "view.image" );
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "new, to be saved as" )
                          && mentions( screen, "unchanged since lens started" ), screen );
    } );

    registry.add( "G4.13 n, Esc or C-g sets the journal aside, and the image loads", []() {
        Scratch scratch;
        const std::string image = scratch.path( "w.ufyimg" );
        const std::string journal = scratch.path( "w.ufyjournal" );
        {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, image );
        }
        for( const char* decline : { "n", "Esc", "C-g" } ) {
            {
                Rig rig;
                for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
                    rig.issue( r );
                }
                rig.submit( "colour( green );" );
            }
            const std::string left = readText( journal );
            UT_CHECK( !left.empty() );

            Rig rig;
            for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
                rig.issue( r );
            }
            UT_CHECK( rig.model().confirmActive() );
            rig.press( decline );
            UT_CHECK_MSG( !rig.model().confirmActive(), decline );
            UT_CHECK_EQ( readText( journal + ".declined" ), left );
            UT_CHECK_MSG( hasLine( rig, "set aside as " + journal + ".declined" ), rig.dump() );
            UT_CHECK_MSG( hasLine( rig, "-- loaded " + image ), rig.dump() );
            UT_CHECK( answers( rig, "colour( $c )" ) == std::vector<std::string>{ "$c = red" } );
            UT_CHECK( !rig.model().image().recovered );
            UT_CHECK_EQ( rig.model().image().journal, journal );
        }
    } );

    // -- leaving with changes unsaved -----------------------------------------

    registry.add( "leaving asks when something is unsaved, and only then", []() {
        Scratch scratch;
        Rig clean;
        clean.press( "C-x C-c" );
        UT_CHECK( clean.model().quitting() );

        Rig rig;
        rig.submit( "colour( red );" );
        const std::string before = rig.model().layout().describe();
        rig.press( "C-x C-c" );
        if ( lens_test::remoteSubject() ) {
            /* The world stays with its daemon: there is nothing to ask. */
            UT_CHECK( rig.model().quitting() && !rig.model().confirmActive() );
            return;
        }
        UT_CHECK_MSG( rig.model().confirmActive() && !rig.model().quitting(), rig.dump() );
        UT_CHECK_EQ( rig.model().contextualTopicId(), std::string( "quitting" ) );
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "Lost unless saved first (F2)" )
                          && mentions( screen, "1 definition, insert or undefine" ), screen );
        /* No journal: nothing to discard, so `d` is no answer. */
        UT_CHECK_MSG( !mentions( screen, "discard" ), screen );
        rig.press( "d" );
        UT_CHECK( !rig.model().quitting() );

        for ( const char* stay : { "n", "Esc", "C-g" } ) {
            if ( !rig.model().confirmActive() ) { rig.press( "C-x C-c" ); }
            rig.press( stay );
            UT_CHECK_MSG( !rig.model().quitting() && !rig.model().confirmActive(), stay );
            UT_CHECK_EQ( rig.model().layout().describe(), before );
        }

        rig.press( "C-x C-c" );
        rig.press( "y" );
        UT_CHECK( rig.model().quitting() && !rig.model().discardingJournal() );

        Rig twice;
        twice.submit( "colour( red );" );
        twice.press( "C-x C-c" );
        twice.press( "C-x C-c" );
        UT_CHECK( twice.model().quitting() );

        Rig saved;
        saved.submit( "colour( red );" );
        save( saved, scratch.path( "w.ufyimg" ) );
        saved.press( "C-x C-c" );
        UT_CHECK( saved.model().quitting() );
    } );

    registry.add( "leaving with a journal says it keeps the changes, and d gives them up", []() {
        Scratch scratch;
        Rig rig;
        for( const CommandRequest& r : rig.model().beginImageSession( scratch.path( "w.ufyimg" ), true ) ) {
            rig.issue( r );
        }
        rig.submit( "colour( red );" );
        rig.press( "C-x C-c" );
        if ( lens_test::remoteSubject() ) {
            UT_CHECK( rig.model().quitting() && !rig.model().discardingJournal() );
            return;
        }
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "The next start offers these again" )
                          && mentions( screen, "w.ufyjournal" )
                          && mentions( screen, "d leave and discard" )
                          && !mentions( screen, "Lost unless" ), screen );
        rig.press( "d" );
        UT_CHECK( rig.model().quitting() && rig.model().discardingJournal() );
    } );

    registry.add( "G4.13 M-x image.recover asks again, naming what recovering would lose", []() {
        Scratch scratch;
        const std::string image = scratch.path( "w.ufyimg" );
        const std::string journal = scratch.path( "w.ufyjournal" );
        {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, image );
            for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
                rig.issue( r );
            }
            rig.submit( "colour( green );" );
        }
        const std::string left = readText( journal );

        /* Started without the journal, and changed since. */
        Rig rig;
        for( const CommandRequest& r : rig.model().beginImageSession( image, false ) ) {
            rig.issue( r );
        }
        UT_CHECK( !rig.model().confirmActive() );
        UT_CHECK( rig.model().image().journal.empty() );
        rig.submit( "shape( round );" );
        command( rig, "image.recover" );
        UT_CHECK( rig.model().confirmActive() );
        const std::string screen = view( rig.model() ).toText();
        UT_CHECK_MSG( mentions( screen, "Recovering replaces this world" )
                          && mentions( screen, "1 definition, insert or undefine" ),
                      screen );
        rig.press( "F1" );
        UT_CHECK_EQ( focused( rig )->help.topicId, std::string( "image.journal" ) );
        rig.focus( PanelKind::Confirm );
        rig.press( "y" );
        UT_CHECK( answers( rig, "colour( $c )" )
                  == ( std::vector<std::string>{ "$c = red", "$c = green" } ) );
        UT_CHECK( answers( rig, "shape( $s )" ).empty() );
        UT_CHECK_EQ( rig.model().image().journal, journal );
        UT_CHECK_EQ( readText( journal ), left );
    } );

    registry.add( "G4.13 the start goes on when the journal cannot be kept", []() {
        Model model = engineless();
        us::Capabilities caps;
        caps.images = true;
        caps.journal = true;
        model.setCapabilities( caps );
        model.takeRequests();
        UT_CHECK_EQ( model.beginImageSession( "w.ufyimg", true ).size(), std::size_t( 1 ) );
        model.noteImageRequest( 5, "journal", "w.ufyjournal" );
        us::Failed failed;
        failed.req = 5;
        failed.reason = "read-only file system";
        model.foldSession( at( 1, failed ) );
        bool loads = false;
        for( const CommandRequest& r : model.takeRequests() ) {
            if( r.kind == "load" && r.path == "w.ufyimg" ) { loads = true; }
        }
        UT_CHECK( loads );
        UT_CHECK( model.image().journal.empty() );

        /* And when it can, the panel says where it is. */
        model.noteImageRequest( 6, "journal", "elsewhere.ufyjournal" );
        us::Journaling journaling;
        journaling.req = 6;
        journaling.path = "elsewhere.ufyjournal";
        model.foldSession( at( 1, journaling ) );
        UT_CHECK_EQ( model.image().journal, std::string( "elsewhere.ufyjournal" ) );
    } );

    registry.add( "G4.13 without a core that journals, the image just loads", []() {
        Model model = engineless();
        us::Capabilities caps;
        caps.images = true;
        model.setCapabilities( caps );
        const std::vector<CommandRequest> start = model.beginImageSession( "w.ufyimg", true );
        UT_CHECK( start.size() == 1 && start[0].kind == "load" && start[0].path == "w.ufyimg" );
        UT_CHECK( model.beginImageSession( "", true ).empty() );
        caps.journal = true;
        model.setCapabilities( caps );
        const std::vector<CommandRequest> journaled = model.beginImageSession( "", true );
        UT_CHECK( journaled.size() == 1 && journaled[0].kind == "journal"
                  && journaled[0].path == "world.ufyjournal" && journaled[0].index == 0 );
    } );

    // -- help: G4 H ------------------------------------------------------------

    registry.add( "G4 H F1 in the Image panel opens its page, and every link resolves", []() {
        Rig rig;
        command( rig, "view.image" );
        UT_CHECK( focused( rig )->kind == PanelKind::Image );
        rig.press( "F1" );
        UT_CHECK_EQ( focused( rig )->help.topicId, std::string( "image" ) );

        const HelpBook* book = rig.model().helpBook();
        for( const char* id : { "image", "image.save", "image.compact", "image.load",
                                "image.insert", "image.startup", "image.journal",
                                "overwrite-policies" } ) {
            const HelpTopic* topic = book->topic( id );
            UT_CHECK_MSG( topic != NULL, id );
            if( !topic ) { continue; }
            for( const std::string& line : topic->lines ) {
                std::string::size_type at = 0;
                while( ( at = line.find( "[[", at ) ) != std::string::npos ) {
                    const std::string::size_type end = line.find( "]]", at );
                    UT_CHECK( end != std::string::npos );
                    const std::string target = line.substr( at + 2, end - at - 2 );
                    UT_CHECK_MSG( book->topic( target ) != NULL,
                                  id << " links [[" << target << "]], which does not exist" );
                    at = end;
                }
            }
        }
        /* The page for the startup goal is reachable from the panel's. */
        bool linked = false;
        for( const std::string& line : book->topic( "image" )->lines ) {
            if( mentions( line, "[[image.startup]]" ) ) { linked = true; }
        }
        UT_CHECK( linked );
    } );

    registry.add( "a startup goal set and not saved counts as unsaved, and a crash keeps it", []() {
        Scratch scratch;
        const std::string image = scratch.path( "w.ufyimg" );
        {
            Rig rig;
            rig.submit( "colour( red );" );
            save( rig, image );
        }
        {
            Rig rig;
            for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
                rig.issue( r );
            }
            UT_CHECK( !hasUnsavedChanges( rig.model().image() ) );
            setStartup( rig, "colour( $c )" );
            UT_CHECK( hasUnsavedChanges( rig.model().image() ) );
            UT_CHECK( rig.model().loadLosses()
                      == std::vector<std::string>{ "the startup goal, colour( $c )" } );
            command( rig, "view.image" );
            UT_CHECK( mentions( view( rig.model() ).toText(), "the startup goal was changed" ) );
            setStartup( rig, "" );
            UT_CHECK( !hasUnsavedChanges( rig.model().image() ) );
            UT_CHECK( !fs::exists( scratch.path( "w.ufyjournal" ) ) );
            setStartup( rig, "colour( $c )" );
        }
        {
            Rig rig;
            for( const CommandRequest& r : rig.model().beginImageSession( image, true ) ) {
                rig.issue( r );
            }
            rig.press( "y" );
            UT_CHECK_EQ( rig.model().image().startupGoal, std::string( "colour( $c )" ) );
            save( rig, image );
            UT_CHECK( !hasUnsavedChanges( rig.model().image() ) );
        }
        UT_CHECK( mentions( readText( image ), "@startup colour( $c )" ) );
    } );

    // -- the files against the disk, and the changes (UI.md sections 3, 8) ---

    registry.add( "the panel marks a file the disk has another text of, and one that is gone", []() {
        Scratch scratch;
        const std::string a = scratch.path( "a.ufy" );
        writeFile( a, "colour( red );\n" );
        Rig rig;
        command( rig, "image.insert" );
        answer( rig, a );
        command( rig, "view.image" );
        UT_CHECK( rig.model().image().historyKnown );
        UT_CHECK_EQ( rig.model().image().history.files.size(), std::size_t( 1 ) );
        UT_CHECK( !mentions( view( rig.model() ).toText(), "on disk" ) );

        writeFile( a, "colour( blue );\n" );
        rig.press( "r" );
        UT_CHECK( mentions( view( rig.model() ).toText(), "a.ufy  differs on disk" ) );
        fs::remove( a );
        rig.press( "r" );
        UT_CHECK( mentions( view( rig.model() ).toText(), "a.ufy  not on disk" ) );
    } );

    registry.add( "the panel lists what was done, newest first, and Up and Down go through it", []() {
        Rig rig;
        rig.submit( "colour( red );" );
        rig.submit( "assert( seen( 7 ) )" );
        rig.submit( "retract( seen( 7 ) )" );
        command( rig, "view.image" );
        const std::string screen = view( rig.model() ).toText();
        const std::size_t retracted = screen.find( "3  retracted seen( 7 )" );
        const std::size_t asserted = screen.find( "2  asserted seen( 7 )" );
        const std::size_t typed = screen.find( "1  typed colour( red );" );
        UT_CHECK_MSG( retracted < asserted && asserted < typed && typed != std::string::npos,
                      "the changes are not all there, newest first:\n" << screen );
        UT_CHECK( mentions( screen, "changes   3, newest first" ) );

        rig.press( "Down" );
        UT_CHECK_EQ( rig.model().image().changeSelected, 1 );
        rig.press( "End" );
        UT_CHECK_EQ( rig.model().image().changeSelected, 2 );
        rig.press( "Up" );

        /* A new change does not move the cursor off the one it is on. */
        const std::uint32_t id = rig.model().image().history.changes[1].id;
        rig.focus( PanelKind::Transcript );
        rig.submit( "size( 1 );" );
        const ImageState& im = rig.model().image();
        UT_CHECK_EQ( im.history.changes.size(), std::size_t( 4 ) );
        UT_CHECK_EQ( im.history.changes[ (std::size_t) im.changeSelected ].id, id );
    } );

    registry.add( "the core is asked for the changes only while the panel shows them", []() {
        Rig rig;
        rig.submit( "colour( red );" );
        UT_CHECK_EQ( rig.asked( "history" ), std::size_t( 0 ) );
        command( rig, "view.image" );
        UT_CHECK_EQ( rig.asked( "history" ), std::size_t( 1 ) );
        rig.press( "Down" );
        UT_CHECK_EQ( rig.asked( "history" ), std::size_t( 1 ) );
        rig.focus( PanelKind::Transcript );
        rig.submit( "colour( blue );" );
        UT_CHECK_EQ( rig.asked( "history" ), std::size_t( 2 ) );
    } );

    registry.add( "a history refused, or a core with none, leaves the panel as it was", []() {
        Model model = engineless();
        model.showPanel( PanelKind::Image );
        for( const CommandRequest& r : model.takeRequests() ) {
            UT_CHECK( r.kind != "history" );
        }
        us::Capabilities caps = model.capabilities();
        caps.history = true;
        model.setCapabilities( caps );
        std::size_t asked = 0;
        for( const CommandRequest& r : model.takeRequests() ) { asked += r.kind == "history"; }
        UT_CHECK_EQ( asked, std::size_t( 1 ) );
        model.image().historyRequest = 9;
        model.foldSession( at( 1, us::Failed{ 9, "gone", false } ) );
        UT_CHECK( !model.image().historyPending && !model.image().historyKnown );
        UT_CHECK_EQ( model.takeRequests().size(), std::size_t( 0 ) );
        UT_CHECK( mentions( view( model ).toText(), "Image" ) );
    } );

    registry.add( "in a tile of any size the panel keeps its key line, and the cursor in view", []() {
        Model model = engineless();
        model.showPanel( PanelKind::Image );
        us::History h;
        for( int i = 0; i < 12; ++i ) {
            us::ModuleFile f;
            f.file = "file" + std::to_string( i ) + ".ufy";
            f.state = i == 11 ? us::ModuleFile::State::Differs : us::ModuleFile::State::Same;
            h.files.push_back( f );
        }
        for( std::uint32_t i = 60; i > 0; --i ) {
            us::Change c;
            c.id = i;
            c.origin.kind = us::Origin::Kind::Transcript;
            c.text = "n( " + std::to_string( i ) + " );";
            h.changes.push_back( c );
        }
        h.total = 60;
        model.foldSession( at( 1, h ) );
        for( int rows = 12; rows <= 60; ++rows ) {
            model.setGeometry( 120, rows );
            Event event;
            event.kind = Event::Kind::Key;
            event.key.code = rows % 2 ? Key::Code::End : Key::Code::Home;
            (void) fold( model, event );
            bool valid = false;
            const ScrollView v = model.observeFocusedScroll( valid );
            UT_CHECK_MSG( !valid || v.cursorVisible(), "the cursor is out of view at " << rows );
            const std::string screen = view( model ).toText();
            if( valid ) {
                UT_CHECK_MSG( mentions( screen, rows % 2 ? "1  typed n( 1 );" : "60  typed n( 60 );" ),
                              "the change under the cursor is not drawn at " << rows );
                UT_CHECK_MSG( mentions( screen, "file11.ufy  differs on disk" ),
                              "the file that differs is not drawn at " << rows );
            }
        }
    } );

    return registry.run( "lens image: save, load, insert and the confirmation "
                         "against a real engine (G4)" ) == 0
               ? 0
               : 1;
}
