/**
 * @file completion-test.cpp
 *
 * Gate G3.6, part 3: completion offers catalogue predicates, builtins and
 * in-scope variables.
 *
 * Two halves. completeAt() on its own, over the cases that decide what a
 * name and a scope ARE -- a clause's end, a string, a comment -- since
 * those are where completion offers the wrong thing. Then Tab in the Source
 * panel, which is what a user presses: what it inserts, what it says, that
 * it is one undo step, and that it moves focus everywhere else. And Tab at
 * the transcript's prompt, which behaves as bash's does (2026-12-29).
 * `lens-session` repeats the builtin case against the real engine, whose
 * describe() is the source the criterion names.
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/model/layouts.hpp"
#include "../src/model/completion.hpp"
#include "../src/model/rule-text.hpp"
#include "../src/model/model.hpp"

#include <string>
#include <vector>

namespace {

using namespace unify_test;
using namespace lens;

us::PredicateKey key( const char* name, std::uint32_t arity )
{
    us::PredicateKey k;
    k.name = name;
    k.arity = arity;
    return k;
}

const std::vector<us::PredicateKey> kPredicates = {
    key( "colour", 1 ), key( "count", 3 ), key( "colour", 2 ),
    key( "print", 1 ), key( "colour", 1 ),   // a repeat, as two sources give
};

/** Complete at the `|` in `marked`, which is taken out first. */
Completion at( const std::string& marked )
{
    const std::size_t bar = marked.find( '|' );
    UT_CHECK_MSG( bar != std::string::npos, "the test's text has no |" );
    std::string text = marked;
    text.erase( bar, 1 );
    return completeAt( text, bar, kPredicates );
}

std::vector<std::string> varsAt( const std::string& marked )
{
    const std::size_t bar = marked.find( '|' );
    std::string text = marked;
    text.erase( bar, 1 );
    return variablesInScope( text, bar );
}

std::string join( const std::vector<std::string>& v )
{
    std::string out;
    for ( std::size_t i = 0; i < v.size(); ++i ) { out += ( i ? " " : "" ) + v[i]; }
    return out;
}

// -- the Source panel --------------------------------------------------------

Model makeModel()
{
    Model model;
    model.setGeometry( 120, 40 );
    installDefaults( model );
    applyStockLayout( model, "browse" );
    model.rebuildHelp();
    return model;
}

void press( Model& model, const char* keys )
{
    KeySeq seq;
    if ( !parseKeySeq( keys, seq ) ) {
        UT_FAIL( "bad key sequence in the test: " << keys );
    }
    for ( const Key& k : seq ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = k;
        ( void ) fold( model, event );
    }
}

void typeText( Model& model, const std::string& text )
{
    for ( char c : text ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = Key::character( (char32_t) (unsigned char) c );
        ( void ) fold( model, event );
    }
}

PanelKind focusedKind( const Model& model )
{
    const Buffer* b = model.focusedBuffer();
    UT_CHECK( b != nullptr );
    return b ? b->kind : PanelKind::Transcript;
}

void focus( Model& model, PanelKind kind )
{
    for ( int i = 0; i < 16; ++i ) {
        if ( focusedKind( model ) == kind ) { return; }
        press( model, "C-x o" );
    }
    UT_FAIL( "the layout has no such panel" );
}

us::CatalogueEntry entry( const char* name, std::uint32_t arity,
                          us::Origin::Kind kind )
{
    us::CatalogueEntry e;
    e.key = key( name, arity );
    e.origin.kind = kind;
    e.clauseCount = 1;
    return e;
}

/**
 * A model with a world -- colour/1, colour/2, count/3 from a module, one
 * synthesized helper, and `print/1` that only describe() mentions -- and a
 * definition in the Source panel, focused, with the point at the end.
 */
