/**
 * @file main.cpp
 *
 * The composition root -- ARCHITECTURE.md sections 1 and 7.
 *
 * Parses argv, builds a model, and either runs the terminal loop or replays
 * a key script headlessly. It is the only place that knows both the terminal
 * and the model exist; everything below it sees one or the other.
 *
 * `--script` is not only a test hook (ACCEPTANCE.md G1.7). It makes any lens
 * bug reproducible by a file, which matters more than usual for a program
 * whose bugs are otherwise reported as "the screen looked wrong".
 */

#include "history-file.hpp"
#include "../model/key-script.hpp"
#include "../modreg/config.hpp"
#include "../modreg/profile.hpp"
#include "../model/layouts.hpp"
#include "local-requests.hpp"
#include "spec.hpp"
#include "session-bridge.hpp"

#include "../model/model.hpp"
#include "../model/view.hpp"

/* The seam, not the far side of it: no FTXUI in here, so it is included
 * even when LENS_HAVE_TERM is off -- `--color` is parsed either way. */
#include "../term/iterminal.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace lens;

struct Options {
    int         width = 0;         //!< 0 = ask the terminal
    int         height = 0;
    std::string layout = "browse";
    std::string scriptPath;

    /**
     * A test spec written in Unify -- see src/app/spec.hpp.
     *
     * Not a debugging aid bolted on: lens ships the engine, and the cases
     * that say what a keystroke must do are data, so they are stated in the
     * language the product exists to run and shipped in the binary that
     * runs them.
     */
    std::string specPath;

    bool        help = false;

    /**
     * Where transcript history is kept -- G2.8. `$HOME/.unify_history`
     * interactively, the file `unify-run -i` keeps, so history carries
     * across the two front ends. Under `--script` there is none unless one
     * is named: a test run must never touch the user's real history, and a
     * golden must not depend on what that history happens to contain.
     */
    std::string historyPath;
    bool        historyNamed = false;
    bool        noHistory = false;

    /**
     * Start a real engine.
     *
     * On by default interactively, and OFF by default under `--script`, so
     * that a shell golden stays a test of the shell. A screen recorded with
     * an engine attached would move whenever the engine's output moved,
     * which is exactly the coupling the golden corpus exists to avoid.
     */
    bool session = false;
    bool noSession = false;

    /**
     * `--connect HOST:PORT`: the engine is the one `unify-lensd` serves
     * there, not one of lens's own (gate G7). Everything else is the same;
     * paths -- an IMAGE, a journal, `image.save` -- are the daemon's.
     */
    bool          connect = false;
    std::string   connectHost;
    std::uint16_t connectPort = 0;

    /**
     * The daemon's token (G7.7): the first line of this file, or else
     * $UNIFY_LENSD_TOKEN -- never an argument, which every user of the
     * machine can read.
     */
    std::string   tokenFile;

    /**
     * The image named on the command line: loaded at start, and where the
     * journal is kept, beside it (G4.13). Empty for a fresh world.
     */
    std::string image;

    /**
     * Keep a journal of the world, so a session that ends without saving
     * can be recovered (IMAGE-FORMAT.md section 8). On by default
     * interactively, off under `--script`, for the reason `session` is:
     * a golden must not write files beside itself, or find one a crashed
     * run left and ask about it.
     */
    bool journal = false;
    bool journalNamed = false;

    /**
     * Open the help panel on the first-steps page at startup.
     *
     * On interactively, because the first person to run lens could not tell
     * how to open a menu, close a window or find a tutorial -- and a screen
     * that does not say is a screen you have to be told about. Off under
     * `--script`, so a golden stays a test of what the script did.
     */
    bool welcome = false;

    /**
     * `lens.toml` -- modreg/config.hpp. Interactively the default file is
     * read if it is there (defaultConfigPath()); under `--script` only a
     * file named with --config is, so no golden can depend on a user's
     * config. `--no-config` reads none.
     */
    std::string configPath;
    bool        noConfig = false;

    /** `--profile` -- modreg/profile.hpp. Wins over lens.toml's; empty: that
     *  one, or the stock keys. */
    std::string profile;

    /** `--color=WHEN` / `--no-color` -- iterminal.hpp's chooseColourTier(). */
    ColourChoice colour = ColourChoice::Auto;

