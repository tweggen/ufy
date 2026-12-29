/**
 * @file module-test.cpp
 *
 * Gate G9 -- modules -- from the shell's side.
 *
 * Two halves.
 *
 * THE CONFORMANCE TEST (G9.3), over every module linked into this binary --
 * the nine panels lens ships, the probe below, and any module added later,
 * with no edit here: `view` is a function of the model (the same model draws
 * the same grid, and drawing changes nothing), `fold` is a function of the
 * model and the key (two models that are the same take the same keys to the
 * same place), and no fold takes long enough to be blocking. That no module
 * performs I/O is checked where it can be without running anything: the
 * layering gate forbids model/, panels/ and modules/ the headers I/O and
 * waiting need (test/check-layering.sh, G9.3).
 *
 * THE PROBE: a module lens has never heard of, defined in this file and
 * linked into this binary only. It obtains, with no lens change, everything
 * G9.2 lists: a menu entry, a hint-line key, an `M-x` entry, a config-file
 * rebinding, help topics -- reachable by F1 and on the generated command
 * page --, a tile, and session events. And I/O, the one way a module may
 * have any: asked for as a request, performed by the app, answered to it.
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/model/layouts.hpp"
#include "../src/model/model.hpp"
#include "../src/model/module.hpp"
#include "../src/model/view.hpp"
#include "../src/app/local-requests.hpp"
#include "../src/modreg/config.hpp"
#include "../src/modreg/help.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace lens;
using namespace unify_test;

// -- the probe ------------------------------------------------------------------

const PanelKind kProbe{ "probe" };

struct ProbeState : ModuleState {
    int events = 0;
    int keys = 0;

    /* The I/O path: what probe.read asks for, and what came back. */
    std::string readPath;
    std::string readText;
    std::string readTag;
    std::vector<std::string> listed;
    std::string why;
};

const ProbeState& probeState( const Model& model )
{
    const ModuleState* state = model.moduleState( "probe" );
    if( !state ) {
        UT_FAIL( "the probe has no state" );
    }
    return static_cast<const ProbeState&>( *state );
}

class ProbePanel final : public Panel {
public:
    PanelKind kind() const override { return kProbe; }
    std::string title() const override { return "Probe"; }

    std::string helpTopic( const Model&, const Buffer& ) const override
    {
        return "probe";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer&, const Key& ) const override
    {
        ++static_cast<ProbeState&>( *model.moduleState( "probe" ) ).keys;
        return std::vector<CommandRequest>();
    }

    void view( CellGrid& grid, const Model& model, const Buffer&,
               const Rect& inner, bool ) const override
    {
        const ProbeState& state = probeState( model );
        std::ostringstream os;
        os << "probe: " << state.events << " events, " << state.keys << " keys";
        grid.drawText( inner.x, inner.y, os.str(), inner.w );
    }
};

class ProbeModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "probe";
        info.title = "Probe";
        return info;   /* the default order: after every panel lens ships */
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "probe.open", "Probe",
                            "Show the probe: how many session events and keys "
                            "it has seen." )
                       .category( "Window" )
                       .helpTopic( "probe" )
                       .onRun( []( Model& m ) {
                           m.showPanel( kProbe );
                           return std::vector<CommandRequest>();
                       } ) );

        /* Asks the app to read a file: the only way a module does I/O. */
        table.add( Command( "probe.read", "Probe read",
                            "Read the probe's file, then list its directory." )
                       .onRun( []( Model& m ) {
                           const ProbeState& state = probeState( m );
                           CommandRequest request;
                           request.kind = "file.read";
                           request.path = state.readPath;
                           request.text = "first";
                           request.module = "probe";
                           return std::vector<CommandRequest>{ request };
                       } ) );
    }

    void bindKeys( Keymap& keymap ) const override
    {
        KeySeq seq;
        seq.push_back( Key::named( Key::Code::F6 ) );
        keymap.bind( seq, "probe.open" );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        HelpTopic topic;
        topic.id = "probe";
        topic.title = "The probe";
        topic.lines = { "A module lens has never heard of.", "",
                        "See [[keys]] for its command." };
        return { topic };
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

    void onSessionEvent( Model& model, const us::Event& ) const override
    {
        ++static_cast<ProbeState&>( *model.moduleState( "probe" ) ).events;
    }

    void onLocalAnswer( Model& model, const LocalAnswer& answer ) const override
    {
        ProbeState& state = static_cast<ProbeState&>( *model.moduleState( "probe" ) );
        if( !answer.ok ) {
            state.why = answer.why;
            return;
        }
        if( answer.kind == "file.read" ) {
            state.readText = answer.text;
            state.readTag = answer.tag;
            /* And ask for more, as a module answering an answer would. */
            const std::string::size_type slash = answer.path.find_last_of( "/\\" );
            CommandRequest list;
            list.kind = "file.list";
            list.path = answer.path.substr( 0, slash );
            list.module = "probe";
            model.queueRequest( list );
        } else if( answer.kind == "file.list" ) {
            state.listed = answer.entries;
        }
    }

    std::unique_ptr<ModuleState> makeState() const override
    {
        return std::unique_ptr<ModuleState>( new ProbeState() );
    }

private:
    ProbePanel m_panel;
};

