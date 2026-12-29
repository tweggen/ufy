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
    m_blockBegin = m_blockEnd = std::string::npos;
    m_blockHidden = false;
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
    /* Text put against either edge of the block is outside it. */
    if( m_blockBegin != std::string::npos && m_blockBegin >= at ) { m_blockBegin += text.size(); }
    if( m_blockEnd != std::string::npos && m_blockEnd > at )      { m_blockEnd += text.size(); }
}


std::string EditBuffer::rawErase( std::size_t at, std::size_t count )
{
    moveGap( at );
    const std::string gone( m_storage.begin() + (std::ptrdiff_t) m_gapEnd,
                            m_storage.begin() + (std::ptrdiff_t)( m_gapEnd + count ) );
    m_gapEnd += count;
    m_linesValid = false;
    for( std::size_t* mark : { &m_blockBegin, &m_blockEnd } ) {
        if( *mark != std::string::npos && *mark > at ) {
            *mark = *mark > at + count ? *mark - count : at;
        }
    }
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
    bool more = true;
    while( more && !m_undo.empty() ) {
        const Change change = m_undo.back();
        m_undo.pop_back();
        apply( change, false );
        m_point = change.pointBefore;
        m_redo.push_back( change );
        more = change.joined;
    }
    return true;
}


bool EditBuffer::redo()
{
    m_killing = false;
    m_vertical = false;
    endBurst();
    if( m_redo.empty() ) { return false; }
    do {
        const Change change = m_redo.back();
        m_redo.pop_back();
        apply( change, true );
        m_point = change.pointAfter;
        m_undo.push_back( change );
    } while( !m_redo.empty() && m_redo.back().joined );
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
    kill( m_point, to, m_point, m_killing );
    m_killing = true;
    return true;
}


void EditBuffer::kill( std::size_t from, std::size_t to, std::size_t pointAfter, bool append )
{
    const std::string gone = eraseStep( from, to, pointAfter );
    if( append && !m_killRing.empty() ) {
        m_killRing.front() += gone;
    } else {
        m_killRing.push_front( gone );
        while( m_killRing.size() > kKillRingDepth ) { m_killRing.pop_back(); }
    }
}


std::string EditBuffer::eraseStep( std::size_t from, std::size_t to, std::size_t pointAfter )
{
    Change change;
    change.inserted = false;
    change.at = from;
    change.pointBefore = m_point;
    change.text = rawErase( from, to - from );
    change.pointAfter = snapBack( std::min( pointAfter, size() ) );
    m_point = change.pointAfter;
    record( change, Burst::None );
    return change.text;
}


void EditBuffer::insertStepAt( std::size_t at, const std::string& text, std::size_t pointAfter,
                               bool joined )
{
    Change change;
    change.inserted = true;
    change.at = at;
    change.text = text;
    change.pointBefore = m_point;
    change.joined = joined;
    rawInsert( at, text );
    change.pointAfter = snapBack( std::min( pointAfter, size() ) );
    m_point = change.pointAfter;
    record( change, Burst::None );
}


bool EditBuffer::deleteLine()
{
    m_vertical = false;
    const std::size_t index = pointLine();
    const std::size_t from = lineStart( index );
    const std::size_t to = lineStart( index + 1 );   // past the last line: the end
    if( from == to ) { return false; }
    setVerticalGoal();
    const std::size_t goal = m_goalColumn;
    kill( from, to, from, m_killing );
    m_point = offsetAtColumn( index, goal );
    m_undo.back().pointAfter = m_point;
    m_killing = true;
    return true;
}


bool EditBuffer::deleteWordRight()
{
    m_vertical = false;
    const std::size_t n = size();
    if( m_point >= n ) { return false; }
    const auto blank = [ this ]( std::size_t at ) {
        return byteAt( at ) == ' ' || byteAt( at ) == '\t';
    };
    std::size_t to = m_point;
    if( byteAt( to ) == '\n' ) {
        ++to;
    } else {
        if( wordByte( byteAt( to ) ) ) {
            while( to < n && wordByte( byteAt( to ) ) ) { to = nextBoundary( to ); }
        } else if( !blank( to ) ) {
            to = nextBoundary( to );
        }
        while( to < n && blank( to ) ) { to = nextBoundary( to ); }
    }
    kill( m_point, to, m_point, m_killing );
    m_killing = true;
    return true;
}


void EditBuffer::openLine()
{
    m_killing = false;
    m_vertical = false;
    insertStepAt( m_point, "\n", m_point, false );
}

// ---------------------------------------------------------------------------
// The block
// ---------------------------------------------------------------------------

void EditBuffer::setBlockBegin()
{
    m_killing = false;
    m_blockBegin = m_point;
    m_blockHidden = false;
}


void EditBuffer::setBlockEnd()
{
    m_killing = false;
    m_blockEnd = m_point;
    m_blockHidden = false;
}


bool EditBuffer::markWord()
{
    m_killing = false;
    std::size_t from = m_point;
    std::size_t to = m_point;
    while( from > 0 && wordByte( byteAt( previousBoundary( from ) ) ) ) { from = previousBoundary( from ); }
    while( to < size() && wordByte( byteAt( to ) ) ) { to = nextBoundary( to ); }
    if( from == to ) { return false; }
    m_blockBegin = from;
    m_blockEnd = to;
    m_blockHidden = false;
    return true;
}


