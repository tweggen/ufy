/**
 * @file width-test.cpp
 *
 * Gate G3.6, part 2: a width corpus of CJK and combining-mark clause heads
 * renders with correct column alignment.
 *
 * The corpus is clause heads because that is what lens shows most: a
 * definition in Source, a binding in Solutions. Unify's names are ASCII
 * (the parser's identifier rule is `[$a-zA-Z_][a-zA-Z_0-9]*`), so the
 * characters that matter sit where a program actually puts them -- in a
 * string argument, and in a comment.
 *
 * Every width and cluster count below was worked out by hand from the
 * Unicode tables, not read back from the code under test: a corpus that
 * asked the implementation what the answer was would pass whatever it did.
 *
 * Four claims, each on something a user sees:
 *  1. each line measures the columns a terminal gives it;
 *  2. drawn, each line ends in that column and keeps its marks (an accent
 *     dropped on the floor is a different word);
 *  3. in the Solutions table, the column after a corpus string starts in
 *     the same place on every row;
 *  4. in the Source panel, the cursor steps a whole character at a time and
 *     sits in the column the grid drew it in.
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/app/layouts.hpp"
#include "../src/model/cell-grid.hpp"
#include "../src/model/model.hpp"
#include "../src/model/view.hpp"
#include "value-builders.hpp"

#include <string>
#include <vector>

namespace {

using namespace unify_test;
using namespace lens;
using namespace lens_test;

struct Entry {
    const char* what;
    const char* content;   //!< the string argument's text
    int clusters;          //!< user-perceived characters in it
    int width;             //!< terminal columns it takes
};

/*
 * `city( "` + content + `" );` -- seven columns, the content, four more.
 * Escapes for everything outside ASCII, so the file means the same thing
 * whatever a compiler or an editor thinks its encoding is.
 */
const Entry kCorpus[] = {
    { "CJK ideographs",                 "\xe6\x9d\xb1\xe4\xba\xac",               2, 4 },  // 東京
    { "Hangul syllables",               "\xec\x84\x9c\xec\x9a\xb8",               2, 4 },  // 서울
    { "Hangul jamo, composed",          "\xe1\x84\x92\xe1\x85\xa1\xe1\x86\xab",   1, 2 },  // ᄒ+ᅡ+ᆫ = 한
    { "fullwidth Latin",                "\xef\xbc\xa1\xef\xbc\xa2\xef\xbc\xa3",   3, 6 },  // ＡＢＣ
    { "halfwidth katakana",             "\xef\xbe\x83\xef\xbd\xbd\xef\xbe\x84",   3, 3 },  // ﾃｽﾄ
    { "hiragana",                       "\xe3\x81\x8b\xe3\x81\xaa",               2, 4 },  // かな
    { "e + combining acute",            "cafe\xcc\x81",                           4, 4 },  // café
    { "precomposed diaeresis",          "na\xc3\xafve",                           5, 5 },  // naïve
    { "i + combining diaeresis",        "nai\xcc\x88ve",                          5, 5 },  // naïve
    { "two marks on one base",          "e\xcc\x81\xcc\x82",                      1, 1 },  // ế
    { "Thai vowel sign",                "\xe0\xb8\x81\xe0\xb8\xb4\xe0\xb8\x99",   2, 2 },  // กิน
    { "emoji with skin tone",           "\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd",       1, 2 },  // 👍🏽
    { "CJK beside ASCII",               "a\xe6\xbc\xa2" "b",                       3, 4 },  // a漢b
};
const std::size_t kCorpusSize = sizeof( kCorpus ) / sizeof( kCorpus[0] );

const int kPrefixWidth = 7;   // city( "
const int kSuffixWidth = 4;   // " );

std::string clauseHead( const Entry& e )
{
    return std::string( "city( \"" ) + e.content + "\" );";
}

Model makeModel()
{
    Model model;
    model.setGeometry( 200, 60 );
    registerShellCommands( model );
    model.keymap() = defaultKeymap();
    applyStockLayout( model, "full" );
    model.rebuildHelp();
    return model;
}

void press( Model& model, const char* keys )
{
    KeySeq seq;
    if ( !parseKeySeq( keys, seq ) ) {
        UT_FAIL( "bad key sequence in the test: " << keys );
    }
    for ( const Key& key : seq ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = key;
        ( void ) fold( model, event );
    }
}

void focus( Model& model, PanelKind kind )
{
    for ( int i = 0; i < 16; ++i ) {
        const Buffer* b = model.focusedBuffer();
        if ( b && b->kind == kind ) { return; }
        press( model, "C-x o" );
    }
    UT_FAIL( "the layout has no such panel" );
}