    /**
     * Gate G8.4, under `--script`: fail the run if any screen it passed
     * through says something with colour alone (cell-grid.hpp's
     * colourAlone()). Every golden screen runs with it, which is what turns
     * "colour-independent by construction" from a claim about the goldens
     * into a check on every frame they pass through.
     */
    bool checkMonochrome = false;

    /**
     * Emit an observation after every step instead of the final screen.
     *
     * "model" is the compact projection an interaction bug lives in --
     * which line is selected, where the viewport is, where the highlight
     * lands. "screen" is the whole grid per step, for when you need the film.
     *
     * This exists because the highlight is an ATTRIBUTE, and the screen dump
     * records characters only. A selection that moves changes nothing a
     * golden can see -- so without this there is no way to show, from
     * outside the program, that a key did what it should.
     */
    std::string trace;
};

void printUsage( std::FILE* out )
{
    std::fprintf( out,
        "usage: unify-lens [options] [IMAGE]\n"
        "  IMAGE                 load this image (a .ufyimg) at start; the\n"
        "                        journal is kept beside it\n"
        "  --layout NAME         start in a named layout (default: browse)\n"
        "  --geometry COLSxROWS  force geometry; required with --script\n"
        "  --script FILE         replay a key script, dump the screen, exit\n"
        "  --spec FILE.ufy       run interaction cases written in Unify, exit\n"
        "  --session             start a Unify engine (default interactively)\n"
        "  --connect HOST:PORT   use the engine unify-lensd serves there\n"
        "                        instead; paths are then the daemon's\n"
        "  --token-file FILE     the daemon's token, in FILE's first line\n"
        "                        (default: $UNIFY_LENSD_TOKEN, if set)\n"
        "  --welcome             open help at startup (default interactively)\n"
        "  --no-welcome          start without the help panel\n"
        "  --trace=model         after each step print where the selection\n"
        "                        and viewport are, instead of the screen\n"
        "  --trace=screen        after each step print the whole screen\n"
        "  --no-session          do not start an engine\n"
        "  --history FILE        keep transcript history in FILE (default\n"
        "                        interactively: $HOME/.unify_history, shared\n"
        "                        with unify-run -i; under --script: none)\n"
        "  --no-history          neither read nor write a history file\n"
        "  --journal             keep a journal, so a session that ends\n"
        "                        without saving can be recovered (default\n"
        "                        interactively)\n"
        "  --no-journal          keep none\n"
        "  --config FILE         read key bindings from FILE (default\n"
        "                        interactively: $XDG_CONFIG_HOME/unify/lens.toml,\n"
        "                        %%APPDATA%%\\unify\\lens.toml on Windows)\n"
        "  --no-config           read no config file\n"
        "  --profile NAME        key profile: emacs (default) or borland;\n"
        "                        overrides the config file's\n"
        "  --color=WHEN          auto (default), truecolor, 256 or mono;\n"
        "                        auto honours NO_COLOR\n"
        "  --no-color            the same as --color=mono\n"
        "  --check-monochrome    with --script: fail if any screen says\n"
        "                        something with colour alone\n"
        "  -h, --help            show this text\n"
        "\n"
        "Layouts: " );
    const std::vector<std::string> names = stockLayoutNames();
    for( std::size_t i = 0; i < names.size(); ++i ) {
        std::fprintf( out, "%s%s", i ? ", " : "", names[i].c_str() );
    }
    std::fprintf( out, "\n"
        "\n"
        "A key script is one key sequence per line, spelled as in the keymap\n"
        "(`C-x 2`, `Tab`, `F1`); blank lines and lines starting with # are\n"
        "ignored. The final screen is written to stdout.\n"
        "\n"
        "A spec is a Unify program stating `case( Name, Steps )` -- a key\n"
        "sequence and what must hold after each step. See\n"
        "lens/test/spec/interaction.ufy for the vocabulary, and\n"
        "src/app/spec.hpp for why the cases are written in Unify at all.\n" );
}


/**
 * `host:port`, or `[v6-address]:port`. The port is 1 to 65535: 0 would mean
 * "any", which is a thing to listen on, not to connect to.
 */