Model editing( const std::string& text,
               const std::vector<us::CatalogueEntry>& more = {},
               int width = 120 )
{
    Model model = makeModel();
    model.setGeometry( width, 40 );

    us::Capabilities caps;               // no coreName: no listing is asked for
    caps.builtins.push_back( key( "print", 1 ) );
    model.setCapabilities( caps );

    us::Listing listing;
    listing.entries = {
        entry( "colour", 1, us::Origin::Kind::Module ),
        entry( "colour", 2, us::Origin::Kind::Module ),
        entry( "count", 3, us::Origin::Kind::Module ),
        entry( "__fe__1", 2, us::Origin::Kind::Synthesized ),
    };
    listing.entries.insert( listing.entries.end(), more.begin(), more.end() );
    us::Event event;
    event.body = listing;
    model.foldSession( event );

    SourceDefinition& d = model.sourceDefinition();
    d.set = true;
    d.key = key( "p", 1 );
    d.editor.setText( text );
    d.baseline = text;
    model.setSourceShows( Model::SourceShows::Definition );
    focus( model, PanelKind::Source );
    press( model, "C-End" );
    return model;
}

std::string sourceText( const Model& model )
{
    return model.sourceDefinition().editor.text();
}

/** The same world, with `text` typed at the transcript's prompt. */
Model prompting( const std::string& text,
                 const std::vector<us::CatalogueEntry>& more = {},
                 int width = 120 )
{
    Model model = editing( "p( $x );", more, width );
    focus( model, PanelKind::Transcript );
    typeText( model, text );
    return model;
}

const TranscriptState& transcriptOf( const Model& model )
{
    const Buffer* b = model.transcript();
    UT_CHECK( b != nullptr );
    return b->transcript;
}

std::string promptText( const Model& model )
{
    const TranscriptState& t = transcriptOf( model );
    return t.input.substr( 0, t.cursor ) + "|" + t.input.substr( t.cursor );
}

/** The transcript's lines from `from` on, one per line. */
std::string linesFrom( const Model& model, std::size_t from )
{
    std::string out;
    const TranscriptState& t = transcriptOf( model );
    for ( std::size_t i = from; i < t.entries.size(); ++i ) {
        out += t.entries[i].text + "\n";
    }
    return out;
}

} // namespace

