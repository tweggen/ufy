#if !defined( _LENS_MODEL_EDITOR_HPP )
#define _LENS_MODEL_EDITOR_HPP

/**
 * @file editor.hpp
 *
 * The text editor's buffer -- gate G3.6, UI.md section 3.1.
 *
 * "A modest editor that never loses text beats an ambitious one." So this is
 * one class with no knowledge of panels, keys or the screen: text in a gap
 * buffer, a point, an undo history grouped by edit burst, and a kill ring.
 * The Source panel owns one; the keys that drive it live in model.cpp.
 *
 * Offsets are BYTES into UTF-8 text, and the point is always on a CLUSTER
 * boundary (unicode.hpp): every movement and every deletion steps a whole
 * user-perceived character -- a letter with its accents, a syllable spelled
 * in jamo -- so no operation leaves half a character, or a letter without
 * its accent, behind.
 *
 * Undo is unbounded within a session (UI.md 3.1) and SEPARATE from world
 * undo (G3.8): it changes the text in front of you, never what the engine
 * answers.
 */

#include <cstddef>
#include <deque>
#include <string>
#include <vector>

namespace lens {

class EditBuffer {
public:
    EditBuffer();
    explicit EditBuffer( const std::string& text );

    /** Replace everything; the point goes to the start and history is cleared. */
    void setText( const std::string& text );

    // -- reading -----------------------------------------------------------

    std::string text() const;
    std::size_t size() const;

    std::size_t point() const { return m_point; }

    /** Never fewer than one: an empty buffer is one empty line. */
    std::size_t lineCount() const;
    std::string line( std::size_t index ) const;
    std::vector<std::string> lines() const;
    std::size_t lineStart( std::size_t index ) const;

    /** The line the point is on, and its byte offset into that line. */
    std::size_t pointLine() const;
    std::size_t pointColumn() const;

    // -- editing at the point ------------------------------------------------

    void insert( const std::string& text );
    bool backspace();        //!< the codepoint before the point
    bool deleteForward();    //!< the codepoint after it

    /**
     * C-k: to the end of the line; at the end of a line, the newline. Kills
     * in a row add to the same kill-ring entry, so C-k C-k C-k then C-y
     * gives back all three.
     */
    bool killLine();

    /** C-y: insert the newest kill. */
    bool yank();

    /**
     * Insert as an undo step of its own, whatever came before -- what a
     * completion is: C-z takes back what Tab added, not the typing too.
     */
    void insertStep( const std::string& text );

    /** The whole line the point is on, newline and all; a kill, as C-k is.
     *  The point keeps its column, on the line that moves up. */
    bool deleteLine();

    /** From the point: a word and the blanks after it, or the blanks, or one
     *  other character and the blanks after it; at the end of a line, the
     *  newline. A kill. */
    bool deleteWordRight();

    /** A newline after the point, which stays: the rest of the line moves
     *  down. */
    void openLine();

    // -- the block ------------------------------------------------------------

    /*
     * Turbo Pascal's block: two marks, set separately, that stay on their
     * text while the cursor goes elsewhere and the text around them changes
     * -- so it is marked in one place and copied or moved to where the
     * cursor then is. Not a selection: typing does not replace it.
     */
    void setBlockBegin();
    void setBlockEnd();
    /** The word the point is on or right after; false if there is none. */
    bool markWord();
    void toggleBlockHidden();

    /** There is a block, and it is not hidden: what the rest work on. */
    bool blockVisible() const;
    std::size_t blockBegin() const;
    std::size_t blockEnd() const;
    std::string blockText() const;

    /** `text` at the point, and the block then. One undo step. */
    void insertBlock( const std::string& text );
    /** To the point; the copy is the block then. One undo step. */
    bool copyBlock();
    /** To the point; false when that is in the block. One undo step. */
    bool moveBlock();
    /** Into the kill ring, so yank brings it back. */
    bool deleteBlock();

    // -- finding ---------------------------------------------------------------

    enum class Found { No, Yes, Wrapped };

    /**
     * The next `what` at or after the point, going on from the start of the
     * text if there is none; the point goes to its end, so that asking
     * again finds the one after. Exact, and only whole characters.
     */
    Found find( const std::string& what );

