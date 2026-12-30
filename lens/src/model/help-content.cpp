/**
 * @file help-content.cpp
 */

#include "help-content.hpp"
#include "../modreg/help.hpp"
#include "../modreg/profile.hpp"

#include <sstream>

namespace lens {

namespace {

void add( std::vector<HelpTopic>& topics, const char* id, const char* title,
          const std::vector<std::string>& lines )
{
    HelpTopic topic;
    topic.id = id;
    topic.title = title;
    topic.lines = lines;
    topics.push_back( topic );
}

} // namespace

HelpBook::HelpBook( const CommandTable& commands, const Keymap& keymap,
                    const std::vector<HelpTopic>& extra )
{
    addBuiltinTopics();
    m_topics.insert( m_topics.end(), extra.begin(), extra.end() );
    /* Written in the stock keys; shown in the ones in effect. Not the page
     * on rebinding, whose keys are examples of what to write in a file. */
    for( HelpTopic& topic : m_topics ) {
        if( topic.id == "config" ) {
            continue;
        }
        for( std::string& line : topic.lines ) {
            line = keymap.respell( line );
        }
    }
    addGeneratedTopics( commands, keymap );
    addProfileTopic( commands );
    addLanguageTopics();
}


void HelpBook::addLanguageTopics()
{
    /*
     * Generated at build time by tools/help-extract.cpp from unify/SPEC.md
     * and unify/LANGUAGE.md. Not written here: see that file for why lens
     * extracts the language reference rather than restating it.
     */
    static const std::vector<HelpTopic> kLanguage = {
#include "language-help.inc"
    };
    m_topics.insert( m_topics.end(), kLanguage.begin(), kLanguage.end() );
}


void HelpBook::addBuiltinTopics()
{
    add( m_topics, "first-steps", "First steps", {
        "unify-lens -- a place to keep a Unify world open and work inside it.",
        "",
        "THE KEYS THAT MATTER",
        "",
        "  F1          help on whatever has focus. You are here.",
        "  F10         the menu bar.  M-<letter> opens one menu.",
        "  M-x         every command there is, searchable.",
        "",
        "  Tab         move to the next tile     S-Tab   the previous one",
        "  C-x 0       close this tile           C-x 1   make it the only one",
        "  C-x 2       split it top/bottom       C-x 3   split it left/right",
        "",
        "  C-x C-c     leave lens.",
        "",
        "TRY SOMETHING",
        "",
        "Move to the Transcript with Tab, and type at the ?- prompt:",
        "",
        "    colour( red );        define a fact  (note the semicolon)",
        "    colour( $x )          ask a question -- $x is a variable",
        "",
        "The answer appears under what you typed. Up and Down walk back",
        "through what you have typed before.",
        "",
        "WHERE TO GO NEXT",
        "",
        "  [[tutorial]]         a first session, step by step",
        "  [[tiling]]           the windows: splitting, closing, folding",
        "  [[keys]]             every command and its key",
        "  [[panels]]           what each kind of tile shows",
        "",
        "Close this tile with C-x 0 when you are done with it. F1 brings it",
        "back.",
    } );

    add( m_topics, "tutorial", "A first session", {
        "Five minutes, from an empty world to a question answered.",
        "",
        "1. FIND THE PROMPT",
        "",
        "   Press Tab until the Transcript tile has the highlighted border.",
        "   It shows `?-` and a cursor.",
        "",
        "2. TEACH IT SOMETHING",
        "",
        "   Type, pressing Enter after each line:",
        "",
        "       colour( red );",
        "       colour( green );",
        "",
        "   Each line ends in a semicolon, which is how Unify knows you are",
        "   stating a fact rather than asking a question. lens answers",
        "   `-- defined colour/1`: one predicate named colour, taking one",
        "   argument.",
        "",
        "3. ASK A QUESTION",
        "",
        "       colour( $x )",
        "",
        "   No semicolon this time. `$x` is a variable, so this asks: what",
        "   are the colours? You get both answers and a count:",
        "",
        "       $x = red",
        "       $x = green",
        "       -- 2 solutions",
        "",
        "4. ASK A NARROWER ONE",
        "",
        "       colour( blue )",
        "",
        "   No variable, so this is a yes/no question -- and the answer is",
        "   `-- no solutions`, because nothing said blue was a colour.",
        "",
        "5. WRITE A RULE",
        "",
        "       warm( $c ) { colour( $c ); $c = red; }",
        "",
        "   A rule holds when everything inside the braces holds. Ask",
        "   `warm( $c )` and you get red alone.",
        "",
        "6. CHANGE IT",
        "",
        "   Press Tab until the Catalogue, on the left, has the highlighted",
        "   border, and move down to warm/1: its text appears in Source, on",
        "   the right. Enter takes you there. Change red to green and press",
        "   F3: that is the rule now. Esc goes back to the list.",
        "",
        "That is the whole idea: state facts, write rules over them, ask",
        "questions. The language itself is documented in unify/LANGUAGE.md.",
        "",
        "See [[first-steps]] for the keys, [[panels]] for what else is on",
        "screen.",
    } );

    add( m_topics, "getting-started", "Getting started", {
        "unify-lens is a text-mode environment for Unify: a place to keep a",
        "world open and work inside it, rather than a program you invoke.",
        "",
        "Everything on screen is a tile. There are no overlapping windows and",
        "no floating palettes; even dialogs are tiles, which is why they can",
        "never land off-screen or clip at 80x24. The one exception is the",
        "menu bar's drop-downs, which open over the tiles and close again.",
        "",
        "  F1     help on whatever has focus -- you are here",
        "  F10    the menu bar  (Left/Right, Enter, Esc; or M-<letter>)",
        "  M-x    every command, with its description and binding",
        "  C-x 0  close this tile",
        "",
        "See [[first-steps]] for the keys worth knowing on day one,",
        "[[tutorial]] for a guided first session, [[tiling]] for the window",
        "manager, [[keys]] for every binding, [[panels]] for what each",
        "tile shows, and [[platform]] for terminals, Windows and colour.",
    } );

    add( m_topics, "tiling", "Tiles and splits", {
        "A binary tree of splits with fractional weights: non-overlapping,",
        "resizable, and always covering the tile area exactly.",
        "",
        "  C-x 2   split above/below",
        "  C-x 3   split side by side",
        "  C-x 0   close the focused tile",
        "  C-x 1   maximise -- discards the others, like Emacs",
        "  M-x window.zoom   the same view, but it keeps the others:",
        "          again brings them back",
        "  Tab     next tile        S-Tab  previous tile",
        "  C-x o   next tile, also from the Source editor and from a line",
        "          begun in the Transcript, where Tab completes a name",
        "",
        "Tiles and buffers are decoupled: any panel can be shown in any tile,",
        "and the same buffer can be open in two tiles at once.",
        "",
        "When the terminal is too small to hold every tile at a readable",
        "size, the least recently focused ones fold into one-line stubs",
        "rather than being drawn too small to read. The tile you are working",
        "in is the last to fold. Nothing is lost: growing the terminal back",
        "restores exactly the arrangement you had, because folding is a",
        "property of how the screen was solved and never of the layout",
        "itself.",
        "",
        "Below 80x24 lens stops rather than drawing something illegible.",
        "",
        "See [[keys]] and [[getting-started]].",
    } );

    add( m_topics, "panels", "The panels", {
        "Each tile shows a panel. None of them is privileged in the code --",
        "the shell knows about tiles, not about what is in them.",
        "",
        "  Transcript    the REPL: goals, results, program output",
        "  Catalogue     module -> (name, arity) -> clause count",
        "  Source        the selected definition, to read and to edit",
        "  Diagnostics   parse and runtime errors, navigable to source",
        "  Solutions     the current query's bindings, one row per solution",
        "  Inspector     one binding as an expandable term tree",
        "  Trace         goal stack, breakpoints, step controls",
        "  Image         the current image, and save/load/insert",
        "  Queries       every query in flight or retained",
        "  Help          this",
        "",
        "Some are still to come; a tile showing placeholder text says",
        "which gate brings it. See [[transcript]] for the one you type into,",
        "[[catalogue]], [[solutions]], [[inspector]], [[diagnostics]],",
        "[[source]], [[image]], [[debugging]], and",
        "[[getting-started]].",
    } );

    add( m_topics, "quitting", "Leaving lens", {
        "C-x C-c leaves. With changes that are not saved it asks first:",
        "",
        "  y            leave. If a journal is kept -- it is, unless lens was",
        "               started with --no-journal -- the next start offers",
        "               the changes again; see [[image.journal]].",
        "  d            leave, and delete that journal: the changes are gone.",
        "               Only offered when there is a journal.",
        "  n, Esc, C-g  stay.",
        "",
        "C-x C-c again, while it asks, is y.",
        "",
        "An edit in the Source panel that F3 has not sent is in no journal,",
        "and is lost by leaving. The dialog names it.",
        "",
        "With an engine in another process the world stays there, so only",
        "such an edit is asked about. See [[remote]] and [[image.save]].",
    } );

    add( m_topics, "config", "Rebinding keys: lens.toml", {
        "Every key lens binds -- its own, the panels', and any module's --",
        "can be bound to something else in a file, lens.toml:",
        "",
        "  Linux, macOS   $XDG_CONFIG_HOME/unify/lens.toml",
        "                 (~/.config/unify/lens.toml if that is not set)",
        "  Windows        %APPDATA%\\unify\\lens.toml",
        "",
        "or the file named with --config FILE. --no-config reads none.",
        "",
        "  # a comment",
        "  [keys]",
        "  \"C-c t\" = \"window.split-rows\"",
        "  F6 = \"view.catalogue\"",
        "  \"F2\" = \"\"",
        "",
        "A key is spelled as help and the hint line print it; the value is",
        "a command's name, as M-x lists them. A binding replaces what the",
        "key ran before, and adds a key for the command rather than taking",
        "its old one away. An empty value unbinds the key.",
        "",
        "  profile = \"borland\"",
        "",
        "before any [table] starts from Turbo Pascal's window keys instead",
        "of the usual ones; what [keys] says still wins. See [[borland]].",
        "--profile NAME on the command line overrides it.",
        "",
        "A mistake costs its own line and nothing else: lens starts, and",
        "the status line names the file and the line. The generated page",
        "[[keys]] shows the bindings in effect.",
    } );

    add( m_topics, "remote", "A remote engine", {
        "lens can use an engine in another process, even on another",
        "machine: unify-lensd serves one, and lens connects to it.",
        "",
        "  unify-lensd                        listens on 127.0.0.1:7411",
        "  unify-lens --connect 127.0.0.1:7411",
        "",
        "Everything works as with lens's own engine. The status line ends",
        "in remote:<host> rather than local.",
        "",
        "PATHS ARE THE DAEMON'S",
        "",
        "An image you save or load, a file you insert, the journal: each",
        "path is on the machine unify-lensd runs on, relative to the",
        "directory it was started in -- not where lens is. The Image panel",
        "says \"paths are on remote:<host>\". To move an image between",
        "machines, copy it there (scp); lens does not carry files across.",
        "",
        "The world is the daemon's too. Quitting lens leaves it there, and",
        "the next unify-lens --connect finds it as it was.",
        "",
        "WHEN THE ENGINE CANNOT BE REACHED",
        "",
        "If the connection goes -- the daemon stopped, the network failed",
        "-- the transcript says \"lost the engine\" and the status line",
        "says degraded. lens goes on: you can type, read, scroll. What you",
        "ask of the engine meanwhile waits, and is sent when it is back;",
        "lens tries again every moment until it is.",
        "",
        "How it comes back decides what you see:",
        "",
        "  the same session   nothing was missed: everything said meanwhile",
        "                     arrives, and a query goes on where it was.",
        "  the same session,  the daemon no longer had all it said",
        "  but too late       meanwhile. The query that was running is",
        "                     ended -- F5 runs it again -- and the catalogue",
        "                     is listed afresh.",
        "  a new daemon       it was restarted: nothing of the old one is",
        "                     there -- no world, no queries, no breakpoints.",
        "                     The query is ended, undo forgets the old world,",
        "                     and lens starts its image again: if the old",
        "                     daemon left a journal, you are asked whether to",
        "                     recover it (see [[image.journal]]), and then",
        "                     the image it had is loaded.",
        "",
        "SECURITY",
        "",
        "Whoever reaches unify-lensd can define clauses, and a clause can",
        "read any file the daemon can. So it listens on loopback unless told",
        "otherwise, and any other address needs a token: the first line of",
        "a file given to both programs with --token-file, or the variable",
        "UNIFY_LENSD_TOKEN. TLS is not implemented -- the token and all else",
        "cross the network unencrypted -- so the supported way to reach an",
        "engine on another machine is an SSH tunnel:",
        "",
        "  ssh -N -L 7411:127.0.0.1:7411 HOST",
        "  unify-lens --connect 127.0.0.1:7411",
        "",
        "See [[image]] and [[image.journal]].",
    } );

    add( m_topics, "platform", "Platforms and terminals", {
        "lens runs on Linux, macOS and Windows, in any terminal that",
        "speaks the usual escape sequences, and draws the same screen on",
        "each: the same characters in the same places.",
        "",
        "WINDOWS",
        "",
        "Windows Terminal, PowerShell and cmd are the supported path. lens",
        "switches the console to virtual terminal processing as it starts;",
        "a console too old to have it (before Windows 10 1809) is told so",
        "in one line.",
        "",
        "Git Bash is the exception. Its window, mintty, is not a Windows",
        "console, and a console program started there gets none -- so lens",
        "says so in one line and stops, rather than drawing a broken",
        "screen. The ways round it:",
        "",
        "  winpty unify-lens   runs lens in a console of its own",
        "  unify-run -i        the plain REPL, which needs no console",
        "",
        "or open Git Bash as a Windows Terminal profile: there it runs in",
        "a real console, and lens works as anywhere else.",
        "",
        "COLOUR",
        "",
        "lens draws in one of three tiers: truecolour, 256 colours, or",
        "monochrome -- bold, reverse and underline, and no hue. It picks",
        "one from the terminal (COLORTERM and TERM; on Windows, the",
        "console), and NO_COLOR, set to anything, means monochrome.",
        "",
        "  --color=WHEN    truecolor, 256, mono, or auto (the default)",
        "  --no-color      the same as --color=mono",
        "",
        "Nothing lens shows depends on colour alone. A selection is",
        "reversed, the focused tile's border bold, an error underlined or",
        "named in words -- monochrome loses hue, never meaning.",
        "",
        "SIZE",
        "",
        "lens needs at least 80x24. In a smaller window it says so and",
        "stops. See [[tiling]].",
    } );

}


void HelpBook::addProfileTopic( const CommandTable& commands )
{
    /* Generated from the profile's own table, as the key page is. */
    HelpTopic topic;
    topic.id = "borland";
    topic.title = "The Borland keys";
    topic.lines = {
        "For hands that learnt Turbo Pascal: `profile = \"borland\"` as the",
        "first line of lens.toml, or --profile borland on the command line.",
        "It changes these keys and leaves the rest as they are:",
        "",
    };
    std::vector<std::string> gone;
    for( const ProfileBinding& b : keyProfileBindings( "borland" ) ) {
        const std::string keys = b.keys;
        const Command* command = commands.find( b.command );
        if( std::string( b.command ).empty() ) {
            bool begins = false;   /* C-k does something still: it begins C-k b */
            for( const ProfileBinding& other : keyProfileBindings( "borland" ) ) {
                begins = begins || std::string( other.keys ).compare( 0, keys.size() + 1, keys + " " ) == 0;
            }
            if( !begins ) { gone.push_back( keys ); }
        } else if( command ) {
            topic.lines.push_back( "  " + keys + std::string( keys.size() < 8 ? 8 - keys.size() : 1, ' ' )
                                   + command->title() );
        }
    }
    std::string without;
    for( const std::string& keys : gone ) {
        without += ( without.empty() ? "" : ", " ) + keys;
    }
    const std::vector<std::string> rest = {
        "",
        "M- is Alt, C- is Ctrl and S- is Shift. Each tile shows the number",
        "that Alt finds it by. " + without + " do nothing.",
        "",
        "Ctrl may stay down for the second key: C-k C-b is C-k b. The keys",
        "that edit are for the Source panel; [[editing]] says what they do.",
        "",
        "Zoom keeps the other tiles: the same key brings them back, and the",
        "next-tile key leafs through them one at a time.",
        "",
        "Some terminals keep keys for themselves -- Alt with a digit often",
        "changes their tab, and F10 or Shift-F10 opens a menu. Turn that off",
        "in the terminal, or bind another key in lens.toml: see [[config]].",
        "",
        "See [[keys]] for every binding in effect, and [[tiling]].",
    };
    topic.lines.insert( topic.lines.end(), rest.begin(), rest.end() );
    m_topics.push_back( topic );
}


void HelpBook::addGeneratedTopics( const CommandTable& commands,
                                   const Keymap& keymap )
{
    /*
     * The keymap page is generated from the live table on every construction,
     * which is what makes UI.md section 5.3's claim -- "so it cannot disagree
     * with the bindings" -- structurally true rather than a promise.
     */
    const std::string page = generateKeymapPage( commands, keymap );

    HelpTopic topic;
    topic.id = "keys";
    topic.title = "Keys and commands";

    std::istringstream in( page );
    std::string line;
    while( std::getline( in, line ) ) {
        topic.lines.push_back( line );
    }
    topic.lines.push_back( "Any key can be rebound: see [[config]]." );
    topic.lines.push_back( "See [[tiling]] and [[getting-started]]." );

    m_topics.push_back( topic );
}


const HelpTopic* HelpBook::topic( const std::string& id ) const
{
    for( std::size_t i = 0; i < m_topics.size(); ++i ) {
        if( m_topics[i].id == id ) {
            return &m_topics[i];
        }
    }
    return NULL;
}


std::vector<std::string> HelpBook::linksOn( const std::string& line )
{
    std::vector<std::string> links;
    std::string::size_type at = 0;

    for( ;; ) {
        const std::string::size_type open = line.find( "[[", at );
        if( open == std::string::npos ) { break; }
        const std::string::size_type close = line.find( "]]", open + 2 );
        if( close == std::string::npos ) { break; }

        links.push_back( line.substr( open + 2, close - open - 2 ) );
        at = close + 2;
    }
    return links;
}


std::string HelpBook::stripLinkMarkup( const std::string& line )
{
    std::string out;
    std::string::size_type at = 0;

    for( ;; ) {
        const std::string::size_type open = line.find( "[[", at );
        if( open == std::string::npos ) {
            out += line.substr( at );
            break;
        }
        const std::string::size_type close = line.find( "]]", open + 2 );
        if( close == std::string::npos ) {
            out += line.substr( at );
            break;
        }
        out += line.substr( at, open - at );
        out += line.substr( open + 2, close - open - 2 );
        at = close + 2;
    }
    return out;
}

} // namespace lens
