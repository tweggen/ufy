/**
 * @file term-print-test.cpp
 *
 * Engine item E6 -- canonical printing of ground terms -- tested at the
 * engine, with the two parser defects it could not live with.
 *
 * The claim is a round trip: print a ground term, parse the text back, and
 * get a term of the same shape, name for name. So the core of this file is
 * a property test over random terms whose names are chosen to break a
 * printer -- quotes, backslashes, newlines, control characters, UTF-8,
 * comment openers, digits, a leading `-`, keywords -- with the parser, not
 * the printer, as the judge. A handful of exact texts pin the canonical
 * form a human reads in an image, and the refusals are named one by one.
 *
 * The parser defects, both from unify/ROADMAP.md: a negative literal in a
 * data position lost its sign (`d( [ -1 ] )` stored `d( [ ( 1 ) ] )`, under
 * an empty-named functor), and `[]` did not parse although `findall`
 * produces it -- so a fact the engine itself asserted could not be written
 * back.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>

#include "vault-unify-term-print.hpp"

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

#include "../session/test-harness.hpp"
#include "../../tools/unify-tool-support.hpp"

namespace {

using namespace unify_test;
using vault::unify::AbstractTerm;
using vault::unify::ArrayTerm;
using vault::unify::Atom;
using vault::unify::ConsTerm;
using vault::unify::MapTerm;
using vault::unify::VarTerm;

void noop( boost::shared_ptr<vault::unify::Job> )
{
}

/** One engine for the whole file: a RuntimeContext leaks its Engine. */
struct Fixture {
    vault::unify::RuntimeContext rt;
    vault::unify::FileDebugInfo* pInfo;

    Fixture() : pInfo( NULL )
    {
        rt.setupDone();
        pInfo = new vault::unify::FileDebugInfo( "<term-print-test>" );
        rt.getWorld()->adoptFileDebugInfo( pInfo );
    }

    /**
     * Parse `text`, which must hold exactly one clause, and return that
     * clause's head -- or NULL, with the parse error count in `errors`.
     */
    const ConsTerm* parseOne( const std::string& text, int& errors )
    {
        vault::unify::ExecutionState* pRoot = rt.getWorld()->getRootState();
        const size_t before = pRoot->m_clauseStore.size();
        errors = rt.parseExecuteSegment( text.begin(), text.end(), &noop, pInfo );
        const size_t after = pRoot->m_clauseStore.size();
        if( errors != 0 || after != before + 1 ) {
            return NULL;
        }
        return pRoot->m_clauseStore.at( after - 1 )->leftHandTerm();
    }

    /** The first argument of the one clause `p( <text> );` parses to. */
    const AbstractTerm* parseArg( const std::string& argText )
    {
        int errors = 0;
        const ConsTerm* pHead = parseOne( "p( " + argText + " );", errors );
        UT_CHECK_MSG( pHead && pHead->getArity() == 1,
                      "'" << argText << "' did not parse as one argument ("
                          << errors << " errors)" );
        return pHead && pHead->getArity() == 1 ? pHead->getTermAt( 0 ) : NULL;
    }
};

Fixture& fixture()
{
    static Fixture f;
    return f;
}

/** Empty when `a` and `b` have the same shape and names; else where they differ. */
std::string difference( const AbstractTerm* a, const AbstractTerm* b,
                        const std::string& at = "" )
{
    if( !a || !b ) {
        return at + ": missing";
    }
    const ConsTerm* ca = dynamic_cast<const ConsTerm*>( a );
    const ConsTerm* cb = dynamic_cast<const ConsTerm*>( b );
    if( ca || cb ) {
        if( !ca || !cb ) { return at + ": cons vs other"; }
        if( ca->getName().value() != cb->getName().value() ) {
            return at + ": name '" + ca->getName().value() + "' vs '"
                + cb->getName().value() + "'";
        }
        if( ca->getArity() != cb->getArity() ) { return at + ": arity"; }
        for( int i = 0; i < ca->getArity(); ++i ) {
            const std::string d = difference( ca->getTermAt( i ), cb->getTermAt( i ),
                                              at + "/" + std::to_string( i ) );
            if( !d.empty() ) { return d; }
        }
        return "";
    }
    const ArrayTerm* aa = dynamic_cast<const ArrayTerm*>( a );
    const ArrayTerm* ab = dynamic_cast<const ArrayTerm*>( b );
    if( aa || ab ) {
        if( !aa || !ab ) { return at + ": array vs other"; }
        if( aa->size() != ab->size() ) { return at + ": array size"; }
        for( int i = 0; i < aa->size(); ++i ) {
            const std::string d = difference( aa->getElementAt( i ), ab->getElementAt( i ),
                                              at + "[" + std::to_string( i ) + "]" );
            if( !d.empty() ) { return d; }
        }
        return "";
    }
    const MapTerm* ma = dynamic_cast<const MapTerm*>( a );
    const MapTerm* mb = dynamic_cast<const MapTerm*>( b );
    if( ma || mb ) {
        if( !ma || !mb ) { return at + ": map vs other"; }
        std::vector<std::pair<const Atom*, AbstractTerm*> > ea, eb;
        ma->getEntries( ea );
        mb->getEntries( eb );
        if( ea.size() != eb.size() ) { return at + ": map size"; }
        for( size_t i = 0; i < ea.size(); ++i ) {
            if( ea[i].first->value() != eb[i].first->value() ) {
                return at + ": key '" + ea[i].first->value() + "' vs '"
                    + eb[i].first->value() + "'";
            }
            const std::string d = difference( ea[i].second, eb[i].second,
                                              at + "{" + ea[i].first->value() + "}" );
            if( !d.empty() ) { return d; }
        }
        return "";
    }
    return at + ": not a ground term";
}

