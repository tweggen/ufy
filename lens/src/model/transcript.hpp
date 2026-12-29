#if !defined( _LENS_MODEL_TRANSCRIPT_HPP )
#define _LENS_MODEL_TRANSCRIPT_HPP

/**
 * @file transcript.hpp
 *
 * The Transcript panel -- UI.md section 3, gate G2. "The REPL, better."
 *
 * It holds what happened, in order: what was typed, what came back, what the
 * program printed, and what went wrong. Past input is re-runnable in place
 * (Oberon: text is executable), which is why an entry keeps the text that
 * produced it rather than only its rendering.
 *
 * This file sees `vault-unify-session.hpp` and nothing else of the engine.
 * That header is pure standard C++ -- gate G0.1 proves it -- so including it
 * costs no link dependency, and the transcript can be tested with no engine
 * present at all. That is the whole reason the boundary was drawn.
 */

#include "vault-unify-session.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

/** One line of the transcript. */
struct TranscriptEntry {
    enum class Kind {
        Input,        //!< a goal or definition the user submitted
        Solution,     //!< one solution's bindings
        Status,       //!< "3 solutions", "no solutions", "aborted"
        Output,       //!< print/emit, via an Output event -- engine item E4
        Diagnostic,   //!< a parse or runtime error -- engine item E10
        Info          //!< lens talking about itself
    };

    Kind        kind = Kind::Info;
    std::string text;

    /**
     * The text that produced this entry, for `F5` re-run.
     *
     * Only Input entries carry it. Kept rather than reconstructed from
     * `text`, because the rendering adds a prompt and may elide -- and
     * re-running an approximation of what the user typed is worse than not
     * offering to re-run at all.
     */
    std::string source;

    /** The query this belongs to, so a cancelled query's rows can be found. */
    us::QueryId query = us::kNoQuery;

    /** Diagnostic detail, for the file:line:column rendering of G2.2. */
    std::string file;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::string sourceLine;
};

/** The panel's own state. */
struct TranscriptState {
    std::vector<TranscriptEntry> entries;

    /** The line being typed. */
    std::string input;

    /**
     * Where the cursor sits in `input`, counted in BYTES.
     *
     * Bytes rather than columns because every edit is a byte operation and
     * only the rendering cares about columns; converting at the edge is one
     * conversion, converting everywhere is a class of off-by-one bug.
     */
    std::size_t cursor = 0;

    /**
     * Previously submitted lines, oldest first -- the same list
     * `$HOME/.unify_history` holds, so lens and `unify-run -i` can read each
     * other's (G2.8).
     */
    std::vector<std::string> history;

    /**
     * Tab at the prompt, twice in a row: Model::keyCount() at the Tab that
     * had nothing to add, and at the question whether to list very many
     * names. Each counts only for the very next key, which is what makes it
     * "in a row" with nothing to reset.
     */
    std::uint64_t tabAt = 0;
    std::uint64_t listAskedAt = 0;

    /** Where Up/Down currently are in `history`; == size() means "not browsing". */
    std::size_t historyIndex = 0;

    /** The query whose solutions are still arriving, or kNoQuery. */
    us::QueryId liveQuery = us::kNoQuery;

    /**
     * Queries the user cancelled whose terminal status has not arrived yet.
     *
     * The UI detaches at once (G2.6) -- it does not wait for the core to
     * agree -- so between the keystroke and the core's `Aborted` there is a
     * window in which a core that raced could still send rows. They are
     * dropped: showing solutions under a query the user stopped would make
     * the stop look like it had not worked. The status itself is still
     * shown, because it is the core's own statement of what it did.
     */
    std::vector<us::QueryId> detached;

    /**
     * The past input line the cursor is on, as an index into `entries`, or
     * -1 when the cursor is at the prompt -- G2.5.
     *
     * Only ever an Input entry: the cursor is there to pick something to
     * re-run, and a solution row is not something you can run. PageUp and
     * PageDown move it from input to input; F5 re-runs the line under it.
     */
    int selected = -1;

    /**
     * The first entry drawn while a past line is selected; see
     * HelpState::top for why this is model state. At the prompt the
     * transcript is pinned to its newest line and this is not consulted.
     */
    int top = 0;

    /** Solutions delivered for the live query, for the status line. */
    std::uint64_t produced = 0;

    /** True once the live query reached a terminal status. */
    bool finished = true;
};

/**
 * How many rows of a transcript tile show history: all but the prompt's.
 *
 * One definition, used by fold, by the interaction projection and by the
 * renderer. If those three disagreed about how tall the list is, the tests
 * would assert a viewport the user never sees.
 */
inline int transcriptHistoryRows( int innerHeight )
{
    return innerHeight > 1 ? innerHeight - 1 : 0;
}

/** The prompt, matching `unify-run`'s so nobody has to unlearn it. */
extern const char* const kTranscriptPrompt;

/**
 * Render one `Value` for a transcript line.
 *
 * Deliberately duplicated rather than shared with the engine's
 * `toDisplayString()`: sharing it would make `model/` link the engine, and
 * the model being link-free from the engine is what lets the whole UI be
 * tested without one. It is twenty lines.
 *
 * The two have since diverged, on purpose and in two places -- this one
 * leaves `Str` unquoted, and marks a cut with U+2026 rather than "..." --
 * each argued where it happens. So do not "resynchronise" them, and do not
 * rely on a golden screen to notice: one golden reaches one arm, and it is
 * `shell-test.cpp` that pins all eight.
 */
std::string renderValue( const us::Value& value );

/** `$x = 1, $y = hello` for one solution's bindings. */
std::string renderBindings(
    const std::vector<std::pair<std::string, us::Value>>& bindings );

/**
 * `file:line:column: message` plus the offending source line and a caret,
 * matching what `unify-run` already prints (G2.2).
 *
 * Returns one entry per line so the transcript can hold them separately and
 * a later gate can make the first of them navigable.
 */
std::vector<TranscriptEntry> renderDiagnostic( const us::Diagnostic& diagnostic );

/**
 * How many history lines are kept -- `unify-run`'s `stifle_history( 1000 )`
 * (unify-repl.cpp). The same number, so the file does not grow or shrink
 * depending on which of the two front ends last wrote it.
 */
constexpr std::size_t kHistoryLimit = 1000;

/**
 * The lines of a `$HOME/.unify_history` file, oldest first -- G2.8.
 *
 * The format is GNU readline's `write_history()` as `unify-run -i` calls it:
 * one entry per line, newline-terminated, no timestamps (the REPL never sets
 * `history_write_timestamps`). Blank lines are skipped, since neither front
 * end ever records one, and a CR before the newline is dropped so a file
 * that passed through a Windows editor still reads back as the same lines.
 */
std::vector<std::string> parseHistory( const std::string& contents );

/** The file `parseHistory()` reads: the newest kHistoryLimit lines. */
std::string formatHistory( const std::vector<std::string>& lines );

/**
 * The transcript as plain text, one line per entry -- G2.9.
 *
 * Exactly the lines on screen, prompts included, in order. Not a
 * re-rendering and not a program: someone reading the file should see what
 * they saw, and a file that could be fed back to the engine would have to
 * leave out the answers, which are the point of keeping a transcript.
 */
std::string transcriptText( const TranscriptState& transcript );

} // namespace lens

#endif // _LENS_MODEL_TRANSCRIPT_HPP
