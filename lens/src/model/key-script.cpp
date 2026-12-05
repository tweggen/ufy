/**
 * @file key-script.cpp
 */

#include "key-script.hpp"
#include "unicode.hpp"

#include <cstdlib>
#include <sstream>

namespace lens {

bool parseGeometry( const std::string& text, int& out_w, int& out_h )
{
    const std::string::size_type x = text.find_first_of( "xX" );
    if( x == std::string::npos ) {
        return false;
    }
    out_w = std::atoi( text.substr( 0, x ).c_str() );
    out_h = std::atoi( text.substr( x + 1 ).c_str() );
    return out_w > 0 && out_h > 0;
}


bool parseKeyScript( const std::string& text, const std::string& path,
                     std::vector<ScriptStep>& out_steps, std::string& out_error )
{
    std::istringstream in( text );
    std::string line;
    int lineNumber = 0;
    while( std::getline( in, line ) ) {
        ++lineNumber;

        {
            const std::string::size_type lead = line.find_first_not_of( " \t\r" );
            const bool isType =
                lead != std::string::npos
                && line.compare( lead, 5, "type " ) == 0;
            if( !isType ) {
                const std::string::size_type hash = line.find( '#' );
                if( hash != std::string::npos ) {
                    line = line.substr( 0, hash );
                }
            }
        }
        if( line.find_first_not_of( " \t\r" ) == std::string::npos ) {
            continue;
        }

        const std::string::size_type first = line.find_first_not_of( " \t\r" );
        const std::string trimmed = line.substr( first );

        if( trimmed.compare( 0, 5, "type " ) == 0 ) {
            /*
             * Literal text, one key per character. Without this a script
             * that types a goal is forty `U+0063` lines, which nobody can
             * read and therefore nobody will maintain -- and an unreadable
             * repro script is not a repro script.
             *
             * Note it deliberately does NOT strip a trailing `#`: a comment
             * marker inside typed text is text. Comments are only stripped
             * from lines that are not `type`.
             */
            const std::string text = line.substr( first + 5 );
            ScriptStep step;
            step.kind = ScriptStep::Kind::Keys;
            const std::vector<char32_t> codepoints = decodeUtf8( text );
            for( std::size_t i = 0; i < codepoints.size(); ++i ) {
                step.keys.push_back( Key::character( codepoints[i] ) );
            }
            if( !step.keys.empty() ) {
                out_steps.push_back( step );
            }
            continue;
        }

        if( trimmed.compare( 0, 7, "resize " ) == 0 ) {
            ScriptStep step;
            step.kind = ScriptStep::Kind::Resize;
            if( !parseGeometry( trimmed.substr( 7 ), step.width, step.height ) ) {
                std::ostringstream os;
                os << path << ":" << lineNumber << ": cannot parse geometry '"
                   << trimmed.substr( 7 ) << "'";
                out_error = os.str();
                return false;
            }
            out_steps.push_back( step );
            continue;
        }

        ScriptStep step;
        step.kind = ScriptStep::Kind::Keys;
        if( !parseKeySeq( trimmed, step.keys ) ) {
            std::ostringstream os;
            os << path << ":" << lineNumber << ": cannot parse key sequence '"
               << trimmed << "'";
            out_error = os.str();
            return false;
        }
        out_steps.push_back( step );
    }
    return true;
}

} // namespace lens