LENS_MODULE( ProbeModule );

// -- helpers ----------------------------------------------------------------------

Model makeModel( const char* layout = "full", int w = 120, int h = 40 )
{
    Model model;
    model.setGeometry( w, h );
    installDefaults( model );
    applyStockLayout( model, layout );
    return model;
}

std::vector<CommandRequest> type( Model& model, const char* keys )
{
    KeySeq seq;
    if( !parseKeySeq( keys, seq ) ) {
        UT_FAIL( "the test itself has a bad key sequence: '" << keys << "'" );
    }
    std::vector<CommandRequest> all;
    for( const Key& key : seq ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = key;
        const std::vector<CommandRequest> got = fold( model, event );
        all.insert( all.end(), got.begin(), got.end() );
    }
    return all;
}

/** Focus a tile showing `kind`, opening one if need be. */
void focusKind( Model& model, const PanelKind& kind )
{
    if( kind == PanelKind::Help ) {
        model.openHelp( "help" );
    } else {
        model.showPanel( kind );
    }
    const Buffer* focused = model.focusedBuffer();
    if( !focused || focused->kind != kind ) {
        UT_FAIL( "could not focus a " << kind.id() << " tile" );
    }
}

std::string describe( const std::vector<CommandRequest>& requests )
{
    std::ostringstream os;
    for( const CommandRequest& r : requests ) {
        os << r.kind << "(" << r.text << "," << r.path << "," << r.handle << ") ";
    }
    return os.str();
}

/** The keys every panel is given: movement, editing, and a few letters. */
const char* const kSweep[] = {
    "Up", "Down", "PageDown", "PageUp", "End", "Home", "Left", "Right",
    "a", "b", "g", "i", "x", "y", "n", "Backspace", "Delete", "Enter",
};

} // namespace


