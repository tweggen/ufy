/**
 * @file editor-test.cpp
 *
 * Gate G3.6, part 1: the editor's buffer never loses text.
 *
 * The property test drives EditBuffer with 10,000 random operations per
 * seed and checks three things after every one:
 *
 *  - its structural invariants hold (EditBuffer::brokenInvariant());
 *  - an EDIT produces exactly what a deliberately naive model -- a
 *    std::string and an offset, no gap, no index -- produces from the same
 *    text and point;
 *  - an UNDO or REDO lands on a text the buffer has actually held before.
 *
 * and at the end that full undo gives back the starting text and full redo
 * the text after the last edit. Undo and redo are checked by those
 * properties rather than against a second implementation of the grouping
 * rule, which would only test that the rule was written down twice; the
 * grouping itself is pinned by the named cases below.
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/model/editor.hpp"
#include "../src/model/unicode.hpp"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace unify_test;
using lens::EditBuffer;

/** A small deterministic generator, so a failure names a seed that repeats. */
struct Rng {
    std::uint64_t s;
    explicit Rng( std::uint64_t seed ) : s( seed * 2654435761u + 1 ) {}
    std::uint32_t next()
    {
        s ^= s << 13; s ^= s >> 7; s ^= s << 17;
        return (std::uint32_t)( s >> 11 );
    }
    std::size_t below( std::size_t n ) { return n ? next() % n : 0; }
};

bool continuation( char c ) { return ( (unsigned char) c & 0xC0 ) == 0x80; }

/*
 * The naive model's own idea of a character: decode everything, then walk
 * codepoints. It shares only the TABLE of what extends a cluster with the
 * code under test (lens::extendsCluster, held to real terminals by the
 * width corpus) -- not the walking, which is the part that could be wrong.
 */
struct Decoded {
    std::vector<std::size_t> offsets;   //!< where each codepoint starts
    std::vector<char32_t> cps;
};

Decoded decode( const std::string& t )
{
    Decoded d;
    for( std::size_t i = 0; i < t.size(); ) {
        std::size_t end = i + 1;
        while( end < t.size() && continuation( t[end] ) ) { ++end; }
        d.offsets.push_back( i );
        const std::vector<char32_t> one = lens::decodeUtf8( t.substr( i, end - i ) );
        d.cps.push_back( one.empty() ? 0xFFFD : one[0] );
        i = end;
    }
    return d;
}

std::size_t indexAt( const Decoded& d, std::size_t offset )
{
    std::size_t i = 0;
    while( i < d.offsets.size() && d.offsets[i] < offset ) { ++i; }
    return i;
}

std::size_t naivePrevious( const std::string& t, std::size_t at )
{
    if( at == 0 ) { return 0; }
    const Decoded d = decode( t );
    std::size_t j = indexAt( d, at ) - 1;
    while( j > 0 && lens::extendsCluster( d.cps[j] ) && d.cps[j - 1] != U'\n' ) { --j; }
    return d.offsets[j];
}

std::size_t naiveNext( const std::string& t, std::size_t at )
{
    if( at >= t.size() ) { return t.size(); }
    const Decoded d = decode( t );
    std::size_t j = indexAt( d, at );
    const bool newline = d.cps[j] == U'\n';
    ++j;
    while( !newline && j < d.cps.size() && d.cps[j] != U'\n'
           && lens::extendsCluster( d.cps[j] ) ) { ++j; }
    return j < d.offsets.size() ? d.offsets[j] : t.size();
}

/** What C-k removes from `t` at `at`. */
std::string naiveKill( const std::string& t, std::size_t at )
{
    if( at >= t.size() ) { return std::string(); }
    if( t[at] == '\n' ) { return "\n"; }
    const std::size_t eol = t.find( '\n', at );
    return t.substr( at, ( eol == std::string::npos ? t.size() : eol ) - at );
}

const char* const kInserts[] = {
    "a", "b", " ", "\n", "$x", "{", "}", "\xc3\xa9" /* é */,
    "\xe6\xbc\xa2" /* 漢 */, "\xf0\x9f\x98\x80" /* 😀 */, "ab\ncd", "colour( red );",
    /* G3.6 part 2: what joins the character before it, alone and attached */
    "\xcc\x81" /* combining acute */, "e\xcc\x81", "\xe1\x85\xa1" /* jamo vowel */,
    "\xe1\x84\x92" /* jamo initial */, "\xf0\x9f\x8f\xbd" /* skin tone */
};

