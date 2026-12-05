#if !defined( _LENS_TEST_VT_SCREEN_HPP )
#define _LENS_TEST_VT_SCREEN_HPP

/**
 * @file vt-screen.hpp
 *
 * Just enough of a terminal to read back what lens drew -- gate G8.2.
 *
 * The golden screens are produced by `--script`, which never touches a
 * terminal, so "goldens identical to Linux at the same geometry" said
 * nothing about what a real terminal SHOWS. This folds the byte stream a
 * terminal receives back into a character grid, so a test can run the real
 * binary on a pty (POSIX) or a pseudo console (Windows), and compare what is
 * on the screen with the golden the same geometry produced headless.
 *
 * Deliberately small: what FTXUI and ConPTY actually emit, and nothing a
 * test needs a real emulator for. Printable text (UTF-8), CR, LF, BS, the
 * cursor movements (CUU, CUD, CUF, CUB, CHA, VPA, CUP), the erases (EL, ED,
 * ECH), insert and delete of characters, and the deferred wrap at the right
 * margin, which DECAWM (`?7l`, FTXUI sends it) switches off. Everything else
 * -- SGR, the other private modes, OSC titles, DCS queries, charset
 * selection -- moves nothing and is swallowed. Characters are one column
 * wide, which is all the screens it is pointed at contain.
 */

#include <string>
#include <vector>

namespace lens_test {

class VtScreen {
public:
    VtScreen( int width, int height )
        : m_width( width ), m_height( height ),
          m_rows( (std::size_t) height, std::u32string( (std::size_t) width, U' ' ) )
    {}

    void feed( const std::string& bytes )
    {
        for( unsigned char c : bytes ) {
            feedByte( c );
        }
    }

    /** The screen as text, one line per row, trailing blanks stripped -- as
     *  CellGrid::toText() writes it, so the two compare directly. */
    std::string text() const
    {
        std::string out;
        for( const std::u32string& row : m_rows ) {
            std::string line;
            for( char32_t ch : row ) {
                appendUtf8( line, ch );
            }
            std::size_t end = line.size();
            while( end > 0 && line[ end - 1 ] == ' ' ) {
                --end;
            }
            line.resize( end );
            out += line;
            out += "\n";
        }
        return out;
    }

private:
    /* Osc covers DCS too (ESC P ... ESC \\): both are strings to skip. */
    enum class State { Ground, Escape, Csi, Osc, OscEscape, Charset };

    void feedByte( unsigned char c )
    {
        switch( m_state ) {
        case State::Ground:    ground( c ); return;
        case State::Escape:    escape( c ); return;
        case State::Csi:       csi( c ); return;
        case State::Osc:
            if( c == 0x07 )      { m_state = State::Ground; }
            else if( c == 0x1b ) { m_state = State::OscEscape; }
            return;
        case State::OscEscape:
            m_state = ( c == '\\' ) ? State::Ground : State::Osc;
            return;
        case State::Charset:
            m_state = State::Ground;
            return;
        }
    }

    void ground( unsigned char c )
    {
        if( m_utf8Left > 0 ) {
            if( ( c & 0xC0 ) == 0x80 ) {
                m_utf8 = ( m_utf8 << 6 ) | ( c & 0x3F );
                if( --m_utf8Left == 0 ) {
                    print( m_utf8 );
                }
                return;
            }
            m_utf8Left = 0;   /* malformed: drop it, read c afresh */
        }

        if( c == 0x1b ) { m_state = State::Escape; return; }
        if( c == '\r' ) { m_x = 0; m_wrapPending = false; return; }
        if( c == '\n' || c == 0x0b || c == 0x0c ) { lineFeed(); return; }
        if( c == '\b' ) {
            if( m_x > 0 ) { --m_x; }
            m_wrapPending = false;
            return;
        }
        if( c < 0x20 || c == 0x7f ) {
            return;   /* BEL, NUL, SO/SI, ... move nothing */
        }
        if( c < 0x80 ) { print( c ); return; }
        if( ( c & 0xE0 ) == 0xC0 ) { m_utf8 = c & 0x1F; m_utf8Left = 1; return; }
        if( ( c & 0xF0 ) == 0xE0 ) { m_utf8 = c & 0x0F; m_utf8Left = 2; return; }
        if( ( c & 0xF8 ) == 0xF0 ) { m_utf8 = c & 0x07; m_utf8Left = 3; return; }
    }

