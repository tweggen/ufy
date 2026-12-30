/**
 * @file test-runner.cpp
 *
 * The test runner -- gate G9's module: a panel over lens's golden-screen
 * corpus, added to lens without changing it.
 *
 * It reads the corpus the way the build does -- the LENS_SCREENS lists in
 * the corpus's CMakeLists.txt name each screen, its geometry, its layout
 * and its key script -- and runs every screen that needs no engine IN
 * PROCESS: a fresh Model, set up exactly as `unify-lens --script` sets one
 * up, the script's keys folded into it, and the final grid compared with
 * the .expected file character for character. Each frame on the way is
 * held to the monochrome rule, as the harness's --check-monochrome holds
 * it. The screens that need an engine are listed and said to need one.
 *
 * What it is built from is the module interface and nothing else
 * (src/model/module.hpp): commands (View and Run menus, M-x), a key -- F6, on the
 * hint line while its tile has focus --, help topics, a tile, session
 * events, and I/O done for it by the app: it never opens a file itself, it
 * asks for one (`file.read`) and is answered (onLocalAnswer). Its state
 * lives in the Model; `view` and `fold` are pure.
 */

#include "../../model/module.hpp"
#include "../../model/key-script.hpp"
#include "../../model/layouts.hpp"
#include "../../modreg/profile.hpp"
#include "../../model/panel-kit.hpp"
#include "../../model/view.hpp"

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

namespace lens {

namespace {

const PanelKind kTests{ "tests" };
const char* const kModuleId = "tests";

/** One screen of the corpus, and what became of it. */
struct ScreenCase {
    enum class Kind { Shell, Welcome, Borland, Session };
    enum class Result { NotRun, Passed, Failed, Unreadable, NeedsEngine };

    std::string name;
    std::string geometry;
    std::string layout;
    std::string script;
    Kind        kind = Kind::Shell;

    std::string keys;      //!< the script's text, once read
    std::string golden;    //!< the .expected file's, once read
    int         arrived = 0;

    Result      result = Result::NotRun;
    std::string why;       //!< Unreadable, or a Failed that never drew
    int         row = -1;  //!< Failed: the first row that differs, 1-based
    std::string expected;
    std::string shown;
};

struct TestsState : ModuleState {
    std::string corpus = "lens";   //!< the directory holding CMakeLists.txt

    enum class Phase { Idle, Reading, Done, Broken };
    Phase       phase = Phase::Idle;
    std::string why;               //!< Broken: the index could not be read
    std::vector<ScreenCase> cases;
    int         waiting = 0;       //!< files asked for and not yet answered

    int selected = 0;
    int top = 0;