/** C-y's line: from its start, its newline with it. */
std::pair<std::size_t, std::size_t> naiveLine( const std::string& t, std::size_t at )
{
    const std::size_t before = at == 0 ? std::string::npos : t.rfind( '\n', at - 1 );
    const std::size_t from = before == std::string::npos ? 0 : before + 1;
    const std::size_t eol = t.find( '\n', at );
    return { from, eol == std::string::npos ? t.size() : eol + 1 };
}

enum Op { Insert, Backspace, Delete, Kill, Yank, MarkBegin, MarkEnd, CopyBlock, MoveBlock,
          DeleteBlock, DeleteLine, OpenLine, Undo, Redo, Move, OpCount };

void runProperty( std::uint64_t seed, int operations )
{
    Rng rng( seed );
    const std::string initial = "colour( red );\n// \xe6\xbc\xa2\n\nwarm( $c ) {\n    colour( $c );\n}";
    EditBuffer b( initial );

    /*
     * Hashes, not texts: ten thousand copies of a growing text is what
     * killed the first version of this test, not the editor.
     */
    std::set<std::size_t> seen;
    const std::hash<std::string> hash;
    seen.insert( hash( initial ) );
    std::string tip = initial;           // the text after the newest edit
    std::string naiveRing;               // the naive kill ring's newest entry
    bool naiveKilling = false;

    for( int i = 0; i < operations; ++i ) {
        const std::string before = b.text();
        const std::size_t point = b.point();
        Op op = (Op) rng.below( OpCount );
        /*
         * Kills in a row grow one kill-ring entry and a yank puts all of it
         * back, so unchecked the text roughly doubles per cycle. Past 4 KB
         * the growing operations become movements; everything else still
         * runs, so the bound changes the mix, never what is checked.
         */
        if( before.size() > 4096 && ( op == Insert || op == Yank || op == CopyBlock ) ) { op = Move; }
        std::string expected = before;
        bool edit = false;

        switch( op ) {
        case Insert: {
            const std::string s = kInserts[ rng.below( sizeof( kInserts ) / sizeof( kInserts[0] ) ) ];
            b.insert( s );
            expected.insert( point, s );
            edit = true;
            naiveKilling = false;
            break;
        }
        case Backspace: {
            const bool did = b.backspace();
            UT_CHECK_EQ( did, point > 0 );
            const std::size_t from = naivePrevious( before, point );
            expected.erase( from, point - from );
            edit = did;
            naiveKilling = false;
            break;
        }
        case Delete: {
            const bool did = b.deleteForward();
            UT_CHECK_EQ( did, point < before.size() );
            expected.erase( point, naiveNext( before, point ) - point );
            edit = did;
            naiveKilling = false;
            break;
        }
        case Kill: {
            const std::string killed = naiveKill( before, point );
            const bool did = b.killLine();
            UT_CHECK_EQ( did, !killed.empty() );
            expected.erase( point, killed.size() );
            if( did ) {
                naiveRing = naiveKilling ? naiveRing + killed : killed;
                naiveKilling = true;
            }
            edit = did;
            break;
        }
        case Yank: {
            const bool did = b.yank();
            UT_CHECK_EQ( did, !naiveRing.empty() );
            expected.insert( point, naiveRing );
            edit = did;
            naiveKilling = false;
            break;
        }
        case MarkBegin: b.setBlockBegin(); naiveKilling = false; break;
        case MarkEnd:   b.setBlockEnd(); naiveKilling = false; break;
        case CopyBlock:
        case MoveBlock:
        case DeleteBlock: {
            /* Where the block is, is the unit tests' question; what is done
             * with the bytes it covers is this one's. */
            const std::size_t from = b.blockBegin(), to = b.blockEnd();
            const bool marked = b.blockVisible();
            UT_CHECK( !marked || ( from < to && to <= before.size() ) );
            const std::string block = marked ? before.substr( from, to - from ) : std::string();
            if( op == CopyBlock ) {
                edit = b.copyBlock();
                UT_CHECK_EQ( edit, marked );
                expected.insert( point, block );
            } else if( op == MoveBlock ) {
                edit = b.moveBlock();
                UT_CHECK_EQ( edit, marked && ( point < from || point > to ) );
                if( edit ) {
                    expected.erase( from, block.size() );
                    expected.insert( point < from ? point : point - block.size(), block );
                }
            } else {
                edit = b.deleteBlock();
                UT_CHECK_EQ( edit, marked );
                expected.erase( marked ? from : 0, block.size() );
                if( edit ) { naiveRing = block; }
            }
            naiveKilling = false;
            break;
        }
        case DeleteLine: {
            const std::pair<std::size_t, std::size_t> line = naiveLine( before, point );
            const std::string gone = before.substr( line.first, line.second - line.first );
            edit = b.deleteLine();
            UT_CHECK_EQ( edit, !gone.empty() );
            expected.erase( line.first, gone.size() );
            if( edit ) {
                naiveRing = naiveKilling ? naiveRing + gone : gone;
                naiveKilling = true;
            }
            break;
        }
        case OpenLine:
            b.openLine();
            expected.insert( point, "\n" );
            edit = true;
            naiveKilling = false;
            break;
        case Undo:
        case Redo: {
            if( op == Undo ) { b.undo(); } else { b.redo(); }
            UT_CHECK_MSG( seen.count( hash( b.text() ) ) == 1,
                          "seed " << seed << " op " << i << ": "
                              << ( op == Undo ? "undo" : "redo" )
                              << " produced a text the buffer never held" );
            naiveKilling = false;
            break;
        }
        default: {
            switch( rng.below( 12 ) ) {
            case 0:  b.moveLeft(); break;
            case 1:  b.moveRight(); break;
            case 2:  b.moveUp(); break;
            case 3:  b.moveDown(); break;
            case 4:  b.moveLineStart(); break;
            case 5:  b.moveLineEnd(); break;
            case 6:  b.moveWordLeft(); break;
            case 7:  b.moveWordRight(); break;
            case 8:  b.moveParagraphUp(); break;
            case 9:  b.moveParagraphDown(); break;
            case 10: b.moveBufferStart(); break;
            default: b.setPoint( rng.below( before.size() + 2 ) ); break;
            }
            UT_CHECK_EQ( b.text(), before );
            naiveKilling = false;
            break;
        }
        }

        const std::string why = b.brokenInvariant();
        UT_CHECK_MSG( why.empty(), "seed " << seed << " op " << i << ": " << why );
        if( op != Undo && op != Redo && op != Move ) {
            UT_CHECK_MSG( b.text() == expected,
                          "seed " << seed << " op " << i << " (" << (int) op
                              << ") at " << point << ": the text is wrong" );
        }
        if( !why.empty() || ( op < Undo && b.text() != expected ) ) {
            return;   // one report per seed, not ten thousand
        }
        if( edit ) { tip = b.text(); }
        seen.insert( hash( b.text() ) );
    }

    while( b.undo() ) {}
    UT_CHECK_MSG( b.text() == initial, "seed " << seed << ": full undo did not round-trip" );
    while( b.redo() ) {}
    UT_CHECK_MSG( b.text() == tip, "seed " << seed << ": full redo did not return" );
}

