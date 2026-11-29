/**
 * @file editor.cpp
 *
 * EditBuffer -- see editor.hpp for what it promises.
 */

#include "editor.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <sstream>

namespace lens {

namespace {

bool continuation( char c ) { return ( (unsigned char) c & 0xC0 ) == 0x80; }

/** Part of a word for C-Left/C-Right: Unify's `$var` and names, and any
 * non-ASCII character, which is far more often a letter than not. */
bool wordByte( char c )
{
    const unsigned char u = (unsigned char) c;
    return u >= 0x80 || ( u >= '0' && u <= '9' ) || ( u >= 'a' && u <= 'z' )
        || ( u >= 'A' && u <= 'Z' ) || u == '_' || u == '$';
}

} // namespace


EditBuffer::EditBuffer() {}

EditBuffer::EditBuffer( const std::string& text )
{
    setText( text );
}


void EditBuffer::setText( const std::string& text )
{
    m_storage.assign( text.begin(), text.end() );
    m_gapStart = m_gapEnd = m_storage.size();
    m_point = 0;
    m_undo.clear();
    m_redo.clear();
    m_burst = Burst::None;
    m_killing = false;
    m_vertical = false;
    m_linesValid = false;
}

// ---------------------------------------------------------------------------
// The gap
// ---------------------------------------------------------------------------

std::size_t EditBuffer::size() const
{
    return m_storage.size() - ( m_gapEnd - m_gapStart );
}


char EditBuffer::byteAt( std::size_t offset ) const
{
    return offset < m_gapStart ? m_storage[ offset ]
                               : m_storage[ offset + ( m_gapEnd - m_gapStart ) ];
}


std::string EditBuffer::text() const
{
    std::string out;
    out.reserve( size() );
    out.append( m_storage.begin(), m_storage.begin() + (std::ptrdiff_t) m_gapStart );
    out.append( m_storage.begin() + (std::ptrdiff_t) m_gapEnd, m_storage.end() );
    return out;
}


void EditBuffer::moveGap( std::size_t at )
{
    if( at < m_gapStart ) {
        const std::size_t n = m_gapStart - at;
        std::move_backward( m_storage.begin() + (std::ptrdiff_t) at,
                            m_storage.begin() + (std::ptrdiff_t) m_gapStart,
                            m_storage.begin() + (std::ptrdiff_t) m_gapEnd );
        m_gapStart -= n;
        m_gapEnd -= n;
    } else if( at > m_gapStart ) {
        const std::size_t n = at - m_gapStart;
        std::move( m_storage.begin() + (std::ptrdiff_t) m_gapEnd,
                   m_storage.begin() + (std::ptrdiff_t)( m_gapEnd + n ),
                   m_storage.begin() + (std::ptrdiff_t) m_gapStart );
        m_gapStart += n;
        m_gapEnd += n;
    }
}


void EditBuffer::rawInsert( std::size_t at, const std::string& text )
{
    moveGap( at );
    if( m_gapEnd - m_gapStart < text.size() ) {
        /* Grow, keeping the gap at `at`: everything after it moves right. */
        const std::size_t tail = m_storage.size() - m_gapEnd;
        const std::size_t grown = std::max( m_storage.size() * 2,
                                            m_storage.size() + text.size() + 64 );
        std::vector<char> storage( grown );
        std::copy( m_storage.begin(), m_storage.begin() + (std::ptrdiff_t) m_gapStart,
                   storage.begin() );
        std::copy( m_storage.begin() + (std::ptrdiff_t) m_gapEnd, m_storage.end(),
                   storage.end() - (std::ptrdiff_t) tail );
        m_storage.swap( storage );
        m_gapEnd = m_storage.size() - tail;
    }
    std::copy( text.begin(), text.end(), m_storage.begin() + (std::ptrdiff_t) m_gapStart );
    m_gapStart += text.size();
    m_linesValid = false;
}


std::string EditBuffer::rawErase( std::size_t at, std::size_t count )
{
    moveGap( at );
    const std::string gone( m_storage.begin() + (std::ptrdiff_t) m_gapEnd,
                            m_storage.begin() + (std::ptrdiff_t)( m_gapEnd + count ) );
    m_gapEnd += count;
    m_linesValid = false;
    return gone;
}

// ---------------------------------------------------------------------------
// Lines
// ---------------------------------------------------------------------------

void EditBuffer::indexLines() const
{
    if( m_linesValid ) { return; }
    m_lineStarts.clear();
    m_lineStarts.push_back( 0 );
    const std::size_t n = size();
    for( std::size_t i = 0; i < n; ++i ) {
        if( byteAt( i ) == '\n' ) { m_lineStarts.push_back( i + 1 ); }
    }
    m_linesValid = true;
}


std::size_t EditBuffer::lineCount() const
{
    indexLines();
    return m_lineStarts.size();
}


std::size_t EditBuffer::lineStart( std::size_t index ) const
{
    indexLines();
    return index < m_lineStarts.size() ? m_lineStarts[ index ] : size();
}


std::string EditBuffer::line( std::size_t index ) const
{
    indexLines();
    if( index >= m_lineStarts.size() ) { return std::string(); }
    const std::size_t from = m_lineStarts[ index ];
    const std::size_t to = index + 1 < m_lineStarts.size()
                               ? m_lineStarts[ index + 1 ] - 1   // not the newline
                               : size();
    std::string out;
    out.reserve( to - from );
    for( std::size_t i = from; i < to; ++i ) { out += byteAt( i ); }
    return out;
}


std::vector<std::string> EditBuffer::lines() const
{
    std::vector<std::string> out;
    const std::size_t n = lineCount();
    out.reserve( n );
    for( std::size_t i = 0; i < n; ++i ) { out.push_back( line( i ) ); }
    return out;
}


std::size_t EditBuffer::pointLine() const
{
    return lineOfOffset( m_point );
}


std::size_t EditBuffer::pointColumn() const
{
    return m_point - lineStart( pointLine() );
}

// ---------------------------------------------------------------------------
// Boundaries
// ---------------------------------------------------------------------------

/*
 * Boundaries are CLUSTER boundaries (G3.6 part 2): a letter and its accents,
 * a Hangul syllable spelled in jamo, an emoji and its skin tone, are one
 * step. A cluster never spans a newline, so the line holding `offset` is
 * all the text that can decide it.
 */
std::size_t EditBuffer::previousBoundary( std::size_t offset ) const
{
    if( offset == 0 ) { return 0; }
    const std::size_t lineIndex = lineOfOffset( offset );
    const std::size_t from = lineStart( lineIndex );
    if( offset == from ) { return offset - 1; }     // back over the newline
    return from + previousCluster( line( lineIndex ), offset - from );
}


std::size_t EditBuffer::nextBoundary( std::size_t offset ) const
{
    const std::size_t n = size();
    if( offset >= n ) { return n; }
    const std::size_t lineIndex = lineOfOffset( offset );
    const std::size_t from = lineStart( lineIndex );
    const std::string text = line( lineIndex );
    if( offset - from >= text.size() ) { return offset + 1; }   // over the newline
    return from + nextCluster( text, offset - from );
}


bool EditBuffer::onBoundary( std::size_t offset ) const
{
    const std::size_t lineIndex = lineOfOffset( offset );
    const std::size_t from = lineStart( lineIndex );
    return isClusterBoundary( line( lineIndex ), offset - from );
}


std::size_t EditBuffer::lineOfOffset( std::size_t offset ) const
{
    indexLines();
    return (std::size_t)( std::upper_bound( m_lineStarts.begin(), m_lineStarts.end(),
                                            offset ) - m_lineStarts.begin() ) - 1;
}


std::size_t EditBuffer::snapBack( std::size_t offset ) const
{
    if( onBoundary( offset ) ) { return offset; }
    const std::size_t lineIndex = lineOfOffset( offset );
    const std::size_t from = lineStart( lineIndex );
    const std::string text = line( lineIndex );
    std::size_t at = 0;
    while( true ) {
        const std::size_t next = nextCluster( text, at );
        if( from + next > offset || next == at ) { return from + at; }
        at = next;
    }
}


std::size_t EditBuffer::snapForward( std::size_t offset ) const
{
    const std::size_t back = snapBack( offset );
    return back == offset ? offset : nextBoundary( back );
}


// ---------------------------------------------------------------------------
// Undo history
// ---------------------------------------------------------------------------

void EditBuffer::endBurst()
{
    m_burst = Burst::None;
}


void EditBuffer::record( const Change& change, Burst burst )
{
    m_redo.clear();
    if( burst != Burst::None && burst == m_burst && !m_undo.empty() ) {
        Change& last = m_undo.back();
        if( burst == Burst::Typing && last.inserted
            && last.at + last.text.size() == change.at ) {
            last.text += change.text;
            last.pointAfter = change.pointAfter;
            return;
        }
        if( burst == Burst::Deleting && !last.inserted ) {
            if( change.at + change.text.size() == last.at ) {          // backwards
                last.text = change.text + last.text;
                last.at = change.at;
                last.pointAfter = change.pointAfter;
                return;
            }
            if( change.at == last.at ) {                               // forwards
                last.text += change.text;
                last.pointAfter = change.pointAfter;
                return;
            }
        }
    }
    m_undo.push_back( change );
    m_burst = burst;
}


void EditBuffer::apply( const Change& change, bool forward )
{
    if( change.inserted == forward ) {
        rawInsert( change.at, change.text );
    } else {
        rawErase( change.at, change.text.size() );
    }
}


bool EditBuffer::undo()
{
    m_killing = false;
    m_vertical = false;
    endBurst();
    if( m_undo.empty() ) { return false; }
    const Change change = m_undo.back();
    m_undo.pop_back();
    apply( change, false );
    m_point = change.pointBefore;
    m_redo.push_back( change );
    return true;
}


bool EditBuffer::redo()
{
    m_killing = false;
    m_vertical = false;
    endBurst();
    if( m_redo.empty() ) { return false; }
    const Change change = m_redo.back();
    m_redo.pop_back();
    apply( change, true );
    m_point = change.pointAfter;
    m_undo.push_back( change );
    return true;
}

// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------

void EditBuffer::insert( const std::string& text )
{
    m_killing = false;
    m_vertical = false;
    if( text.empty() ) { return; }
    Change change;
    change.inserted = true;
    change.at = m_point;
    change.text = text;
    change.pointBefore = m_point;
    rawInsert( m_point, text );
    /* Text that joins what follows it -- a letter typed before a lone
     * accent -- would leave the point inside the cluster it made. */
    change.pointAfter = snapForward( m_point + text.size() );
    m_point = change.pointAfter;
    /*
     * A burst of typing is one undo step; a newline is a step of its own
     * and ends the burst, so undo takes back a line at a time rather than
     * a whole session's typing.
     */
    const bool newline = text.find( '\n' ) != std::string::npos;
    record( change, newline ? Burst::None : Burst::Typing );
    if( newline ) { endBurst(); }
}


bool EditBuffer::backspace()
{
    m_killing = false;
    m_vertical = false;
    if( m_point == 0 ) { return false; }
    const std::size_t from = previousBoundary( m_point );
    Change change;
    change.inserted = false;
    change.at = from;
    change.pointBefore = m_point;
    change.text = rawErase( from, m_point - from );
    /* Deleting a newline can put a lone accent after a letter, and the
     * point inside the cluster that makes. */
    change.pointAfter = snapBack( from );
    m_point = change.pointAfter;
    record( change, Burst::Deleting );
    return true;
}


bool EditBuffer::deleteForward()
{
    m_killing = false;
    m_vertical = false;
    if( m_point >= size() ) { return false; }
    const std::size_t to = nextBoundary( m_point );
    Change change;
    change.inserted = false;
    change.at = m_point;
    change.pointBefore = m_point;
    change.text = rawErase( m_point, to - m_point );
    change.pointAfter = snapBack( m_point );
    m_point = change.pointAfter;
    record( change, Burst::Deleting );
    return true;
}


bool EditBuffer::killLine()
{
    m_vertical = false;
    const std::size_t n = size();
    if( m_point >= n ) { return false; }
    std::size_t to = m_point;
    if( byteAt( to ) == '\n' ) {
        to = m_point + 1;
    } else {
        while( to < n && byteAt( to ) != '\n' ) { ++to; }
    }
    Change change;
    change.inserted = false;
    change.at = m_point;
    change.pointBefore = m_point;
    change.text = rawErase( m_point, to - m_point );
    change.pointAfter = snapBack( m_point );
    m_point = change.pointAfter;
    record( change, Burst::None );

    if( m_killing && !m_killRing.empty() ) {
        m_killRing.front() += change.text;
    } else {
        m_killRing.push_front( change.text );
        while( m_killRing.size() > kKillRingDepth ) { m_killRing.pop_back(); }
    }
    m_killing = true;
    return true;
}


bool EditBuffer::yank()
{
    if( m_killRing.empty() ) {
        m_killing = false;
        m_vertical = false;
        return false;
    }
    insertStep( m_killRing.front() );   // a yank is one step, whatever it holds
    return true;
}


void EditBuffer::insertStep( const std::string& text )
{
    m_killing = false;
    m_vertical = false;
    if( text.empty() ) { return; }
    Change change;
    change.inserted = true;
    change.at = m_point;
    change.text = text;
    change.pointBefore = m_point;
    rawInsert( m_point, text );
    change.pointAfter = snapForward( m_point + text.size() );
    m_point = change.pointAfter;
    record( change, Burst::None );
}

// ---------------------------------------------------------------------------
// Movement
// ---------------------------------------------------------------------------

void EditBuffer::setPoint( std::size_t offset )
{
    m_killing = false;
    m_vertical = false;
    endBurst();
    const std::size_t n = size();
    if( offset > n ) { offset = n; }
    while( offset > 0 && offset < n && continuation( byteAt( offset ) ) ) { --offset; }
    m_point = snapBack( offset );
}


void EditBuffer::moveLeft()  { setPoint( previousBoundary( m_point ) ); }
void EditBuffer::moveRight() { setPoint( nextBoundary( m_point ) ); }

void EditBuffer::moveLineStart() { setPoint( lineStart( pointLine() ) ); }

void EditBuffer::moveLineEnd()
{
    const std::size_t lineIndex = pointLine();
    setPoint( lineStart( lineIndex ) + line( lineIndex ).size() );
}


void EditBuffer::setVerticalGoal()
{
    if( m_vertical ) { return; }
    /* In COLUMNS, as the screen has them: across a line of ideographs the
     * cursor stays over the same place, not the same character count. */
    const std::string text = line( pointLine() );
    m_goalColumn = (std::size_t) displayWidth( text.substr( 0, pointColumn() ) );
}


std::size_t EditBuffer::offsetAtColumn( std::size_t lineIndex, std::size_t column ) const
{
    /* The last place on the line at or before `column`: a wide character
     * the column falls inside is not entered. */
    const std::string text = line( lineIndex );
    std::size_t used = 0;
    std::size_t at = 0;
    for( const Cluster& c : clusters( text ) ) {
        if( used + (std::size_t) c.width > column ) { break; }
        used += (std::size_t) c.width;
        at = c.end;
    }
    return lineStart( lineIndex ) + at;
}


void EditBuffer::moveUp()
{
    /* Even when there is no line to go to: any command between two kills
     * starts a new kill-ring entry, and ends a burst of typing. */
    m_killing = false;
    endBurst();
    setVerticalGoal();
    const std::size_t lineIndex = pointLine();
    if( lineIndex == 0 ) { return; }
    const std::size_t goal = m_goalColumn;
    setPoint( offsetAtColumn( lineIndex - 1, goal ) );
    m_vertical = true;
    m_goalColumn = goal;
}


void EditBuffer::moveDown()
{
    m_killing = false;
    endBurst();
    setVerticalGoal();
    const std::size_t lineIndex = pointLine();
    if( lineIndex + 1 >= lineCount() ) { return; }
    const std::size_t goal = m_goalColumn;
    setPoint( offsetAtColumn( lineIndex + 1, goal ) );
    m_vertical = true;
    m_goalColumn = goal;
}


void EditBuffer::moveWordRight()
{
    const std::size_t n = size();
    std::size_t at = m_point;
    while( at < n && !wordByte( byteAt( at ) ) ) { at = nextBoundary( at ); }
    while( at < n && wordByte( byteAt( at ) ) )  { at = nextBoundary( at ); }
    setPoint( at );
}


void EditBuffer::moveWordLeft()
{
    std::size_t at = m_point;
    while( at > 0 && !wordByte( byteAt( previousBoundary( at ) ) ) ) { at = previousBoundary( at ); }
    while( at > 0 && wordByte( byteAt( previousBoundary( at ) ) ) )  { at = previousBoundary( at ); }
    setPoint( at );
}


void EditBuffer::moveParagraphUp()
{
    /* To the nearest empty line above, or the start: Emacs's M-{. */
    std::size_t lineIndex = pointLine();
    while( lineIndex > 0 ) {
        --lineIndex;
        if( line( lineIndex ).empty() ) { setPoint( lineStart( lineIndex ) ); return; }
    }
    setPoint( 0 );
}


void EditBuffer::moveParagraphDown()
{
    const std::size_t count = lineCount();
    std::size_t lineIndex = pointLine();
    while( lineIndex + 1 < count ) {
        ++lineIndex;
        if( line( lineIndex ).empty() ) { setPoint( lineStart( lineIndex ) ); return; }
    }
    setPoint( size() );
}


void EditBuffer::moveBufferStart() { setPoint( 0 ); }
void EditBuffer::moveBufferEnd()   { setPoint( size() ); }

// ---------------------------------------------------------------------------
// Invariants
// ---------------------------------------------------------------------------

std::string EditBuffer::brokenInvariant() const
{
    std::ostringstream why;
    if( m_gapStart > m_gapEnd || m_gapEnd > m_storage.size() ) {
        why << "the gap [" << m_gapStart << ", " << m_gapEnd << ") is outside "
            << m_storage.size() << " bytes of storage";
        return why.str();
    }
    const std::size_t n = size();
    if( m_point > n ) {
        why << "the point " << m_point << " is past the end " << n;
        return why.str();
    }
    if( m_point < n && continuation( byteAt( m_point ) ) ) {
        why << "the point " << m_point << " is inside a codepoint";
        return why.str();
    }
    if( !onBoundary( m_point ) ) {
        why << "the point " << m_point << " is inside a character (between a "
            << "base and its marks)";
        return why.str();
    }
    const std::string whole = text();
    std::string joined;
    const std::vector<std::string> all = lines();
    for( std::size_t i = 0; i < all.size(); ++i ) {
        if( i > 0 ) { joined += '\n'; }
        joined += all[i];
    }
    if( joined != whole ) {
        return "the line index disagrees with the text";
    }
    return std::string();
}

} // namespace lens