    int sessionEvents = 0;         //!< G9.2: it sees the session's events
};

TestsState& stateOf( Model& model )
{
    return static_cast<TestsState&>( *model.moduleState( kModuleId ) );
}

const TestsState& stateOf( const Model& model )
{
    return static_cast<const TestsState&>( *model.moduleState( kModuleId ) );
}

/** The last component of a path: what the panel calls the corpus. */
std::string lastComponent( std::string path )
{
    while( path.size() > 1 && ( path.back() == '/' || path.back() == '\\' ) ) {
        path.pop_back();
    }
    const std::string::size_type at = path.find_last_of( "/\\" );
    return at == std::string::npos ? path : path.substr( at + 1 );
}

CommandRequest readRequest( const std::string& path, const std::string& tag )
{
    CommandRequest request;
    request.kind = "file.read";
    request.path = path;
    request.text = tag;
    request.module = kModuleId;
    return request;
}

// -- reading the corpus -----------------------------------------------------------

/**
 * The quoted `name|geometry|layout|script` entries of `set(<list> ...)` in
 * a CMakeLists.txt -- how the build names the corpus, so it is how this
 * reads it rather than keeping a second list that could disagree.
 */
std::vector<ScreenCase> screensOf( const std::string& cmake, const std::string& list,
                                   ScreenCase::Kind kind )
{
    std::vector<ScreenCase> out;
    const std::string open = "set(" + list;
    std::string::size_type at = 0;
    for( ;; ) {
        at = cmake.find( open, at );
        if( at == std::string::npos ) {
            return out;
        }
        at += open.size();
        if( at < cmake.size() && ( cmake[at] == ' ' || cmake[at] == '\n'
                                   || cmake[at] == '\r' || cmake[at] == '\t' ) ) {
            break;   /* LENS_SCREENS, not LENS_SCREENS_SOMETHING */
        }
    }
    const std::string::size_type close = cmake.find( ')', at );
    const std::string body = cmake.substr( at, close == std::string::npos
                                                   ? std::string::npos : close - at );
    std::string::size_type q = 0;
    while( ( q = body.find( '"', q ) ) != std::string::npos ) {
        const std::string::size_type end = body.find( '"', q + 1 );
        if( end == std::string::npos ) {
            break;
        }
        const std::string entry = body.substr( q + 1, end - q - 1 );
        q = end + 1;

        std::vector<std::string> parts;
        std::istringstream in( entry );
        std::string part;
        while( std::getline( in, part, '|' ) ) {
            parts.push_back( part );
        }
        if( parts.size() != 4 ) {
            continue;
        }
        ScreenCase c;
        c.name = parts[0];
        c.geometry = parts[1];
        c.layout = parts[2];
        c.script = parts[3];
        c.kind = kind;
        out.push_back( c );
    }
    return out;
}

// -- running one screen ---------------------------------------------------------------

std::string withoutCarriageReturns( const std::string& text )
{
    std::string out;
    out.reserve( text.size() );
    for( char c : text ) {
        if( c != '\r' ) {
            out += c;
        }
    }
    return out;
}

std::vector<std::string> linesOf( const std::string& text )
{
    std::vector<std::string> lines;
    std::istringstream in( text );
    std::string line;
    while( std::getline( in, line ) ) {
        lines.push_back( line );
    }
    return lines;
}

/**
 * Replay `c` in a fresh Model, exactly as `unify-lens --script` would with
 * --no-session: the same defaults, layout, welcome page and status line;
 * every key folded; what a key asks of the engine answered as the app
 * answers it with no engine; each frame held to the monochrome rule.
 */
void replay( ScreenCase& c )
{
    int width = 0;
    int height = 0;
    std::vector<ScriptStep> steps;
    std::string error;
    if( !parseGeometry( c.geometry, width, height )
        || !parseKeyScript( c.keys, c.script + ".keys", steps, error ) ) {
        c.result = ScreenCase::Result::Unreadable;
        c.why = error.empty() ? "cannot read the geometry '" + c.geometry + "'" : error;
        return;
    }

    Model model;
    model.setGeometry( width, height );
    installDefaults( model );
    if( !applyStockLayout( model, c.layout ) ) {
        c.result = ScreenCase::Result::Unreadable;
        c.why = "no layout '" + c.layout + "'";
        return;
    }
    if( c.kind == ScreenCase::Kind::Borland ) {
        ( void ) applyKeyProfile( "borland", model.commands(), model.keymap() );
        model.rebuildHelp();
    }
    if( c.kind == ScreenCase::Kind::Welcome ) {
        model.openHelp( HelpBook::welcomeTopicId(), /* takeLargestTile */ true );
    }
    model.setStatus( "gen 0 \xc2\xb7 0 clauses \xc2\xb7 idle \xc2\xb7 no session \xc2\xb7 "
                     + c.layout );

    const auto monochrome = [ & ]( const std::string& after ) {
        int x = 0;
        int y = 0;
        if( c.result != ScreenCase::Result::Failed
            && findColourAlone( view( model ), x, y ) ) {
            c.result = ScreenCase::Result::Failed;
            std::ostringstream os;
            os << "after " << after << ", colour alone says something at row "
               << ( y + 1 ) << ", column " << ( x + 1 );
            c.why = os.str();
        }
    };
    monochrome( "<start>" );

    for( const ScriptStep& step : steps ) {
        if( step.kind == ScriptStep::Kind::Resize ) {
            Event event;
            event.kind = Event::Kind::Resize;
            event.width = step.width;
            event.height = step.height;
            ( void ) fold( model, event );
            monochrome( "resize " + std::to_string( step.width ) + "x"
                        + std::to_string( step.height ) );
            continue;
        }
        for( const Key& key : step.keys ) {
            Event event;
            event.kind = Event::Kind::Key;
            event.key = key;
            for( const CommandRequest& request : fold( model, event ) ) {
                if( request.kind == "write-file" || request.kind == "file.read"
                    || request.kind == "file.list" ) {
                    c.result = ScreenCase::Result::Unreadable;
                    c.why = "the script asks the app for I/O, which a replay does not do";
                    return;
                }
                /* What the app says when there is no engine to ask. */
                model.setMessage( "no session: lens was started without an engine" );
            }
            monochrome( key.toString() );
        }
        if( model.quitting() ) {
            break;
        }
    }
    monochrome( "the script" );
    if( c.result == ScreenCase::Result::Failed ) {
        return;   /* the monochrome rule, already said */
    }

    const std::string shown = view( model ).toText();
    const std::string expected = withoutCarriageReturns( c.golden );
    if( shown == expected ) {
        c.result = ScreenCase::Result::Passed;
        return;
    }
    c.result = ScreenCase::Result::Failed;
    const std::vector<std::string> a = linesOf( expected );
    const std::vector<std::string> b = linesOf( shown );
    const std::size_t rows = std::max( a.size(), b.size() );
    for( std::size_t r = 0; r < rows; ++r ) {
        const std::string ea = r < a.size() ? a[r] : std::string();
        const std::string eb = r < b.size() ? b[r] : std::string();
        if( ea != eb || r >= a.size() || r >= b.size() ) {
            c.row = (int) r + 1;
            c.expected = ea;
            c.shown = eb;
            return;
        }
    }
}

/** Every file a case needs has come: run it, and see whether that was the last. */
void arrived( TestsState& state, ScreenCase& c )
{
    if( ++c.arrived == 2 && c.result == ScreenCase::Result::NotRun ) {
        replay( c );
    }
    if( --state.waiting == 0 ) {
        state.phase = TestsState::Phase::Done;
    }
}

/** Start a run: ask for the index. Everything else follows from its answer. */
std::vector<CommandRequest> startRun( Model& model )
{
    TestsState& state = stateOf( model );
    state.phase = TestsState::Phase::Reading;
    state.why.clear();
    state.cases.clear();
    state.waiting = 0;
    state.selected = 0;
    state.top = 0;
    return { readRequest( state.corpus + "/CMakeLists.txt", "index" ) };
}

void showTests( Model& model )
{
    model.showPanel( kTests );
}

// -- the summary ----------------------------------------------------------------------

struct Counts {
    int passed = 0, failed = 0, unreadable = 0, engine = 0;
};

Counts countOf( const TestsState& state )
{
    Counts n;
    for( const ScreenCase& c : state.cases ) {
        switch( c.result ) {
        case ScreenCase::Result::Passed:      ++n.passed; break;
        case ScreenCase::Result::Failed:      ++n.failed; break;
        case ScreenCase::Result::Unreadable:  ++n.unreadable; break;
        case ScreenCase::Result::NeedsEngine: ++n.engine; break;
        case ScreenCase::Result::NotRun:      break;
        }
    }
    return n;
}

const char* resultWord( ScreenCase::Result result )
{
    switch( result ) {
    case ScreenCase::Result::Passed:      return "ok";
    case ScreenCase::Result::Failed:      return "FAILED";
    case ScreenCase::Result::Unreadable:  return "unreadable";
    case ScreenCase::Result::NeedsEngine: return "needs engine";
    case ScreenCase::Result::NotRun:      return "...";
    }
    return "";
}

/** Rows the list gets: all but the two header rows and the three of detail. */
int listRows( int innerHeight )
{
    return std::max( 1, innerHeight - 5 );
}

// -- the panel ------------------------------------------------------------------------

class TestsPanel final : public Panel {
public:
    PanelKind kind() const override { return kTests; }
    std::string title() const override { return "Golden tests"; }

