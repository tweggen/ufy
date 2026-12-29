/**
 * @file config.cpp
 */

#include "config.hpp"
#include "profile.hpp"

#include <cctype>
#include <sstream>

namespace lens {

namespace {

std::string trim( const std::string& text )
{
    const std::string::size_type begin = text.find_first_not_of( " \t\r" );
    if( begin == std::string::npos ) {
        return std::string();
    }
    const std::string::size_type end = text.find_last_not_of( " \t\r" );
    return text.substr( begin, end - begin + 1 );
}

bool isBareKeyChar( char c )
{
    return std::isalnum( (unsigned char) c ) || c == '_' || c == '-';
}

/**
 * A TOML basic string starting at text[at] == '"'. Sets `out` and moves
 * `at` past the closing quote; false, with `why`, if there is none.
 */
bool readString( const std::string& text, std::size_t& at, std::string& out,
                 std::string& why )
{
    out.clear();
    for( ++at; at < text.size(); ++at ) {
        const char c = text[at];
        if( c == '"' ) {
            ++at;
            return true;
        }
        if( c == '\\' ) {
            if( ++at >= text.size() ) { break; }
            switch( text[at] ) {
            case '"':  out += '"'; break;
            case '\\': out += '\\'; break;
            case 't':  out += '\t'; break;
            case 'n':  out += '\n'; break;
            default:
                why = std::string( "unknown escape \\" ) + text[at];
                return false;
            }
            continue;
        }
        out += c;
    }
    why = "a string that does not end";
    return false;
}

/** Everything after `at` must be blank or a comment. */
bool restIsEmpty( const std::string& text, std::size_t at )
{
    const std::string rest = trim( text.substr( at ) );
    return rest.empty() || rest[0] == '#';
}

std::string where( const std::string& name, int line )
{
    std::ostringstream os;
    os << name << ":" << line << ": ";
    return os.str();
}

} // namespace


Config parseConfig( const std::string& text, const std::string& name )
{
    Config config;
    std::string table;

    std::istringstream in( text );
    std::string raw;
    int line = 0;
    while( std::getline( in, raw ) ) {
        ++line;
        const std::string l = trim( raw );
        if( l.empty() || l[0] == '#' ) {
            continue;
        }

        if( l[0] == '[' ) {
            const std::string::size_type close = l.find( ']' );
            const std::string inside =
                close == std::string::npos ? std::string() : trim( l.substr( 1, close - 1 ) );
            bool bare = !inside.empty();
            for( char c : inside ) {
                bare = bare && ( isBareKeyChar( c ) || c == '.' );
            }
            if( close == std::string::npos || !bare || !restIsEmpty( l, close + 1 ) ) {
                config.problems.push_back( where( name, line ) + "cannot read the table header '"
                                           + l + "'" );
                continue;
            }
            table = inside;
            continue;
        }

        /* key = "value" */
        ConfigEntry entry;
        entry.table = table;
        entry.line = line;
        std::size_t at = 0;
        std::string why;
        if( l[0] == '"' ) {
            if( !readString( l, at, entry.key, why ) ) {
                config.problems.push_back( where( name, line ) + why );
                continue;
            }
        } else {
            while( at < l.size() && isBareKeyChar( l[at] ) ) {
                ++at;
            }
            entry.key = l.substr( 0, at );
        }
        while( at < l.size() && ( l[at] == ' ' || l[at] == '\t' ) ) {
            ++at;
        }
        if( entry.key.empty() || at >= l.size() || l[at] != '=' ) {
            config.problems.push_back( where( name, line ) + "expected key = \"value\", not '"
                                       + l + "'" );
            continue;
        }
        ++at;
        while( at < l.size() && ( l[at] == ' ' || l[at] == '\t' ) ) {
            ++at;
        }
        if( at >= l.size() || l[at] != '"' ) {
            config.problems.push_back( where( name, line ) + "the value of '" + entry.key
                                       + "' must be a quoted string" );
            continue;
        }
        if( !readString( l, at, entry.value, why ) ) {
            config.problems.push_back( where( name, line ) + why );
            continue;
        }
        if( !restIsEmpty( l, at ) ) {
            config.problems.push_back( where( name, line ) + "something after the value of '"
                                       + entry.key + "'" );
            continue;
        }
        config.entries.push_back( entry );
    }
    return config;
}


std::vector<std::string> applyConfig( const Config& config, const std::string& name,
                                      const CommandTable& commands, Keymap& keymap,
                                      const std::string& profile )
{
    std::vector<std::string> problems;
    std::vector<std::string> unknownTables;

    /* The settings before any table, the profile above all: it goes under
     * every binding below, wherever in the file it stands. */
    if( !profile.empty() ) {
        const std::string why = applyKeyProfile( profile, commands, keymap );
        if( !why.empty() ) {
            problems.push_back( why );
        }
    }
    for( const ConfigEntry& entry : config.entries ) {
        if( !entry.table.empty() ) {
            continue;
        }
        if( entry.key != "profile" ) {
            problems.push_back( where( name, entry.line ) + "lens knows no setting '" + entry.key
                                + "' outside a table; only profile" );
            continue;
        }
        const std::string why = isKeyProfile( entry.value ) && !profile.empty()
            ? std::string()   /* the command line chose another */
            : applyKeyProfile( entry.value, commands, keymap );
        if( !why.empty() ) {
            problems.push_back( where( name, entry.line ) + why );
        }
    }

    for( const ConfigEntry& entry : config.entries ) {
        if( entry.table.empty() ) {
            continue;
        }
        if( entry.table != "keys" ) {
            const std::string& table = entry.table;
            bool said = false;
            for( const std::string& t : unknownTables ) { said = said || t == table; }
            if( !said ) {
                unknownTables.push_back( table );
                problems.push_back( where( name, entry.line ) + "lens knows no table ["
                                    + table + "]; only [keys]" );
            }
            continue;
        }

        KeySeq seq;
        if( !parseKeySeq( entry.key, seq ) || seq.empty() ) {
            problems.push_back( where( name, entry.line ) + "cannot read the key '"
                                + entry.key + "'" );
            continue;
        }

        if( entry.value.empty() ) {
            keymap.unbind( seq );
            continue;
        }
        if( !commands.find( entry.value ) ) {
            problems.push_back( where( name, entry.line ) + "no command '" + entry.value
                                + "' -- " + keymap.respell( "M-x" ) + " lists every one" );
            continue;
        }

        /* Replaces what the key ran; refused only if it would be ambiguous. */
        const std::string before = keymap.lookup( seq );
        keymap.unbind( seq );
        const std::string why = keymap.bind( seq, entry.value );
        if( !why.empty() ) {
            if( !before.empty() ) {
                keymap.bind( seq, before );
            }
            problems.push_back( where( name, entry.line ) + why );
        }
    }
    return problems;
}

} // namespace lens