bool parseHostPort( const std::string& text, std::string& out_host,
                    std::uint16_t& out_port )
{
    std::string host;
    std::string port;
    if( !text.empty() && text[0] == '[' ) {
        const std::string::size_type close = text.find( "]:" );
        if( close == std::string::npos ) { return false; }
        host = text.substr( 1, close - 1 );
        port = text.substr( close + 2 );
    } else {
        const std::string::size_type colon = text.rfind( ':' );
        if( colon == std::string::npos ) { return false; }
        host = text.substr( 0, colon );
        port = text.substr( colon + 1 );
    }
    if( host.empty() || port.empty() || port.size() > 5
        || port.find_first_not_of( "0123456789" ) != std::string::npos ) {
        return false;
    }
    const long n = std::atol( port.c_str() );
    if( n < 1 || n > 65535 ) { return false; }
    out_host = host;
    out_port = static_cast<std::uint16_t>( n );
    return true;
}


bool parseArgs( int argc, char** argv, Options& out, std::string& out_error )
{
    for( int i = 1; i < argc; ++i ) {
        const std::string arg = argv[i];

        if( arg == "-h" || arg == "--help" ) {
            out.help = true;
            return true;
        }

        const char* value = NULL;
        std::string name = arg;
        const std::string::size_type eq = arg.find( '=' );
        if( eq != std::string::npos ) {
            name = arg.substr( 0, eq );
            value = argv[i] + eq + 1;
        }

        const auto takeValue = [ & ]( const char*& slot ) -> bool {
            if( value ) { slot = value; return true; }
            if( i + 1 >= argc ) { return false; }
            slot = argv[ ++i ];
            return true;
        };

        if( name == "--layout" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) { out_error = "--layout needs a name"; return false; }
            out.layout = v;
        } else if( name == "--geometry" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) { out_error = "--geometry needs COLSxROWS"; return false; }
            if( !parseGeometry( v, out.width, out.height ) ) {
                out_error = std::string( "cannot parse geometry '" ) + v + "'";
                return false;
            }
        } else if( name == "--spec" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) { out_error = "--spec needs a file"; return false; }
            out.specPath = v;
        } else if( name == "--script" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) { out_error = "--script needs a file"; return false; }
            out.scriptPath = v;
        } else if( name == "--trace" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) {
                out_error = "--trace needs model or screen";
                return false;
            }
            out.trace = v;
            if( out.trace != "model" && out.trace != "screen" ) {
                out_error = "--trace must be 'model' or 'screen'";
                return false;
            }
        } else if( name == "--history" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) { out_error = "--history needs a file"; return false; }
            out.historyPath = v;
            out.historyNamed = true;
        } else if( name == "--no-history" ) {
            out.noHistory = true;
        } else if( name == "--welcome" ) {
            out.welcome = true;
        } else if( name == "--no-welcome" ) {
            out.welcome = false;
        } else if( name == "--session" ) {
            out.session = true;
        } else if( name == "--no-session" ) {
            out.session = false;
            out.noSession = true;
        } else if( name == "--connect" ) {
            const char* v = nullptr;
            if( !takeValue( v ) ) { out_error = "--connect needs HOST:PORT"; return false; }
            if( !parseHostPort( v, out.connectHost, out.connectPort ) ) {
                out_error = "--connect needs HOST:PORT, not '" + std::string( v ) + "'";
                return false;
            }
            out.connect = true;
            out.session = true;
        } else if( name == "--token-file" ) {
            const char* v = nullptr;
            if( !takeValue( v ) ) { out_error = "--token-file needs a file"; return false; }
            out.tokenFile = v;
        } else if( name == "--color" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) {
                out_error = "--color needs auto, truecolor, 256 or mono";
                return false;
            }
            if( !parseColourChoice( v, out.colour ) ) {
                out_error = "--color must be auto, truecolor, 256 or mono, not '"
                          + std::string( v ) + "'";
                return false;
            }
        } else if( name == "--config" ) {
            const char* v = NULL;
            if( !takeValue( v ) ) { out_error = "--config needs a file"; return false; }
            out.configPath = v;
        } else if( name == "--profile" ) {
            const char* v = NULL;
            if( !takeValue( v ) || !isKeyProfile( v ) ) {
                out_error = "--profile must be emacs or borland"
                          + ( v ? ", not '" + std::string( v ) + "'" : std::string() );
                return false;
            }
            out.profile = v;
        } else if( name == "--no-config" ) {
            out.noConfig = true;
        } else if( name == "--no-color" ) {
            out.colour = ColourChoice::Monochrome;
        } else if( name == "--check-monochrome" ) {
            out.checkMonochrome = true;
        } else if( name == "--journal" ) {
            out.journal = true;
            out.journalNamed = true;
        } else if( name == "--no-journal" ) {
            out.journal = false;
            out.journalNamed = true;
        } else if( !arg.empty() && arg[0] != '-' && out.image.empty() ) {
            out.image = arg;
        } else {
            out_error = "unknown option '" + arg + "'";
            return false;
        }
    }
    if( !out.tokenFile.empty() && !out.connect ) {
        out_error = "--token-file is for --connect";
        return false;
    }
    if( out.connect && out.noSession ) {
        out_error = "--connect and --no-session contradict each other";
        return false;
    }
    return true;
}


