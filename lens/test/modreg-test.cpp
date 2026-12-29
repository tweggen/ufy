/**
 * @file modreg-test.cpp
 *
 * The command table, keymaps and the generated help surfaces -- the "H"
 * criterion of ACCEPTANCE.md G1.
 *
 * The criteria this discharges, in the gate's own words: "M-x lists every
 * registered command; the generated keymap page matches the live command
 * table (asserted, not eyeballed); a command registered without help text
 * fails the build"; and "the hint line is non-empty in every golden".
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/modreg/command.hpp"
#include "../src/modreg/config.hpp"
#include "../src/modreg/help.hpp"
#include "../src/modreg/keymap.hpp"

namespace {

using namespace unify_test;
using namespace lens;

/** A table with enough shape to exercise the generated surfaces. */
CommandTable sampleTable()
{
    CommandTable table;
    table.add( Command( "window.split-rows", "Split above/below",
                        "Divide the focused tile into two stacked tiles." ) );
    table.add( Command( "window.focus-next", "Next tile",
                        "Move focus to the next tile, wrapping at the end." ) );
    table.add( Command( "help.contextual", "Help",
                        "Open help on whatever currently has focus." ) );
    table.add( Command( "query.cancel", "Cancel query",
                        "Detach from the running query." ) );
    return table;
}

bool contains( const std::string& haystack, const std::string& needle )
{
    return haystack.find( needle ) != std::string::npos;
}

} // namespace