    void escape( unsigned char c )
    {
        m_state = State::Ground;
        switch( c ) {
        case '[': m_state = State::Csi; m_params.clear(); m_private = false; return;
        case ']': case 'P': case 'X': case '^': case '_':
            m_state = State::Osc;   /* OSC, DCS, SOS, PM, APC: skipped whole */
            return;
        case '(': case ')': case '*': case '+': m_state = State::Charset; return;
        case '7': m_savedX = m_x; m_savedY = m_y; return;
        case '8': m_x = m_savedX; m_y = m_savedY; m_wrapPending = false; return;
        case 'D': lineFeed(); return;
        case 'E': m_x = 0; lineFeed(); return;
        case 'M': if( m_y > 0 ) { --m_y; } return;
        case 'c': clearAll(); m_x = m_y = 0; return;
        default:  return;   /* ESC =, ESC >, ... */
        }
    }

    void csi( unsigned char c )
    {
        if( c >= '0' && c <= '9' ) {
            m_params.push_back( (char) c );
            return;
        }
        if( c == ';' || c == ':' ) { m_params.push_back( ';' ); return; }
        if( c == '?' || c == '>' || c == '=' || c == '<' ) { m_private = true; return; }
        if( c >= 0x20 && c <= 0x2f ) { return; }   /* intermediates */

        m_state = State::Ground;
        if( m_private ) {
            /* DEC modes: only autowrap (7) moves anything. FTXUI turns it
             * off, and with it on, a full last row would scroll the screen. */
            if( ( c == 'h' || c == 'l' ) && m_params == "7" ) {
                m_autowrap = ( c == 'h' );
            }
            return;   /* alternate screen, cursor, mouse, ... */
        }

        const std::vector<int> p = numbers();
        const auto arg = [ & ]( std::size_t i, int fallback ) {
            return ( i < p.size() && p[i] > 0 ) ? p[i] : fallback;
        };
        const auto raw = [ & ]( std::size_t i ) {
            return i < p.size() ? p[i] : 0;
        };

        m_wrapPending = false;
        switch( c ) {
        case 'A': m_y = clampY( m_y - arg( 0, 1 ) ); break;
        case 'B': m_y = clampY( m_y + arg( 0, 1 ) ); break;
        case 'C': m_x = clampX( m_x + arg( 0, 1 ) ); break;
        case 'D': m_x = clampX( m_x - arg( 0, 1 ) ); break;
        case 'E': m_x = 0; m_y = clampY( m_y + arg( 0, 1 ) ); break;
        case 'F': m_x = 0; m_y = clampY( m_y - arg( 0, 1 ) ); break;
        case 'G': case '`': m_x = clampX( arg( 0, 1 ) - 1 ); break;
        case 'd': m_y = clampY( arg( 0, 1 ) - 1 ); break;
        case 'H': case 'f':
            m_y = clampY( arg( 0, 1 ) - 1 );
            m_x = clampX( arg( 1, 1 ) - 1 );
            break;
        case 'K': eraseInLine( raw( 0 ) ); break;
        case 'J': eraseInDisplay( raw( 0 ) ); break;
        case 'X': {
            const int n = arg( 0, 1 );
            for( int x = m_x; x < m_x + n && x < m_width; ++x ) { cell( x, m_y ) = U' '; }
            break;
        }
        case '@': {
            std::u32string& row = m_rows[ (std::size_t) m_y ];
            row.insert( (std::size_t) m_x, (std::size_t) arg( 0, 1 ), U' ' );
            row.resize( (std::size_t) m_width );
            break;
        }
        case 'P': {
            std::u32string& row = m_rows[ (std::size_t) m_y ];
            const std::size_t n = (std::size_t) arg( 0, 1 );
            row.erase( (std::size_t) m_x, n );
            row.resize( (std::size_t) m_width, U' ' );
            break;
        }
        default: break;   /* SGR (m), DSR (n), scroll regions, ... */
        }
    }