int main()
{
    Registry registry;

    // -- G9.3: every module conforms ------------------------------------------------

    registry.add( "G9.3 every panel draws the same grid from the same model, "
                  "and drawing changes nothing", []() {
        int panels = 0;
        for( const Module* module : modules() ) {
            for( const Panel* panel : module->panels() ) {
                ++panels;
                Model model = makeModel();
                focusKind( model, panel->kind() );
                const CellGrid first = view( model );
                const CellGrid second = view( model );
                UT_CHECK_MSG( first == second,
                              module->info().id << ": two views of one model differ" );
                for( const char* key : kSweep ) {
                    ( void ) type( model, key );
                    const CellGrid a = view( model );
                    const CellGrid b = view( model );
                    UT_CHECK_MSG( a == b, module->info().id << ": after " << key
                                              << ", two views of one model differ" );
                }
            }
        }
        UT_CHECK_MSG( panels >= 10, "expected the nine panels and the probe; found "
                                        << panels );
    } );

    registry.add( "G9.3 every panel's fold is a function of the model and the key", []() {
        for( const Module* module : modules() ) {
            for( const Panel* panel : module->panels() ) {
                Model a = makeModel();
                Model b = makeModel();
                focusKind( a, panel->kind() );
                focusKind( b, panel->kind() );
                for( const char* key : kSweep ) {
                    const std::string ra = describe( type( a, key ) );
                    const std::string rb = describe( type( b, key ) );
                    UT_CHECK_MSG( ra == rb, module->info().id << ": " << key
                                                << " asked for '" << ra << "' once and '"
                                                << rb << "' the other time" );
                    UT_CHECK_MSG( view( a ) == view( b ),
                                  module->info().id << ": " << key
                                      << " left two equal models different" );
                }
            }
        }
    } );

    registry.add( "G9.3 no panel's fold blocks", []() {
        using clock = std::chrono::steady_clock;
        for( const Module* module : modules() ) {
            for( const Panel* panel : module->panels() ) {
                Model model = makeModel();
                focusKind( model, panel->kind() );
                for( const char* key : kSweep ) {
                    const auto start = clock::now();
                    ( void ) type( model, key );
                    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        clock::now() - start ).count();
                    /* Generous, for a sanitized build on a busy runner: a fold
                     * that waited on anything would take seconds. */
                    UT_CHECK_MSG( ms < 500, module->info().id << ": " << key
                                                << " took " << ms << " ms" );
                }
            }
        }
    } );

    // -- G9.2, with no lens change: what the probe obtains ---------------------------

    registry.add( "G9.2 a module lens has never heard of gets a command, in M-x", []() {
        Model model = makeModel();
        const Command* command = model.commands().find( "probe.open" );
        UT_CHECK( command != NULL );

        ( void ) type( model, "M-x" );
        for( const char c : std::string( "probe" ) ) {
            const char key[] = { c, '\0' };
            ( void ) type( model, key );
        }
        const std::vector<const Command*> matches = model.paletteMatches();
        UT_CHECK_MSG( std::find( matches.begin(), matches.end(), command ) != matches.end(),
                      "M-x probe does not offer the probe's command" );
    } );

    registry.add( "G9.2 ... a menu entry", []() {
        Model model = makeModel();
        const std::vector<std::string> headings = menuCategories();
        const int window = (int) ( std::find( headings.begin(), headings.end(), "Window" )
                                   - headings.begin() );
        bool found = false;
        for( const Command* c : model.menuItems( window ) ) {
            found = found || c->id() == "probe.open";
        }
        UT_CHECK_MSG( found, "the Window menu does not list the probe" );
    } );

    registry.add( "G9.2 ... a hint-line key, and the key works", []() {
        Model model = makeModel();
        const std::vector<Hint> hints =
            functionKeyHints( model.commands(), model.keymap(), &model );
        bool found = false;
        for( const Hint& h : hints ) {
            found = found || ( h.key == "F6" && h.commandId == "probe.open" );
        }
        UT_CHECK_MSG( found, "no F6 hint for the probe" );

        ( void ) type( model, "F6" );
        UT_CHECK( model.focusedBuffer() && model.focusedBuffer()->kind == kProbe );
    } );

    registry.add( "G9.2 ... a tile, which draws and takes keys", []() {
        Model model = makeModel();
        ( void ) type( model, "F6" );
        ( void ) type( model, "a" );
        ( void ) type( model, "b" );
        const std::string screen = view( model ).toText();
        UT_CHECK_MSG( screen.find( "Probe" ) != std::string::npos, "no Probe tile:\n" << screen );
        UT_CHECK_MSG( screen.find( "probe: 0 events, 2 keys" ) != std::string::npos,
                      "the probe did not draw what it holds:\n" << screen );
    } );

    registry.add( "G9.2 ... session events", []() {
        Model model = makeModel();
        us::Event event;
        us::Output output;
        output.stream = "stdout";
        output.text = "hello\n";
        event.body = output;
        model.foldSession( event );
        model.foldSession( event );
        UT_CHECK_EQ( probeState( model ).events, 2 );
    } );

    registry.add( "G9 H ... help: F1 on its tile, and on the generated command page", []() {
        Model model = makeModel();
        UT_CHECK( model.helpBook()->topic( "probe" ) != NULL );

        ( void ) type( model, "F6" );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "probe" ) );

        const HelpTopic* keys = model.helpBook()->topic( "keys" );
        UT_CHECK( keys != NULL );
        bool listed = false;
        for( const std::string& line : keys->lines ) {
            listed = listed || line.find( "probe.open" ) != std::string::npos;
        }
        UT_CHECK_MSG( listed, "the generated command page does not list probe.open" );
    } );

    registry.add( "G9.2 ... a config-file rebinding of its command", []() {
        Model model = makeModel();
        const Config config = parseConfig( "[keys]\n\"C-x p\" = \"probe.open\"\n",
                                           "lens.toml" );
        const std::vector<std::string> problems =
            applyConfig( config, "lens.toml", model.commands(), model.keymap() );
        UT_CHECK_MSG( problems.empty(), problems.front() );
        ( void ) type( model, "C-x p" );
        UT_CHECK( model.focusedBuffer() && model.focusedBuffer()->kind == kProbe );
    } );

    registry.add( "G9 a module's I/O: asked for as a request, done by the app, "
                  "answered to it alone", []() {
        /* A file in a directory of its own, so the listing is known. */
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path()
            / ( "lens-module-io-" + std::to_string( (long long)
                    std::chrono::steady_clock::now().time_since_epoch().count() ) );
        fs::create_directories( dir );
        const std::string file = ( dir / "probe-input.txt" ).u8string();
        {
            std::ofstream out( file.c_str(), std::ios::binary );
            out << "hello from a file\n";
        }

        Model model = makeModel();
        static_cast<ProbeState&>( *model.moduleState( "probe" ) ).readPath = file;
        std::vector<CommandRequest> issued;
        dispatchRequests( model, model.commands().find( "probe.read" )->run( model ),
                          [ & ]( const CommandRequest& r ) { issued.push_back( r ); } );

        const ProbeState& state = probeState( model );
        UT_CHECK_MSG( state.why.empty(), state.why );
        UT_CHECK_EQ( state.readText, std::string( "hello from a file\n" ) );
        UT_CHECK_EQ( state.readTag, std::string( "first" ) );
        UT_CHECK_EQ( state.listed.size(), (std::size_t) 1 );
        UT_CHECK_EQ( state.listed.empty() ? std::string() : state.listed[0],
                     std::string( "probe-input.txt" ) );
        UT_CHECK_MSG( issued.empty(), "the module's I/O reached the session" );

        /* A directory opens like a file and reads as nothing: said, not read. */
        static_cast<ProbeState&>( *model.moduleState( "probe" ) ).readPath = dir.u8string();
        dispatchRequests( model, model.commands().find( "probe.read" )->run( model ),
                          []( const CommandRequest& ) {} );
        UT_CHECK_MSG( probeState( model ).why.find( "it is not a file" ) != std::string::npos,
                      probeState( model ).why );

        std::error_code ignored;
        fs::remove_all( dir, ignored );
    } );

    return registry.run( "lens modules (G9)" ) == 0 ? 0 : 1;
}