void EditBuffer::toggleBlockHidden()
{
    m_killing = false;
    m_blockHidden = !m_blockHidden;
}


/* An edit can put a mark inside a character -- an accent typed after a letter
 * that ended the block. The block is then all of that character. */
std::size_t EditBuffer::blockBegin() const
{
    return m_blockBegin == std::string::npos ? 0 : snapBack( m_blockBegin );
}


std::size_t EditBuffer::blockEnd() const
{
    return m_blockEnd == std::string::npos ? 0 : snapForward( m_blockEnd );
}


bool EditBuffer::blockVisible() const
{
    return !m_blockHidden && m_blockBegin != std::string::npos
        && m_blockEnd != std::string::npos && m_blockBegin < m_blockEnd;
}


std::string EditBuffer::blockText() const
{
    return blockVisible() ? text().substr( blockBegin(), blockEnd() - blockBegin() )
                          : std::string();
}


void EditBuffer::insertBlock( const std::string& text )
{
    m_killing = false;
    m_vertical = false;
    const std::size_t at = m_point;
    insertStepAt( at, text, at, false );
    m_blockBegin = at;
    m_blockEnd = at + text.size();
    m_blockHidden = false;
}


bool EditBuffer::copyBlock()
{
    m_killing = false;
    m_vertical = false;
    if( !blockVisible() ) { return false; }
    insertBlock( blockText() );
    return true;
}


bool EditBuffer::moveBlock()
{
    m_killing = false;
    m_vertical = false;
    if( !blockVisible() ) { return false; }
    const std::size_t from = blockBegin();
    const std::size_t to = blockEnd();
    if( m_point >= from && m_point <= to ) { return false; }
    const std::size_t at = m_point < from ? m_point : m_point - ( to - from );
    const std::string block = eraseStep( from, to, at );
    insertStepAt( at, block, at, true );
    m_blockBegin = at;
    m_blockEnd = at + block.size();
    return true;
}


bool EditBuffer::deleteBlock()
{
    m_killing = false;
    m_vertical = false;
    if( !blockVisible() ) { return false; }
    const std::size_t from = blockBegin();
    const std::size_t to = blockEnd();
    kill( from, to,
          m_point <= from ? m_point : m_point >= to ? m_point - ( to - from ) : from, false );
    return true;
}

// ---------------------------------------------------------------------------
// Finding
// ---------------------------------------------------------------------------

std::size_t EditBuffer::findWhole( const std::string& text, const std::string& what,
                                   std::size_t from, std::size_t to ) const
{
    if( what.empty() ) { return std::string::npos; }
    for( std::size_t at = text.find( what, from );
         at != std::string::npos && at + what.size() <= to; at = text.find( what, at + 1 ) ) {
        if( onBoundary( at ) && onBoundary( at + what.size() ) ) { return at; }
    }
    return std::string::npos;
}


EditBuffer::Found EditBuffer::find( const std::string& what )
{
    const std::string all = text();
    Found found = Found::Yes;
    std::size_t at = findWhole( all, what, m_point, all.size() );
    if( at == std::string::npos ) {
        found = Found::Wrapped;
        at = findWhole( all, what, 0, all.size() );
    }
    if( at == std::string::npos ) { return Found::No; }
    setPoint( at + what.size() );
    return found;
}


std::size_t EditBuffer::replaceAll( const std::string& what, const std::string& with )
{
    m_killing = false;
    m_vertical = false;
    const std::string all = text();
    const bool inBlock = blockVisible();
    const std::size_t end = inBlock ? blockEnd() : all.size();

    std::vector<std::size_t> places;
    for( std::size_t at = findWhole( all, what, inBlock ? blockBegin() : 0, end );
         at != std::string::npos; at = findWhole( all, what, at + what.size(), end ) ) {
        places.push_back( at );
    }
    if( places.empty() || what == with ) { return places.size(); }

    /* Where an offset into the old text is in the new one; one inside a
     * replaced piece goes to the piece's end. */
    const auto moved = [ & ]( std::size_t offset ) {
        if( offset == std::string::npos ) { return offset; }
        std::size_t before = 0;
        while( before < places.size() && places[before] + what.size() <= offset ) { ++before; }
        std::size_t to = offset;
        if( before < places.size() && places[before] < offset ) {
            to = places[before] + what.size();
            ++before;
        }
        return to - before * what.size() + before * with.size();
    };

    /* One span out and one in, whatever the count: from the first to the last. */
    const std::size_t first = places.front();
    const std::size_t last = places.back() + what.size();
    std::string span;
    std::size_t at = first;
    for( std::size_t place : places ) {
        span.append( all, at, place - at );
        span += with;
        at = place + what.size();
    }
    const std::size_t point = moved( m_point );
    const std::size_t begin = moved( m_blockBegin );
    const std::size_t finish = moved( m_blockEnd );
    eraseStep( first, last, first );
    if( span.empty() ) {
        m_point = snapBack( std::min( point, size() ) );
        m_undo.back().pointAfter = m_point;
    } else {
        insertStepAt( first, span, point, true );
    }
    m_blockBegin = begin;
    m_blockEnd = finish;
    return places.size();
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