/** The grid row as text, marks included, so a test can say what it read. */
std::string rowText( const CellGrid& grid, int y )
{
    std::string out;
    for ( int x = 0; x < grid.width(); ++x ) {
        const Cell& c = grid.at( x, y );
        if ( c.ch == 0 ) { continue; }
        out += encodeUtf8( c.ch );
        for ( char32_t m : c.marks ) { out += encodeUtf8( m ); }
    }
    while ( !out.empty() && out.back() == ' ' ) { out.pop_back(); }
    return out;
}

} // namespace

int main()
{
    Registry registry;

    registry.add( "G3.6 every corpus line measures the columns a terminal "
                  "gives it", []() {
        for ( const Entry& e : kCorpus ) {
            UT_CHECK_MSG( displayWidth( std::string( e.content ) ) == e.width,
                          e.what << ": " << displayWidth( std::string( e.content ) )
                                 << " columns, a terminal gives " << e.width );
            UT_CHECK_EQ( displayWidth( clauseHead( e ) ),
                         kPrefixWidth + e.width + kSuffixWidth );
        }
        /* A mark with no letter before it -- typed at the start of a line --
         * is drawn on a space, one column, rather than vanishing. */
        UT_CHECK_EQ( displayWidth( std::string( "\xcc\x81x" ) ), 2 );
        /* And a comment, which is the other place a program says things. */
        UT_CHECK_EQ( displayWidth( std::string( "// \xe6\x9d\xb1\xe4\xba\xac"
                                                "\xe3\x82\xbf\xe3\x83\xaf\xe3\x83\xbc" ) ),
                     3 + 10 );   // 東京タワー
    } );

    registry.add( "G3.6 drawn, every line ends in its column and keeps its marks",
                  []() {
        CellGrid grid( 60, (int) kCorpusSize );
        for ( std::size_t i = 0; i < kCorpusSize; ++i ) {
            const Entry& e = kCorpus[i];
            const std::string text = clauseHead( e );
            const int drawn = grid.drawText( 0, (int) i, text, 60 );
            UT_CHECK_MSG( drawn == kPrefixWidth + e.width + kSuffixWidth,
                          e.what << ": drew " << drawn << " columns" );
            grid.put( drawn, (int) i, U'|' );
            UT_CHECK_MSG( rowText( grid, (int) i ) == text + "|",
                          e.what << ": the row reads back as '"
                                 << rowText( grid, (int) i ) << "'" );
            /* The marker is where the width says, not merely after the text. */
            UT_CHECK_MSG( grid.at( kPrefixWidth + e.width + kSuffixWidth, (int) i ).ch == U'|',
                          e.what << ": the column after it is not where it should be" );
        }
        /* A title too long for its box is cut between characters, never
         * between a letter and its accent. */
        CellGrid box( 9, 3 );
        box.drawBox( 0, 0, 9, 3, "cafe\xcc\x81" "cafe\xcc\x81" );
        const std::string top = rowText( box, 0 );
        UT_CHECK_MSG( top.find( "e\xcc\x81" ) != std::string::npos
                          || top.find( "caf\xe2\x80\xa6" ) != std::string::npos,
                      "the title was cut inside a character: " << top );
        UT_CHECK_MSG( top.find( "e\xe2\x80\xa6" ) == std::string::npos,
                      "the accent was cut off its letter: " << top );

        /* The golden form keeps the marks too: toText is what goldens hold. */
        const std::string all = grid.toText();
        UT_CHECK_MSG( all.find( "cafe\xcc\x81" ) != std::string::npos,
                      "toText dropped the combining acute" );
    } );

    registry.add( "G3.6 the Solutions table keeps its columns aligned across the "
                  "corpus", []() {
        Model model = makeModel();
        model.beginQuery( 7 );
        for ( std::size_t i = 0; i < kCorpusSize; ++i ) {
            us::Solution s;
            s.index = i;
            s.bindings = { { "$c", vStr( kCorpus[i].content ) }, { "$n", vAtom( "zz" ) } };
            us::Event event;
            event.header.query = 7;
            event.body = s;
            model.foldSession( event );
        }
        focus( model, PanelKind::Solutions );
        const Rect inner = model.innerRectOf( model.layout().focused() );
        const CellGrid grid = view( model );

        /* Every row of the table (the transcript shows them too; not that):
         * where does `zz` start? */
        std::vector<int> columns;
        std::vector<int> rows;
        for ( int y = inner.y; y < inner.y + inner.h; ++y ) {
            for ( int x = inner.x; x + 1 < inner.x + inner.w; ++x ) {
                if ( grid.at( x, y ).ch == U'z' && grid.at( x + 1, y ).ch == U'z' ) {
                    columns.push_back( x );
                    rows.push_back( y );
                    break;
                }
            }
        }
        UT_CHECK_EQ( columns.size(), kCorpusSize );
        if ( columns.size() != kCorpusSize ) { return; }

        /*
         * Rows agreeing with EACH OTHER is not enough: a table that measured
         * and drew with the same wrong rule would agree with itself. Each
         * string must also take exactly the columns a terminal gives it:
         * from its first character, `width` columns of it and then nothing
         * but padding up to the next column.
         */
        for ( std::size_t i = 0; i < kCorpusSize; ++i ) {
            const Entry& e = kCorpus[i];
            const char32_t first = decodeUtf8( e.content )[0];
            int start = -1;
            for ( int x = inner.x; x < columns[i]; ++x ) {
                if ( grid.at( x, rows[i] ).ch == first ) { start = x; break; }
            }
            UT_CHECK_MSG( start >= 0, e.what << ": its first character is not on its row" );
            if ( start < 0 ) { continue; }
            const Cell& last = grid.at( start + e.width - 1, rows[i] );
            UT_CHECK_MSG( last.ch != U' ' || e.width == 0,
                          e.what << ": narrower on screen than " << e.width << " columns" );
            for ( int x = start + e.width; x < columns[i]; ++x ) {
                UT_CHECK_MSG( grid.at( x, rows[i] ).ch == U' ',
                              e.what << ": wider on screen than " << e.width << " columns" );
                if ( grid.at( x, rows[i] ).ch != U' ' ) { break; }
            }
        }
    } );

    registry.add( "G3.6 in Source the cursor steps a whole character and sits "
                  "where it was drawn", []() {
        Model model = makeModel();
        std::string text;
        for ( std::size_t i = 0; i < kCorpusSize; ++i ) {
            text += ( i ? "\n" : "" ) + clauseHead( kCorpus[i] );
        }
        SourceDefinition& d = model.sourceDefinition();
        d.set = true;
        d.key.name = "city";
        d.key.arity = 1;
        d.editor.setText( text );
        d.baseline = text;
        model.setSourceShows( Model::SourceShows::Definition );
        focus( model, PanelKind::Source );
        const Rect inner = model.innerRectOf( model.layout().focused() );

        for ( std::size_t i = 0; i < kCorpusSize; ++i ) {
            const Entry& e = kCorpus[i];

            /* On the first character of the string: the block holds all of
             * it, base and marks, in the column after the opening quote. */
            press( model, "Home" );
            for ( int k = 0; k < kPrefixWidth; ++k ) { press( model, "Right" ); }
            {
                const CellGrid grid = view( model );
                const int y = inner.y + 2 + (int) i;
                const Cell& block = grid.at( inner.x + kPrefixWidth, y );
                const std::vector<Cluster> parts = clusters( e.content );
                UT_CHECK_MSG( block.attr.reverse && block.ch == parts[0].base
                                  && block.marks == parts[0].marks,
                              e.what << ": the cursor block does not hold the whole "
                                        "first character" );
            }

            press( model, "Home" );
            for ( int k = 0; k < kPrefixWidth + e.clusters; ++k ) { press( model, "Right" ); }
            /* On the closing quote, whatever the content was made of. */
            const std::size_t column = d.editor.pointColumn();
            UT_CHECK_MSG( d.editor.line( i ).substr( column, 1 ) == "\"",
                          e.what << ": " << ( kPrefixWidth + e.clusters )
                                 << " steps right is not the closing quote" );

            const CellGrid grid = view( model );
            const int y = inner.y + 2 + (int) i;
            int cursorX = -1;
            for ( int x = inner.x; x < inner.x + inner.w; ++x ) {
                if ( grid.at( x, y ).attr.reverse ) { cursorX = x; break; }
            }
            UT_CHECK_MSG( cursorX == inner.x + kPrefixWidth + e.width,
                          e.what << ": the cursor is drawn in column "
                                 << ( cursorX - inner.x ) << ", the quote is in "
                                 << ( kPrefixWidth + e.width ) );
            press( model, "Down" );
        }
    } );

    registry.add( "G3.6 the prompt's cursor covers a whole character", []() {
        /* Found writing this test: the block under the cursor was one BYTE
         * of the input, so on a CJK character it drew U+FFFD. */
        Model model = makeModel();
        focus( model, PanelKind::Transcript );
        for ( const char* cp : { "a", "\xe6\x9d\xb1", "e\xcc\x81" } ) {   // a 東 é
            const std::vector<char32_t> chars = decodeUtf8( cp );
            for ( char32_t ch : chars ) {
                Event event;
                event.kind = Event::Kind::Key;
                event.key = Key::character( ch );
                ( void ) fold( model, event );
            }
        }
        press( model, "Left" );    // onto é: one step, the e and its accent
        press( model, "Left" );    // onto 東
        const CellGrid grid = view( model );
        bool found = false;
        for ( int y = 0; y < grid.height() && !found; ++y ) {
            for ( int x = 0; x < grid.width(); ++x ) {
                const Cell& c = grid.at( x, y );
                if ( c.attr.reverse && c.ch == U'\u6771' ) { found = true; break; }
                UT_CHECK_MSG( !( c.attr.reverse && c.ch == U'\uFFFD' ),
                              "the cursor block holds a broken character" );
            }
        }
        UT_CHECK_MSG( found, "no cursor block on the ideograph" );
    } );

    registry.add( "G3.6 Up and Down keep the screen column across a wide line",
                  []() {
        /* `ab|` over a line of two ideographs: the column is 2, which is
         * AFTER the first ideograph -- not two characters into it. */
        EditBuffer b( "abcd\n\xe6\x9d\xb1\xe4\xba\xac\nabcd" );
        b.setPoint( 2 );
        b.moveDown();
        UT_CHECK_EQ( b.pointColumn(), std::size_t( 3 ) );   // after 東, in bytes
        b.moveDown();
        UT_CHECK_EQ( b.pointColumn(), std::size_t( 2 ) );

        /* And starting ON the wide line: after one ideograph is column 2,
         * which on the line below is two letters in, not one. */
        EditBuffer w( "abcd\n\xe6\x9d\xb1\xe4\xba\xac\nabcd" );
        w.setPoint( 5 + 3 );   // line 1, after 東
        w.moveDown();
        UT_CHECK_EQ( w.pointColumn(), std::size_t( 2 ) );
    } );

    registry.add( "G3.6 joining a line onto a lone accent keeps the cursor between "
                  "characters", []() {
        /* `a` / `´x`: Backspace at the start of the second line joins them,
         * and the accent lands on the a. The cursor, which was before the
         * accent, would now be inside `á`. */
        EditBuffer b( "a\n\xcc\x81x" );
        b.setPoint( 2 );
        UT_CHECK( b.backspace() );
        UT_CHECK_EQ( b.text(), std::string( "a\xcc\x81x" ) );
        UT_CHECK_MSG( b.brokenInvariant().empty(), b.brokenInvariant() );
        UT_CHECK_EQ( b.point(), std::size_t( 0 ) );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string( "a\n\xcc\x81x" ) );
        b.redo();
        UT_CHECK_MSG( b.brokenInvariant().empty(), "after redo: " << b.brokenInvariant() );
    } );

    registry.add( "G3.6 a newline never takes the marks after it", []() {
        UT_CHECK_EQ( nextCluster( std::string( "\n\xcc\x81" ), 0 ), std::size_t( 1 ) );
        UT_CHECK_EQ( previousCluster( std::string( "\n\xcc\x81" ), 3 ), std::size_t( 1 ) );
        UT_CHECK_EQ( displayWidth( std::string( "a\n\xcc\x81" ) ), 2 );   // a, and the lone mark
    } );

    registry.add( "G3.6 Backspace takes a character with all its marks", []() {
        EditBuffer b( "cafe\xcc\x81" );
        b.moveBufferEnd();
        UT_CHECK( b.backspace() );
        UT_CHECK_EQ( b.text(), std::string( "caf" ) );
        EditBuffer f( "e\xcc\x81x" );
        UT_CHECK( f.deleteForward() );   // forwards too: the e and its acute
        UT_CHECK_EQ( f.text(), std::string( "x" ) );
        EditBuffer c( "e\xcc\x81x" );
        c.moveRight();
        UT_CHECK_EQ( c.point(), std::size_t( 3 ) );   // past the e AND its acute
        c.setPoint( 1 );                              // between e and its mark
        UT_CHECK_EQ( c.point(), std::size_t( 0 ) );   // snapped back to the e
    } );

    return registry.run( "lens width: CJK and combining marks line up (G3.6)" ) == 0
               ? 0
               : 1;
}