std::string printed( const AbstractTerm* p )
{
    std::string text, why;
    UT_CHECK_MSG( vault::unify::printGroundTerm( p, text, why ),
                  "refused: " << why );
    return text;
}

// -- hand-built terms ----------------------------------------------------------

ConsTerm* atom( const std::string& name )
{
    return new ConsTerm( Atom( name ), 0, NULL );
}

ConsTerm* cons( const std::string& name, std::vector<AbstractTerm*> args )
{
    return new ConsTerm( Atom( name ), (int) args.size(), args.data() );
}

ArrayTerm* array( std::vector<AbstractTerm*> elements )
{
    return new ArrayTerm( elements.data(), (int) elements.size() );
}

MapTerm* map( std::vector<std::pair<std::string, AbstractTerm*> > pairs )
{
    std::vector<const Atom*> keys;
    std::vector<AbstractTerm*> values;
    for( size_t i = 0; i < pairs.size(); ++i ) {
        keys.push_back( new Atom( pairs[i].first ) );
        values.push_back( pairs[i].second );
    }
    return new MapTerm( keys.data(), values.data(), (int) pairs.size() );
}

/** A refusal, and that its reason names what was refused. */
void refused( AbstractTerm* p, const std::string& mention )
{
    std::string text, why;
    const bool ok = vault::unify::printGroundTerm( p, text, why );
    UT_CHECK_MSG( !ok, "printed what cannot read back: " << text );
    UT_CHECK_MSG( why.find( mention ) != std::string::npos,
                  "the reason '" << why << "' does not mention '" << mention << "'" );
    vault::unify::deleteTermTree( p );
}

// -- random terms --------------------------------------------------------------

struct Random {
    std::uint64_t state;
    explicit Random( std::uint64_t seed ) : state( seed * 2654435761u + 1 ) {}
    std::uint32_t next()
    {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        return (std::uint32_t) state;
    }
    std::uint32_t below( std::uint32_t n ) { return next() % n; }
};

/** Pieces a name is made of, chosen for what breaks a printer. */
const char* const kPieces[] = {
    "a", "Z", "_", "0", "9", "f", "-", " ", "\"", "\\", "\n", "\t", "\r",
    "\a", "\b", "\f", "\v", "\x01", "\x7f", "/", "*", "//", "/*", "*/", ";",
    "{", "}", "(", ")", "[", "]", ",", ":", "$", "'", "..", "=",
    "\xc3\xa9",          // é
    "\xe6\x9d\xb1",      // 東
    "e\xcc\x81",         // e and a combining acute
};
const size_t kPieceCount = sizeof( kPieces ) / sizeof( kPieces[0] );

/** Whole names worth having on their own. */
const char* const kNames[] = {
    "if", "query", "import", "foreach", "for", "true", "__builtin_arith",
    "-7", "-0", "007", "0", "", "-", "--1", "1-", "x1", "_", "hall",
    "cut", "assert", "retract", "findall", "concat", "strlen",
};
const size_t kNameCount = sizeof( kNames ) / sizeof( kNames[0] );

bool isHex( char c )
{
    return ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) || ( c >= 'A' && c <= 'F' );
}

std::string randomName( Random& r )
{
    if( r.below( 3 ) == 0 ) {
        return kNames[ r.below( (std::uint32_t) kNameCount ) ];
    }
    std::string out;
    const std::uint32_t n = r.below( 6 );
    for( std::uint32_t i = 0; i < n; ++i ) {
        const std::string piece = kPieces[ r.below( (std::uint32_t) kPieceCount ) ];
        /* A control character written \xHH must not run into a hex digit:
         * that one IS refused, and has a case of its own below. */
        if( !out.empty() && ( out.back() == '\x01' || out.back() == '\x7f' )
            && isHex( piece[0] ) ) {
            out += ' ';
        }
        out += piece;
    }
    return out;
}