    std::vector<int> numbers() const
    {
        std::vector<int> out;
        int value = 0;
        bool any = false;
        for( char ch : m_params ) {
            if( ch == ';' ) { out.push_back( any ? value : 0 ); value = 0; any = false; }
            else { value = value * 10 + ( ch - '0' ); any = true; }
        }
        if( any || !m_params.empty() ) { out.push_back( any ? value : 0 ); }
        return out;
    }

    void print( char32_t ch )
    {
        if( m_wrapPending ) {
            m_x = 0;
            lineFeed();
        }
        cell( m_x, m_y ) = ch;
        if( m_x + 1 >= m_width ) {
            /* The margin: wrap on the NEXT glyph -- or, with autowrap off,
             * overwrite the last column. */
            m_wrapPending = m_autowrap;
        } else {
            ++m_x;
        }
    }

    void lineFeed()
    {
        m_wrapPending = false;
        if( m_y + 1 < m_height ) {
            ++m_y;
            return;
        }
        m_rows.erase( m_rows.begin() );
        m_rows.push_back( std::u32string( (std::size_t) m_width, U' ' ) );
    }

    void eraseInLine( int mode )
    {
        const int from = mode == 0 ? m_x : 0;
        const int to = mode == 1 ? m_x + 1 : m_width;
        for( int x = from; x < to && x < m_width; ++x ) { cell( x, m_y ) = U' '; }
    }

    void eraseInDisplay( int mode )
    {
        if( mode == 2 || mode == 3 ) { clearAll(); return; }
        eraseInLine( mode );
        if( mode == 0 ) {
            for( int y = m_y + 1; y < m_height; ++y ) { clearRow( y ); }
        } else {
            for( int y = 0; y < m_y; ++y ) { clearRow( y ); }
        }
    }

    void clearRow( int y ) { m_rows[ (std::size_t) y ].assign( (std::size_t) m_width, U' ' ); }
    void clearAll() { for( int y = 0; y < m_height; ++y ) { clearRow( y ); } }

    char32_t& cell( int x, int y ) { return m_rows[ (std::size_t) y ][ (std::size_t) x ]; }
    int clampX( int x ) const { return x < 0 ? 0 : ( x >= m_width ? m_width - 1 : x ); }
    int clampY( int y ) const { return y < 0 ? 0 : ( y >= m_height ? m_height - 1 : y ); }

    static void appendUtf8( std::string& out, char32_t ch )
    {
        if( ch < 0x80 ) {
            out += (char) ch;
        } else if( ch < 0x800 ) {
            out += (char) ( 0xC0 | ( ch >> 6 ) );
            out += (char) ( 0x80 | ( ch & 0x3F ) );
        } else if( ch < 0x10000 ) {
            out += (char) ( 0xE0 | ( ch >> 12 ) );
            out += (char) ( 0x80 | ( ( ch >> 6 ) & 0x3F ) );
            out += (char) ( 0x80 | ( ch & 0x3F ) );
        } else {
            out += (char) ( 0xF0 | ( ch >> 18 ) );
            out += (char) ( 0x80 | ( ( ch >> 12 ) & 0x3F ) );
            out += (char) ( 0x80 | ( ( ch >> 6 ) & 0x3F ) );
            out += (char) ( 0x80 | ( ch & 0x3F ) );
        }
    }

    int m_width;
    int m_height;
    std::vector<std::u32string> m_rows;
    int m_x = 0;
    int m_y = 0;
    int m_savedX = 0;
    int m_savedY = 0;
    bool m_wrapPending = false;
    bool m_autowrap = true;

    State m_state = State::Ground;
    std::string m_params;
    bool m_private = false;

    char32_t m_utf8 = 0;
    int m_utf8Left = 0;
};

} // namespace lens_test

#endif // _LENS_TEST_VT_SCREEN_HPP
