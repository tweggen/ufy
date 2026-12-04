#if !defined( _LENS_MODEL_DEBUGGER_HPP )
#define _LENS_MODEL_DEBUGGER_HPP

/**
 * @file debugger.hpp
 *
 * The Trace panel's state -- gate G6, "Debug". UI.md section 3:
 *
 *   Trace   Goal stack, breakpoints, step controls. Renders "unavailable"
 *           when `describe()` reports no debug capability.
 *
 * One query at a time: the one the Solutions and Inspector panels show, or
 * one that halted while nothing else was stopped here. The session's
 * debugger does the rest -- a breakpoint halts a query at a goal's CALL,
 * Step and StepOver go on to the next halt, and a traced query reports its
 * steps only as fast as they are asked for (G6.4) -- and this is lens's
 * record of what it said.
 *
 * Like results.hpp this sees `vault-unify-session.hpp` and nothing else of
 * the engine, so every line of it is testable with no engine present.
 */

#include "vault-unify-session.hpp"

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

/**
 * Trace steps asked for at once: by F9, as the query starts, and by each
 * Down past the end of the trace after that. About two screens of a Trace
 * tile -- the demand is the user reading, not the engine running.
 */
constexpr std::uint32_t kTraceBatch = 50;

/**
 * Steps held at most. A trace is read a batch at a time, so this is only
 * reached by reading it -- but reading a runaway recursion for long enough
 * would reach anything, and G6.4 says a trace does not exhaust memory. The
 * oldest are let go and counted, and the panel says how many.
 */
constexpr std::size_t kTraceKept = 2000;

/** A debug request lens sent and the core has not answered. */
struct PendingDebug {
    std::string      what;   //!< "step", "over", "continue", "add", "remove"
    us::PredicateKey key;    //!< for a breakpoint
};

/**
 * Where a halted goal is written, for the Source panel to show (G6.2).
 * The goal is in a clause of its CALLER's predicate -- the frame below it
 * on the stack -- so that is the definition shown, and file and line say
 * which of its lines to mark.
 */
struct GoalPlace {
    bool             set = false;
    us::PredicateKey definition;   //!< the caller's predicate, module looked up
    std::string      file;
    std::uint32_t    line = 0;
    std::string      goalName;     //!< tells apart two clauses on one line number
};

/** The Trace panel's state. */
struct DebugState {
    /** The query shown; kNoQuery before any. */
    us::QueryId query = us::kNoQuery;

    /** Started by F9: its steps are reported, as its credit allows. */
    bool traced = false;

    /**
     * Steps asked for and not yet reported. Lens knows it exactly: it asks,
     * and each step reported -- not a halt, which credit does not withhold
     * -- spends one. At 0 a traced query that has not finished is waiting
     * for the next Down past the end of the trace.
     */
    std::uint64_t credit = 0;

    /** Every step reported, oldest first, and how many were let go. */
    std::deque<us::TraceEvent> steps;
    std::uint64_t dropped = 0;

    /** Waiting at a halt for Step, StepOver or Continue. */
    bool halted = false;

    /**
     * Stopped after an answer nobody has asked for yet (engine item E11):
     * the core said `Running`, and no step comes, however much credit
     * there is, until `query.more` asks for answers.
     */
    bool waitingAnswers = false;

    /** The halt: the step it stopped at and the goal stack, innermost first. */
    us::TraceEvent stop;

    /** The query reached a terminal status. */
    bool finished = false;
    std::string ended;   //!< how, in a word or two

    /** Breakpoints set, by name and arity, in the order they were set. */
    std::vector<us::PredicateKey> breakpoints;

    /** Debug requests in flight, so a Failed can say which one it answers. */
    std::map<us::RequestId, PendingDebug> pending;

    /** The goal Source is being sent to, until its definition arrives. */
    GoalPlace place;

    int cursor = 0;
    int top = 0;
};

/** A traced query that has spent its credit and is waiting to be read. */
inline bool traceWaiting( const DebugState& d )
{
    return d.query != us::kNoQuery && d.traced && !d.finished && !d.halted
        && !d.waitingAnswers && d.credit == 0;
}

/** One line of the Trace panel. */
struct TraceRow {
    enum class Kind {
        Heading,      //!< "Stack", "Breakpoints", "Trace"
        Frame,        //!< a goal on the stack at a halt
        Breakpoint,
        Step,         //!< a step of the trace
        Note          //!< what is waiting, what was let go
    };
    Kind kind = Kind::Note;
    std::string text;
    int index = -1;   //!< into stop.stack, breakpoints or steps
};

/**
 * The Trace panel's rows, in order. Pure, and the single definition used by
 * fold, by the scroll projection and by the renderer -- see
 * transcriptHistoryRows() for why three callers must not each count rows
 * their own way.
 */
std::vector<TraceRow> traceRows( const DebugState& debug );

/** `call`, `exit`, `redo`, `fail`, `break`. */
std::string traceKindName( us::TraceEvent::Kind kind );

/** `name/arity`. */
std::string predicateName( const us::PredicateKey& key );

/** Parse `name/arity`; false if it is not one. */
bool parsePredicateName( const std::string& text, us::PredicateKey& out_key );

/**
 * The line of a definition's text that `file`:`line` is, or -1.
 *
 * `spans` says where each clause of the text was written
 * (SourceText::clauses). Two clauses can claim the same line -- two
 * definitions typed at the prompt are each numbered from 1 -- and then the
 * one whose line calls `goalName` is taken. Pure, for the test.
 */
int locateSourceLine( const std::vector<us::ClauseSpan>& spans,
                      const std::vector<std::string>& lines,
                      const std::string& file, std::uint32_t line,
                      const std::string& goalName );

} // namespace lens

#endif // _LENS_MODEL_DEBUGGER_HPP