    /**
     * Every `what` in the block if one is visible, else in the text; the
     * point and the block stay on their text. One undo step.
     *
     * @return how many
     */
    std::size_t replaceAll( const std::string& what, const std::string& with );

    // -- movement -------------------------------------------------------------

    void setPoint( std::size_t offset );      //!< clamped, snapped back to a boundary
    void moveLeft();
    void moveRight();
    void moveUp();
    void moveDown();
    void moveLineStart();
    void moveLineEnd();
    void moveWordLeft();
    void moveWordRight();
    void moveParagraphUp();
    void moveParagraphDown();
    void moveBufferStart();
    void moveBufferEnd();

    // -- undo -----------------------------------------------------------------

    bool undo();
    bool redo();
    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }

    const std::deque<std::string>& killRing() const { return m_killRing; }

    /** Kill-ring entries kept, newest first; older ones are dropped. */
    static constexpr std::size_t kKillRingDepth = 60;

    /**
     * Every structural promise, checked: the gap within the storage, the
     * point within the text and on a codepoint boundary, the line index
     * agreeing with the text. Empty when all hold; otherwise what broke.
     */
    std::string brokenInvariant() const;

private:
    struct Change {
        bool        inserted = true;   //!< false: `text` was deleted
        std::size_t at = 0;
        std::string text;
        std::size_t pointBefore = 0;
        std::size_t pointAfter = 0;
        /** One step with the change before it: a move is a deletion and an
         *  insertion, and undoing half of it would leave neither text. */
        bool        joined = false;
    };

    /** What the last edit was, so the next one knows whether it continues it. */
    enum class Burst { None, Typing, Deleting };

    void moveGap( std::size_t at );
    void rawInsert( std::size_t at, const std::string& text );
    std::string rawErase( std::size_t at, std::size_t count );

    /**
     * Record a change. One that continues the current burst is joined to
     * the change before it, so a burst is ONE change and one undo step.
     */
    void record( const Change& change, Burst burst );
    void apply( const Change& change, bool forward );
    void endBurst();

    /** Erase or insert as a step of its own, leaving the point at `pointAfter`
     *  (snapped to a character). */
    std::string eraseStep( std::size_t from, std::size_t to, std::size_t pointAfter );
    void insertStepAt( std::size_t at, const std::string& text, std::size_t pointAfter,
                       bool joined );
    /** eraseStep(), into the kill ring: onto its newest entry if `append`. */
    void kill( std::size_t from, std::size_t to, std::size_t pointAfter, bool append );
    /** Where `what` next is whole characters, in [from, to); npos if nowhere. */
    std::size_t findWhole( const std::string& text, const std::string& what,
                           std::size_t from, std::size_t to ) const;

    std::size_t previousBoundary( std::size_t offset ) const;
    std::size_t nextBoundary( std::size_t offset ) const;
    bool onBoundary( std::size_t offset ) const;
    std::size_t lineOfOffset( std::size_t offset ) const;
    /** The nearest cluster boundary at or before / after `offset`. */
    std::size_t snapBack( std::size_t offset ) const;
    std::size_t snapForward( std::size_t offset ) const;
    /** Where on a line the screen column `column` falls (G3.6 part 2). */
    std::size_t offsetAtColumn( std::size_t lineIndex, std::size_t column ) const;
    char byteAt( std::size_t offset ) const;
    void indexLines() const;
    void setVerticalGoal();

    std::vector<char> m_storage;
    std::size_t m_gapStart = 0;
    std::size_t m_gapEnd = 0;
    std::size_t m_point = 0;

    std::vector<Change> m_undo;
    std::vector<Change> m_redo;
    Burst m_burst = Burst::None;

    /** The block's marks. Kept by rawInsert and rawErase, so every edit,
     *  undo included, moves them. npos until set. */
    std::size_t m_blockBegin = std::string::npos;
    std::size_t m_blockEnd = std::string::npos;
    bool m_blockHidden = false;

    std::deque<std::string> m_killRing;
    bool m_killing = false;      //!< the last command was a kill

    /** Up/Down keep the screen column they started from (display width). */
    bool m_vertical = false;
    std::size_t m_goalColumn = 0;

    mutable std::vector<std::size_t> m_lineStarts;
    mutable bool m_linesValid = false;
};

} // namespace lens

#endif // _LENS_MODEL_EDITOR_HPP
