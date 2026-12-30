/**
 * @file test-runner-test.cpp
 *
 * Gate G9.2 and H for the test runner itself: what it obtains from lens
 * with no lens change -- a menu entry, a hint-line key, an `M-x` entry, a
 * config-file rebinding, help topics (by F1, and on the generated command
 * page), a tile, and session events -- and its I/O, done for it by the app.
 * G9.3, its conformance, is lens-module's: that test runs over every module
 * linked in, this one included, with no edit.
 *
 * usage: lens-test-runner-test <fixture-corpus-dir>
 */

#include "../../../../../unify/test/session/test-harness.hpp"

#include "../../../app/local-requests.hpp"
#include "../../../model/layouts.hpp"
#include "../../../model/model.hpp"
#include "../../../model/module.hpp"
#include "../../../model/view.hpp"
#include "../../../modreg/config.hpp"
#include "../../../modreg/help.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace {

using namespace lens;
using namespace unify_test;

std::string g_fixture;

Model makeModel()
{
    Model model;
    model.setGeometry( 120, 40 );
    installDefaults( model );
    applyStockLayout( model, "browse" );
    return model;
}

void type( Model& model, const char* keys )
{
    KeySeq seq;
    if( !parseKeySeq( keys, seq ) ) {
        UT_FAIL( "bad key sequence in the test: " << keys );
    }
    for( const Key& key : seq ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = key;
        dispatchRequests( model, fold( model, event ), []( const CommandRequest& r ) {
            UT_FAIL( "the test runner asked the session for " << r.kind );
        } );
    }
}

void typeText( Model& model, const std::string& text )
{
    for( char c : text ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = Key::character( (char32_t) (unsigned char) c );
        dispatchRequests( model, fold( model, event ), []( const CommandRequest& ) {} );
    }
}

bool focusedOnTests( const Model& model )
{
    const Buffer* focused = model.focusedBuffer();
    return focused && std::string( focused->kind.id() ) == "tests";
}

/** M-x tests.corpus, naming the fixture: opens the panel and runs it. */
void runFixture( Model& model )
{
    type( model, "M-x" );
    typeText( model, "tests.corpus" );
    type( model, "Enter" );
    type( model, "C-u" );
    typeText( model, g_fixture );
    type( model, "Enter" );
}

} // namespace


int main( int argc, char** argv )
{
    /* The layering gate holds this directory -- tests too -- to no I/O
     * headers, so a wrong command line is just a status. */
    if( argc != 2 ) {
        return 2;
    }
    g_fixture = argv[1];

    Registry registry;

    registry.add( "G9.2 a menu entry: View > Golden tests, and Run runs them", []() {
        Model model = makeModel();
        const std::vector<std::string> headings = menuCategories();
        const auto holds = [ & ]( const char* menu, const char* id ) {
            const int heading = (int) ( std::find( headings.begin(), headings.end(), menu )
                                        - headings.begin() );
            for( const Command* c : model.menuItems( heading ) ) {
                if( c->id() == id ) { return true; }
            }
            return false;
        };
        UT_CHECK( holds( "View", "tests.open" ) );
        UT_CHECK( holds( "Run", "tests.run" ) );
        UT_CHECK( holds( "Run", "tests.corpus" ) );
    } );

    registry.add( "G9.2 an M-x entry", []() {
        Model model = makeModel();
        type( model, "M-x" );
        typeText( model, "tests" );
        bool found = false;
        for( const Command* c : model.paletteMatches() ) {
            found = found || c->id() == "tests.open";
        }
        UT_CHECK( found );
    } );

    registry.add( "G9.2 a tile, and its run, through the app's I/O", []() {
        Model model = makeModel();
        runFixture( model );
        UT_CHECK( focusedOnTests( model ) );
        const std::string screen = view( model ).toText();
        UT_CHECK_MSG( screen.find( "fixture: 1 ok \xc2\xb7 1 failed \xc2\xb7 1 unreadable "
                                   "\xc2\xb7 1 need an engine" ) != std::string::npos,
                      screen );
    } );

    registry.add( "G9.2 a hint-line key: F6, while its tile has focus, and only then", []() {
        Model model = makeModel();
        const auto hinted = [ & ]() {
            for( const Hint& h : functionKeyHints( model.commands(), model.keymap(), &model ) ) {
                if( h.key == "F6" && h.commandId == "tests.run" ) {
                    return true;
                }
            }
            return false;
        };
        UT_CHECK_MSG( !hinted(), "F6 is on the hint line of every screen; it would "
                                 "change every golden lens has" );
        runFixture( model );
        UT_CHECK( hinted() );
        type( model, "F6" );   /* and runs it again */
        UT_CHECK( view( model ).toText().find( "fixture: 1 ok" ) != std::string::npos );
    } );

    registry.add( "G9.2 a config-file rebinding", []() {
        Model model = makeModel();
        const Config config = parseConfig( "[keys]\n\"C-x t\" = \"tests.open\"\n", "lens.toml" );
        const std::vector<std::string> problems =
            applyConfig( config, "lens.toml", model.commands(), model.keymap() );
        UT_CHECK_MSG( problems.empty(), problems.front() );
        type( model, "C-x t" );
        UT_CHECK( focusedOnTests( model ) );
    } );

    registry.add( "G9.2 session events", []() {
        Model model = makeModel();
        runFixture( model );
        us::Event event;
        us::Output output;
        output.stream = "stdout";
        output.text = "x\n";
        event.body = output;
        model.foldSession( event );
        model.foldSession( event );
        UT_CHECK( view( model ).toText().find( "2 session events" ) != std::string::npos );
    } );

    registry.add( "G9 H its help: F1 on its tile, and on the generated command page", []() {
        Model model = makeModel();
        runFixture( model );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "tests" ) );
        const HelpTopic* keys = model.helpBook()->topic( "keys" );
        UT_CHECK( keys != NULL );
        bool listed = false;
        for( const std::string& line : keys->lines ) {
            listed = listed || line.find( "tests.run" ) != std::string::npos;
        }
        UT_CHECK_MSG( listed, "tests.run is not on the generated command page" );
        for( const std::string& line : model.helpBook()->topic( "tests" )->lines ) {
            for( const std::string& link : HelpBook::linksOn( line ) ) {
                UT_CHECK_MSG( model.helpBook()->topic( link ) != NULL,
                              "the tests topic links to '" << link << "', which is not there" );
            }
        }
    } );

    return registry.run( "the test runner (G9)" ) == 0 ? 0 : 1;
}