int main()
{
    Registry registry;

    // -- the command table -------------------------------------------------

    registry.add( "H a command with no help text is refused", []() {
        CommandTable table;

        const std::string problem =
            table.add( Command( "bad.command", "Bad", "" ) );
        UT_CHECK_MSG( !problem.empty(),
                      "a command with empty help text was accepted" );
        UT_CHECK_MSG( contains( problem, "help" ),
                      "the rejection should say what is missing, got: "
                          << problem );
        UT_CHECK_EQ( table.size(), std::size_t( 0 ) );

        /* Whitespace is not help text either. */
        UT_CHECK( !table.add( Command( "bad.two", "Bad", "   \t " ) ).empty() );
        UT_CHECK_EQ( table.size(), std::size_t( 0 ) );
    } );

    registry.add( "H a command with no title or id is refused", []() {
        CommandTable table;
        UT_CHECK( !table.add( Command( "", "Title", "Help." ) ).empty() );
        UT_CHECK( !table.add( Command( "an.id", "", "Help." ) ).empty() );
        UT_CHECK_EQ( table.size(), std::size_t( 0 ) );
    } );

    registry.add( "a duplicate command id is refused", []() {
        CommandTable table;
        UT_CHECK( table.add( Command( "a.b", "A B", "Does a b." ) ).empty() );
        const std::string problem =
            table.add( Command( "a.b", "Other", "Different help." ) );
        UT_CHECK_MSG( !problem.empty(), "a duplicate id was accepted" );
        UT_CHECK_EQ( table.size(), std::size_t( 1 ) );
    } );

    registry.add( "commands are found by id and keep registration order", []() {
        const CommandTable table = sampleTable();
        UT_CHECK_EQ( table.size(), std::size_t( 4 ) );
        UT_CHECK( table.find( "help.contextual" ) != NULL );
        UT_CHECK( table.find( "no.such.command" ) == NULL );
        UT_CHECK_EQ( table.all()[0].id(), std::string( "window.split-rows" ) );
        UT_CHECK_EQ( table.all()[3].id(), std::string( "query.cancel" ) );
    } );

    // -- keys --------------------------------------------------------------

    registry.add( "keys round-trip through their printed form", []() {
        const char* spellings[] = {
            "a", "C-x", "M-x", "F1", "F12", "Tab", "S-Tab", "Esc",
            "C-M-a", "PageDown", "Enter"
        };
        for ( const char* spelling : spellings ) {
            Key key;
            UT_CHECK_MSG( Key::parse( spelling, key ),
                          "could not parse key '" << spelling << "'" );
            UT_CHECK_MSG( key.toString() == spelling,
                          "'" << spelling << "' printed back as '"
                              << key.toString() << "'" );
        }

        Key unused;
        UT_CHECK( !Key::parse( "", unused ) );
        UT_CHECK( !Key::parse( "Nonsense", unused ) );
    } );

    registry.add( "key sequences round-trip", []() {
        KeySeq seq;
        UT_CHECK( parseKeySeq( "C-x 2", seq ) );
        UT_CHECK_EQ( seq.size(), std::size_t( 2 ) );
        UT_CHECK_EQ( toString( seq ), std::string( "C-x 2" ) );

        UT_CHECK( parseKeySeq( "C-x C-c", seq ) );
        UT_CHECK_EQ( toString( seq ), std::string( "C-x C-c" ) );
    } );

    // -- the keymap --------------------------------------------------------

    registry.add( "a binding that is a prefix of another is refused", []() {
        Keymap map;
        KeySeq chord;
        KeySeq prefix;
        UT_CHECK( parseKeySeq( "C-x 2", chord ) );
        UT_CHECK( parseKeySeq( "C-x", prefix ) );

        UT_CHECK( map.bind( chord, "window.split-rows" ).empty() );

        /*
         * The ambiguity that matters: with both bound, the input loop would
         * have to decide on seeing C-x whether to fire or wait, and either
         * choice is wrong half the time. Refusing here turns a subtle input
         * bug into a startup message.
         */
        const std::string problem = map.bind( prefix, "something.else" );
        UT_CHECK_MSG( !problem.empty(),
                      "binding a prefix of an existing chord was accepted" );
        UT_CHECK_MSG( contains( problem, "prefix" ),
                      "the rejection should explain the conflict, got: "
                          << problem );

        /* And the other direction: extending an existing single-key binding. */
        Keymap other;
        UT_CHECK( other.bind( prefix, "a.command" ).empty() );
        UT_CHECK( !other.bind( chord, "b.command" ).empty() );
    } );

    registry.add( "rebinding the same sequence twice is refused", []() {
        Keymap map;
        KeySeq seq;
        UT_CHECK( parseKeySeq( "F5", seq ) );
        UT_CHECK( map.bind( seq, "query.run" ).empty() );
        UT_CHECK( !map.bind( seq, "query.other" ).empty() );
        UT_CHECK_EQ( map.lookup( seq ), std::string( "query.run" ) );
    } );

    registry.add( "prefixes are recognised so a chord can be read", []() {
        Keymap map;
        KeySeq chord;
        UT_CHECK( parseKeySeq( "C-x 2", chord ) );
        UT_CHECK( map.bind( chord, "window.split-rows" ).empty() );

        KeySeq partial;
        partial.push_back( chord[0] );
        UT_CHECK_MSG( map.isPrefix( partial ),
                      "C-x must read as a prefix while C-x 2 is bound" );
        UT_CHECK_MSG( map.lookup( partial ).empty(),
                      "a bare prefix must not resolve to a command" );
        UT_CHECK_MSG( !map.isPrefix( chord ),
                      "a complete binding is not a prefix of itself" );
    } );

    /* The shell's own. The panels bind theirs as modules -- F2, F3, Tab and
     * the rest; shell-test checks the assembled map (G9). */
    registry.add( "the default keymap binds the tiling commands of UI.md", []() {
        const Keymap map = defaultKeymap();

        struct Expected { const char* keys; const char* command; };
        const Expected expected[] = {
            { "C-x 2", "window.split-rows" },
            { "C-x 3", "window.split-columns" },
            { "C-x 0", "window.close" },
            { "C-x 1", "window.maximise" },
            { "C-x o", "window.focus-next" },
            { "S-Tab", "window.focus-prev" },
            { "F1",    "help.contextual" },
            { "F10",   "menu.open" },
            { "M-x",   "command.palette" },
            { "M-f",   "menu.file" },
            { "M-w",   "menu.world" },
            { "M-n",   "menu.window" },   /* World has the W */
            { "M-h",   "menu.help" },
        };
        for ( const Expected& e : expected ) {
            KeySeq seq;
            UT_CHECK( parseKeySeq( e.keys, seq ) );
            UT_CHECK_MSG( map.lookup( seq ) == e.command,
                          "'" << e.keys << "' should run " << e.command
                              << ", got '" << map.lookup( seq ) << "'" );
        }
    } );

    // -- generated help ----------------------------------------------------

    registry.add( "H the generated keymap page matches the live table", []() {
        const CommandTable table = sampleTable();

        Keymap map;
        KeySeq seq;
        UT_CHECK( parseKeySeq( "C-x 2", seq ) );
        UT_CHECK( map.bind( seq, "window.split-rows" ).empty() );
        UT_CHECK( parseKeySeq( "Tab", seq ) );
        UT_CHECK( map.bind( seq, "window.focus-next" ).empty() );
        UT_CHECK( parseKeySeq( "F1", seq ) );
        UT_CHECK( map.bind( seq, "help.contextual" ).empty() );
        /* query.cancel is deliberately left unbound. */

        const std::string page = generateKeymapPage( table, map );

        /*
         * Asserted, not eyeballed. Every command in the table appears, with
         * its help text, and with the binding the KEYMAP reports -- so a
         * page that fell behind a rebinding fails here rather than misleading
         * a user.
         */
        for ( const Command& command : table.all() ) {
            UT_CHECK_MSG( contains( page, command.id() ),
                          "command '" << command.id()
                              << "' is missing from the generated keymap page" );
            UT_CHECK_MSG( contains( page, command.help() ),
                          "the help text of '" << command.id()
                              << "' is missing from the generated page" );

            const KeySeq binding = map.bindingFor( command.id() );
            if ( binding.empty() ) {
                continue;
            }
            UT_CHECK_MSG( contains( page, toString( binding ) ),
                          "the binding " << toString( binding ) << " of '"
                              << command.id() << "' is missing from the page" );
        }

        UT_CHECK_MSG( contains( page, "(unbound)" ),
                      "an unbound command must be shown as unbound rather than "
                      "omitted -- discovering a command exists must not require "
                      "it to have a key" );
    } );

    registry.add( "H the hint line is never blank while commands are bound",
                  []() {
        const CommandTable table = sampleTable();
        Keymap map;
        KeySeq seq;
        UT_CHECK( parseKeySeq( "F1", seq ) );
        UT_CHECK( map.bind( seq, "help.contextual" ).empty() );

        const std::vector<Hint> hints = functionKeyHints( table, map );
        UT_CHECK_MSG( hints.size() == 1,
                      "expected one function-key hint, got " << hints.size() );
        UT_CHECK_EQ( hints[0].key, std::string( "F1" ) );
        UT_CHECK_EQ( hints[0].title, std::string( "Help" ) );

        const std::string line = renderHintLine( hints, 80 );
        UT_CHECK_EQ( (int) line.size(), 80 );
        UT_CHECK_MSG( contains( line, "F1 Help" ),
                      "the hint line should read 'F1 Help', got: '"
                          << line << "'" );
        UT_CHECK_MSG( line.find_first_not_of( ' ' ) != std::string::npos,
                      "the hint line is blank" );
    } );

    registry.add( "H the hint line is exactly the requested width", []() {
        const CommandTable table = sampleTable();
        Keymap map;
        KeySeq seq;
        for ( const char* k : { "F1", "F2", "F3", "F4" } ) {
            UT_CHECK( parseKeySeq( k, seq ) );
            map.bind( seq, "help.contextual" );
        }

        const std::vector<Hint> hints = functionKeyHints( table, map );
        for ( int width : { 10, 20, 40, 80, 120 } ) {
            const std::string line = renderHintLine( hints, width );
            UT_CHECK_MSG( (int) line.size() == width,
                          "at width " << width << " the hint line was "
                              << line.size() << " columns" );
        }
        UT_CHECK( renderHintLine( hints, 0 ).empty() );
    } );

    registry.add( "H a binding to an unregistered command is visible, not silent",
                  []() {
        CommandTable table;
        Keymap map;
        KeySeq seq;
        UT_CHECK( parseKeySeq( "F7", seq ) );
        UT_CHECK( map.bind( seq, "typo.in.the.config" ).empty() );

        const std::vector<Hint> hints = functionKeyHints( table, map );
        UT_CHECK_MSG( hints.size() == 1,
                      "a binding to an unknown command should still produce a "
                      "hint, so a config typo is visible rather than silently "
                      "doing nothing" );
        UT_CHECK_MSG( contains( hints[0].title, "not registered" ),
                      "the hint should say the command is unknown, got: "
                          << hints[0].title );
    } );

    registry.add( "an empty table generates a page that says so", []() {
        const CommandTable table;
        const Keymap map;
        const std::string page = generateKeymapPage( table, map );
        UT_CHECK( !page.empty() );
        UT_CHECK( contains( page, "no commands" ) );
    } );

    // -- modified function keys, key profiles ------------------------------

    registry.add( "a function key held with Alt, Ctrl or Shift is read from its escape", []() {
        const struct { const char* input; const char* key; } kGood[] = {
            { "\x1B[1;3R",  "M-F3" },     /* xterm: F1 to F4 */
            { "\x1B[1;2P",  "S-F1" },
            { "\x1B[13;3~", "M-F3" },     /* kitty, and older terminals */
            { "\x1B[20;5~", "C-F9" },
            { "\x1B[17;2~", "S-F6" },
            { "\x1B[15;5~", "C-F5" },
            { "\x1B[24;8~", "C-M-S-F12" },
        };
        for ( const auto& c : kGood ) {
            Key key;
            UT_CHECK_MSG( functionKeyFromEscape( c.input, key ), c.key << " was not read" );
            UT_CHECK_EQ( key.toString(), std::string( c.key ) );
            Key again;
            UT_CHECK( Key::parse( c.key, again ) );
            UT_CHECK_MSG( again == key, c.key << " does not read back as itself" );
        }
        for ( const char* bad : { "", "\x1B", "\x1B[15~", "\x1BOR", "\x1B[1;1R", "\x1B[1;9R",
                                  "\x1B[2;3R", "\x1B[16;3~", "\x1B[1;5D", "\x1B[;3R", "\x1B[1;R",
                                  "\x1B[1;3;3R", "\x1B[999999999999;3~", "\x1Bx" } ) {
            Key key;
            UT_CHECK_MSG( !functionKeyFromEscape( bad, key ),
                          "'" << ( *bad ? bad + 1 : bad ) << "' was read as " << key.toString() );
        }
    } );

    registry.add( "respell: a text names the keys in effect, and only keys", []() {
        Keymap map;
        const auto bind = [ &map ]( const char* keys, const char* command ) {
            KeySeq seq;
            UT_CHECK( parseKeySeq( keys, seq ) );
            map.unbind( seq );
            if ( *command ) { UT_CHECK_EQ( map.bind( seq, command ), std::string() ); }
        };
        bind( "F1", "help" );
        bind( "F5", "run" );
        bind( "C-z", "edit.undo" );
        bind( "C-x C-z", "world.undo" );
        bind( "C-x 0", "close" );
        bind( "M-x", "command.palette" );
        bind( "Tab", "complete" );
        const std::string text = "F5 runs; C-x 0 closes; M-x run; Tab moves";
        UT_CHECK_EQ( map.respell( text ), text );      /* nothing is stock */
        map.markStock();
        UT_CHECK_EQ( map.respell( text ), text );      /* nothing changed */

        bind( "C-F9", "run" );
        bind( "F5", "zoom" );
        bind( "C-x 0", "" );
        bind( "M-F3", "close" );
        bind( "C-z", "" );
        bind( "Tab", "" );
        UT_CHECK_EQ( map.respell( text ), std::string( "C-F9 runs; M-F3 closes; M-x run; Tab moves" ) );

        /* The longer key is not the shorter one inside it, nor F5 in F50. */
        UT_CHECK_EQ( map.respell( "C-x C-z" ), std::string( "C-x C-z" ) );
        UT_CHECK_EQ( map.respell( "F50 /tmp/F5 F5-x xF5 \"F5\"" ),
                     std::string( "F50 /tmp/F5 F5-x xF5 \"F5\"" ) );
        UT_CHECK_EQ( map.respell( "(F5), F5." ), std::string( "(C-F9), C-F9." ) );

        /* A command with no key left is run by name. */
        UT_CHECK_EQ( map.respell( "C-z undoes" ), std::string( "M-x edit.undo undoes" ) );

        /* The next column stays where it was, or two spaces on. */
        UT_CHECK_EQ( map.respell( "  F5      run it" ), std::string( "  C-F9    run it" ) );
        UT_CHECK_EQ( map.respell( "  C-x 0   close" ), std::string( "  M-F3    close" ) );
        UT_CHECK_EQ( map.respell( "  F5  run it" ), std::string( "  C-F9  run it" ) );
    } );

    registry.add( "lens.toml: the profile goes under [keys], and mistakes are named", []() {
        CommandTable table;
        for ( const char* id : { "window.zoom", "window.close", "window.focus-next", "app.quit",
                                 "command.palette", "transcript.rerun" } ) {
            table.add( Command( id, id, "help" ) );
        }
        const auto at = []( const Keymap& map, const char* keys ) {
            KeySeq seq;
            UT_CHECK( parseKeySeq( keys, seq ) );
            return map.lookup( seq );
        };

        Keymap map = defaultKeymap();
        std::vector<std::string> problems = applyConfig(
            parseConfig( "profile = \"borland\"\n[keys]\nF6 = \"window.zoom\"\n", "t" ),
            "t", table, map );
        UT_CHECK_MSG( problems.empty(), problems[0] );
        UT_CHECK_EQ( at( map, "F5" ), std::string( "window.zoom" ) );
        UT_CHECK_EQ( at( map, "F6" ), std::string( "window.zoom" ) );       /* the user's */
        UT_CHECK_EQ( at( map, "M-F3" ), std::string( "window.close" ) );
        UT_CHECK_EQ( at( map, "M-x" ), std::string( "app.quit" ) );
        UT_CHECK_EQ( at( map, "S-F1" ), std::string( "command.palette" ) );
        UT_CHECK_EQ( at( map, "C-x C-c" ), std::string() );
        UT_CHECK_EQ( at( map, "C-x 2" ), std::string( "window.split-rows" ) );
        UT_CHECK_EQ( at( map, "S-F9" ), std::string() );   /* tests.run is not there */

        /* The command line's profile wins over the file's. */
        map = defaultKeymap();
        problems = applyConfig( parseConfig( "profile = \"borland\"\n", "t" ), "t", table, map,
                                "emacs" );
        UT_CHECK( problems.empty() );
        UT_CHECK_EQ( at( map, "M-x" ), std::string( "command.palette" ) );

        map = defaultKeymap();
        problems = applyConfig(
            parseConfig( "profile = \"wordstar\"\ncolour = \"blue\"\n", "t" ), "t", table, map );
        UT_CHECK_EQ( problems.size(), (std::size_t) 2 );
        UT_CHECK( contains( problems[0], "t:1:" ) && contains( problems[0], "wordstar" )
                  && contains( problems[0], "borland" ) );
        UT_CHECK( contains( problems[1], "t:2:" ) && contains( problems[1], "colour" ) );
        UT_CHECK( map.bindings() == defaultKeymap().bindings() );
    } );

    // -- lens.toml (G9.2) --------------------------------------------------

    registry.add( "G9.2 lens.toml: tables, quoted and bare keys, comments", []() {
        const Config c = parseConfig(
            "# a comment\n"
            "\n"
            "[keys]\n"
            "\"C-x 2\" = \"window.focus-next\"   # trailing comment\n"
            "F6 = \"window.split-rows\"\n"
            "  \"F2\" = \"\"\n"
            "\"q\\\"uote\" = \"a \\\\ b\"\n",
            "lens.toml" );
        UT_CHECK_MSG( c.problems.empty(), "problems: " << ( c.problems.empty() ? "" : c.problems[0] ) );
        UT_CHECK_EQ( c.entries.size(), (std::size_t) 4 );
        UT_CHECK_EQ( c.entries[0].table, std::string( "keys" ) );
        UT_CHECK_EQ( c.entries[0].key, std::string( "C-x 2" ) );
        UT_CHECK_EQ( c.entries[0].value, std::string( "window.focus-next" ) );
        UT_CHECK_EQ( c.entries[0].line, 4 );
        UT_CHECK_EQ( c.entries[1].key, std::string( "F6" ) );
        UT_CHECK_EQ( c.entries[2].value, std::string() );
        UT_CHECK_EQ( c.entries[3].key, std::string( "q\"uote" ) );
        UT_CHECK_EQ( c.entries[3].value, std::string( "a \\ b" ) );
    } );

    registry.add( "G9.2 lens.toml: every unreadable line is named, and the rest still read", []() {
        const Config c = parseConfig(
            "[keys\n"                       /* 1 */
            "F1 = window.split-rows\n"      /* 2: unquoted value */
            "\"F3 = \"x\"\n"             /* 3: the key's string runs on */
            "F4 \"x\"\n"                  /* 4: no = */
            "F5 = \"x\" junk\n"           /* 5: after the value */
            "[keys]\n"
            "F6 = \"window.split-rows\"\n", /* 7: fine */
            "cfg" );
        UT_CHECK_EQ( c.problems.size(), (std::size_t) 5 );
        UT_CHECK( contains( c.problems[0], "cfg:1:" ) );
        UT_CHECK( contains( c.problems[1], "cfg:2:" ) );
        UT_CHECK( contains( c.problems[1], "quoted string" ) );
        UT_CHECK( contains( c.problems[4], "cfg:5:" ) );
        UT_CHECK_EQ( c.entries.size(), (std::size_t) 1 );   /* line 7 */
        UT_CHECK_EQ( c.entries[0].line, 7 );
    } );

    registry.add( "G9.2 lens.toml rebinds, adds, unbinds -- and says what it could not", []() {
        const CommandTable table = sampleTable();
        Keymap map;
        KeySeq f1, f2, f6, cx, cx2;
        parseKeySeq( "F1", f1 );
        parseKeySeq( "F2", f2 );
        parseKeySeq( "F6", f6 );
        parseKeySeq( "C-x", cx );
        parseKeySeq( "C-x 2", cx2 );
        map.bind( f1, "help.contextual" );
        map.bind( f2, "query.cancel" );
        map.bind( cx2, "window.split-rows" );

        const Config c = parseConfig(
            "[keys]\n"
            "F1 = \"window.focus-next\"\n"      /* rebind */
            "F6 = \"help.contextual\"\n"        /* add a key for a command */
            "F2 = \"\"\n"                       /* unbind */
            "F7 = \"no.such.command\"\n"        /* refused: no command */
            "\"C-x\" = \"help.contextual\"\n" /* refused: prefix of C-x 2 */
            "\"Hyper-q\" = \"help.contextual\"\n" /* refused: no such key */
            "[colours]\n"
            "accent = \"cyan\"\n",                 /* refused: no such table */
            "lens.toml" );
        UT_CHECK( c.problems.empty() );
        const std::vector<std::string> problems = applyConfig( c, "lens.toml", table, map );

        UT_CHECK_EQ( map.lookup( f1 ), std::string( "window.focus-next" ) );
        UT_CHECK_EQ( map.lookup( f6 ), std::string( "help.contextual" ) );
        UT_CHECK_EQ( map.lookup( f2 ), std::string() );
        UT_CHECK_EQ( map.lookup( cx2 ), std::string( "window.split-rows" ) );
        UT_CHECK( !map.isPrefix( f6 ) );

        UT_CHECK_EQ( problems.size(), (std::size_t) 4 );
        UT_CHECK( contains( problems[0], "lens.toml:5:" ) && contains( problems[0], "no.such.command" ) );
        UT_CHECK( contains( problems[1], "lens.toml:6:" ) && contains( problems[1], "prefix" ) );
        UT_CHECK( contains( problems[2], "lens.toml:7:" ) && contains( problems[2], "Hyper-q" ) );
        UT_CHECK( contains( problems[3], "lens.toml:9:" ) && contains( problems[3], "[colours]" ) );
    } );

    return registry.run( "lens command table and help (G1 H)" ) == 0 ? 0 : 1;
}
