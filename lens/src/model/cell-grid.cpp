/**
 * @file cell-grid.cpp
 */

#include "cell-grid.hpp"

namespace lens {

namespace {

const Cell kBlankCell = Cell();

/*
 * Box drawing, as escapes rather than as literal glyphs.
 *
 * Two reasons, and the second is the one that bit. A named constant says
 * which corner it is, where the glyph itself renders ambiguously in many
 * editors and identically to its neighbours at small sizes. And an escape
 * means nothing about this file depends on the compiler agreeing that the
 * source is UTF-8 -- MSVC assumes the system codepage unless told otherwise,
 * and read `U'\u250C'` as several characters, which is error C2015.
 *
 * The build passes /utf-8 to MSVC as well, because string literals elsewhere
 * still need it. This makes the character constants correct even without it.
 */
const char32_t kBoxHorizontal = U'\u2500';   /* -- */
const char32_t kBoxVertical   = U'\u2502';   /* |  */
const char32_t kBoxTopLeft    = U'\u250C';
const char32_t kBoxTopRight   = U'\u2510';
const char32_t kBoxBottomLeft = U'\u2514';
const char32_t kBoxBottomRight= U'\u2518';

} // namespace

// ---------------------------------------------------------------------------

Attr monochrome( const Attr& attr )
{
    Attr out = attr;
    if( attr.colour == Colour::Selection ) {
        out.reverse = true;
    }
    out.colour = Colour::Default;
    return out;
}

bool colourAlone( const Attr& attr )
{
    switch( attr.colour ) {
    case Colour::Accent:
    case Colour::Warning:
    case Colour::Error:
        return !attr.bold && !attr.reverse && !attr.underline;
    case Colour::Default:
    case Colour::Dim:
    case Colour::Selection:
        return false;
    }
    return false;
}

CellGrid::CellGrid( int width, int height )
{
    resize( width, height );
}


void CellGrid::resize( int width, int height )
{
    m_width = width > 0 ? width : 0;
    m_height = height > 0 ? height : 0;
    m_cells.assign( (std::size_t) ( m_width * m_height ), Cell() );
}


const Cell& CellGrid::at( int x, int y ) const
{
    if( x < 0 || y < 0 || x >= m_width || y >= m_height ) {
        return kBlankCell;
    }
    return m_cells[ (std::size_t) ( y * m_width + x ) ];
}


void CellGrid::put( int x, int y, char32_t ch, const Attr& attr )
{
    if( x < 0 || y < 0 || x >= m_width || y >= m_height ) {
        return;
    }
    Cell& cell = m_cells[ (std::size_t) ( y * m_width + x ) ];
    cell.ch = ch;
    cell.marks.clear();
    cell.attr = attr;
}


void CellGrid::fill( int x, int y, int w, int h, char32_t ch, const Attr& attr )
{
    for( int row = y; row < y + h; ++row ) {
        for( int col = x; col < x + w; ++col ) {
            put( col, row, ch, attr );
        }
    }
}


int CellGrid::drawText( int x, int y, const std::string& utf8, int maxWidth,
                        const Attr& attr )
{
    if( maxWidth <= 0 ) {
        return 0;
    }

    int drawn = 0;

    /*
     * By cluster (G3.6): a base and its combining marks are one cell, so an
     * accent is drawn on its letter rather than dropped or pushed into the
     * next column -- and the width counted here is the width displayWidth()
     * reports, which is what every caller lays out with.
     */
    for( const Cluster& c : clusters( utf8 ) ) {
        const int w = c.width;
        if( 0 == w ) {
            continue;   /* a control character: never drawn */
        }

        if( drawn + w > maxWidth ) {
            break;   /* a wide character that would straddle the edge */
        }

        put( x + drawn, y, c.base, attr );
        if( !c.marks.empty() && x + drawn >= 0 && x + drawn < m_width
            && y >= 0 && y < m_height ) {
            m_cells[ (std::size_t) ( y * m_width + x + drawn ) ].marks = c.marks;
        }
        if( 2 == w ) {
            /*
             * The second column of a wide character is blanked rather than
             * left as it was, so the cell behind it cannot show through.
             * U+0000 marks it as a continuation for the terminal layer.
             */
            put( x + drawn + 1, y, 0, attr );
        }
        drawn += w;
    }

    return drawn;
}


void CellGrid::drawBox( int x, int y, int w, int h, const std::string& title,
                        const Attr& attr )
{
    if( w < 2 || h < 2 ) {
        /* Too small for a border; fill it so nothing shows through. */
        fill( x, y, w, h, U' ', attr );
        return;
    }

    for( int col = x + 1; col < x + w - 1; ++col ) {
        put( col, y, kBoxHorizontal, attr );
        put( col, y + h - 1, kBoxHorizontal, attr );
    }
    for( int row = y + 1; row < y + h - 1; ++row ) {
        put( x, row, kBoxVertical, attr );
        put( x + w - 1, row, kBoxVertical, attr );
    }

    put( x, y, kBoxTopLeft, attr );
    put( x + w - 1, y, kBoxTopRight, attr );
    put( x, y + h - 1, kBoxBottomLeft, attr );
    put( x + w - 1, y + h - 1, kBoxBottomRight, attr );

    if( title.empty() ) {
        return;
    }

    /* " title " inset one cell from the corner, truncated with an ellipsis. */
    const int available = w - 4;
    if( available <= 0 ) {
        return;
    }

    std::string shown = title;
    if( displayWidth( shown ) > available ) {
        /* Cut between clusters, never between a letter and its accent. */
        std::string truncated;
        int used = 0;
        for( const Cluster& c : clusters( shown ) ) {
            if( used + c.width > available - 1 ) {
                break;
            }
            truncated += shown.substr( c.begin, c.end - c.begin );
            used += c.width;
        }
        truncated += "…";
        shown = truncated;
    }

    put( x + 1, y, U' ', attr );
    const int drawn = drawText( x + 2, y, shown, available, attr );
    put( x + 2 + drawn, y, U' ', attr );
}


std::string CellGrid::toText() const
{
    std::string out;

    for( int y = 0; y < m_height; ++y ) {
        std::string line;
        for( int x = 0; x < m_width; ++x ) {
            const Cell& cell = at( x, y );
            if( 0 == cell.ch ) {
                continue;   /* the second column of a wide character */
            }
            line += encodeUtf8( cell.ch );
            for( char32_t mark : cell.marks ) {
                line += encodeUtf8( mark );
            }
        }

        /* Strip trailing blanks: see the header for why. */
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


bool CellGrid::operator == ( const CellGrid& o ) const
{
    return m_width == o.m_width && m_height == o.m_height
        && m_cells == o.m_cells;
}

bool findColourAlone( const CellGrid& grid, int& out_x, int& out_y )
{
    for( int y = 0; y < grid.height(); ++y ) {
        for( int x = 0; x < grid.width(); ++x ) {
            const Cell& cell = grid.at( x, y );
            if( cell.ch == U' ' || cell.ch == 0 ) {
                continue;
            }
            if( colourAlone( cell.attr ) ) {
                out_x = x;
                out_y = y;
                return true;
            }
        }
    }
    return false;
}

} // namespace lens
