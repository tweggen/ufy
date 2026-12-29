#include "completion.hpp"

#include <algorithm>
#include <cctype>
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
                       const std::vector<us::PredicateKey>& predicates,
                       const std::vector<std::string>& words, EmptyName empty )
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
    const bool any = begin == point && empty == EmptyName::Offer;
    if ( begin == point && !any ) {
        out.why = "nothing to complete: Tab completes a predicate name or a $variable";
        return out;
    }
    if ( !any && !variable && digit( text[begin] ) ) {
        out.why = "nothing to complete: a number is not a name";
        return out;
    }

    out.begin = begin;
    out.prefix = text.substr( begin, point - begin );

    if ( variable || any ) {
        out.kind = any ? Completion::Kind::Any : Completion::Kind::Variable;
        for ( const std::string& v : variablesOf( text, s, point ) ) {
            if ( v.compare( 0, out.prefix.size(), out.prefix ) == 0 ) {
                out.candidates.push_back( v );
            }
        }
        out.shown = out.candidates;
    }
    if ( !variable ) {
        if ( !any ) { out.kind = Completion::Kind::Predicate; }
        const auto fits = [&]( const std::string& name ) {
            return any ? !name.empty() && name[0] != '_'
                       : name.compare( 0, out.prefix.size(), out.prefix ) == 0;
        };
        std::map<std::string, std::set<std::uint32_t> > arities;
        for ( const us::PredicateKey& k : predicates ) {
            if ( fits( k.name ) ) { arities[k.name].insert( k.arity ); }
        }
        for ( const std::string& w : words ) {
            if ( fits( w ) ) { arities[w]; }
        }
        for ( const auto& name : arities ) {
            out.candidates.push_back( name.first );
            if ( name.second.empty() ) { out.shown.push_back( name.first ); }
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

std::vector<us::PredicateKey> clauseHeads( const std::string& text )
{
    /*
     * Comments become spaces and string contents an `x`, so what is left
     * can be read with no state: a string argument is still one argument,
     * and a comma in one separates nothing.
     */
    std::string code = text;
    enum class In { Code, String, LineComment, BlockComment } in = In::Code;
    for ( std::size_t i = 0; i < code.size(); ++i ) {
        const char c = text[i];
        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
        switch ( in ) {
        case In::String:
            if ( c == '\\' && i + 1 < code.size() ) { code[i] = code[i + 1] = 'x'; ++i; }
            else if ( c == '"' ) { in = In::Code; }
            else { code[i] = 'x'; }
            break;
        case In::LineComment:
            if ( c == '\n' ) { in = In::Code; } else { code[i] = ' '; }
            break;
        case In::BlockComment:
            if ( c == '*' && next == '/' ) { code[i] = code[i + 1] = ' '; ++i; in = In::Code; }
            else if ( c != '\n' ) { code[i] = ' '; }
            break;
        case In::Code:
            if ( c == '"' ) { in = In::String; }
            else if ( c == '/' && next == '/' ) { code[i] = code[i + 1] = ' '; ++i; in = In::LineComment; }
            else if ( c == '/' && next == '*' ) { code[i] = code[i + 1] = ' '; ++i; in = In::BlockComment; }
            break;
        }
    }

    std::vector<us::PredicateKey> heads;
    std::size_t begin = 0;
    std::vector<std::size_t> ends = scan( text, std::string::npos ).clauseEnds;
    ends.push_back( text.size() );
    for ( std::size_t end : ends ) {
        std::size_t i = begin;
        begin = end;
        while ( i < end && std::isspace( (unsigned char) code[i] ) ) { ++i; }
        if ( i >= end || digit( code[i] ) || !nameChar( code[i] ) ) { continue; }
        const std::size_t nameBegin = i;
        while ( i < end && nameChar( code[i] ) ) { ++i; }
        us::PredicateKey key;
        key.name = code.substr( nameBegin, i - nameBegin );
        if ( key.name == "query" ) { continue; }
        while ( i < end && std::isspace( (unsigned char) code[i] ) ) { ++i; }
        if ( i < end && code[i] == '(' ) {
            int depth = 0;
            bool any = false;
            std::uint32_t commas = 0;
            bool closed = false;
            for ( ++i; i < end; ++i ) {
                const char c = code[i];
                if ( c == '(' || c == '[' || c == '{' ) { ++depth; }
                else if ( ( c == ')' || c == ']' || c == '}' ) && depth > 0 ) { --depth; }
                else if ( c == ')' ) { closed = true; break; }
                else if ( c == ',' && depth == 0 ) { ++commas; }
                if ( !std::isspace( (unsigned char) c ) ) { any = true; }
            }
            if ( !closed ) { continue; }
            key.arity = any ? commas + 1 : 0;
        }
        heads.push_back( key );
    }
    return heads;
}

} // namespace lens
