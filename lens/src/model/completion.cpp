#include "completion.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace lens {

namespace {

bool nameChar( char c )
{
    return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' )
        || ( c >= '0' && c <= '9' ) || c == '_';
}

bool digit( char c ) { return c >= '0' && c <= '9'; }

/** A `$variable` as the scan found it. */
struct Occurrence {
    std::size_t begin = 0;
    std::size_t end = 0;
};

/**
 * One pass over the text the way the parser's skipper reads it: what the
 * point is inside of, where each top-level clause ends, and every
 * `$variable` outside strings and comments.
 *
 * `atPoint` is sampled only between tokens: never between the two bytes
 * of a comment's opening or closing pair or of an escape, nor inside a
 * `$name`. A point there follows a slash, a star, a backslash, or a name
 * with more name after it, so there is nothing to complete whatever it is
 * reported to be inside.
 */
struct Scan {
    enum class Inside { Code, String, LineComment, BlockComment };

    Inside atPoint = Inside::Code;
    std::vector<std::size_t> clauseEnds;   //!< one past each clause's last byte
    std::vector<Occurrence>  variables;
};

Scan scan( const std::string& text, std::size_t point )
{
    Scan out;
    Scan::Inside inside = Scan::Inside::Code;
    int parens = 0, braces = 0;

    const std::size_t n = text.size();
    std::size_t i = 0;
    while ( i <= n ) {
        if ( i == point ) { out.atPoint = inside; }
        if ( i == n ) { break; }
        const char c = text[i];
        const char next = i + 1 < n ? text[i + 1] : '\0';

        switch ( inside ) {
        case Scan::Inside::String:
            if ( c == '\\' && i + 1 < n ) { i += 2; continue; }   // and what it escapes
            if ( c == '"' ) { inside = Scan::Inside::Code; }
            ++i;
            continue;
        case Scan::Inside::LineComment:
            if ( c == '\n' ) { inside = Scan::Inside::Code; }
            ++i;
            continue;
        case Scan::Inside::BlockComment:
            if ( c == '*' && next == '/' ) {
                inside = Scan::Inside::Code;
                i += 2;
                continue;
            }
            ++i;
            continue;
        case Scan::Inside::Code:
            break;
        }

        if ( c == '"' ) { inside = Scan::Inside::String; ++i; continue; }
        if ( c == '/' && next == '/' ) {
            inside = Scan::Inside::LineComment;
            i += 2;
            continue;
        }
        if ( c == '/' && next == '*' ) {
            inside = Scan::Inside::BlockComment;
            i += 2;
            continue;
        }
        if ( c == '$' ) {
            Occurrence o;
            o.begin = i;
            std::size_t j = i + 1;
            while ( j < n && nameChar( text[j] ) ) { ++j; }
            o.end = j;
            out.variables.push_back( o );
            i = j;
            continue;
        }

        /* A stray closer -- text half typed -- unbalances nothing after it. */
        const bool open = parens == 0;
        switch ( c ) {
        case '(': ++parens; break;
        case ')': if ( parens > 0 ) { --parens; } break;
        case '{': ++braces; break;
        case '}':
            if ( braces > 0 ) { --braces; }
            if ( open && braces == 0 ) { out.clauseEnds.push_back( i + 1 ); }
            break;
        case ';':
            if ( open && braces == 0 ) { out.clauseEnds.push_back( i + 1 ); }
            break;
        default:
            break;
        }
        ++i;
    }
    return out;
}

/** The clause around `point`: [begin, end). */
void clauseAround( const Scan& s, std::size_t point, std::size_t size,
                   std::size_t& begin, std::size_t& end )
{
    begin = 0;
    end = size;
    for ( std::size_t e : s.clauseEnds ) {
        if ( e <= point ) { begin = e; }
        else { end = e; break; }
    }
}

std::vector<std::string> variablesOf( const std::string& text, const Scan& s,
                                      std::size_t point )
{
    std::size_t begin = 0, end = 0;
    clauseAround( s, point, text.size(), begin, end );
    std::set<std::string> names;
    for ( const Occurrence& o : s.variables ) {
        if ( o.begin < begin || o.end > end ) { continue; }
        if ( o.begin < point && point <= o.end ) { continue; }   // being typed
        if ( o.end - o.begin < 2 ) { continue; }                 // a bare `$`
        names.insert( text.substr( o.begin, o.end - o.begin ) );
    }
    return std::vector<std::string>( names.begin(), names.end() );
}

std::string commonPrefix( const std::vector<std::string>& sorted,
                          const std::string& prefix )
{
    if ( sorted.empty() ) { return prefix; }
    const std::string& a = sorted.front();
    const std::string& b = sorted.back();
    std::size_t k = 0;
    while ( k < a.size() && k < b.size() && a[k] == b[k] ) { ++k; }
    return a.substr( 0, k );
}

} // namespace


std::vector<std::string> variablesInScope( const std::string& text,
                                           std::size_t point )
{
    if ( point > text.size() ) { point = text.size(); }
    return variablesOf( text, scan( text, point ), point );
}


Completion completeAt( const std::string& text, std::size_t point,
                       const std::vector<us::PredicateKey>& predicates )
{
    Completion out;
    if ( point > text.size() ) { point = text.size(); }

    const Scan s = scan( text, point );
    switch ( s.atPoint ) {
    case Scan::Inside::String:
        out.why = "nothing to complete inside a string";
        return out;
    case Scan::Inside::LineComment:
    case Scan::Inside::BlockComment:
        out.why = "nothing to complete inside a comment";
        return out;
    case Scan::Inside::Code:
        break;
    }

    if ( point < text.size() && nameChar( text[point] ) ) {
        out.why = "Tab completes at the end of a name, not inside one";
        return out;
    }
    std::size_t begin = point;
    while ( begin > 0 && nameChar( text[begin - 1] ) ) { --begin; }
    const bool variable = begin > 0 && text[begin - 1] == '$';
    if ( variable ) { --begin; }
    if ( begin == point ) {
        out.why = "nothing to complete: Tab completes a predicate name or a $variable";
        return out;
    }
    if ( !variable && digit( text[begin] ) ) {
        out.why = "nothing to complete: a number is not a name";
        return out;
    }

    out.begin = begin;
    out.prefix = text.substr( begin, point - begin );

    if ( variable ) {
        out.kind = Completion::Kind::Variable;
        for ( const std::string& v : variablesOf( text, s, point ) ) {
            if ( v.compare( 0, out.prefix.size(), out.prefix ) == 0 ) {
                out.candidates.push_back( v );
            }
        }
        out.shown = out.candidates;
    } else {
        out.kind = Completion::Kind::Predicate;
        std::map<std::string, std::set<std::uint32_t> > arities;
        for ( const us::PredicateKey& k : predicates ) {
            if ( k.name.compare( 0, out.prefix.size(), out.prefix ) == 0 ) {
                arities[k.name].insert( k.arity );
            }
        }
        for ( const auto& name : arities ) {
            out.candidates.push_back( name.first );
            for ( std::uint32_t a : name.second ) {
                std::ostringstream os;
                os << name.first << "/" << a;
                out.shown.push_back( os.str() );
            }
        }
    }
    out.common = commonPrefix( out.candidates, out.prefix );
    return out;
}

} // namespace lens