/** A name a 0-arity or n-arity ConsTerm may have: nothing the parser renames. */
std::string randomFunctor( Random& r, int arity )
{
    std::string name = randomName( r );
    if( !name.empty() && name[0] == '$' ) { name = "x" + name; }
    if( arity == 0 && name == "cut" ) { name += "x"; }
    if( arity == 1 && ( name == "assert" || name == "retract" ) ) { name += "x"; }
    return name;
}

AbstractTerm* randomTerm( Random& r, int depth )
{
    const std::uint32_t kind = depth <= 0 ? 0 : r.below( 5 );
    switch( kind ) {
    case 1: {
        const int arity = 1 + (int) r.below( 3 );
        std::vector<AbstractTerm*> args;
        for( int i = 0; i < arity; ++i ) { args.push_back( randomTerm( r, depth - 1 ) ); }
        return cons( randomFunctor( r, arity ), args );
    }
    case 2: {
        std::vector<AbstractTerm*> elements;
        const std::uint32_t n = r.below( 4 );   // empty arrays included
        for( std::uint32_t i = 0; i < n; ++i ) { elements.push_back( randomTerm( r, depth - 1 ) ); }
        return array( elements );
    }
    case 3: {
        std::vector<std::pair<std::string, AbstractTerm*> > pairs;
        const std::uint32_t n = 1 + r.below( 3 );
        for( std::uint32_t i = 0; i < n; ++i ) {
            /* Keys are not renamed or turned into variables: anything goes. */
            std::string key = randomName( r );
            bool clash = false;
            for( size_t k = 0; k < pairs.size(); ++k ) { clash |= pairs[k].first == key; }
            if( clash ) { continue; }
            pairs.push_back( std::make_pair( key, randomTerm( r, depth - 1 ) ) );
        }
        return map( pairs );
    }
    default:
        return atom( randomFunctor( r, 0 ) );
    }
}

} // namespace


