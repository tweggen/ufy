#if !defined( _VAULT_UNIFY_SESSION_HPP )
#define _VAULT_UNIFY_SESSION_HPP

/**
 * @file vault-unify-session.hpp
 *
 * The boundary between any Unify front end and any Unify core.
 *
 * Specified in plans/todo/lens/SESSION-API.md; the gates it must satisfy
 * are in plans/todo/lens/ACCEPTANCE.md G0.
 *
 * THIS HEADER DELIBERATELY INCLUDES NO OTHER UNIFY HEADER AND NO BOOST
 * HEADER. That is not a stylistic preference -- it is gate G0.1, enforced
 * by a dedicated compile target (`unify-session-isolation`) that compiles a
 * translation unit including this file and nothing else of ours, and by
 * gate G0.2, a grep for engine type names and raw pointers in signatures
 * (test/session/check-header-hygiene.sh). If you find yourself wanting a
 * `Clause*` here, the thing you actually want is a value in section 3.
 *
 * The five invariants every element below serves (SESSION-API.md section 1):
 *
 *   1. Values only.        No engine type and no pointer into engine memory
 *                          ever crosses. Handles are opaque integers.
 *   2. Asynchronous.       Requests return an id; answers arrive as events.
 *                          Nothing here blocks, `describe()` excepted.
 *   3. Pull, not push.     Every unbounded producer is demand-driven.
 *                          Program output cannot be -- nobody demands a
 *                          `print` -- so it is budgeted instead (section 4.1).
 *   4. One ordered stream.  Monotonic `seq`, plus a per-query `querySeq` so
 *                          a front end can order one query's events without
 *                          depending on the global order surviving a
 *                          concurrent core.
 *   5. Generation-stamped. Every event carries the `worldGeneration` it was
 *                          produced under, so a view knows it is stale
 *                          without having to ask.
 *
 * Namespace note (2026-09-06): SESSION-API.md writes `namespace
 * unify::session`. The rest of this codebase lives in `vault::unify`, and a
 * second top-level `unify` namespace next to `vault::unify` would be a
 * genuine ambiguity trap inside `namespace vault`. So the boundary is
 * `vault::unify::session`, with `namespace unify_session` reserved for
 * nothing. SESSION-API.md carries a revision note recording this.
 */

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vault {
namespace unify {
namespace session {

// ---------------------------------------------------------------------------
// 1. Handles
//
// Every handle is an opaque integer, session-scoped and monotonic. Nothing
// the front end holds can dangle, because nothing the front end holds is a
// pointer. This is invariant 1, and it is what makes a BEAM core or a socket
// a change of implementation rather than a change of every caller.
// ---------------------------------------------------------------------------

using RequestId = std::uint64_t;   //!< identifies one request and its answers
using QueryId   = std::uint64_t;   //!< identifies one running/retained query
using ModuleId  = std::uint64_t;   //!< identifies one loaded module
using Seq       = std::uint64_t;   //!< global event sequence, monotonic from 1
using Gen       = std::uint64_t;   //!< world generation (engine mutation count)

/** The value 0 is never a valid id; it means "none". */
constexpr RequestId kNoRequest = 0;
constexpr QueryId   kNoQuery   = 0;
constexpr ModuleId  kNoModule  = 0;

/**
 * The two demand-driven streams a query produces.
 *
 * They share one `demand` verb rather than having one each, because they
 * share one back-pressure problem: a producer that can outrun its consumer
 * without bound.
 */
enum class Stream {
    Solutions,
    Trace
};

// ---------------------------------------------------------------------------
// 2. The value model  (SESSION-API.md section 3)
//
// A self-contained tree. No interning, no back-references, no pointers into a
// world -- because on BEAM it is a copied message and over a socket it is
// bytes. It mirrors the engine's term kinds one-for-one, which is what makes
// the LocalSession conversion mechanical.
// ---------------------------------------------------------------------------

struct Value {
    enum class Kind {
        Atom,    //!< bare name; `name` holds it
        Int,     //!< `i`
        Float,   //!< `f`
        Str,     //!< `name` holds the text
        Var,     //!< unbound; `name` holds the *display* name, e.g. "$p"
        Cons,    //!< compound; `name` is the functor, `args` the arguments
        Array,   //!< `args`
        Map      //!< `pairs`
    };

    Kind        kind = Kind::Atom;
    std::string name;              //!< Atom | Str | Var | Cons functor
    std::int64_t i = 0;            //!< Int
    double       f = 0.0;          //!< Float

    std::vector<Value>                                  args;   //!< Cons | Array
    std::vector<std::pair<std::string, Value>>          pairs;  //!< Map

    /**
     * Load-bearing. A binding may be enormous; a 40-row screen cannot show it
     * and a socket should not carry it. The core truncates at the budget in
     * QueryOptions and marks the node; the front end renders an ellipsis and
     * calls inspect() to go deeper.
     *
     * A front end that ignores this field will silently show the user a
     * *wrong* term rather than a shortened one, so treat rendering it as
     * mandatory, not decorative.
     */
    bool truncated = false;
};

/**
 * How much of a value the core may serialise before it must truncate.
 *
 * Both limits are per-value, not per-event: a solution with twenty bindings
 * may legitimately carry twenty budgets' worth of tree.
 */
struct ValueBudget {
    std::uint32_t maxDepth = 8;      //!< nesting levels before truncation
    std::uint32_t maxNodes = 512;    //!< total nodes in one value
    std::uint32_t maxStringBytes = 4096;  //!< per Str/Atom leaf
};

/**
 * The address of a node inside a Value, as the index path from its root.
 *
 * An empty path is the root itself. For Map nodes the index is the index
 * into `pairs`, not a key lookup, so a path stays valid across a core that
 * does not preserve key order -- and stays a plain integer vector on the
 * wire.
 */
using ValuePath = std::vector<std::uint32_t>;

// ---------------------------------------------------------------------------
// 3. Program-level vocabulary
// ---------------------------------------------------------------------------

/**
 * A predicate's identity: what the browser lists and what `source`,
 * `undefine` and every diagnostic refer to.
 */
struct PredicateKey {
    std::string   name;
    std::uint32_t arity = 0;
    ModuleId      module = kNoModule;

    bool operator==( const PredicateKey& other ) const {
        return arity == other.arity
            && module == other.module
            && name == other.name;
    }
    bool operator!=( const PredicateKey& other ) const {
        return !( *this == other );
    }
    /** Ordered so a catalogue can be a std::map and a listing is stable. */
    bool operator<( const PredicateKey& other ) const {
        if ( module != other.module ) return module < other.module;
        if ( name   != other.name   ) return name   < other.name;
        return arity < other.arity;
    }
};

/**
 * Where a clause came from -- engine item E1.
 *
 * Today the engine infers "not user code" from a `__` name prefix and a
 * dynamic_cast (unify-repl.cpp). The catalogue, the source view, the image
 * writer and compaction all need this to be a fact rather than a heuristic,
 * which is why it is a field on the clause and not a guess made here.
 */
struct Origin {
    enum class Kind {
        Module,       //!< parsed from a module's source text
        Asserted,     //!< created at run time by assert/asserta/assertz
        Builtin,      //!< provided by the engine
        Synthesized,  //!< produced by desugaring: __fe__N, __for__N, __if__N
        Transcript    //!< typed by a human at a prompt
    };

    Kind        kind = Kind::Module;
    ModuleId    module = kNoModule;
    std::string file;             //!< empty for Asserted/Builtin/Transcript
    std::uint32_t line = 0;       //!< 1-based; 0 when unknown
    std::uint32_t column = 0;     //!< 1-based; 0 when unknown
    std::uint32_t endLine = 0;    //!< 1-based; 0 when unknown
};

/**
 * What `define` should do when the text defines a predicate that already
 * has clauses.
 *
 * The distinction between Append and ReplacePredicates is the difference
 * between a consult and an edit-and-save, and it is the whole reason
 * `define` can serve both a transcript line and a file: they are one
 * operation with different policies, not two operations.
 */
enum class OverwritePolicy {
    Append,             //!< add clauses after any existing ones (consult)
    ReplacePredicates,  //!< for each predicate the text defines, drop its
                        //!< existing clauses first (edit-and-save). Engine
                        //!< item E3.
    Fail                //!< refuse if any predicate the text defines exists
};

/** What a `listing` should include. Metadata only -- never source text. */
struct ListingFilter {
    std::optional<ModuleId> module;       //!< unset: every module
    std::string             namePrefix;   //!< empty: no name filter
    std::optional<std::uint32_t> arity;   //!< unset: any arity

    bool includeBuiltins = false;
    bool includeSynthesized = false;

    /**
     * Paging. The browser shows thousands of keys; `Listing.more` says
     * whether another page exists. 0 means "the core's default page size",
     * which `describe()` reports.
     */
    std::uint32_t limit = 0;
    std::uint32_t offset = 0;
};

/** One row of the catalogue -- engine item E2. */
struct CatalogueEntry {
    PredicateKey  key;
    Origin        origin;         //!< of the *first* clause; kind is the
                                  //!< predicate's kind
    std::uint32_t clauseCount = 0;
    Gen           generation = 0; //!< world generation of the last change
};

// ---------------------------------------------------------------------------
// 4. Query vocabulary
// ---------------------------------------------------------------------------

struct QueryOptions {
    /**
     * How many solutions to deliver without waiting for a `demand`.
     *
     * Non-zero means the first screenful arrives in one round trip, which is
     * the difference between a usable and an unusable remote session.
     */
    std::uint32_t initialDemand = 0;

    /**
     * How many trace steps to deliver up front; only meaningful with trace.
     * Zero means the query stops before its first step and waits for a
     * `demand( q, Stream::Trace, n )` -- see `trace`.
     */
    std::uint32_t initialTraceDemand = 0;

    ValueBudget budget;

    /**
     * Emit TraceEvents for this query. Requires Capabilities::debug.
     *
     * Demand-driven (invariant 3, gate G6.4): each step reported spends one
     * unit of the query's trace credit, and a query whose credit is spent
     * stops where it is, producing nothing, until `demand` gives it more.
     * A traced query therefore does not finish before its trace has been
     * read. With real demand (Capabilities::realDemand) each solution still
     * arrives as the trace reaches it, and one not asked for stops the
     * query too, until its own `demand`; buffered, none arrive before the
     * end.
     *
     * The debugger attaches to a query when it starts: one asked for here,
     * or one started while a breakpoint is set (AddBreakpoint). Neither can
     * be added to a query already running.
     */
    bool trace = false;

    /**
     * Keep the query's solutions (and their term trees) after it finishes, so
     * `inspect` can expand a truncated value without re-running a goal that
     * may be nondeterministic or have side effects. Engine item E15.
     *
     * The cost is that the front end then owes a `release`. QueryStatus
     * reports `retained` so that debt is visible rather than assumed.
     */
    bool retain = true;
};

/**
 * Options for writing an image (plans/todo/lens/IMAGE-FORMAT.md).
 *
 * There is deliberately no way to leave part of the world out. An image is
 * a replay of the world's change log, and a later change can name a clause
 * an earlier one made -- a retract of an asserted fact, a redefinition of a
 * predicate typed at the prompt -- so an image missing the earlier entry
 * does not load to a smaller world, it loads to a wrong one.
 */
struct SaveOptions {
    /**
     * A goal run after `load` completes, as if typed at the prompt: written
     * as the image's `@startup`. Empty for none. One line.
     */
    std::string startupGoal;

    /**
     * `save --compact` (IMAGE-FORMAT.md section 3, gate G4.14): fold the
     * change log into the module text, so the image says what the world
     * is rather than how it got there. Modules keep their text less the
     * clauses the world no longer has, plus the ones it gained, each where
     * trial order puts it; what no module ever defined goes in a `define`
     * after them. The world loads the same either way. When it cannot be
     * done nothing is written and Failed says why; a save without it can
     * still be made.
     */
    bool compact = false;
};

/**
 * What `journal` does when a journal is already at the path it is given,
 * one this session did not write: a session that ended without saving
 * (IMAGE-FORMAT.md section 8).
 */
enum class FoundJournal {
    Ask,        //!< touch nothing; answer JournalFound, and keep journaling as before
    Recover,    //!< replace the world with the one the journal holds
    SetAside    //!< rename it to `<path>.declined`, replacing an older one, and start afresh
};

/**
 * Where the journal of the image at `image` is kept: beside it, as
 * `world.ufyjournal` for `world.ufyimg` -- the extension replaced when it
 * is `.ufyimg`, appended otherwise. Front end and core both need the
 * rule, and must agree on it, so it is here.
 */
inline std::string journalPathFor( const std::string& image )
{
    static const std::string kImage = ".ufyimg";
    if( image.size() > kImage.size()
        && image.compare( image.size() - kImage.size(), kImage.size(), kImage ) == 0 ) {
        return image.substr( 0, image.size() - kImage.size() ) + ".ufyjournal";
    }
    return image + ".ufyjournal";
}

/** Severity of a Diagnostic. */
enum class Severity {
    Note,
    Warning,
    Error
};

/** One frame of a goal stack, reported when a query halts (TraceEvent). */
struct StackFrame {
    PredicateKey key;
    std::uint32_t depth = 0;
    std::string   file;
    std::uint32_t line = 0;
    Value         goal;      //!< with what is bound at the halt (G6.1)
};

// -- debug commands: one variant, one verb ---------------------------------
//
// Lens gate G6. A query HALTS at a breakpoint or after a step: it waits,
// alone, for Step, StepOver or Continue, while other queries and every
// other request go on. Each halt is reported once, by a TraceEvent with
// `halted` set and the goal stack filled in, whatever the trace credit.
// A command that needs a halted query and is given another answers Failed.

/**
 * Report this query's steps (`on`) or stop reporting them. The query must
 * have been started with the debugger attached (QueryOptions::trace).
 * With `query` = kNoQuery it sets the default for queries started from now
 * on, as though each asked for `trace`.
 */
struct SetTrace        { QueryId query = kNoQuery; bool on = false; };

/**
 * Halt every query the debugger is attached to when it calls a goal of
 * this predicate -- the CALL port, not REDO. Matched by name and arity;
 * `module` is not consulted. A query started while any breakpoint is set
 * has the debugger attached, so it can be halted; one started before
 * cannot, and runs as it would have.
 */
struct AddBreakpoint   { PredicateKey key; };
struct RemoveBreakpoint{ PredicateKey key; };

/** From a halt: go on to the next step, and halt there. */
struct Step            { QueryId query = kNoQuery; };

/**
 * From a halt: go on and halt at the next step no deeper than this one --
 * over the goals this one calls, to its own EXIT or FAIL when it is a CALL.
 */
struct StepOver        { QueryId query = kNoQuery; };

/** From a halt: go on, halting again only at a breakpoint. */
struct Continue        { QueryId query = kNoQuery; };

/**
 * The goal stack of a query that is stopped -- halted, or waiting for trace
 * credit: answered by a TraceEvent restating its last step, with the stack.
 */
struct StackAt         { QueryId query = kNoQuery; };

using DebugCommand = std::variant<
    SetTrace,
    AddBreakpoint,
    RemoveBreakpoint,
    Step,
    StepOver,
    Continue,
    StackAt >;

// ---------------------------------------------------------------------------
// 5. Capabilities  (the one synchronous answer)
// ---------------------------------------------------------------------------

/**
 * What this core can do, answerable before any request is legal.
 *
 * A proxy answers this from the handshake it completed while connecting,
 * not from a round trip -- which is the only reason a synchronous call is
 * tolerable in an otherwise fully asynchronous interface.
 */
struct Capabilities {
    std::string coreName;      //!< e.g. "vault-unify-core"
    std::string coreVersion;
    std::string location;      //!< "local", or "remote:<host>" -- used to
                               //!< label image paths (SESSION-API.md 7)

    bool debug = false;            //!< the `debug` verb and traced queries (G6)
    bool structuredSolutions = false; //!< E7 landed; false => Str leaves only
    bool realDemand = false;       //!< E11: a query waits to be asked;
                                   //!< false => "buffered"
    bool realCancel = false;       //!< E8 landed; false => best-effort
    bool images = false;           //!< save/load/insert usable
    bool journal = false;          //!< `journal` usable (IMAGE-FORMAT.md 8)
    bool compact = false;          //!< SaveOptions::compact honoured (G4.14)
    bool retention = false;        //!< E15 landed; false => inspect fails
    bool history = false;          //!< `history` usable

    std::uint32_t defaultListingPageSize = 200;
    std::uint32_t resumeBufferEvents = 0;  //!< how far back subscribe() can go

    /** The core's builtin predicates, for the help extractor (G0 "H"). */
    std::vector<PredicateKey> builtins;

    /**
     * Diagnostics counters, exposed so the contract suite can assert on
     * leak-shaped properties (G0.10) rather than on timing.
     */
    std::uint64_t retainedQueries = 0;
    std::uint64_t liveRequests = 0;
};

// ---------------------------------------------------------------------------
// 6. Events  (SESSION-API.md section 4)
// ---------------------------------------------------------------------------

struct EventHeader {
    Seq seq = 0;                        //!< global, monotonic, gapless
    Gen worldGeneration = 0;

    /**
     * Set on every query-attributable event -- including Output and
     * Diagnostic.
     *
     * Today a single FIFO worker makes "the output that just arrived belongs
     * to the running query" accidentally true. On a concurrent core two
     * queries interleave their `print` output and it becomes unattributable,
     * and adding this field later would change the wire format of the two
     * highest-volume events. So it is here from the start.
     */
    std::optional<QueryId> query;

    /** Per-query subsequence, gapless, from 1. Meaningful iff `query` is set. */
    std::uint64_t querySeq = 0;
};

// -- request envelope ------------------------------------------------------

/** The core accepted a request. Always the first event for that request. */
struct Started { RequestId req = kNoRequest; };

/**
 * Infrastructure failure -- not a user error and not a query outcome.
 * `fatal` distinguishes "this request failed" from "this session is over".
 */
struct Failed {
    RequestId   req = kNoRequest;
    std::string reason;
    bool        fatal = false;
};

// -- program ---------------------------------------------------------------

struct Defined {
    RequestId                 req = kNoRequest;
    ModuleId                  module = kNoModule;
    std::vector<PredicateKey> added;
    std::vector<PredicateKey> replaced;
    /**
     * Parallel to `replaced`: how many clauses each now has. UI.md section
     * 10 rule 3 -- a redefinition is reported as `route/3 replaced (4
     * clauses)`, never silently -- and the count is the core's to know.
     */
    std::vector<std::uint32_t> replacedClauses;
    std::vector<PredicateKey> removed;
    /**
     * Non-zero when the text had errors. The matching Diagnostics are
     * separate events: a bad `define` must produce both, never one alone.
     */
    std::uint32_t             errorCount = 0;
    /**
     * How many top-level `query { ... }` blocks the text ran. Lens G3.8:
     * a world undo can take clauses back but not what a query did, so an
     * undo entry for a define that ran one must say it cannot be undone.
     */
    std::uint32_t             queriesRun = 0;
};

struct Listing {
    RequestId                   req = kNoRequest;
    std::vector<CatalogueEntry> entries;
    bool                        more = false;
};

/**
 * Where one clause of a SourceText's `text` was written -- lens G6.2: a
 * halted goal is reported by file and line (StackFrame), and the Source
 * panel showing its definition has to find that line in the text. The
 * clauses of one predicate need not be next to each other in a file, nor
 * in the same file, so one line for the whole text would not do.
 */
struct ClauseSpan {
    std::uint32_t textLine = 0;  //!< 0-based line of `text` the clause starts on
    std::string   file;          //!< as a StackFrame names it
    std::uint32_t line = 0;      //!< the line of `file` that is `textLine`; 0 unknown
};

struct SourceText {
    RequestId    req = kNoRequest;
    PredicateKey key;
    std::string  text;
    Origin       origin;
    /** One per clause, in `text`'s order. May be empty: a core that cannot
     *  say where its clauses were written leaves it so, and the text is
     *  still the definition. A clause with no text of its own (one a query
     *  asserted) has line 0. */
    std::vector<ClauseSpan> clauses;
};

// -- history ---------------------------------------------------------------

/** Which of the changes `history` answers with: the newest `limit` of them
 *  after the newest `offset`. */
struct HistoryFilter {
    std::uint32_t offset = 0;
    std::uint32_t limit = 200;
};

/**
 * A file the world was built from, and whether it is still what the world
 * was given. The core looks, since paths are the core's (SESSION-API.md
 * section 7), and it looks when asked: nothing is watched.
 */
struct ModuleFile {
    enum class State {
        Same,       //!< the file is the text the world read
        Differs,    //!< it was edited since, or the image came from elsewhere
        Missing     //!< it is not there, or cannot be read
    };

    std::string file;
    State       state = State::Same;
};

/** One entry of the world's change log (IMAGE-FORMAT.md section 3). */
struct Change {
    enum class Kind {
        Text,       //!< a text parsed into the world: `origin` says from where
        Assert,     //!< a fact a query asserted
        Retract,    //!< a clause a query retracted
        Undefine    //!< a predicate taken out whole
    };

    Kind            kind = Kind::Text;
    std::uint32_t   id = 0;           //!< 1-based, in the order they happened
    Gen             generation = 0;

    // -- Text
    Origin          origin;           //!< Module or Transcript; file and line
    OverwritePolicy policy = OverwritePolicy::Append;
    std::string     text;             //!< its first line that says something
    std::uint32_t   errors = 0;

    // -- Assert, Retract, Undefine
    PredicateKey    key;
    Value           fact;             //!< Assert, Retract: the clause's head

    /** Text: the clauses it added. Undefine: the clauses it took out. */
    std::uint32_t   clauses = 0;
};

/** The answer to `history`. */
struct History {
    RequestId               req = kNoRequest;
    Gen                     generation = 0;   //!< the world as of this one
    std::vector<ModuleFile> files;            //!< in the order first read
    std::vector<Change>     changes;          //!< newest first
    std::uint32_t           total = 0;        //!< changes there are in all
};

// -- queries ---------------------------------------------------------------

struct Solution {
    std::uint64_t index = 0;   //!< 0-based, in production order
    std::vector<std::pair<std::string, Value>> bindings;
};

struct QueryStatus {
    enum class State {
        Running,    //!< accepted; more may come on demand
        Exhausted,  //!< no more solutions exist
        Complete,   //!< the requested count was delivered
        Failed,     //!< the goal errored out
        Aborted,    //!< cancelled
        Blocked     //!< reserved for ROADMAP 5.3 async builtins; a v1 core
                    //!< never emits this
    };

    State         state = State::Running;
    std::uint64_t produced = 0;
    /** True while `inspect` is possible and a `release` is owed. */
    bool          retained = false;
    std::string   detail;
};

struct Expanded {
    RequestId req = kNoRequest;
    ValuePath path;
    Value     value;
};

// -- debug -----------------------------------------------------------------

/**
 * One step of a traced query: a goal passing a port of its box (CALL, EXIT,
 * REDO, FAIL), or the halt at a breakpoint. `depth` counts the goals it was
 * called from, 0 for the query's own; `goal` is the goal with what is bound
 * at that port. A halt is reported once, as BreakpointHit for a breakpoint
 * (it stands for that CALL) and as its port's kind after a step, with
 * `halted` set and `stack` filled in.
 */
struct TraceEvent {
    enum class Kind { Call, Exit, Redo, Fail, BreakpointHit };

    Kind          kind = Kind::Call;
    std::uint32_t depth = 0;
    PredicateKey  key;
    Value         goal;
    /** The goal stack, innermost first: filled in on a halt and in answer
     *  to StackAt, empty on the steps of a trace that runs on. */
    std::vector<StackFrame> stack;
    bool          halted = false;    //!< execution is waiting for Step/Continue
};

// -- ambient ---------------------------------------------------------------

/**
 * Program output -- engine item E4.
 *
 * Exists because a remote engine's `print` sent to that process's stdout is
 * lost on another machine. Note that the default sink must still reproduce
 * today's byte-for-byte format or the engine goldens break.
 *
 * Output is the one unbounded producer that cannot be demanded (nobody
 * demands a `print`), so the core budgets it instead: it coalesces adjacent
 * writes and reports what it discarded. A front end renders `droppedBytes`
 * as an elision marker; ignoring it means silently lying about the program's
 * output.
 */
struct Output {
    std::string   stream;          //!< "stdout" or "stderr"
    std::string   text;
    std::uint64_t droppedBytes = 0;
};

/**
 * A user error: parse error, unknown predicate, UnifyError -- engine item
 * E10. Carries the offending source line, because the diagnostics panel
 * navigates to it and re-reading the file is not possible for a transcript
 * line or a remote core.
 */
struct Diagnostic {
    std::optional<RequestId> req;
    Severity      sev = Severity::Error;
    std::string   file;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::string   message;
    std::string   sourceLine;
};

// -- image -----------------------------------------------------------------

/** A `save` finished: the image is at `path`, complete. */
struct Saved {
    RequestId     req = kNoRequest;
    std::string   path;
    Gen           generation = 0;   //!< the world as of this generation
    std::uint32_t modules = 0;      //!< `@module` blocks written
    std::uint32_t changes = 0;      //!< `@change` entries written
    std::uint64_t bytes = 0;

    /**
     * The journal kept from now on -- `path`'s, journalPathFor( path ) --
     * when the session keeps one; empty when it does not. Holding nothing
     * while the world is as saved, it is not there at all until the world
     * changes again.
     */
    std::string   journal;
    /** Where a journal this session did not write, found there, was put. */
    std::string   journalSetAside;

    /** The image is compacted: SaveOptions::compact asked, and it was. */
    bool          compacted = false;
};

/**
 * A `load` finished: the world is the image's now, the previous one gone.
 * Followed by WorldChanged. When the image has a startup goal it has been
 * started, as `startup`, exactly as if typed at the prompt: its solutions,
 * output and status arrive as that query's, and a goal that fails says so
 * there -- the load has happened either way (G4.10).
 */
struct Loaded {
    RequestId     req = kNoRequest;
    std::string   path;
    Gen           generation = 0;   //!< the loaded world's, which starts afresh
    std::uint32_t modules = 0;      //!< `@module` blocks read
    std::uint32_t changes = 0;      //!< `@change` entries applied
    std::uint32_t errors = 0;       //!< parse errors its texts had, again
    std::string   startupGoal;      //!< empty for none
    QueryId       startup = kNoQuery;

    /**
     * A journal was recovered (`journal` with FoundJournal::Recover), not an
     * image loaded: `path` is empty, the world is the one that session left,
     * unsaved, and the startup goal was not run -- it had run already,
     * in the session the journal kept.
     */
    bool          recovered = false;
    /**
     * The end of the journal that had been cut short -- the process killed
     * while writing -- and was left out; 0 when it was whole.
     */
    std::uint64_t droppedBytes = 0;

    /** As Saved's: the journal kept from now on, and one found and set aside. */
    std::string   journal;
    std::string   journalSetAside;
};

/**
 * The answer to `journal` when the session journals to `path` from now on
 * (or, for an empty `path`, no longer journals).
 */
struct Journaling {
    RequestId   req = kNoRequest;
    std::string path;
    std::string setAside;   //!< where a found journal was put; empty if none
};

/**
 * The answer to `journal` with FoundJournal::Ask when a journal this
 * session did not write is at `path`. Nothing was done: the front end asks
 * its user, then calls `journal` again with Recover or SetAside.
 */
struct JournalFound {
    RequestId     req = kNoRequest;
    std::string   path;
    std::uint64_t bytes = 0;
    std::string   modified;          //!< UTC, `2026-12-01T10:22:03Z`
    /** What it holds, when it could be read; `readable` false says why not. */
    bool          readable = false;
    std::string   why;
    std::uint32_t modules = 0;
    std::uint32_t changes = 0;
    std::uint64_t droppedBytes = 0;  //!< a cut-short end a recovery would leave out
};

/** The answer to `startup`: the goal is the world's now, and journaled. */
struct StartupSet {
    RequestId   req = kNoRequest;
    std::string goal;
};

/** One signal every view can invalidate on, instead of each panel polling. */
struct WorldChanged {
    Gen           generation = 0;
    std::uint32_t clauseCount = 0;
    std::uint32_t predicateCount = 0;
};

// -- the event ------------------------------------------------------------

using EventBody = std::variant<
    Started,
    Failed,
    Defined,
    Listing,
    SourceText,
    Solution,
    QueryStatus,
    Expanded,
    TraceEvent,
    Output,
    Diagnostic,
    WorldChanged,
    Saved,
    Loaded,
    Journaling,
    JournalFound,
    History,
    StartupSet >;

struct Event {
    EventHeader header;
    EventBody   body;
};

/**
 * Where events are delivered.
 *
 * Called on the session's own thread, never on the caller's. An
 * implementation of this interface must not block: it is expected to push
 * onto a queue the UI thread drains. This is the rule in ARCHITECTURE.md
 * section 3 -- the session thread never touches the model.
 */
class EventSink {
public:
    virtual ~EventSink() = default;
    virtual void onEvent( const Event& event ) = 0;
};

// ---------------------------------------------------------------------------
// 7. The interface
// ---------------------------------------------------------------------------

/**
 * One value model, and an event stream that answers every request.
 *
 * Every method except describe() returns immediately with an id; the answer
 * arrives on the event stream. Deliberately so even for LocalSession, which
 * could answer synchronously: the extra indirection is the price of the
 * abstraction being real rather than nominal, and it is what lets one
 * contract suite run against an in-process core, a fake, and a socket.
 */
class Session {
public:
    virtual ~Session() = default;

    // -- lifecycle ---------------------------------------------------------

    /** The sole synchronous call; see Capabilities. */
    virtual Capabilities describe() const = 0;

    /**
     * Release every retained query, stop delivering events, and detach.
     * Idempotent. After close(), every request answers Failed{fatal=true}.
     */
    virtual void close() = 0;

    /**
     * Begin delivery to `sink`.
     *
     * `resumeFrom` is part of the interface rather than a proxy-private
     * trick: pass the last `seq` seen to resume after a dropped connection.
     * If the core's bounded buffer no longer reaches back that far it
     * answers Failed{"resume point expired"}, after which the front end owes
     * itself a full refresh. Both paths are exercised by FakeSession.
     *
     * `resumeFrom == 0` means "from now on".
     *
     * A hand-over: once it returns, the previous sink is not called again.
     * (Lens G7: a SessionServer lets its session go this way, then goes.)
     */
    virtual void subscribe( EventSink& sink, Seq resumeFrom = 0 ) = 0;

    // -- program -----------------------------------------------------------

    /**
     * The single ingestion path. A transcript line, a file, an edited
     * predicate and an `insert` are one operation with different Origin and
     * OverwritePolicy; collapsing them is most of what keeps this API small.
     */
    virtual RequestId define( std::string text,
                              Origin origin,
                              OverwritePolicy policy ) = 0;

    /** Engine item E3. "Define nothing for this key" cannot express deletion. */
    virtual RequestId undefine( PredicateKey key, ModuleId scope ) = 0;

    /** Catalogue metadata only -- never source text. */
    virtual RequestId listing( ListingFilter filter ) = 0;

    /** One definition's text: a rarer, much larger payload than a listing. */
    virtual RequestId source( PredicateKey key ) = 0;

    // -- queries -----------------------------------------------------------

    virtual QueryId   solve( std::string goalText, QueryOptions options ) = 0;

    /**
     * Ask for `n` more items of one stream. Invariant 3.
     *
     * With Capabilities::realDemand (engine item E11) the producer is
     * throttled, not a buffer drained: a query's solutions are sent as they
     * are found while any are owed, and the first found beyond that stops
     * the query until a `demand` -- so the core is at most one solution
     * ahead of what was asked for, and that one is how a `Running` status
     * knows there is more. A goal with no more solutions than were asked
     * for ends with its terminal status at once.
     */
    virtual RequestId demand( QueryId query, Stream stream, std::uint32_t n ) = 0;

    /**
     * Best-effort in v1: it always produces a terminal QueryStatus so the
     * front end can detach. A query waiting for a demand, or stopped in the
     * debugger, is stopped for real; a running one stops at its next
     * solution (E11) or, traced, its next step -- but one that finds no
     * solution and is not traced runs on, with a single-worker engine and
     * no bounded slices (E8). The UI must say so rather than imply
     * otherwise -- plan section 6.
     */
    virtual RequestId cancel( QueryId query ) = 0;

    /**
     * Drop a retained query and its term trees. Without this, a session
     * leaks one retained query per query run.
     *
     * A query released before it ended is ended too, quietly -- no status,
     * since the front end has stopped listening: one waiting for a demand
     * or stopped in the debugger is let go at once, and a running one as
     * `cancel` would stop it.
     */
    virtual RequestId release( QueryId query ) = 0;

    /**
     * Expand a truncated node of a delivered solution. Re-running the query
     * to see a term is wrong: queries are nondeterministic and may have side
     * effects. Requires Capabilities::retention.
     */
    virtual RequestId inspect( QueryId query,
                               std::uint64_t solutionIndex,
                               ValuePath path,
                               ValueBudget budget ) = 0;

    // -- image -------------------------------------------------------------
    //
    // Paths resolve on the CORE's filesystem. With a remote core an image
    // saved from a front end lands on the engine's machine; the front end
    // labels the path using Capabilities::location. Streaming file contents
    // across this boundary instead would add a file-transfer concern to the
    // API and make `save` on a large world a front-end memory problem.
    // Moving images between machines is scp's job.

    virtual RequestId save  ( std::string path, SaveOptions options ) = 0;

    /**
     * Replace the world with the image at `path` (IMAGE-FORMAT.md): Loaded,
     * or Failed with the world as it was. A synchronisation point: it waits
     * for every query already running to finish -- their effects would
     * otherwise land in a world nobody can see -- and requests made after
     * it wait for it. Events keep flowing meanwhile.
     */
    virtual RequestId load  ( std::string path ) = 0;
    virtual RequestId insert( std::string path, OverwritePolicy policy ) = 0;

    /**
     * Keep a journal of the world at `path` from now on (IMAGE-FORMAT.md
     * section 8): the world as an image, written as it changes, so a
     * session that ends without saving -- killed, or the power gone -- can
     * be recovered. No event reaches the front end before the journal
     * holds the world as of that event's generation. While the world is as
     * it was last saved or loaded there is no journal file at all.
     *
     * After a `save` or `load` of P the journal moves to journalPathFor( P );
     * one found there that this session did not write is set aside, never
     * overwritten. An empty `path` stops journaling and leaves the file.
     *
     * `found` says what to do when a journal is already at `path`. With
     * Recover this replaces the world, so it is a synchronisation point as
     * `load` is. Answered by Journaling, JournalFound, Loaded or Failed.
     */
    virtual RequestId journal( std::string path, FoundJournal found ) = 0;

    /**
     * The startup goal the world is to have, before a `save` writes it into
     * an image: so that a journal has it, and a session that ends without
     * saving does not lose it. Empty for none. Nothing is run, and a goal
     * other than the image's counts as a change. Answered by StartupSet.
     */
    virtual RequestId startup( std::string goal ) = 0;

    /**
     * How the world came to be: the files it was built from, each with
     * whether the disk still agrees, and its newest changes. Answered by
     * History, or Failed by a core that keeps none.
     */
    virtual RequestId history( HistoryFilter filter ) = 0;

    // -- debug -------------------------------------------------------------

    /**
     * One verb over a command variant rather than seven methods. A core
     * reporting `debug: false` must answer Failed here -- never crash.
     * What each command does is at its declaration (section 4).
     */
    virtual RequestId debug( DebugCommand command ) = 0;
};

using SessionPtr = std::shared_ptr<Session>;

} // namespace session
} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_SESSION_HPP