void type( EditBuffer& b, const std::string& s )
{
    for( char c : s ) { b.insert( std::string( 1, c ) ); }
}

} // namespace

int main()
{
    Registry registry;

    registry.add( "G3.6 10,000 random edits never corrupt the buffer, and full "
                  "undo round-trips", []() {
        for( std::uint64_t seed = 1; seed <= 3; ++seed ) {
            runProperty( seed, 10000 );
        }
    } );

    registry.add( "G3.6 a typed word is one undo step", []() {
        EditBuffer b;
        type( b, "hello" );
        UT_CHECK_EQ( b.text(), std::string( "hello" ) );
        UT_CHECK( b.undo() );
        UT_CHECK_EQ( b.text(), std::string() );
        UT_CHECK( !b.undo() );
        UT_CHECK( b.redo() );
        UT_CHECK_EQ( b.text(), std::string( "hello" ) );
        UT_CHECK_EQ( b.point(), std::size_t( 5 ) );
    } );

    registry.add( "G3.6 moving ends a burst, and a newline is a step of its own",
                  []() {
        EditBuffer b;
        type( b, "ab" );
        b.moveLeft();
        type( b, "c" );
        UT_CHECK_EQ( b.text(), std::string( "acb" ) );
        b.moveLineEnd();
        type( b, "\n" );
        type( b, "d" );
        UT_CHECK_EQ( b.text(), std::string( "acb\nd" ) );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string( "acb\n" ) );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string( "acb" ) );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string( "ab" ) );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string() );
    } );

    registry.add( "G3.6 a newline typed straight after a word does not join it",
                  []() {
        EditBuffer b;
        type( b, "ab\ncd" );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string( "ab\n" ) );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string( "ab" ) );
    } );

    registry.add( "G3.6 deleting in a row is one step, in either direction", []() {
        EditBuffer b( "abcdef" );
        b.setPoint( 4 );
        b.backspace();
        b.backspace();
        UT_CHECK_EQ( b.text(), std::string( "abef" ) );
        b.undo();
        UT_CHECK_EQ( b.text(), std::string( "abcdef" ) );
        UT_CHECK_EQ( b.point(), std::size_t( 4 ) );
    } );

    registry.add( "G3.6 kills in a row are one kill; yank brings it back", []() {
        EditBuffer b( "one\ntwo\nthree" );
        b.killLine();
        b.killLine();
        b.killLine();
        UT_CHECK_EQ( b.text(), std::string( "\nthree" ) );
        UT_CHECK_EQ( b.killRing().size(), std::size_t( 1 ) );
        b.moveBufferEnd();
        UT_CHECK( b.yank() );
        UT_CHECK_EQ( b.text(), std::string( "\nthreeone\ntwo" ) );

        /* A movement between kills starts a new entry. */
        b.moveBufferStart();
        b.killLine();
        b.moveRight();
        b.killLine();
        UT_CHECK_EQ( b.killRing().size(), std::size_t( 3 ) );
    } );

    registry.add( "G3.6 the kill ring keeps the newest sixty", []() {
        EditBuffer b;
        for( int i = 0; i < 61; ++i ) {
            b.insert( "k" + std::to_string( i ) + "\n" );
        }
        b.moveBufferStart();
        for( int i = 0; i < 61; ++i ) {
            b.killLine();         // the line's text ...
            b.killLine();         // ... and its newline: one entry
            b.moveRight();        // a command between: the next is a new entry
            b.moveLeft();
        }
        UT_CHECK_EQ( b.killRing().size(), EditBuffer::kKillRingDepth );
        UT_CHECK_EQ( b.killRing().front(), std::string( "k60\n" ) );
        UT_CHECK_EQ( b.killRing().back(), std::string( "k1\n" ) );   // k0 was dropped
    } );

    registry.add( "G3.6 a new edit forgets what could have been redone", []() {
        EditBuffer b;
        type( b, "ab" );
        b.undo();
        UT_CHECK( b.canRedo() );
        type( b, "x" );
        UT_CHECK( !b.canRedo() );
        UT_CHECK_EQ( b.text(), std::string( "x" ) );
    } );

    registry.add( "G3.6 a character is never cut in half", []() {
        EditBuffer b( "a\xe6\xbc\xa2" "b" );   // a 漢 b
        b.moveBufferEnd();
        b.moveLeft();
        UT_CHECK_EQ( b.point(), std::size_t( 4 ) );
        UT_CHECK( b.backspace() );
        UT_CHECK_EQ( b.text(), std::string( "ab" ) );
        b.setPoint( 2 );   // asked for the middle of nothing in particular
        UT_CHECK( b.brokenInvariant().empty() );
        EditBuffer c( "\xe6\xbc\xa2" );
        c.setPoint( 1 );   // inside the character: snapped back
        UT_CHECK_EQ( c.point(), std::size_t( 0 ) );
    } );

    registry.add( "G3.6 up and down keep their column across a short line", []() {
        EditBuffer b( "abcdef\nab\nabcdef" );
        b.setPoint( 5 );
        b.moveDown();
        UT_CHECK_EQ( b.pointLine(), std::size_t( 1 ) );
        UT_CHECK_EQ( b.pointColumn(), std::size_t( 2 ) );
        b.moveDown();
        UT_CHECK_EQ( b.pointColumn(), std::size_t( 5 ) );
        b.moveUp();
        UT_CHECK_EQ( b.pointColumn(), std::size_t( 2 ) );
        b.moveUp();
        UT_CHECK_EQ( b.pointLine(), std::size_t( 0 ) );
        UT_CHECK_EQ( b.pointColumn(), std::size_t( 5 ) );
    } );

    registry.add( "a block stays on its text while the text around it changes", []() {
        EditBuffer b( "one two three" );
        UT_CHECK( !b.blockVisible() );
        b.setPoint( 4 ); b.setBlockBegin();
        UT_CHECK( !b.blockVisible() );          /* half a block is none */
        b.setPoint( 7 ); b.setBlockEnd();
        UT_CHECK( b.blockVisible() );
        UT_CHECK_EQ( b.blockText(), std::string( "two" ) );
        b.setPoint( 0 ); type( b, "a " );
        b.moveBufferEnd(); type( b, "!" );
        UT_CHECK_EQ( b.blockText(), std::string( "two" ) );
        /* Typed against either edge: outside. Typed inside: inside. */
        b.setPoint( b.blockBegin() ); b.insert( "<" );
        b.setPoint( b.blockEnd() );   b.insert( ">" );
        UT_CHECK_EQ( b.blockText(), std::string( "two" ) );
        b.setPoint( b.blockBegin() + 1 ); b.insert( "-" );
        UT_CHECK_EQ( b.blockText(), std::string( "t-wo" ) );
        /* Hidden and shown again; an end put before the beginning is no block. */
        b.toggleBlockHidden(); UT_CHECK( !b.blockVisible() );
        b.toggleBlockHidden(); UT_CHECK( b.blockVisible() );
        b.moveBufferStart(); b.setBlockEnd();
        UT_CHECK( !b.blockVisible() );
        UT_CHECK( b.blockText().empty() && !b.copyBlock() && !b.moveBlock() && !b.deleteBlock() );
    } );

    registry.add( "copying, moving and deleting a block are one undo step each", []() {
        const std::string text = "a;\nb;\nc;\n";
        EditBuffer b( text );
        const auto markA = [ &b ]() {
            b.setPoint( 0 ); b.setBlockBegin(); b.setPoint( 3 ); b.setBlockEnd();
        };
        markA();
        b.moveBufferEnd();
        UT_CHECK( b.moveBlock() );
        UT_CHECK_EQ( b.text(), std::string( "b;\nc;\na;\n" ) );
        /* The cursor before it and the mark still on it, as Turbo Pascal had. */
        UT_CHECK_EQ( b.point(), std::size_t( 6 ) );
        UT_CHECK_EQ( b.blockText(), std::string( "a;\n" ) );
        UT_CHECK( b.undo() );
        UT_CHECK_EQ( b.text(), text );
        UT_CHECK( b.redo() );
        UT_CHECK_EQ( b.text(), std::string( "b;\nc;\na;\n" ) );
        UT_CHECK( !b.redo() );
        b.undo();

        markA();
        UT_CHECK( !b.moveBlock() );            /* onto itself */
        UT_CHECK( b.copyBlock() );
        UT_CHECK_EQ( b.text(), std::string( "a;\na;\nb;\nc;\n" ) );
        UT_CHECK_EQ( b.blockBegin(), std::size_t( 3 ) );   /* the copy is the block now */
        b.undo();
        UT_CHECK_EQ( b.text(), text );

        markA();
        b.moveBufferEnd();
        UT_CHECK( b.deleteBlock() );
        UT_CHECK_EQ( b.text(), std::string( "b;\nc;\n" ) );
        UT_CHECK_EQ( b.point(), b.size() );
        UT_CHECK( !b.blockVisible() );
        UT_CHECK( b.yank() );                  /* deleted, not lost */
        UT_CHECK_EQ( b.text(), std::string( "b;\nc;\na;\n" ) );
    } );

    registry.add( "lines and words: delete, open, mark", []() {
        EditBuffer b( "alpha one\nbeta two\ngamma" );
        b.setPoint( 13 );                      /* column 3 of the second line */
        UT_CHECK( b.deleteLine() );
        UT_CHECK_EQ( b.text(), std::string( "alpha one\ngamma" ) );
        UT_CHECK_EQ( b.pointColumn(), std::size_t( 3 ) );
        UT_CHECK( b.deleteLine() );
        UT_CHECK_EQ( b.text(), std::string( "alpha one\n" ) );
        UT_CHECK( !b.deleteLine() );
        UT_CHECK( b.yank() );                  /* both, as kills in a row are one */
        UT_CHECK_EQ( b.text(), std::string( "alpha one\nbeta two\ngamma" ) );

        b.setPoint( 0 );
        UT_CHECK( b.deleteWordRight() );       /* the word and the space after it */
        UT_CHECK_EQ( b.line( 0 ), std::string( "one" ) );
        UT_CHECK( b.deleteWordRight() );
        UT_CHECK_EQ( b.line( 0 ), std::string() );
        UT_CHECK( b.deleteWordRight() );       /* at the end of a line, its newline */
        UT_CHECK_EQ( b.line( 0 ), std::string( "beta two" ) );

        b.setPoint( 4 );
        b.openLine();
        UT_CHECK_EQ( b.line( 0 ), std::string( "beta" ) );
        UT_CHECK_EQ( b.point(), std::size_t( 4 ) );
        b.undo();
        b.setPoint( 6 );
        UT_CHECK( b.markWord() );
        UT_CHECK_EQ( b.blockText(), std::string( "two" ) );
        UT_CHECK_EQ( b.point(), std::size_t( 6 ) );
        b.setPoint( 5 );
        b.insert( "( " );
        b.setPoint( 5 );
        UT_CHECK( !b.markWord() );             /* on a bracket: no word */
        UT_CHECK_EQ( b.blockText(), std::string( "two" ) );
    } );

    registry.add( "find goes on from the cursor and round the end; never into half a character",
                  []() {
        EditBuffer b( "red\ngreen red\ne\xcc\x81 e" );
        using Found = EditBuffer::Found;
        UT_CHECK( b.find( "red" ) == Found::Yes );
        UT_CHECK_EQ( b.point(), std::size_t( 3 ) );
        UT_CHECK( b.find( "red" ) == Found::Yes );
        UT_CHECK_EQ( b.point(), std::size_t( 13 ) );
        UT_CHECK( b.find( "red" ) == Found::Wrapped );
        UT_CHECK_EQ( b.point(), std::size_t( 3 ) );
        UT_CHECK( b.find( "blue" ) == Found::No );
        UT_CHECK( b.find( "" ) == Found::No );
        UT_CHECK_EQ( b.point(), std::size_t( 3 ) );
        b.setPoint( 14 );
        UT_CHECK( b.find( "e" ) == Found::Yes );
        UT_CHECK_EQ( b.point(), b.size() );    /* not the e under the accent */
    } );

    registry.add( "replace: everywhere, or in the block, as one undo step", []() {
        const std::string text = "x( 1 );\nx( 2 );\nx( 3 );";
        EditBuffer b( text );
        b.setPoint( 10 );
        UT_CHECK_EQ( b.replaceAll( "x", "colour" ), std::size_t( 3 ) );
        UT_CHECK_EQ( b.text(), std::string( "colour( 1 );\ncolour( 2 );\ncolour( 3 );" ) );
        UT_CHECK_EQ( b.point(), std::size_t( 20 ) );   /* on the same text */
        b.undo();
        UT_CHECK_EQ( b.text(), text );
        UT_CHECK_EQ( b.point(), std::size_t( 10 ) );

        b.setPoint( 8 ); b.setBlockBegin();
        b.setPoint( 15 ); b.setBlockEnd();
        UT_CHECK_EQ( b.replaceAll( "x", "yy" ), std::size_t( 1 ) );
        UT_CHECK_EQ( b.text(), std::string( "x( 1 );\nyy( 2 );\nx( 3 );" ) );
        UT_CHECK_EQ( b.blockText(), std::string( "yy( 2 );" ) );
        UT_CHECK_EQ( b.replaceAll( "x", "z" ), std::size_t( 0 ) );
        /* What it put in is not looked at again. */
        b.setText( "aaa" );
        UT_CHECK_EQ( b.replaceAll( "a", "aa" ), std::size_t( 3 ) );
        UT_CHECK_EQ( b.text(), std::string( "aaaaaa" ) );
        UT_CHECK_EQ( b.replaceAll( "", "x" ), std::size_t( 0 ) );
    } );

    registry.add( "G3.6 setText starts a fresh history", []() {
        EditBuffer b;
        type( b, "old" );
        b.setText( "new" );
        UT_CHECK( !b.canUndo() );
        UT_CHECK_EQ( b.point(), std::size_t( 0 ) );
        const std::vector<std::string> expected = { "new" };
        UT_CHECK( b.lines() == expected );
    } );

    return registry.run( "lens editor: the buffer never loses text (G3.6)" ) == 0 ? 0 : 1;
}