/** A key script from a file -- key-script.hpp says what one is. */
bool readKeyScript( const std::string& path, std::vector<ScriptStep>& out_steps,
                    std::string& out_error )
{
    std::ifstream in( path.c_str(), std::ios::binary );
    if( !in ) {
        out_error = "cannot open script '" + path + "'";
        return false;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return parseKeyScript( text.str(), path, out_steps, out_error );
}


void buildModel( Model& model, const Options& options, int width, int height )
{
    model.setGeometry( width, height );
    installDefaults( model );
    applyStockLayout( model, options.layout );

    if( options.welcome ) {
        model.openHelp( HelpBook::welcomeTopicId(), /* takeLargestTile */ true );
    }

    std::ostringstream status;
    status << "gen 0 \xc2\xb7 0 clauses \xc2\xb7 idle \xc2\xb7 no session \xc2\xb7 "
           << options.layout;
    model.setStatus( status.str() );
}


/**
 * Where lens.toml is looked for when no --config names one: the XDG base
 * directory, `$XDG_CONFIG_HOME/unify/lens.toml` -- `~/.config/unify/` when
 * that is not set -- and `%APPDATA%\unify\lens.toml` on Windows
 * (ARCHITECTURE.md section 7). Empty if neither variable gives a home.
 */
std::string defaultConfigPath()
{
#if defined( _WIN32 )
    if( const char* appData = std::getenv( "APPDATA" ) ) {
        if( *appData ) {
            return std::string( appData ) + "\\unify\\lens.toml";
        }
    }
    return std::string();
#else
    if( const char* xdg = std::getenv( "XDG_CONFIG_HOME" ) ) {
        if( *xdg ) {
            return std::string( xdg ) + "/unify/lens.toml";
        }
    }
    if( const char* home = std::getenv( "HOME" ) ) {
        if( *home ) {
            return std::string( home ) + "/.config/unify/lens.toml";
        }
    }
    return std::string();
#endif
}


/**
 * Read and apply the config this run uses, after installDefaults() -- so a
 * binding can name any module's command -- and rebuild the help, so the
 * generated key page shows the keys in effect.
 *
 * @return the problems, `path:line: what`. `out_fatal` is set for a named
 *     file that cannot be read at all; a missing DEFAULT file is no
 *     problem, since most people have none.
 */
std::vector<std::string> applyConfigFile( Model& model, const Options& options,
                                          bool interactive, bool& out_fatal )
{
    out_fatal = false;
    std::vector<std::string> problems;
    const auto profileOnly = [ & ]() {
        if( !options.profile.empty() ) {
            const std::string why =
                applyKeyProfile( options.profile, model.commands(), model.keymap() );
            if( !why.empty() ) {
                problems.push_back( why );
            }
            model.rebuildHelp();
        }
        return problems;
    };
    if( options.noConfig ) {
        return profileOnly();
    }
    const bool named = !options.configPath.empty();
    const std::string path = named ? options.configPath
                                   : ( interactive ? defaultConfigPath() : std::string() );
    if( path.empty() ) {
        return profileOnly();
    }

    std::ifstream in( path.c_str(), std::ios::binary );
    if( !in ) {
        if( named ) {
            problems.push_back( "cannot read the config file '" + path + "'" );
            out_fatal = true;
        }
        return profileOnly();
    }
    std::ostringstream text;
    text << in.rdbuf();

    const Config config = parseConfig( text.str(), path );
    problems = config.problems;
    const std::vector<std::string> applied =
        applyConfig( config, path, model.commands(), model.keymap(), options.profile );
    problems.insert( problems.end(), applied.begin(), applied.end() );
    model.rebuildHelp();
    return problems;
}


/** The history file this run uses, or empty for none. */
std::string historyPathFor( const Options& options, bool interactive )
{
    if( options.noHistory ) {
        return std::string();
    }
    if( options.historyNamed ) {
        return options.historyPath;
    }
    return interactive ? defaultHistoryPath() : std::string();
}


/**
 * Put the file's lines into the transcript's history, so Up recalls what
 * was typed last time -- here or in unify-run. A file that cannot be read
 * costs this session its recall and nothing else, so it is a message, not
 * a refusal to start.
 */
void loadHistory( Model& model, const std::string& path )
{
    Buffer* transcript = model.transcript();
    if( path.empty() || !transcript ) {
        return;
    }
    std::vector<std::string> lines;
    std::string error;
    if( !loadHistoryFile( path, lines, error ) ) {
        model.setMessage( error );
        return;
    }
    transcript->transcript.history = lines;
    transcript->transcript.historyIndex = lines.size();
}


/** Write the history back. Returns an error string, or empty. */
std::string saveHistory( const Model& model, const std::string& path )
{
    const Buffer* transcript = model.transcript();
    if( path.empty() || !transcript ) {
        return std::string();
    }
    std::string error;
    if( !saveHistoryFile( path, transcript->transcript.history, error ) ) {
        return "cannot save history: " + error;
    }
    return std::string();
}


/** One `--trace=model` record: what a user would perceive right now. */
std::string traceLine( const Model& model, const std::string& what )
{
    std::ostringstream os;
    os << what;
    while( os.str().size() < 14 ) { os << ' '; }

    const Buffer* focused = model.focusedBuffer();
    os << " focus=" << ( focused ? focused->title : std::string( "-" ) );

    bool valid = false;
    const ScrollView scroll = model.observeFocusedScroll( valid );
    if( valid ) {
        os << " line=" << scroll.cursorLine
           << " top=" << scroll.topLine
           << " row=" << scroll.cursorScreenRow()
           << " rows=" << scroll.viewportRows
           << " of=" << scroll.totalLines;
    }
    os << " tiles=" << model.layout().tileCount();
    if( !model.message().empty() ) {
        os << " msg=\"" << model.message() << "\"";
    }
    return os.str();
}


/** Lens's own engine, or the daemon's. */
std::string startSession( SessionBridge& bridge, const Options& options )
{
    if( !options.connect ) {
        return bridge.start();
    }
    std::string token;
    if( !options.tokenFile.empty() ) {
        std::ifstream in( options.tokenFile.c_str(), std::ios::binary );
        if( !in ) {
            return "cannot read the token file '" + options.tokenFile + "'";
        }
        std::getline( in, token );
        while( !token.empty() && ( token.back() == '\r' || token.back() == ' '
                                   || token.back() == '\t' ) ) {
            token.pop_back();
        }
        if( token.empty() ) {
            return "the token file '" + options.tokenFile + "' has no token in its first line";
        }
    } else if( const char* fromEnvironment = std::getenv( "UNIFY_LENSD_TOKEN" ) ) {
        token = fromEnvironment;
    }
    return bridge.connect( options.connectHost, options.connectPort, token );
}


/**
 * The user left with `d`: the journal of this session, and only that, goes.
 *
 * On destruction, and declared before the bridge -- so when the session is
 * gone and will not write the file again.
 */
class JournalDiscard {
public:
    ~JournalDiscard()
    {
        if( !m_path.empty() ) {
            std::remove( m_path.c_str() );
        }
    }
    void noteQuit( const Model& model )
    {
        if( model.quitting() && model.discardingJournal() ) {
            m_path = model.image().journal;
        }
    }
private:
    std::string m_path;
};


int runScript( const Options& options )
{
    /*
     * Headless. A geometry is required rather than guessed: the whole point
     * of this mode is that its output is reproducible, and inheriting
     * whatever terminal happened to be attached would make a golden depend
     * on the window it was recorded in.
     */
    if( options.width <= 0 || options.height <= 0 ) {
        std::fprintf( stderr, "unify-lens: --script requires --geometry\n" );
        return 2;
    }

    if( options.width < Model::kMinWidth || options.height < Model::kMinHeight ) {
        std::fprintf( stderr, "%s\n",
            Model::tooSmallMessage( options.width, options.height ).c_str() );
        return 1;
    }

    Model model;
    buildModel( model, options, options.width, options.height );
    {
        bool fatal = false;
        const std::vector<std::string> problems =
            applyConfigFile( model, options, false, fatal );
        for( const std::string& problem : problems ) {
            std::fprintf( stderr, "unify-lens: %s\n", problem.c_str() );
        }
        if( fatal ) {
            return 2;
        }
    }
    const std::string historyPath = historyPathFor( options, false );
    loadHistory( model, historyPath );

    JournalDiscard discard;   /* before the bridge, so it acts after it */
    SessionBridge bridge;
    if( options.session ) {
        const std::string error = startSession( bridge, options );
        if( !error.empty() ) {
            std::fprintf( stderr, "unify-lens: %s\n", error.c_str() );
            return 2;
        }
        model.setCapabilities( bridge.capabilities() );
    }

    /*
     * Everything the script does, then everything the engine has to say
     * about it, before the next step. A golden screen has to be a function
     * of the script rather than of how fast this machine is.
     */
    bool lost = false;
    const auto settle = [ & ]() {
        if( !options.session || lost ) {
            return;
        }
        /*
         * Until nothing more is asked: an event can ask for something
         * (a WorldChanged asks for a listing, a paged listing for its next
         * page), and the screen is only a function of the script once the
         * answers to THOSE have landed too.
         */
        for( int round = 0; round < 64; ++round ) {
            if( !bridge.settle() ) {
                /* A daemon that went away: the screen would be a function
                 * of when, so the run says so and fails. */
                std::fprintf( stderr, "unify-lens: the engine at %s:%u stopped answering\n",
                              options.connectHost.c_str(),
                              (unsigned) options.connectPort );
                lost = true;
                return;
            }
            const std::size_t delivered = bridge.deliver( model );
            const std::vector<CommandRequest> asked = model.takeRequests();
            if( asked.empty() && delivered == 0 ) {
                break;
            }
            dispatchRequests( model, asked, [ & ]( const CommandRequest& r ) { bridge.issue( model, r ); } );
        }
    };
    settle();   /* the first listing setCapabilities() asked for */
    if( options.session ) {
        const std::vector<CommandRequest> start =
            model.beginImageSession( options.image, options.journal );
        for( std::size_t i = 0; i < start.size(); ++i ) {
            bridge.issue( model, start[i] );
        }
        settle();
    }

    /* The layout name was validated in main() before anything was built. */
    std::vector<ScriptStep> script;
    std::string error;
    if( !readKeyScript( options.scriptPath, script, error ) ) {
        std::fprintf( stderr, "unify-lens: %s\n", error.c_str() );
        return 2;
    }

    const auto emitTrace = [ & ]( const std::string& what ) {
        if( options.trace == "model" ) {
            std::printf( "%s\n", traceLine( model, what ).c_str() );
        } else if( options.trace == "screen" ) {
            std::printf( "--- %s\n%s", what.c_str(),
                         view( model ).toText().c_str() );
        }
    };
    emitTrace( "<start>" );

    /*
     * G8.4: every frame, not just the last -- a menu opened and closed
     * again, a dialog answered, never reach the final screen.
     */
    bool colourAloneSeen = false;
    const auto checkMonochrome = [ & ]( const std::string& what ) {
        if( !options.checkMonochrome || colourAloneSeen ) {
            return;
        }
        const CellGrid grid = view( model );
        int x = 0;
        int y = 0;
        if( !findColourAlone( grid, x, y ) ) {
            return;
        }
        std::string text;
        const Attr attr = grid.at( x, y ).attr;
        for( int c = x; c < grid.width() && grid.at( c, y ).attr == attr; ++c ) {
            if( grid.at( c, y ).ch != 0 ) {
                text += encodeUtf8( grid.at( c, y ).ch );
            }
        }
        std::fprintf( stderr,
            "unify-lens: after %s, colour alone says something at row %d,"
            " column %d: \"%s\" -- give it bold, reverse or underline too\n",
            what.c_str(), y + 1, x + 1, text.c_str() );
        colourAloneSeen = true;
    };
    checkMonochrome( "<start>" );

    for( std::size_t i = 0; i < script.size(); ++i ) {
        const ScriptStep& step = script[i];

        if( step.kind == ScriptStep::Kind::Resize ) {
            if( step.width < Model::kMinWidth
                || step.height < Model::kMinHeight ) {
                std::fprintf( stderr, "%s\n",
                    Model::tooSmallMessage( step.width, step.height ).c_str() );
                return 1;
            }
            Event event;
            event.kind = Event::Kind::Resize;
            event.width = step.width;
            event.height = step.height;
            ( void ) fold( model, event );
            {
                std::ostringstream what;
                what << "resize " << step.width << "x" << step.height;
                emitTrace( what.str() );
                checkMonochrome( what.str() );
            }
            continue;
        }

        for( std::size_t k = 0; k < step.keys.size(); ++k ) {
            Event event;
            event.kind = Event::Kind::Key;
            event.key = step.keys[k];

            const std::vector<CommandRequest> requests = fold( model, event );
            dispatchRequests( model, requests, [ & ]( const CommandRequest& r ) { bridge.issue( model, r ); } );
            if( !requests.empty() || model.hasRequests() ) {
                settle();
            }
            emitTrace( step.keys[k].toString() );
            checkMonochrome( step.keys[k].toString() );
        }
        if( model.quitting() ) {
            break;
        }
    }
    discard.noteQuit( model );

    settle();
    checkMonochrome( "the script" );

    {
        const std::string historyError = saveHistory( model, historyPath );
        if( !historyError.empty() ) {
            std::fprintf( stderr, "unify-lens: %s\n", historyError.c_str() );
            return 1;
        }
    }

    const int status = ( lost || colourAloneSeen ) ? 1 : 0;
    if( !options.trace.empty() ) {
        return status;   /* you asked for the film, not the frame */
    }

    const CellGrid grid = view( model );
    std::fputs( grid.toText().c_str(), stdout );
    return status;
}


#if defined( LENS_HAVE_TERM )
int runInteractive( const Options& options )
{
    std::string error;
    std::unique_ptr<ITerminal> terminal = makeTerminal( options.colour, error );
    if( !terminal ) {
        std::fprintf( stderr, "%s\n", error.c_str() );
        return 2;
    }

    TerminalCapabilities caps = terminal->capabilities();
    int width = options.width > 0 ? options.width : caps.width;
    int height = options.height > 0 ? options.height : caps.height;

    /*
     * ACCEPTANCE.md G1.4: below the minimum lens exits with the pinned
     * message and a non-zero status. It does NOT render something
     * illegible and hope, and it does not silently pick a different layout.
     */
    if( width < Model::kMinWidth || height < Model::kMinHeight ) {
        std::fprintf( stderr, "%s\n",
            Model::tooSmallMessage( width, height ).c_str() );
        return 1;
    }

    Model model;
    buildModel( model, options, width, height );
    {
        /* A config with a typo costs the line with the typo, not the
         * session: lens starts, and the status line says what was wrong. */
        bool fatal = false;
        const std::vector<std::string> problems =
            applyConfigFile( model, options, true, fatal );
        if( !problems.empty() ) {
            std::ostringstream said;
            said << problems.front();
            if( problems.size() > 1 ) {
                said << " (and " << ( problems.size() - 1 ) << " more)";
            }
            model.setMessage( said.str() );
        }
    }
    const std::string historyPath = historyPathFor( options, true );
    loadHistory( model, historyPath );

    /*
     * Saved on every way out of the loop, and reported only once the
     * terminal is back to normal -- a message printed while the alternate
     * screen is up is a message nobody sees.
     */
    const auto finish = [ & ]( int status ) {
        const std::string historyError = saveHistory( model, historyPath );
        terminal.reset();
        if( !historyError.empty() ) {
            std::fprintf( stderr, "unify-lens: %s\n", historyError.c_str() );
        }
        return status;
    };

    JournalDiscard discard;   /* before the bridge, so it acts after it */
    SessionBridge bridge;
    if( options.session ) {
        const std::string sessionError = startSession( bridge, options );
        if( !sessionError.empty() ) {
            std::fprintf( stderr, "unify-lens: %s\n", sessionError.c_str() );
            return 2;
        }
        model.setCapabilities( bridge.capabilities() );
        /* G4.13: the journal first -- a session may have left one -- then
         * the image named on the command line. */
        const std::vector<CommandRequest> start =
            model.beginImageSession( options.image, options.journal );
        for( std::size_t i = 0; i < start.size(); ++i ) {
            bridge.issue( model, start[i] );
        }
    } else if( !options.image.empty() ) {
        model.setMessage( "no engine (--no-session): " + options.image + " not loaded" );
    }

    for( ;; ) {
        /*
         * Session events first, then the terminal. The UI thread NEVER
         * blocks on the session -- it drains whatever has arrived and
         * carries on, which is the rule the whole boundary was shaped
         * around.
         */
        ( void ) bridge.deliver( model );
        /* What those events asked for -- see Model::takeRequests(). */
        dispatchRequests( model, model.takeRequests(), [ & ]( const CommandRequest& r ) { bridge.issue( model, r ); } );

        terminal->draw( view( model ) );

        const TerminalEvent te = terminal->poll( 50 );
        if( te.kind == TerminalEvent::Kind::Closed ) {
            break;
        }

        Event event;
        if( te.kind == TerminalEvent::Kind::Key ) {
            event.kind = Event::Kind::Key;
            event.key = te.key;
        } else if( te.kind == TerminalEvent::Kind::Resize ) {
            if( te.width < Model::kMinWidth || te.height < Model::kMinHeight ) {
                const int status = finish( 1 );
                std::fprintf( stderr, "%s\n",
                    Model::tooSmallMessage( te.width, te.height ).c_str() );
                return status;
            }
            event.kind = Event::Kind::Resize;
            event.width = te.width;
            event.height = te.height;
        } else {
            continue;
        }

        dispatchRequests( model, fold( model, event ), [ & ]( const CommandRequest& r ) { bridge.issue( model, r ); } );

        if( model.quitting() ) {
            break;
        }
    }
    discard.noteQuit( model );

    return finish( 0 );
}
#endif

} // namespace