int main()
{
    Registry registry;

    // -- what a name is ---------------------------------------------------------

    registry.add( "G3.6 a name completes from the predicates, each name once", []() {
        const Completion c = at( "p( $x ) { col|" );
        UT_CHECK( c.kind == Completion::Kind::Predicate );
        UT_CHECK_EQ( c.prefix, std::string( "col" ) );
        UT_CHECK_EQ( c.begin, std::size_t( 10 ) );
        UT_CHECK_EQ( join( c.candidates ), std::string( "colour" ) );
        UT_CHECK_EQ( c.common, std::string( "colour" ) );
        /* Shown with every arity: colour/1 and colour/2 are two predicates. */
        UT_CHECK_EQ( join( c.shown ), std::string( "colour/1 colour/2" ) );
    } );

    registry.add( "G3.6 several candidates share the longest common prefix", []() {
        const Completion c = at( "c|" );
        UT_CHECK_EQ( join( c.candidates ), std::string( "colour count" ) );
        UT_CHECK_EQ( c.common, std::string( "co" ) );
        UT_CHECK_EQ( join( c.shown ), std::string( "colour/1 colour/2 count/3" ) );

        const Completion none = at( "zz|" );
        UT_CHECK( none.kind == Completion::Kind::Predicate );
        UT_CHECK( none.candidates.empty() );
        UT_CHECK_EQ( none.common, std::string( "zz" ) );
    } );

    registry.add( "G3.6 only a name is completed: not a number, not mid-word, "
                  "not nothing", []() {
        UT_CHECK( at( "p( |" ).kind == Completion::Kind::Nothing );
        UT_CHECK( at( "|" ).kind == Completion::Kind::Nothing );
        UT_CHECK( at( "p( 12|" ).kind == Completion::Kind::Nothing );
        UT_CHECK( at( "p( co|l" ).kind == Completion::Kind::Nothing );
        UT_CHECK( !at( "p( co|l" ).why.empty() );
        /* A digit inside a name is a name; `_` may start one. */
        UT_CHECK( at( "p( c0|" ).kind == Completion::Kind::Predicate );
        UT_CHECK_EQ( at( "p( _c|" ).prefix, std::string( "_c" ) );
        /* At the end of the text and before punctuation alike. */
        UT_CHECK_EQ( at( "p( co| )" ).common, std::string( "co" ) );
    } );

    // -- strings and comments -------------------------------------------------------

    registry.add( "G3.6 nothing is completed inside a string or a comment", []() {
        const char* const inside[] = {
            "p( \"co|",                // an unterminated string
            "p( \"x\" ) { q( \"co|\" ); }",
            "p( \"say \\\"co|",        // an escaped quote does not end it
            "// co|",
            "p; // co|\nq;",
            "/* co|",
            "/* a\n co| */",
        };
        for ( const char* m : inside ) {
            const Completion c = at( m );
            UT_CHECK_MSG( c.kind == Completion::Kind::Nothing && !c.why.empty(),
                          "completed inside: " << m );
        }
        const char* const outside[] = {
            "p( \"x\", co|",           // after a closed string
            "p( \"\\\\\", co|",        // a string ending in an escaped backslash
            "// x\nco|",               // a line comment ends with its line
            "/* x */ co|",
            "p( \"/*\" ) { co|",       // a comment opener inside a string
        };
        for ( const char* m : outside ) {
            UT_CHECK_MSG( at( m ).kind == Completion::Kind::Predicate,
                          "did not complete: " << m );
        }
    } );

    // -- variables in scope ---------------------------------------------------------

    registry.add( "G3.6 a $name completes from the variables of its clause", []() {
        const Completion c = at( "p( $xs, $y ) { q( $xs ); $x|" );
        UT_CHECK( c.kind == Completion::Kind::Variable );
        UT_CHECK_EQ( c.prefix, std::string( "$x" ) );
        UT_CHECK_EQ( join( c.candidates ), std::string( "$xs" ) );
        UT_CHECK_EQ( join( c.shown ), std::string( "$xs" ) );
        /* `$` alone offers them all. */
        UT_CHECK_EQ( join( at( "p( $xs, $y ) { q( $|" ).candidates ),
                     std::string( "$xs $y" ) );
    } );

    registry.add( "G3.6 a clause's variables are its own: `;` and `}` end one", []() {
        UT_CHECK_EQ( join( varsAt( "p( $apple );\nq( $ant ) { r( $a|" ) ),
                     std::string( "$ant" ) );
        UT_CHECK_EQ( join( varsAt( "p( $one ) { q( $one ); }\nr( $two ) { s( $|" ) ),
                     std::string( "$two" ) );
        /* Right after a clause's `;` is the next clause. */
        UT_CHECK_EQ( join( varsAt( "p( $a );| q( $b );" ) ), std::string( "$b" ) );
        /* After the point, up to the clause's end, is in scope too. */
        UT_CHECK_EQ( join( varsAt( "p( $x ) { q( $| ); r( $later ); }\ns( $next );" ) ),
                     std::string( "$later $x" ) );
        /* A `;` inside the body separates goals; it ends no clause. */
        UT_CHECK_EQ( join( varsAt( "p( $x ) { q( $x ); r( $| ); }" ) ),
                     std::string( "$x" ) );
        /* Nor do braces nested in a body, or a map's braces in a head. */
        UT_CHECK_EQ( join( varsAt( "p( $x ) { if( $x ) { q( $y ); } r( $| ); }" ) ),
                     std::string( "$x $y" ) );
        UT_CHECK_EQ( join( varsAt( "p( { k: $m } ) { q( $| ); }" ) ),
                     std::string( "$m" ) );
        /* Text half typed: a stray closer unbalances nothing after it. */
        UT_CHECK_EQ( join( varsAt( "p ) ( $a );\nq( $b ) { $|" ) ), std::string( "$b" ) );
        UT_CHECK_EQ( join( varsAt( "} p( $a );\nq( $b ) { $|" ) ), std::string( "$b" ) );
        /* A `query { }` block is a scope of its own. */
        UT_CHECK_EQ( join( varsAt( "query { p( $q ); }\nr( $r ) { $|" ) ),
                     std::string( "$r" ) );
    } );

    registry.add( "G3.6 a $name in a string or a comment is not a variable, "
                  "and their ; and } end nothing", []() {
        UT_CHECK_EQ( join( varsAt( "p( \"$fake\", $real ) { // $note\n /* $old */ q( $| ); }" ) ),
                     std::string( "$real" ) );
        UT_CHECK_EQ( join( varsAt( "p( $x ) { q( \"; } ;\" ); // ; }\n /* } */ r( $| ); }" ) ),
                     std::string( "$x" ) );
    } );

    registry.add( "G3.6 the name being typed is not offered back, but its other "
                  "occurrences are", []() {
        UT_CHECK( varsAt( "p( $abc|" ).empty() );
        UT_CHECK_EQ( join( varsAt( "p( $abc ) { q( $abc| ); }" ) ),
                     std::string( "$abc" ) );
        /* `$` alone is a name the parser accepts; nothing to offer, though. */
        UT_CHECK_EQ( join( varsAt( "p( $, $a ) { q( $ ); $|" ) ), std::string( "$a" ) );
        /* Each name once, however often it appears. */
        UT_CHECK_EQ( join( varsAt( "p( $b, $a, $b ) { q( $a, $b ); $|" ) ),
                     std::string( "$a $b" ) );
    } );

    // -- Tab in the Source panel -------------------------------------------------------

    registry.add( "G3.6 Tab in Source completes a catalogue predicate", []() {
        Model model = editing( "p( $x ) { col" );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p( $x ) { colour" ) );
        UT_CHECK( model.sourceDefinition().dirty );
        UT_CHECK( focusedKind( model ) == PanelKind::Source );
        /* The arities are what tell the user which colour this is. */
        UT_CHECK_MSG( model.message().find( "colour/1" ) != std::string::npos
                          && model.message().find( "colour/2" ) != std::string::npos,
                      "message: " << model.message() );
    } );

    registry.add( "G3.6 Tab in Source completes a builtin that describe() names", []() {
        Model model = editing( "p( $x ) { pr" );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p( $x ) { print" ) );
    } );

    registry.add( "G3.6 Tab in Source completes a variable in scope", []() {
        Model model = editing( "p( $total ) { q( $other );\n  r( $t" );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ),
                     std::string( "p( $total ) { q( $other );\n  r( $total" ) );
    } );

    registry.add( "G3.6 with several candidates Tab extends to what they share "
                  "and lists them", []() {
        Model model = editing( "p { c" );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { co" ) );
        UT_CHECK_MSG( model.message().find( "colour/1" ) != std::string::npos
                          && model.message().find( "count/3" ) != std::string::npos,
                      "message: " << model.message() );
        /* Again: nothing more is shared, so nothing changes but the list. */
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { co" ) );
        UT_CHECK( model.message().find( "count/3" ) != std::string::npos );
    } );

    registry.add( "G3.6 more candidates than the line holds: as many as fit, "
                  "and how many more", []() {
        static const char* const names[] = {
            "shade_aa", "shade_ab", "shade_ac", "shade_ad", "shade_ae", "shade_af",
            "shade_ag", "shade_ah", "shade_ai", "shade_aj", "shade_ak", "shade_al",
        };
        std::vector<us::CatalogueEntry> shades;
        for ( const char* n : names ) {
            shades.push_back( entry( n, 1, us::Origin::Kind::Module ) );
        }
        Model model = editing( "p { sh", shades, 60 );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { shade_a" ) );
        const std::string& m = model.message();
        UT_CHECK_MSG( m.size() <= 58, "longer than the line: " << m );
        UT_CHECK_MSG( m.find( "shade_aa/1" ) == 0, "message: " << m );
        /* 10 columns each, two between, and "  (+N more)": four fit. */
        UT_CHECK_MSG( m.find( "shade_ad/1  (+8 more)" ) != std::string::npos,
                      "message: " << m );

        /* The message line is the width less a column each side, and all
         * twelve take 142 columns: at 144 they fit, at 143 the last does not. */
        Model narrow = editing( "p { sh", shades, 143 );
        press( narrow, "Tab" );
        UT_CHECK_MSG( narrow.message().find( "shade_ak/1  (+1 more)" ) != std::string::npos,
                      "message: " << narrow.message() );
        Model wide = editing( "p { sh", shades, 144 );
        press( wide, "Tab" );
        UT_CHECK_MSG( wide.message().find( "more" ) == std::string::npos
                          && wide.message().find( "shade_al/1" ) != std::string::npos,
                      "message: " << wide.message() );
    } );

    registry.add( "G3.6 Tab offers no synthesized helper and says when nothing "
                  "matches", []() {
        Model model = editing( "p { __f" );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { __f" ) );
        UT_CHECK_MSG( model.message().find( "__f" ) != std::string::npos,
                      "message: " << model.message() );
        UT_CHECK( !model.sourceDefinition().dirty );
    } );

    registry.add( "G3.6 Tab inside a string changes nothing and says why", []() {
        Model model = editing( "p( \"col" );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p( \"col" ) );
        UT_CHECK( focusedKind( model ) == PanelKind::Source );
        UT_CHECK_MSG( model.message().find( "string" ) != std::string::npos,
                      "message: " << model.message() );
    } );

    registry.add( "G3.6 a completion is one undo step of its own", []() {
        Model model = editing( "p { " );
        typeText( model, "col" );
        press( model, "Tab" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { colour" ) );
        press( model, "C-z" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { col" ) );
        press( model, "C-z" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { " ) );
        press( model, "M-z M-z" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { colour" ) );
        /* Typing after it starts a burst of its own, too. */
        typeText( model, "(" );
        press( model, "C-z" );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { colour" ) );
    } );

    registry.add( "G3.6 Tab moves focus everywhere but the Source editor, and "
                  "C-x o from anywhere", []() {
        Model model = editing( "p { col" );
        press( model, "C-x o" );
        UT_CHECK( focusedKind( model ) != PanelKind::Source );
        /* Tab is focus-next outside Source: round the layout, back to it. */
        bool reached = false;
        for ( int i = 0; i < 16 && !reached; ++i ) {
            press( model, "Tab" );
            reached = focusedKind( model ) == PanelKind::Source;
        }
        UT_CHECK( reached );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { col" ) );

        /* On the policy selector Tab is not editing, so it moves focus. */
        press( model, "C-Home Up" );
        UT_CHECK( model.sourceDefinition().selectorFocused );
        press( model, "Tab" );
        UT_CHECK( focusedKind( model ) != PanelKind::Source );
        UT_CHECK_EQ( sourceText( model ), std::string( "p { col" ) );

        /* And S-Tab leaves the editor, the way back out without C-x o. */
        Model other = editing( "p { col" );
        press( other, "S-Tab" );
        UT_CHECK( focusedKind( other ) != PanelKind::Source );
    } );

    // -- Tab at the transcript's prompt: bash's rules ----------------------------------

    registry.add( "Tab at the prompt: one name fits, so it is written out, ready "
                  "for its arguments", []() {
        Model model = prompting( "cou" );
        press( model, "Tab" );
        UT_CHECK_EQ( promptText( model ), std::string( "count( |" ) );
        UT_CHECK( focusedKind( model ) == PanelKind::Transcript );
        UT_CHECK( transcriptOf( model ).entries.empty() );

        /* colour/1 and colour/2 are one name: nothing is left to choose. */
        Model both = prompting( "? col" );
        press( both, "Tab" );
        UT_CHECK_EQ( promptText( both ), std::string( "? colour( |" ) );

        /* Written out already: Tab still says so, by going on. */
        Model whole = prompting( "print" );
        press( whole, "Tab" );
        UT_CHECK_EQ( promptText( whole ), std::string( "print( |" ) );
    } );

    registry.add( "Tab at the prompt: a predicate without arguments gets (), a "
                  "variable a space", []() {
        Model go = prompting( "g", { entry( "go", 0, us::Origin::Kind::Module ) } );
        press( go, "Tab" );
        UT_CHECK_EQ( promptText( go ), std::string( "go()|" ) );

        Model var = prompting( "count( $total, $t" );
        press( var, "Tab" );
        UT_CHECK_EQ( promptText( var ), std::string( "count( $total, $total |" ) );
    } );

    registry.add( "Tab at the prompt before more text adds the name and nothing "
                  "after it", []() {
        Model model = prompting( "cou( $x )" );
        press( model, "Home Right Right Right Tab" );
        UT_CHECK_EQ( promptText( model ), std::string( "count|( $x )" ) );
    } );

    registry.add( "Tab at the prompt: several fit, so it goes as far as they agree; "
                  "twice more lists them", []() {
        Model model = prompting( "col", { entry( "colour_of", 2, us::Origin::Kind::Module ) } );
        press( model, "Tab" );
        UT_CHECK_EQ( promptText( model ), std::string( "colour|" ) );
        UT_CHECK( transcriptOf( model ).entries.empty() );
        UT_CHECK_MSG( model.message().find( "2 names" ) != std::string::npos,
                      "message: " << model.message() );

        /* Nothing to add: bash rings the bell here, lens says why. */
        press( model, "Tab" );
        UT_CHECK_EQ( promptText( model ), std::string( "colour|" ) );
        UT_CHECK( transcriptOf( model ).entries.empty() );
        UT_CHECK_MSG( model.message().find( "Tab again" ) != std::string::npos,
                      "message: " << model.message() );

        press( model, "Tab" );
        UT_CHECK_EQ( promptText( model ), std::string( "colour|" ) );
        const std::string listed = linesFrom( model, 0 );
        UT_CHECK_MSG( listed.find( "colour/1" ) != std::string::npos
                          && listed.find( "colour/2" ) != std::string::npos
                          && listed.find( "colour_of/2" ) != std::string::npos,
                      "listed: " << listed );
        /* Not input: PageUp has nothing here to run again. */
        for ( const TranscriptEntry& e : transcriptOf( model ).entries ) {
            UT_CHECK( e.kind == TranscriptEntry::Kind::Info );
        }
    } );

    registry.add( "Tab at the prompt: any key between two Tabs starts over", []() {
        Model model = prompting( "co" );
        press( model, "Tab Left Right Tab" );
        UT_CHECK( transcriptOf( model ).entries.empty() );
        press( model, "C-x o S-Tab Tab" );
        UT_CHECK( focusedKind( model ) == PanelKind::Transcript );
        UT_CHECK( transcriptOf( model ).entries.empty() );
        press( model, "Tab" );
        UT_CHECK( !transcriptOf( model ).entries.empty() );
    } );

    registry.add( "Tab at the prompt lists in columns, down and then across", []() {
        std::vector<us::CatalogueEntry> shades;
        for ( char c = 'a'; c <= 'z'; ++c ) {
            const std::string name = std::string( "shade_" ) + c;
            shades.push_back( entry( name.c_str(), 1, us::Origin::Kind::Module ) );
        }
        Model model = prompting( "shade_", shades );
        press( model, "Tab Tab" );
        const TranscriptState& t = transcriptOf( model );
        const int width = model.innerRectOf( model.layout().focused() ).w;
        /* 9 columns each and two between. */
        const std::size_t across = (std::size_t) width / 11;
        const std::size_t rows = ( 26 + across - 1 ) / across;
        UT_CHECK_EQ( t.entries.size(), rows );
        UT_CHECK( rows > 1 );
        UT_CHECK_EQ( t.entries[0].text.substr( 0, 9 ), std::string( "shade_a/1" ) );
        UT_CHECK_EQ( t.entries[1].text.substr( 0, 9 ), std::string( "shade_b/1" ) );
        for ( const TranscriptEntry& e : t.entries ) {
            UT_CHECK_MSG( (int) e.text.size() <= width, "too wide: " << e.text );
            UT_CHECK( e.text.empty() || e.text.back() != ' ' );
        }
    } );

    registry.add( "Tab at the prompt asks before it lists more than a hundred", []() {
        std::vector<us::CatalogueEntry> many;
        for ( int i = 0; i < 101; ++i ) {
            many.push_back( entry( ( "many_" + std::to_string( 1000 + i ) ).c_str(), 1,
                                   us::Origin::Kind::Module ) );
        }
        Model model = prompting( "many_1", many );
        /* many_10 and many_11: they agree on no more than was typed. */
        press( model, "Tab Tab" );
        UT_CHECK( transcriptOf( model ).entries.empty() );
        UT_CHECK_MSG( model.message().find( "101" ) != std::string::npos,
                      "message: " << model.message() );
        press( model, "n" );
        UT_CHECK( transcriptOf( model ).entries.empty() );
        UT_CHECK_EQ( promptText( model ), std::string( "many_1|" ) );
        press( model, "Tab Tab y" );
        UT_CHECK( !transcriptOf( model ).entries.empty() );
        UT_CHECK_EQ( promptText( model ), std::string( "many_1|" ) );
        /* Only the key right after the question answers it. */
        press( model, "Tab Tab Left Right y" );
        UT_CHECK_EQ( promptText( model ), std::string( "many_1y|" ) );
    } );

    registry.add( "Tab at the prompt where no name was begun offers every name", []() {
        Model model = prompting( "count( $n, " );
        press( model, "Tab" );
        UT_CHECK_EQ( promptText( model ), std::string( "count( $n, |" ) );
        UT_CHECK( transcriptOf( model ).entries.empty() );
        press( model, "Tab" );
        const std::string listed = linesFrom( model, 0 );
        UT_CHECK_MSG( listed.find( "$n" ) != std::string::npos
                          && listed.find( "colour/1" ) != std::string::npos
                          && listed.find( "print/1" ) != std::string::npos,
                      "listed: " << listed );
        /* As bash leaves out the files whose names begin with a dot. */
        UT_CHECK_MSG( listed.find( "__" ) == std::string::npos, "listed: " << listed );
    } );

    registry.add( "Tab at the prompt completes the language's own words too", []() {
        Model model = prompting( "forea" );
        press( model, "Tab" );
        UT_CHECK_EQ( promptText( model ), std::string( "foreach |" ) );
        Model call = prompting( "findal" );
        press( call, "Tab" );
        UT_CHECK_EQ( promptText( call ), std::string( "findall( |" ) );
    } );

    registry.add( "Tab at the prompt: nothing fits, or nothing to complete, and it "
                  "says so", []() {
        Model none = prompting( "zz" );
        press( none, "Tab Tab" );
        UT_CHECK_EQ( promptText( none ), std::string( "zz|" ) );
        UT_CHECK( transcriptOf( none ).entries.empty() );
        UT_CHECK_MSG( none.message().find( "zz" ) != std::string::npos,
                      "message: " << none.message() );

        Model quoted = prompting( "colour( \"co" );
        press( quoted, "Tab Tab" );
        UT_CHECK_EQ( promptText( quoted ), std::string( "colour( \"co|" ) );
        UT_CHECK( transcriptOf( quoted ).entries.empty() );
        UT_CHECK_MSG( quoted.message().find( "string" ) != std::string::npos,
                      "message: " << quoted.message() );
    } );

    registry.add( "Tab at an empty prompt still moves to the next tile", []() {
        Model model = prompting( "" );
        press( model, "Tab" );
        UT_CHECK( focusedKind( model ) != PanelKind::Transcript );
    } );

    registry.add( "renamedRule: heads and goals, and nothing that only looks like one", []() {
        const struct { const char* arity; const char* before; const char* after; } kCases[] = {
            { "1", "f( a );\nf( $x ) { f( $x ); }", "g( a );\ng( $x ) { g( $x ); }" },
            /* Another arity is another predicate. */
            { "1", "f( a );\nf( a, b );", "g( a );\nf( a, b );" },
            { "1", "h( $x ) { !f( $x ); ! f( $x ); $x != f; }",
                   "h( $x ) { !g( $x ); ! g( $x ); $x != f; }" },
            { "1", "h { if( f( a ) ) { f( b ); } f( c ); }",
                   "h { if( g( a ) ) { g( b ); } g( c ); }" },
            { "1", "h { for( $i = 0; f( $i ); $i = $i + 1 ) { f( $i ); } }",
                   "h { for( $i = 0; g( $i ); $i = $i + 1 ) { g( $i ); } }" },
            { "1", "h { foreach( $x : [ f( 1 ), b ] ) { f( $x ); } f( 2 ); }",
                   "h { foreach( $x : [ f( 1 ), b ] ) { g( $x ); } g( 2 ); }" },
            /* findall: its template is a term, its goal a goal. */
            { "1", "h { $a = findall( f( $x ), f( $x ) ); }",
                   "h { $a = findall( f( $x ), g( $x ) ); }" },
            { "1", "h { assert( f( a ) ); retract( f( b ) ); }",
                   "h { assert( g( a ) ); retract( g( b ) ); }" },
            /* Terms, atoms, strings, comments, maps, variables, longer names. */
            { "1", "h( f( a ) ) { p( f( a ) ); $x = f( a ); f( a ) = $x; }",
                   "h( f( a ) ) { p( f( a ) ); $x = f( a ); f( a ) = $x; }" },
            { "1", "h { print( \"f( a );\" ); /* f( a ); */ p( $f, ff, f_ ); } // f( a );",
                   "h { print( \"f( a );\" ); /* f( a ); */ p( $f, ff, f_ ); } // f( a );" },
            { "1", "h { $m = { a: f( 1 ) }; f( { b: f( 2 ) } ); }",
                   "h { $m = { a: f( 1 ) }; g( { b: f( 2 ) } ); }" },
            { "1", "f /* why */ ( \"a, b\" ) ;", "g /* why */ ( \"a, b\" ) ;" },
            { "1", "query { f( a ); } f( b );", "query { g( a ); } g( b );" },
            /* No arguments, no parentheses. */
            { "0", "f { f; !f; p( f ); $x = f; f == $x; }",
                   "g { g; !g; p( f ); $x = f; f == $x; }" },
            { "0", "f;\nf( a ) { if( f ) { f; } }", "g;\nf( a ) { if( g ) { g; } }" },
            /* Half typed: as far as it can be read. */
            { "1", "f( a ); f( ", "g( a ); f( " },
            { "1", "} ) f( a ); ]", "} ) f( a ); ]" },
        };
        for ( const auto& c : kCases ) {
            us::PredicateKey f;
            f.name = "f";
            f.arity = (std::uint32_t) ( c.arity[0] - '0' );
            const std::string got = renamedRule( c.before, f, "g" );
            UT_CHECK_MSG( got == c.after, "from " << c.before << "\n     got " << got
                                          << "\n    want " << c.after );
        }
    } );

    registry.add( "callsRule: a goal, not a head; isRuleName: the language's", []() {
        us::PredicateKey f;
        f.name = "f";
        f.arity = 1;
        UT_CHECK( callsRule( "h { f( a ); }", f ) );
        UT_CHECK( !callsRule( "f( a );", f ) );
        UT_CHECK( !callsRule( "h { f( a, b ); p( f( a ) ); }", f ) );
        for ( const char* good : { "a", "_a", "aB_9" } ) { UT_CHECK( isRuleName( good ) ); }
        for ( const char* bad : { "", "9a", "$a", "a b", "a-b", "a/1" } ) {
            UT_CHECK_MSG( !isRuleName( bad ), bad );
        }
    } );

    registry.add( "clauseHeads: what each clause defines, as source.new checks it", []() {
        const auto heads = []( const std::string& text ) {
            std::string out;
            for ( const us::PredicateKey& k : clauseHeads( text ) ) {
                out += ( out.empty() ? "" : " " ) + k.name + "/" + std::to_string( k.arity );
            }
            return out;
        };
        UT_CHECK_EQ( heads( "colour( red );\ncolour( green );" ),
                     std::string( "colour/1 colour/1" ) );
        UT_CHECK_EQ( heads( "warm( $c ) { colour( $c ); $c = red; }" ), std::string( "warm/1" ) );
        UT_CHECK_EQ( heads( "edge( a, f( b, c ), [ 1, 2 ] );" ), std::string( "edge/3" ) );
        UT_CHECK_EQ( heads( "say( \"a, b; c\" );" ), std::string( "say/1" ) );
        UT_CHECK_EQ( heads( "// note( x );\n/* old( y ); */ new( z );" ), std::string( "new/1" ) );
        UT_CHECK_EQ( heads( "go( );\nquery { go(); }\nstop;" ), std::string( "go/0 stop/0" ) );
        /* Half typed: left out, not guessed at. */
        UT_CHECK_EQ( heads( "colour( red );\nshade( dark" ), std::string( "colour/1" ) );
        UT_CHECK_EQ( heads( "" ), std::string( "" ) );
    } );

    return registry.run( "lens completion: predicates, builtins, variables (G3.6)" ) == 0
               ? 0 : 1;
}
