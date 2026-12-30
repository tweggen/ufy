/**
 * @file rule-text.cpp
 */

#include "rule-text.hpp"

#include "completion.hpp"

#include <cctype>

namespace lens {

namespace {

bool digit( char c ) { return c >= '0' && c <= '9'; }

bool nameChar( char c )
{
    return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || digit( c ) || c == '_';
}

bool space( char c ) { return std::isspace( (unsigned char) c ) != 0; }

std::size_t skipSpace( const std::string& code, std::size_t i )
{
    while ( i < code.size() && space( code[i] ) ) { ++i; }
    return i;
}

/**
 * The arguments of the list opening at `open`: how many, and one past its
 * `)`. False if it never closes.
 */
bool argumentList( const std::string& code, std::size_t open,
                   std::uint32_t& count, std::size_t& after )
{
    int depth = 0;
    bool any = false;
    count = 0;
    for ( std::size_t i = open + 1; i < code.size(); ++i ) {
        const char c = code[i];
        if ( c == ')' && depth == 0 ) {
            count = any ? count + 1 : 0;
            after = i + 1;
            return true;
        }
        if ( c == '(' || c == '[' || c == '{' ) { ++depth; }
        else if ( ( c == ')' || c == ']' || c == '}' ) && depth > 0 ) { --depth; }
        else if ( c == ',' && depth == 0 ) { ++count; }
        if ( !space( c ) ) { any = true; }
    }
    return false;
}

/** What an open bracket holds, as far as goals are concerned. */
enum class Inside {
    Body,      //!< `{ ... }` of a clause, a query, an if or a loop: statements
    Goals,     //!< `( ... )` of if, for, assert, retract: a goal, `;` another
    Findall,   //!< a goal after the first comma
    Data       //!< arguments, an array, a map
};

} // namespace


std::vector<RuleName> ruleNames( const std::string& text )
{
    const std::string code = codeOnly( text );
    std::vector<RuleName> out;
    std::vector<Inside> open;

    bool goalNext = true;    /* a statement can begin here */
    bool bodyNext = false;   /* a `{` here opens statements, not a map */

    std::size_t i = 0;
    while ( i < code.size() ) {
        const char c = code[i];
        if ( space( c ) ) { ++i; continue; }
        const bool top = open.empty();
        const bool statements = top || open.back() == Inside::Body
                             || open.back() == Inside::Goals;

        if ( c == '$' ) {
            for ( ++i; i < code.size() && nameChar( code[i] ); ) { ++i; }
            goalNext = false;
            continue;
        }
        if ( nameChar( c ) ) {
            const std::size_t begin = i;
            while ( i < code.size() && nameChar( code[i] ) ) { ++i; }
            const std::string name = code.substr( begin, i - begin );
            const std::size_t after = skipSpace( code, i );
            const bool list = after < code.size() && code[after] == '(';
            const bool goal = goalNext && !digit( c );
            goalNext = false;

            if ( list && name == "findall" ) {
                open.push_back( Inside::Findall );
                i = after + 1;
                continue;
            }
            if ( !goal ) { continue; }
            if ( list && !top && ( name == "if" || name == "for" || name == "foreach" ) ) {
                open.push_back( name == "foreach" ? Inside::Data : Inside::Goals );
                goalNext = name != "foreach";
                i = after + 1;
                continue;
            }
            if ( top && name == "query" && after < code.size() && code[after] == '{' ) {
                bodyNext = true;
                continue;
            }

            RuleName found;
            found.begin = begin;
            found.end = i;
            found.key.name = name;
            found.head = top;
            std::size_t past = after;
            if ( list && !argumentList( code, after, found.key.arity, past ) ) {
                past = code.size();   /* half typed: nothing to go by */
                bodyNext = false;
                continue;
            }
            /* A goal is all of its statement: `size( $x ) = $y;` compares a
             * term, and `red == $c;` an atom. */
            past = skipSpace( code, past );
            const bool whole = past == code.size() || code[past] == ';' || code[past] == ')'
                            || code[past] == '}' || ( top && code[past] == '{' );
            if ( whole ) { out.push_back( found ); }
            if ( list && !top && ( name == "assert" || name == "retract" ) ) {
                open.push_back( Inside::Goals );
                goalNext = true;
                i = after + 1;
                continue;
            }
            bodyNext = top;
            continue;
        }

        ++i;
        switch ( c ) {
        case '!':
            /* `!goal`; `!=` comes after an operand, where no goal begins. */
            break;
        case '(':
        case '[':
            open.push_back( Inside::Data );
            goalNext = false;
            break;
        case '{':
            /* A map is only ever where a term is; a body follows its head. */
            open.push_back( bodyNext ? Inside::Body : Inside::Data );
            goalNext = bodyNext;
            bodyNext = false;
            break;
        case ')':
        case ']':
        case '}': {
            const Inside was = top ? Inside::Data : open.back();
            if ( !top ) { open.pop_back(); }
            goalNext = c == '}' && was == Inside::Body;
            /* `if( ... )` and the loops are followed by their body; so is a
             * clause's head, whatever its arguments were. */
            bodyNext = c == ')' && ( open.empty() || open.back() == Inside::Body );
            break;
        }
        case ';':
            goalNext = statements;
            bodyNext = false;
            break;
        case ',':
            goalNext = !top && open.back() == Inside::Findall;
            break;
        default:
            goalNext = false;
            bodyNext = false;
            break;
        }
    }
    return out;
}


std::string renamedRule( const std::string& text, const us::PredicateKey& key,
                         const std::string& name )
{
    std::string out;
    std::size_t at = 0;
    for ( const RuleName& found : ruleNames( text ) ) {
        if ( found.key.name != key.name || found.key.arity != key.arity ) { continue; }
        out += text.substr( at, found.begin - at ) + name;
        at = found.end;
    }
    return out + text.substr( at );
}


bool callsRule( const std::string& text, const us::PredicateKey& key )
{
    for ( const RuleName& found : ruleNames( text ) ) {
        if ( !found.head && found.key.name == key.name && found.key.arity == key.arity ) {
            return true;
        }
    }
    return false;
}


bool isRuleName( const std::string& name )
{
    if ( name.empty() || digit( name[0] ) ) { return false; }
    for ( char c : name ) {
        if ( !nameChar( c ) ) { return false; }
    }
    return true;
}

} // namespace lens