int main( int argc, char** argv )
{
    Options options;
    std::string error;

    if( !parseArgs( argc, argv, options, error ) ) {
        std::fprintf( stderr, "unify-lens: %s\n", error.c_str() );
        printUsage( stderr );
        return 2;
    }

    if( options.help ) {
        printUsage( stdout );
        return 0;
    }

    {
        /* Reject an unknown layout before anything else happens. */
        Model probe;
        if( !applyStockLayout( probe, options.layout ) ) {
            std::fprintf( stderr, "unify-lens: no such layout '%s'\n",
                          options.layout.c_str() );
            printUsage( stderr );
            return 2;
        }
    }

    if( !options.specPath.empty() ) {
        return runSpec( options.specPath, std::cout );
    }

    if( !options.scriptPath.empty() ) {
        return runScript( options );
    }

    /*
     * Interactively an engine is the point, so it is the default; under
     * --script it is opt-in, so a shell golden stays a test of the shell.
     */
    {
        bool sessionOff = false;
        bool welcomeOff = false;
        for( int i = 1; i < argc; ++i ) {
            const std::string arg = argv[i];
            if( arg == "--no-session" ) { sessionOff = true; }
            if( arg == "--no-welcome" ) { welcomeOff = true; }
        }
        if( !options.session ) { options.session = !sessionOff; }
        if( !options.welcome ) { options.welcome = !welcomeOff; }
        if( !options.journalNamed ) { options.journal = true; }
    }

#if defined( LENS_HAVE_TERM )
    return runInteractive( options );
#else
    std::fprintf( stderr,
        "unify-lens: built without a terminal backend "
        "(-DLENS_BUILD_TERM=OFF).\n"
        "  Only --script is available in this build.\n" );
    return 2;
#endif
}