int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    // -- the parser ------------------------------------------------------------

    registry.add( "a negative number in data keeps its sign", []() {
        const AbstractTerm* p = fixture().parseArg( "[ x, -1, 2 ]" );
        const ArrayTerm* a = dynamic_cast<const ArrayTerm*>( p );
        UT_CHECK( a && a->size() == 3 );
        if( a && a->size() == 3 ) {
            const ConsTerm* minus = dynamic_cast<const ConsTerm*>( a->getElementAt( 1 ) );
            UT_CHECK( minus && minus->getArity() == 0 );
            UT_CHECK_EQ( minus ? minus->getName().value() : std::string( "?" ),
                         std::string( "-1" ) );
        }
        const ConsTerm* three = dynamic_cast<const ConsTerm*>( fixture().parseArg( "-3" ) );
        UT_CHECK_EQ( three ? three->getName().value() : std::string( "?" ), std::string( "-3" ) );

        /* Binary minus is still binary, with or without the spaces. */
        UT_CHECK_EQ( printed( fixture().parseArg( "5 -3" ) ),
                     std::string( "__builtin_arith( \"-\", 5, 3 )" ) );
        UT_CHECK_EQ( printed( fixture().parseArg( "5 - -3" ) ),
                     std::string( "__builtin_arith( \"-\", 5, -3 )" ) );
    } );

    registry.add( "a minus before anything but digits is 0 minus it, not a "
                  "nameless functor", []() {
        UT_CHECK_EQ( printed( fixture().parseArg( "- 3" ) ),
                     std::string( "__builtin_arith( \"-\", 0, 3 )" ) );
        UT_CHECK_EQ( printed( fixture().parseArg( "-x" ) ),
                     std::string( "__builtin_arith( \"-\", 0, x )" ) );
        UT_CHECK_EQ( printed( fixture().parseArg( "-f( 2 )" ) ),
                     std::string( "__builtin_arith( \"-\", 0, f( 2 ) )" ) );
    } );

    registry.add( "an empty array literal parses", []() {
        const ArrayTerm* empty = dynamic_cast<const ArrayTerm*>( fixture().parseArg( "[]" ) );
        UT_CHECK( empty && empty->size() == 0 );
        UT_CHECK_EQ( printed( fixture().parseArg( "[ [], [ a ], [ ] ]" ) ),
                     std::string( "[ [], [ a ], [] ]" ) );
    } );

    // -- the canonical form ------------------------------------------------------

    registry.add( "E6 the canonical text of each kind of name and term", []() {
        struct Case { const char* source; const char* text; };
        const Case cases[] = {
            { "hall",                     "hall" },
            { "room_2B",                  "room_2B" },
            { "\"hall\"",                 "hall" },          // the same atom
            { "9",                        "9" },
            { "007",                      "007" },
            { "-7",                       "-7" },
            { "\"hello world\"",          "\"hello world\"" },
            { "\"say \\\"hi\\\"\"",       "\"say \\\"hi\\\"\"" },
            { "\"a\\\\b\"",               "\"a\\\\b\"" },
            { "\"line\\nbreak\\ttab\"",   "\"line\\nbreak\\ttab\"" },
            { "\"\xe6\x9d\xb1\xe4\xba\xac\"", "\"\xe6\x9d\xb1\xe4\xba\xac\"" },  // raw UTF-8
            { "\"\"",                     "\"\"" },
            { "\"-\"",                    "\"-\"" },
            { "\"12abc\"",                "\"12abc\"" },
            { "\"// not a comment\"",     "\"// not a comment\"" },
            { "colour( red, \"light blue\" )", "colour( red, \"light blue\" )" },
            { "\"two words\"( x )",       "\"two words\"( x )" },
            { "[ a, [], 3 ]",             "[ a, [], 3 ]" },
            { "{ b: 2, a: 1 }",           "{ a: 1, b: 2 }" },
            { "{ \"two words\": x, $k: y }", "{ $k: y, \"two words\": x }" },
            { "0 - 3",                    "__builtin_arith( \"-\", 0, 3 )" },
            { "cut",                      "__builtin_cut" },  // renamed when parsed
        };
        for( const Case& c : cases ) {
            UT_CHECK_EQ( printed( fixture().parseArg( c.source ) ), std::string( c.text ) );
        }

        ConsTerm* head = cons( "volume", { atom( "hall" ), atom( "9" ) } );
        std::string text, why;
        UT_CHECK( vault::unify::printGroundFact( head, text, why ) );
        UT_CHECK_EQ( text, std::string( "volume( hall, 9 );" ) );
        vault::unify::deleteTermTree( head );
    } );

    registry.add( "E6 refused: what no spelling reads back to", []() {
        refused( new VarTerm(), "variable" );
        refused( cons( "p", { atom( "a" ), new VarTerm() } ), "variable" );
        refused( atom( "$x" ), "$" );
        refused( cons( "$f", { atom( "a" ) } ), "$" );
        refused( atom( "cut" ), "cut" );
        refused( cons( "assert", { atom( "a" ) } ), "assert" );
        refused( cons( "retract", { atom( "a" ) } ), "retract" );
        refused( array( { atom( "ok" ), atom( "\x01" "a" ) } ), "hex" );
        refused( atom( "\x7f" "F" ), "hex" );

        /* Their neighbours are fine: other arities, keys, a control
         * character with no hex digit after it. */
        ConsTerm* ok = cons( "p", {
            cons( "cut", { atom( "a" ) } ),
            cons( "assert", { atom( "a" ), atom( "b" ) } ),
            atom( "retract" ),
            map( { { "$k", atom( "v" ) }, { "cut", atom( "w" ) } } ),
            atom( "\x01" "z" ),
            atom( "\x7f" ),
        } );
        std::string text, why;
        UT_CHECK_MSG( vault::unify::printGroundTerm( ok, text, why ), "refused: " << why );
        UT_CHECK_EQ( text, std::string( "p( cut( a ), assert( a, b ), retract, "
                                        "{ $k: v, cut: w }, \"\\x01z\", \"\\x7f\" )" ) );
        const std::string d = difference( ok, fixture().parseArg( text ) );
        UT_CHECK_MSG( d.empty(), "did not read back: " << d );
        vault::unify::deleteTermTree( ok );
    } );

    // -- the round trip ----------------------------------------------------------

    registry.add( "E6 every random ground term reads back as itself", []() {
        for( std::uint64_t seed = 1; seed <= 3; ++seed ) {
            Random r( seed );
            for( int i = 0; i < 2000; ++i ) {
                AbstractTerm* term = randomTerm( r, 4 );
                std::string text, why;
                if( !vault::unify::printGroundTerm( term, text, why ) ) {
                    UT_FAIL( "seed " << seed << " term " << i << " refused: " << why );
                }
                const AbstractTerm* back = fixture().parseArg( text );
                const std::string d = difference( term, back );
                if( !d.empty() ) {
                    UT_FAIL( "seed " << seed << " term " << i << ": " << text
                                     << "\n        differs at " << d );
                }
                vault::unify::deleteTermTree( term );
            }
        }
    } );

    return registry.run( "unify engine: E6 canonical printing of ground terms" ) == 0
               ? 0 : 1;
}
