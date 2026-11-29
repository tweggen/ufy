/**
 * @file vault-unify-term-print.cpp
 *
 * Engine item E6. See the header for the promise and the refusals; the
 * rules below are the parser's, read off vault-unify-parser.hpp, and each
 * says which rule it mirrors.
 */

#include "vault-unify-term-print.hpp"

#include <vector>

namespace vault {
namespace unify {

namespace {

bool letter( char c )
{
    return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || c == '_';
}

bool digit( char c ) { return c >= '0' && c <= '9'; }

bool hexDigit( char c )
{
    return digit( c ) || ( c >= 'a' && c <= 'f' ) || ( c >= 'A' && c <= 'F' );
}

/**
 * Written bare, the parser reads the name back as itself: m_ruleId
 * (`[$a-zA-Z_][a-zA-Z_0-9]*`) or m_ruleNumber (`-?[0-9]+`). A `$` name is
 * a name only as a map key; anywhere else print() has refused it already.
 */
bool bare( const std::string& name )
{
    if( name.empty() ) {
        return false;
    }
    if( letter( name[0] ) || name[0] == '$' ) {
        for( std::string::size_type i = 1; i < name.size(); ++i ) {
            if( !letter( name[i] ) && !digit( name[i] ) ) {
                return false;
            }
        }
        return true;
    }
    std::string::size_type i = name[0] == '-' ? 1 : 0;
    if( i == name.size() ) {
        return false;
    }
    for( ; i < name.size(); ++i ) {
        if( !digit( name[i] ) ) {
            return false;
        }
    }
    return true;
}

/** m_unescapedString's escapes, the other way round. */
bool quote( const std::string& name, std::string& out, std::string& why )
{
    static const char kHex[] = "0123456789abcdef";
    out += '"';
    for( std::string::size_type i = 0; i < name.size(); ++i ) {
        const unsigned char c = (unsigned char) name[i];
        switch( c ) {
        case '"':  out += "\\\""; continue;
        case '\\': out += "\\\\"; continue;
        case '\a': out += "\\a";  continue;
        case '\b': out += "\\b";  continue;
        case '\f': out += "\\f";  continue;
        case '\n': out += "\\n";  continue;
        case '\r': out += "\\r";  continue;
        case '\t': out += "\\t";  continue;
        case '\v': out += "\\v";  continue;
        default:   break;
        }
        if( c < 0x20 || c == 0x7f ) {
            /* `\x` takes every hex digit that follows it (qi::hex), so a
             * hex digit after the escape would be read into it. */
            if( i + 1 < name.size() && hexDigit( name[i + 1] ) ) {
                why = "a control character followed by a hex digit cannot be "
                      "written as a Unify string literal";
                return false;
            }
            out += "\\x";
            out += kHex[ c >> 4 ];
            out += kHex[ c & 0xf ];
            continue;
        }
        out += (char) c;   // UTF-8 and the rest of ASCII, as they are
    }
    out += '"';
    return true;
}

bool name( const std::string& n, std::string& out, std::string& why )
{
    if( bare( n ) ) {
        out += n;
        return true;
    }
    return quote( n, out, why );
}

bool print( const AbstractTerm* p, std::string& out, std::string& why )
{
    if( const ConsTerm* c = dynamic_cast<const ConsTerm*>( p ) ) {
        const std::string& n = c->getName().value();
        const int arity = c->getArity();
        /* AnyTermFactory::operator()( const ConsTermInput& ): a name
         * beginning with `$` becomes a VarTerm, and these are renamed. */
        if( !n.empty() && n[0] == '$' ) {
            why = "the name '" + n + "' begins with $, which the parser reads "
                  "as a variable";
            return false;
        }
        if( ( arity == 0 && n == "cut" )
            || ( arity == 1 && ( n == "assert" || n == "retract" ) ) ) {
            why = "the parser renames '" + n + "' with " + std::to_string( arity )
                + " argument(s) to a builtin, however it is written";
            return false;
        }
        if( !name( n, out, why ) ) {
            return false;
        }
        if( arity == 0 ) {
            return true;
        }
        out += "( ";
        for( int i = 0; i < arity; ++i ) {
            if( i ) { out += ", "; }
            if( !print( c->getTermAt( i ), out, why ) ) {
                return false;
            }
        }
        out += " )";
        return true;
    }
    if( const ArrayTerm* a = dynamic_cast<const ArrayTerm*>( p ) ) {
        if( a->size() == 0 ) {
            out += "[]";
            return true;
        }
        out += "[ ";
        for( int i = 0; i < a->size(); ++i ) {
            if( i ) { out += ", "; }
            if( !print( a->getElementAt( i ), out, why ) ) {
                return false;
            }
        }
        out += " ]";
        return true;
    }
    if( const MapTerm* m = dynamic_cast<const MapTerm*>( p ) ) {
        /* Never empty: the grammar has no `{}`, and the engine copies maps
         * rather than building them. */
        std::vector<std::pair<const Atom*, AbstractTerm*> > entries;
        m->getEntries( entries );
        out += "{ ";
        for( std::size_t i = 0; i < entries.size(); ++i ) {
            if( i ) { out += ", "; }
            /* m_ruleMapPair: a key is an atom, never a variable or renamed. */
            if( !name( entries[i].first->value(), out, why ) ) {
                return false;
            }
            out += ": ";
            if( !print( entries[i].second, out, why ) ) {
                return false;
            }
        }
        out += " }";
        return true;
    }
    why = "the term is not ground: it holds an unbound variable";
    return false;
}

} // namespace


bool printGroundTerm( const AbstractTerm* pTerm,
                      std::string& out_text, std::string& out_why )
{
    out_text.clear();
    out_why.clear();
    return print( pTerm, out_text, out_why );
}


bool printGroundFact( const ConsTerm* pHead,
                      std::string& out_text, std::string& out_why )
{
    if( !printGroundTerm( pHead, out_text, out_why ) ) {
        return false;
    }
    out_text += ";";
    return true;
}

} // namespace unify
} // namespace vault