    std::string helpTopic( const Model&, const Buffer& ) const override
    {
        return "tests";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        TestsState& state = stateOf( model );
        const Rect inner = model.innerRectOf( model.layout().focused() );
        const int next = moveListCursor( key, state.selected, (int) state.cases.size(),
                                         listRows( inner.h ) );
        if( next >= 0 ) {
            state.selected = next;
            lens::followCursor( model, buffer );
        }
        return std::vector<CommandRequest>();
    }

    void followCursor( Model& model, Buffer&, const Rect& inner ) const override
    {
        TestsState& state = stateOf( model );
        state.top = ensureVisible( state.selected, (int) state.cases.size(),
                                   listRows( inner.h ), state.top );
    }

    bool observeScroll( const Model& model, const Buffer&, const Rect& inner,
                        ScrollView& view ) const override
    {
        const TestsState& state = stateOf( model );
        if( state.cases.empty() ) {
            return false;
        }
        view.cursorLine = state.selected;
        view.topLine = state.top;
        view.viewportRows = listRows( inner.h );
        view.totalLines = (int) state.cases.size();
        return true;
    }

    void view( CellGrid& grid, const Model& model, const Buffer&,
               const Rect& inner, bool focused ) const override
    {
        const TestsState& state = stateOf( model );
        Attr bold;
        bold.bold = true;
        Attr dim;
        dim.colour = Colour::Dim;

        /* Row 0: what was run, and how it went. */
        std::ostringstream head;
        head << lastComponent( state.corpus ) << ": ";
        switch( state.phase ) {
        case TestsState::Phase::Idle:
            head << "not run yet";
            break;
        case TestsState::Phase::Reading:
            head << "reading...";
            break;
        case TestsState::Phase::Broken:
            head << state.why;
            break;
        case TestsState::Phase::Done: {
            const Counts n = countOf( state );
            head << n.passed << " ok \xc2\xb7 " << n.failed << " failed";
            if( n.unreadable > 0 ) {
                head << " \xc2\xb7 " << n.unreadable << " unreadable";
            }
            head << " \xc2\xb7 " << n.engine << " need an engine";
            break;
        }
        }
        grid.drawText( inner.x, inner.y, head.str(), inner.w, bold );
        if( inner.h < 2 ) {
            return;
        }
        std::ostringstream keys;
        keys << "F6 runs the corpus \xc2\xb7 M-x tests.corpus picks one \xc2\xb7 "
             << state.sessionEvents << " session events";
        grid.drawText( inner.x, inner.y + 1, model.keymap().respell( keys.str() ),
                       inner.w, dim );

        if( state.cases.empty() ) {
            return;
        }

        /* The list. */
        const int rows = listRows( inner.h );
        const int top = ensureVisible( state.selected, (int) state.cases.size(), rows,
                                       state.top );
        for( int r = 0; r < rows; ++r ) {
            const int index = top + r;
            if( index >= (int) state.cases.size() || 2 + r >= inner.h ) {
                break;
            }
            const ScreenCase& c = state.cases[ (std::size_t) index ];
            Attr attr;
            if( c.result == ScreenCase::Result::Failed
                || c.result == ScreenCase::Result::Unreadable ) {
                attr.bold = true;   /* in words and in weight, never in hue alone */
                attr.colour = Colour::Error;
            } else if( c.result == ScreenCase::Result::NeedsEngine ) {
                attr.colour = Colour::Dim;
            }
            if( index == state.selected ) {
                attr.reverse = focused;
                attr.bold = attr.bold || !focused;
            }
            std::string word = resultWord( c.result );
            word.resize( 13, ' ' );
            grid.drawText( inner.x, inner.y + 2 + r, "  " + word + c.name, inner.w, attr );
        }

        /* The selected one's trouble, if it has any. */
        const ScreenCase& c = state.cases[ (std::size_t) state.selected ];
        const int at = inner.y + inner.h - 3;
        if( inner.h < 6 ) {
            return;
        }
        if( c.result == ScreenCase::Result::Failed && c.row > 0 && c.why.empty() ) {
            std::ostringstream what;
            what << c.name << ": row " << c.row << " differs";
            grid.drawText( inner.x, at, what.str(), inner.w, bold );
            grid.drawText( inner.x, at + 1, " expected \xe2\x94\x82" + c.expected, inner.w );
            grid.drawText( inner.x, at + 2, " shown    \xe2\x94\x82" + c.shown, inner.w );
        } else if( !c.why.empty() ) {
            grid.drawText( inner.x, at, c.name + ":", inner.w, bold );
            grid.drawText( inner.x, at + 1, " " + c.why, inner.w );
        } else if( c.result == ScreenCase::Result::NeedsEngine ) {
            grid.drawText( inner.x, at, c.name + ": a session screen -- ctest runs it",
                           inner.w, dim );
        }
    }
};


class TestRunnerModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = kModuleId;
        info.title = "Golden tests";
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "tests.open", "Golden tests",
                            "Open the golden-test panel and run lens's golden-screen "
                            "corpus in process: every screen that needs no engine, "
                            "compared with its .expected file." )
                       .menu( "View", 40 )
                       .helpTopic( "tests" )
                       .onRun( []( Model& m ) {
                           showTests( m );
                           return startRun( m );
                       } ) );

        table.add( Command( "tests.run", "Run tests",
                            "Run the golden-screen corpus again." )
                       .menu( "Run", 40 )
                       .helpTopic( "tests" )
                       .hintWhenEnabled()
                       .enabledWhen( []( const Model& m ) {
                           const Buffer* focused = m.focusedBuffer();
                           return focused && focused->kind == kTests;
                       } )
                       .onRun( []( Model& m ) { return startRun( m ); } ) );

        table.add( Command( "tests.corpus", "Golden test corpus\xe2\x80\xa6",
                            "Name the directory whose CMakeLists.txt lists the "
                            "golden screens -- lens's source directory -- and run "
                            "it." )
                       .menu( "Run", 41 )
                       .helpTopic( "tests" )
                       .onRun( []( Model& m ) {
                           m.openPrompt( "Corpus directory: ", stateOf( m ).corpus,
                               []( Model& mm, const std::string& text ) {
                                   if( !text.empty() ) {
                                       stateOf( mm ).corpus = text;
                                   }
                                   showTests( mm );
                                   return startRun( mm );
                               } );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    void bindKeys( Keymap& keymap ) const override
    {
        bindDefault( keymap, "F6", "tests.run" );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "tests", "Golden tests", {
            "lens checks its own screens: every golden screen in its test",
            "corpus is a key script and the screen it must end on, and this",
            "panel runs them -- here, in lens, without the build.",
            "",
            "  Help > Golden tests   open the panel and run the corpus",
            "  F6                    run it again (while the panel has focus)",
            "  M-x tests.corpus      name the corpus: lens's source directory,",
            "                        the one holding its CMakeLists.txt",
            "  Up / Down             choose a screen; a failed one shows the",
            "                        first row that differs below the list",
            "",
            "Each screen that needs no engine is replayed in a fresh lens,",
            "set up as `unify-lens --script` sets one up, and its last frame",
            "compared with the .expected file. Every frame on the way is held",
            "to the monochrome rule too (see [[platform]]). Screens that need",
            "an engine are listed; ctest runs those.",
            "",
            "The corpus is read as the build reads it: the LENS_SCREENS lists",
            "in its CMakeLists.txt. The default is `lens`, from the directory",
            "lens was started in -- the top of the repository.",
            "",
            "This panel is a module (see [[keys]] for its commands): it was",
            "added to lens as one directory and one line, and nothing else.",
        } );
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

    void onSessionEvent( Model& model, const us::Event& ) const override
    {
        ++stateOf( model ).sessionEvents;
    }

    void onLocalAnswer( Model& model, const LocalAnswer& answer ) const override
    {
        TestsState& state = stateOf( model );

        if( answer.tag == "index" ) {
            if( !answer.ok ) {
                state.phase = TestsState::Phase::Broken;
                state.why = answer.why;
                return;
            }
            const std::string& cmake = answer.text;
            for( const auto& list : { std::make_pair( "LENS_SCREENS", ScreenCase::Kind::Shell ),
                                      std::make_pair( "LENS_WELCOME_SCREENS", ScreenCase::Kind::Welcome ),
                                      std::make_pair( "LENS_BORLAND_SCREENS", ScreenCase::Kind::Borland ),
                                      std::make_pair( "LENS_SESSION_SCREENS", ScreenCase::Kind::Session ) } ) {
                const std::vector<ScreenCase> found = screensOf( cmake, list.first, list.second );
                state.cases.insert( state.cases.end(), found.begin(), found.end() );
            }
            if( state.cases.empty() ) {
                state.phase = TestsState::Phase::Broken;
                state.why = "no LENS_SCREENS in " + answer.path;
                return;
            }
            for( std::size_t i = 0; i < state.cases.size(); ++i ) {
                ScreenCase& c = state.cases[i];
                if( c.kind == ScreenCase::Kind::Session ) {
                    c.result = ScreenCase::Result::NeedsEngine;
                    continue;
                }
                const std::string index = std::to_string( i );
                model.queueRequest( readRequest(
                    state.corpus + "/test/screens/" + c.script + ".keys", "keys:" + index ) );
                model.queueRequest( readRequest(
                    state.corpus + "/test/golden/" + c.name + ".expected", "golden:" + index ) );
                state.waiting += 2;
            }
            if( state.waiting == 0 ) {
                state.phase = TestsState::Phase::Done;
            }
            return;
        }

        const std::string::size_type colon = answer.tag.find( ':' );
        if( colon == std::string::npos ) {
            return;
        }
        const std::size_t i = (std::size_t) std::stoul( answer.tag.substr( colon + 1 ) );
        if( i >= state.cases.size() ) {
            return;
        }
        ScreenCase& c = state.cases[i];
        if( !answer.ok && c.result == ScreenCase::Result::NotRun ) {
            c.result = ScreenCase::Result::Unreadable;
            c.why = answer.why;
        } else if( answer.tag.compare( 0, colon, "keys" ) == 0 ) {
            c.keys = answer.text;
        } else {
            c.golden = answer.text;
        }
        arrived( state, c );
    }

    std::unique_ptr<ModuleState> makeState() const override
    {
        return std::unique_ptr<ModuleState>( new TestsState() );
    }

private:
    TestsPanel m_panel;
};

} // namespace

LENS_MODULE( TestRunnerModule );

} // namespace lens
