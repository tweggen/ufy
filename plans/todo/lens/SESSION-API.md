# `unify::session` — the core boundary

Companion to [`../lens-text-mode-environment.md`](../lens-text-mode-environment.md).
Deliverable D1: the complete surface between any Unify front end and any
Unify core — **15 requests, 12 events, one value model**.

Design brief (plan requirement (c)): lean and small, and shaped so that
replacing the core with a BEAM implementation, or putting a network between
the two, changes an implementation and not a single caller.

> **Implementation note (2026-09-06).** The header is
> `unify/include/vault-unify-session.hpp` and its namespace is
> `vault::unify::session`, not the `unify::session` written below. The rest
> of the codebase lives in `vault::unify`, and a second top-level `unify`
> namespace beside it would be a genuine ambiguity trap for any code inside
> `namespace vault`. Nothing else in this document changes: the request
> list, the event list and the value model are implemented as specified.
> `solve()` is worth one clarification it did not spell out — it returns a
> `QueryId` rather than a `RequestId`, so it emits no `Started`; its
> acknowledgement is its first `QueryStatus`, which with `initialDemand = 0`
> is the only event until a `demand` arrives.

> **Revision note (2026-09-06, after architecture review).** The first draft
> claimed 13 requests and 7 events and was not closed over its own
> acceptance gates: it had no debug/trace event, no way to expand a
> truncated value, no query-lifetime verb, and no query attribution on
> `Output`/`Diagnostic` — the last of which is unfixable-without-a-break
> once a BEAM core runs two queries at once. Those four holes are closed
> below, at the cost of two requests and five events. Better a 15-request
> API that closes than a 13-request one that has to break.

---

## 1. The five invariants

Every element below serves one of these. Anything serving none does not
belong in the boundary.

1. **Values only.** No engine type, no pointer into engine memory, ever
   crosses. Handles are opaque integers, session-scoped.
2. **Asynchronous and correlated.** Requests return an id and nothing else;
   answers arrive as events. No call blocks.
3. **Pull, not push, for every unbounded producer.** Solutions *and* trace
   steps are demand-driven. Program output cannot be (nobody demands a
   `print`), so it is budgeted and coalesced instead — see §4.1.
4. **One ordered event stream**, with a monotonic `seq`, plus a per-query
   subsequence so a front end can order one query's events without
   depending on the global order surviving a concurrent core.
5. **Generation-stamped.** Every event carries the `worldGeneration` it was
   produced under, so a view knows it is stale without asking.

## 2. Interface

```cpp
namespace unify::session {

using RequestId = uint64_t;   // opaque, session-scoped, monotonic
using QueryId   = uint64_t;   // opaque, session-scoped
using ModuleId  = uint64_t;   // opaque, session-scoped
using Seq       = uint64_t;   // global event sequence, monotonic from 1
using Gen       = uint64_t;   // world generation (engine mutation counter)

enum class Stream { Solutions, Trace };

class Session {
public:
    virtual ~Session() = default;

    // -- lifecycle -----------------------------------------------------
    virtual Capabilities describe() const = 0;          // the one sync call
    virtual void         close()          = 0;
    virtual void         subscribe( EventSink&, Seq resumeFrom = 0 ) = 0;

    // -- program -------------------------------------------------------
    virtual RequestId define   ( std::string text, Origin origin,
                                 OverwritePolicy policy ) = 0;
    virtual RequestId undefine ( PredicateKey key, ModuleId scope ) = 0;
    virtual RequestId listing  ( ListingFilter filter ) = 0;
    virtual RequestId source   ( PredicateKey key ) = 0;

    // -- queries -------------------------------------------------------
    virtual QueryId   solve    ( std::string goalText, QueryOptions opt ) = 0;
    virtual RequestId demand   ( QueryId, Stream, uint32_t n ) = 0;
    virtual RequestId cancel   ( QueryId ) = 0;
    virtual RequestId release  ( QueryId ) = 0;
    virtual RequestId inspect  ( QueryId, uint64_t solutionIndex,
                                 ValuePath path, ValueBudget budget ) = 0;

    // -- image ---------------------------------------------------------
    virtual RequestId save     ( std::string path, SaveOptions opt ) = 0;
    virtual RequestId load     ( std::string path ) = 0;
    virtual RequestId insert   ( std::string path, OverwritePolicy policy ) = 0;
    virtual RequestId journal  ( std::string path, FoundJournal found ) = 0;
    virtual RequestId startup  ( std::string goal ) = 0;
    virtual RequestId history  ( HistoryFilter filter ) = 0;

    // -- debug (single verb, behind a capability flag) -------------------
    virtual RequestId debug    ( DebugCommand cmd ) = 0;
};

} // namespace unify::session
```

`describe()` is the sole synchronous call, and only because it must be
answerable before any request is legal — a proxy answers it from the
handshake it completed while connecting, not from a round trip.

`subscribe` takes `resumeFrom` so reconnection is part of the interface
rather than a proxy-private trick (§5).

### 2.1 Why each request exists

| Request | Serves | Why it is not something else |
| --- | --- | --- |
| `define` | (b) insert, and all editing | The single ingestion path. A transcript line, a file, an edited predicate and an `insert` are one operation with different `Origin`/`OverwritePolicy`; collapsing them is most of what keeps the API small. *(2026-11-28, lens G3.8: a `Module` origin that names a `file` is honoured -- the clauses land in that file's module, the first at `origin.line` -- so a world undo can put a module's predicate back where it came from.)* |
| `undefine` | editing, `ReplacePredicates` | "Define nothing for this key" cannot express deletion. Engine item **E3** (predicate-scoped retract) — done 2026-11-28 |
| `listing` | browser | Catalogue *metadata* only. The browser shows thousands of keys and the source of none of them |
| `source` | source panel | One definition's text is a rarer, larger payload than `listing`. Splitting them is the difference between a browser that opens instantly over a socket and one that does not. Since engine item E5 (2026-11-28) the text is what the user typed, per clause, and parses back. *(2026-12-03, lens G6 step 3: `clauses` says where each clause of the text was written -- its first line, which is the head's less the comment lines kept above it -- so a front end can mark the line a halted goal reports by file and line. One for the whole text would not do: a predicate's clauses need not be next to each other, nor in one file. A core that cannot say leaves it empty. Additive: no request changed.)* |
| `solve` | queries | `QueryOptions` carries `initialDemand` (first screen in one round trip), the value `budget`, and `trace` |
| `demand` | invariant 3 | Takes a `Stream` so solutions and trace steps share one back-pressure mechanism instead of needing two verbs. *(2026-12-04, E11: real for solutions too -- a query is never more than one solution ahead of what was asked for; §3.1.)* |
| `cancel` | partial failure | Best-effort in v1 — plan §6. *(2026-12-04, E11: real for a query waiting for a demand, and a running one stops at its next solution; a goal that finds none still runs on.)* |
| `release` | **added in revision** | Demand-driven delivery means the core retains undelivered solutions and (for `inspect`) their term trees. Without an explicit release, a session leaks one retained query per query run. `close` releases all. Engine item **E15**. *(2026-12-04, E11: a query released before it ended is ended too, without a status -- its job freed if it was waiting for a demand or stopped in the debugger.)* |
| `inspect` | **added in revision** | Expands a `truncated` value node by path. Re-running the query to see a term is wrong: queries are nondeterministic and may have side effects. Needs the solution term trees retained past job completion — engine item **E15**, since `~SolveJob` frees them. *(2026-12-04: E15 is closed as already done. E7's grounded clones outlive the job, and `LocalSession` keeps them until `release`.)* |
| `save`/`load`/`insert` | requirement (b) | Paths resolve **core-side** (§7) |
| `journal` | G4.13, **added 2026-12-01** | Only the core sees every change, a query's asserts among them, so only the core can keep the world's journal ([IMAGE-FORMAT.md](IMAGE-FORMAT.md) §8). The front end says where, and what to do about a journal a session left there. The file, like an image, is on the core's filesystem (§7) |
| `startup` | the journal, **added 2026-12-29** | A startup goal set and not yet saved was known only to the front end, so a journal could not have it. Setting it runs nothing; `StartupSet` answers |
| `history` | the Image panel, **added 2026-12-29** | How the world came to be: its files, each compared with the disk, and its newest changes. Only the core has the change log, and only the core can compare a file, since paths are the core's (§7). Not part of `listing`: that is what the world holds, asked for on every change, and this reads the disk |
| `debug` | debugging | One verb over a `DebugCommand` variant (`SetTrace`, `AddBreakpoint`, `RemoveBreakpoint`, `Step`, `StepOver`, `Continue`, `StackAt`) rather than seven methods. Behind `Capabilities.debug`. *(2026-12-03, lens G6 step 2: `LocalSession` reports `debug: true`. The debugger is attached to a query when it starts -- asked for with `QueryOptions.trace`, or a breakpoint is set -- and never later. A query halts at a breakpoint, matched by name and arity at its CALL, or after `Step`/`StepOver`, and waits alone for `Step`, `StepOver` or `Continue`: other queries, `define`, `listing`, `save` go on. Each halt is one `TraceEvent` with `halted` and the goal stack, whatever the credit. A traced query whose trace credit is spent stops before the step it cannot report and does not finish, nor deliver solutions, until `demand( q, Trace, n )`. `cancel` really stops a query the debugger is attached to. `load` and journal recovery end a stopped query, `Aborted`, rather than wait for it: its user cannot step it while the load holds every request.)* |
| `describe`/`close`/`subscribe` | lifecycle | |

Rejected, deliberately: any request returning a value directly; anything
named `eval`; a "wait until idle" call (see
[ARCHITECTURE.md](ARCHITECTURE.md) §3); and any access to `World`,
`Clause`, `UnifyContext` or `SolveJob` in any form.

## 3. The value model

A self-contained tree — no interning, no back-references, no pointers into
a world — because on BEAM it is a copied message and over a socket it is
bytes.

```cpp
struct Value {
    enum class Kind { Atom, Int, Float, Str, Var, Cons, Array, Map };
    Kind                              kind;
    std::string                       name;   // Atom | Str | Var | Cons functor
    int64_t                           i = 0;
    double                            f = 0;
    std::vector<Value>                args;   // Cons | Array
    std::vector<std::pair<std::string,Value>> pairs;  // Map
    bool                              truncated = false;
};
```

It mirrors the engine's term kinds (`ConsTerm`, `VarTerm`, `MapTerm`,
`ArrayTerm`, atoms, numbers) one-for-one, which makes the `LocalSession`
conversion mechanical and the BEAM mapping obvious (tuple, integer, float,
binary, unbound marker, list, map).

`truncated` is load-bearing. A binding may be enormous; a 40-row screen
cannot show it and a socket should not carry it. The core truncates at the
depth/size budget carried in `QueryOptions` and marks the node; the front
end renders an ellipsis and calls `inspect(q, index, path, budget)` to go
deeper. `Var` carries the variable's display name for unbound bindings —
a Prolog front end that loses this is unusable for the debugging cases that
matter most.

### 3.1 Two interim degradations, both stated as such

**Structured solutions.** Until ROADMAP Phase 1's open item lands,
`SolveJob::getSolutionList()` yields `map<string,string>`
(`vault-unify-solvejob.hpp:92`), so `LocalSession` emits `Kind::Str` leaves
and `inspect` answers `Failed{"structured solutions unavailable"}`. An API
difference this is not; only the adapter and the inspector's richness
change. Gate G5 pins this as the floor so it cannot be mistaken for done.

**Demand.** `performSlice()` runs a query to completion in one call and
solutions materialise only at `onFinished`, so until ROADMAP Phase 3's
bounded slices *and* a per-solution emission hook (engine item E11) land,
`demand` drains a buffer the core already computed in full. The API is
right; the back-pressure is not yet real. This is the same class of
half-truth as `cancel`, and it gets the same treatment: the status line
says "buffered" rather than implying flow control, and G0.6 asserts the
observable contract without claiming the producer was throttled.

> **Landed (2026-12-04, engine item E11).** The demand is real now, and it
> did not need bounded slices: the per-query pause G6 built does it. A
> `SolveJob` tells each solution to a `SolutionHook` as it finds it, and
> the hook may pause the job there, between two solutions. `LocalSession`
> sends a solution at once if it is owed (`initialDemand` plus every
> `demand` so far) and otherwise stops the job until a `demand`: so the
> core is at most **one** solution ahead of what was asked for. That one
> is what lets `Running` mean "there is more" -- a goal with exactly as
> many solutions as were asked for still ends with `Exhausted` at once,
> as it did when buffered. `describe()` reports `realDemand: true`, and
> lens's status line says `demand`. An endless generator now answers what
> it is asked and waits; before, it never answered at all, since its
> solutions were held for an end it never reached. A query waiting for a
> demand is stopped for real by `cancel`, `release` (quietly) and `load`
> (`Aborted`, as for a query stopped in the debugger). One that is
> running stops at its next solution -- which leaves E8 only the goal that
> runs on without finding any. *(2026-12-05: E8 is done. A running goal
> stops at its next step, solution or not; `realCancel` is true.)*

## 4. Events

```cpp
struct EventHeader {
    Seq  seq;                 // global, monotonic, gapless
    Gen  worldGeneration;
    std::optional<QueryId> query;   // set on every query-attributable event
    uint64_t querySeq = 0;          // per-query subsequence when query is set
};

// request envelope
struct Started    { RequestId req; };
struct Failed     { RequestId req; std::string reason; bool fatal; };

// program
struct Defined    { RequestId req; ModuleId module;
                    std::vector<PredicateKey> added, replaced, removed;
                    std::vector<uint32_t> replacedClauses;  // parallel to replaced
                    uint32_t errorCount;
                    uint32_t queriesRun; };  // top-level query blocks the text ran
                                             // (2026-11-28, lens G3.8: what a query
                                             // did cannot be undone by retraction)
struct Listing    { RequestId req; std::vector<CatalogueEntry> entries; bool more; };
struct SourceText { RequestId req; PredicateKey key; std::string text; Origin origin;
                    std::vector<ClauseSpan> clauses; };  // where each clause was
                                             // written (2026-12-03, lens G6.2)
struct ClauseSpan { uint32_t textLine;       // its first line of `text`, 0-based
                    std::string file; uint32_t line; };  // and of `file`; 0 unknown

// queries
struct Solution   { uint64_t index;
                    std::vector<std::pair<std::string,Value>> bindings; };
struct QueryStatus{ enum State { Running, Exhausted, Complete,
                                 Failed, Aborted, Blocked } state;
                    uint64_t produced; bool retained; std::string detail; };
struct Expanded   { RequestId req; ValuePath path; Value value; };

// debug
struct TraceEvent { enum Kind { Call, Exit, Redo, Fail, BreakpointHit } kind;
                    uint32_t depth; PredicateKey key; Value goal;
                    std::vector<StackFrame> stack;   // on a halt, and for StackAt
                    bool halted; };
// StackFrame gained `goal`, the frame's goal as bound at the halt
// (2026-12-03, G6 step 2), so a goal stack can be shown, not just named.

// ambient
struct Output     { std::string stream; std::string text;
                    uint64_t droppedBytes; };
struct Diagnostic { std::optional<RequestId> req; Severity sev;
                    std::string file; int line, column;
                    std::string message, sourceLine; };
struct WorldChanged { Gen generation; uint32_t clauseCount, predicateCount; };

// image (2026-11-29, lens G4)
struct Saved      { RequestId req; std::string path; Gen generation;
                    uint32_t modules, changes; uint64_t bytes; };
struct Loaded     { RequestId req; std::string path; Gen generation;
                    uint32_t modules, changes, errors;
                    std::string startupGoal; QueryId startup;
                    bool recovered; uint64_t droppedBytes;       // 2026-12-01
                    std::string journal, journalSetAside; };
// Saved gained `journal` and `journalSetAside` too (2026-12-01), and
// `compacted` (2026-12-01, G4.14).

// the journal (2026-12-01, lens G4.13)
struct Journaling   { RequestId req; std::string path, setAside; };
struct JournalFound { RequestId req; std::string path; uint64_t bytes;
                      std::string modified; bool readable; std::string why;
                      uint32_t modules, changes; uint64_t droppedBytes; };
```

Eighteen kinds since 2026-12-29: `StartupSet` answers `startup`, and
`History` answers `history`. `files` are
the module texts the world was built from, one entry a file, in the order
first read: `Same` as what the world last read of it, `Differs`, or
`Missing`. The core looks when it is asked and watches nothing. `changes`
are change-log entries (IMAGE-FORMAT.md §3), newest first, cut to
`HistoryFilter`'s `limit` after its `offset`, out of `total`. Each carries a
line's worth: a text's first telling line, a fact under a small value
budget. A file re-inserted before an image was saved is recorded there as an
undo is, so after loading it is compared with the text first read, unless
the disk holds just what was re-inserted. `Capabilities.history` says
whether a core answers it. The wire format went to version 2 with it.

Sixteen kinds since 2026-12-01: `Journaling` and `JournalFound` answer
`journal`. With a journal kept, **no event reaches the front end before
the journal holds the world as of that event's generation**: what a user
saw happen is what a crash leaves. (Solutions and output are the
exception, synced at most every quarter second, and the query's end is
never one of them.) While the world is as last saved or loaded there is no
journal file at all. After a `save` or `load` of P the journal moves to
`journalPathFor( P )`, beside the image; a journal this session did not
write, found there, is set aside as `<journal>.declined`, never
overwritten. `journal` with `FoundJournal::Ask` touches nothing when it
finds one and answers `JournalFound`; the front end asks its user and
calls again with `Recover`, which is a synchronisation point like `load`
and answers `Loaded` with `recovered` set and no startup goal run, or with
`SetAside`. `Capabilities.journal` says whether a core keeps one.

Fourteen kinds. `Loaded` is the fourteenth (2026-11-30). A `load` that
succeeded replaced the world, and is followed by `WorldChanged`. Its
startup goal, if the image has one, has been started as an ordinary query,
`startup`, as if typed at the prompt. Its output and status arrive as
that query's, so a goal that fails says so there and the load stands
(G4.10). `errors` counts the parse errors the image's texts had again. A
load is a synchronisation point. It waits for every query already running
to finish, since their effects would land in a world nobody can see, and
requests made after it wait for it. Events keep flowing meanwhile. A load
that fails answers `Failed`, and the world is the one it was.

`insert` (2026-11-30) answers like `define`: `Defined`, with
`added`/`replaced`, then `WorldChanged`. It is all or nothing, on engine
item E12. A file that does not parse, holds a query, or under `Fail`
defines a predicate that exists inserts nothing at all. A `Diagnostic`
says why; the parse errors come from the parser, and the refusals are the
insert's own. `Defined.errorCount` counts them all, and `Defined` adds
nothing. `Failed` is kept for a file that cannot be opened.

`Saved` is the thirteenth (2026-11-29): a `save` that
succeeded has to say so, and `Defined` (which the first fake answered
with) is a claim about the program, not about a file. `SaveOptions` carries
only `startupGoal`: an image is a replay of the change log, so it cannot
leave out the transcript or the asserted facts. See
[IMAGE-FORMAT.md](IMAGE-FORMAT.md), revision note of 2026-11-29.

`SaveOptions.compact` (2026-12-01, G4.14) asks for the same world with
its change log folded into the module text: no history, the same answers
(IMAGE-FORMAT.md §3). `Saved.compacted` says it was done. A world that
cannot be compacted answers `Failed`, and nothing is written; no session
makes one, since the log holds the very text each clause was parsed from.
`Capabilities.compact` says whether a core honours the option.

Of the original twelve, the five added in revision are `Expanded`, `TraceEvent`, and
the `query`/`querySeq`/`droppedBytes` attribution fields that turn `Output`,
`Diagnostic` and `QueryStatus` into things a concurrent core can emit
truthfully.

Requirements, not commentary:

- **Query attribution is on `EventHeader`, not on individual events.**
  Today a single FIFO worker makes "the output that just arrived belongs to
  the query that is running" accidentally true. On BEAM, where a query is a
  process, two concurrent queries interleave their `print` output and it
  becomes unattributable. Adding `QueryId` after the fact would change the
  wire format of the two highest-volume events, so it goes in now — one
  field, and the reason the API is worth having.
- `Diagnostic` carries file, line, column **and the offending source line**.
  The engine formats exactly this today but only as text on stderr
  (`reportParseError`, `vault-unify-runtime-context.cpp:99-102`) and returns
  callers nothing but an error *count*; runtime `UnifyError`s keep only a
  count and the last message (`getErrorCount()`/`getLastError()`,
  `vault-unify-solvejob.hpp:161,167`). Producing these structurally is real
  engine work — item **E10**, not adapter work, and the first draft was
  wrong to imply otherwise.
- `Output` exists because of engine item E4. A remote engine's `print`
  must arrive here; sent to the engine process's stdout it is lost on
  another machine. Note that today `print` writes `"print: " << s` to
  `std::cout` (`vault-unify-clause-builtin-print.cpp:28`); the default sink
  must reproduce that byte-for-byte or the engine goldens break.
- `QueryStatus::retained` tells the front end whether `inspect` is still
  possible and whether `release` is owed.
- `QueryStatus::Blocked` is reserved for ROADMAP 5.3's async builtins.
  Defining it now costs nothing; a v1 core never emits it.
- `WorldChanged` lets every view invalidate on one signal instead of each
  panel re-querying after every `define`.

### 4.1 Output is budgeted, not demanded

`print` in a loop is the likeliest runaway producer in the system, and
nobody can "demand" output. So the core applies a rate/size budget per
query, coalesces adjacent writes into one event, and reports what it
discarded in `droppedBytes`; the front end renders `… 4.2 MB elided`. The
first draft exempted `Output` from invariant 3 and said nothing — which
would have made the single most likely flood the one unhandled case.

## 5. Ordering, and an honest note about it

`seq` is globally monotonic and gapless within a session; `querySeq` orders
one query's events independently.

**The single ordered stream is a front-end simplicity choice, not a
consequence of BEAM.** The first draft argued the opposite — that
pairwise-only message ordering on BEAM *implies* one stream — and that is
backwards: a gapless total order across concurrent query processes requires
funnelling everything through one serialising process, which is the
unbounded-mailbox shape the same document warns against. The real
justification is that a tiled terminal UI folding one ordered stream is
dramatically simpler to test and reason about than one merging N channels,
and `querySeq` means a future core may relax the global order to
per-query order without breaking any front end that only relies on the
latter. Head-of-line blocking is accepted at v1 volumes and mitigated by
`Listing.more` paging and §4.1's output budget.

Reconnection: `subscribe(sink, resumeFrom = seq)` replays from the core's
bounded buffer, or answers `Failed{"resume point expired"}`, after which
the front end does a full `listing` refresh. Both paths are exercised by
`FakeSession`, which drops the connection mid-query in every gate's tests.

*(2026-12-04, lens G7 step 1.)* Over a socket the buffer is the server's
(`SessionServer`, 4096 events, reported as `resumeBufferEvents`), and the
`seq` a front end sees is the server's numbering, so an answer the server
makes itself has its place in the stream. A `ProxySession` that loses its
connection makes a new one at its next message and resubscribes from the
last event it delivered on its own; a front end that calls `subscribe`
with a resume point gets that point. A resume point from another session
-- the daemon restarted -- is expired, whatever its number. `subscribe` is
also a hand-over: once it returns, the previous sink is not called again.

In-process all of this costs a counter increment. That is the point: the
expensive-looking parts are free locally and load-bearing remotely, so
nobody deletes them for local performance.

## 6. Errors

Three kinds, kept distinct because the environment presents them
differently and merging them is the usual mistake:

| Kind | Carried by | Presented as |
| --- | --- | --- |
| **User error** — parse error, unknown predicate, `UnifyError` | `Diagnostic` (+ `Defined.errorCount`) | Diagnostics panel, navigable to source |
| **Query outcome** — no solutions, exhausted, cut short | `QueryStatus` | Transcript status, unalarming |
| **Infrastructure** — connection lost, engine crashed, request rejected | `Failed` (`fatal` distinguishes "this request" from "this session") | Status line; session marked degraded |

A no-solutions query is not an error; a dropped socket is not a diagnostic.

*(2026-12-05, G7 step 3.)* A connection lost is not a `Failed` after all:
an event has a place in the session's `seq` order, and the loss comes
from no core -- it happens while the order is interrupted. `ProxySession`
tells it beside the stream instead (`setLinkObserver`: `Lost`, then
`Resumed`, `Expired` or `Replaced`), ordered with the events, and the
front end marks the session degraded from that. A refused request is
still a `Failed`, and so is an expired resume point, which the server
puts in the stream as before.
`UnifyError` maps to `Diagnostic{Severity::Error}` and increments the
query's error count without aborting it — matching what `unify-run` already
does with `getErrorCount()`.

## 7. Paths, and the daemon's trust boundary

`save`/`load`/`insert` paths resolve **on the core's filesystem**. With
`--connect`, an image saved from lens lands on the engine's machine; the
image panel labels the path `local` or `remote:<host>`. Streaming file
contents across the boundary instead would add a file-transfer concern to
the API and make `save` on a large world a front-end memory problem.
Moving images between machines is `scp`'s job.

That makes `unify-lensd` a service that accepts `define` — which can
`import` any file the daemon can read, and, in the vault lineage this
engine comes from, eventually drive actuators. So, stated as a requirement
rather than left to be discovered:

- **Binds to loopback by default.** A non-loopback bind requires an
  explicit `--listen` and refuses to start without a credential.
- **A shared-secret token** on connect, in `describe()`'s handshake.
- **TLS is out of scope for v1**; the supported remote story is a
  loopback bind plus an SSH tunnel, and the daemon says so in `--help`.
- G7 gates all three. A network daemon with an `eval`-equivalent and no
  authentication statement is not something to leave implicit.

*(2026-12-05, G7 step 2.)* `location` is `local`, or `remote:<host>` as
the front end named the host; lens shows it at the end of the status line
and, when it is not `local`, as "paths are on remote:<host>" in the Image
panel -- the only two places a remote screen differs from a local one.
Until the credential exists (step 3), `unify-lensd` refuses every address
that is not loopback rather than accept one without it. A front end that
quits does not `close()` a daemon's session: closing releases the world
for everyone, and keeping it is what the daemon is for.

*(2026-12-05, G7 step 3.)* The credential is a token: the first line of a
file named with `--token-file`, or `$UNIFY_LENSD_TOKEN`, on both sides. A
non-loopback `--listen` without one refuses to start; with one, the daemon
warns that TLS is not implemented. A Hello without the token is refused
("this server requires a token"), and one with a wrong token ("the token
is wrong"). A connection that has not said hello within
`SessionServer::Options::handshakeTimeout` (10 s) is let go.

*(2026-12-05, after G7.)* Both ends notice a peer that vanished without
closing: the proxy asks for a sync point after 5 s of silence and gives
the connection up after 15 s (`ProxySession::Options::heartbeat`,
`deadAfter`), and the server lets a front end go after 30 s of silence
(`clientTimeout`) -- else a vanished one would keep every other out.

## 8. Contract suite (D7)

One suite, three subjects: `LocalSession`, `FakeSession`, `ProxySession`.
*(2026-12-04: all three run -- `ProxySession` as the subject `proxy`, over
loopback to a `SessionServer` in front of a `LocalSession`, with no case
skipped.)*
A boundary feature exists when it passes on all three. Representative
obligations:

- `define` of a bad program yields `Diagnostic`s *and* a `Defined` with a
  non-zero `errorCount` — never silence, never only one of the two.
- `solve` with `initialDemand = 3` on a 10-solution goal yields exactly 3
  `Solution`s, then `QueryStatus::Running`, and nothing more until `demand`.
- Events are strictly increasing and gapless in `seq`; `querySeq` is
  gapless per query; no `Solution` ever follows its query's terminal
  `QueryStatus`.
- Every event that could have been caused by a query carries `query`.
  Asserted by running two queries concurrently against `FakeSession` and
  checking every `Output` and `Diagnostic` is attributed.
- `cancel` always produces a terminal `QueryStatus`, even when the core
  cannot actually stop the work.
- `release` after a terminal status makes `inspect` answer `Failed`, and
  the core's retained-query count returns to zero (asserted via
  `describe()`'s diagnostics counters).
- A 500 ms delayed reply hangs nothing and fires no front-end assertion.
- After an injected disconnect mid-query, resubscription resumes at `seq`
  or reports expiry; the front end reaches a consistent world view either
  way.
- On a core without the debugger, `describe()` reports `debug: false`,
  and `debug(...)` and `demand( q, Trace, n )` answer `Failed` — never
  crash. Run against `FakeSession` with `debug: false` as a subject of its
  own (gate G6.3).
- A traced query delivers no more trace steps than were demanded, and has
  not finished until its trace is read (gate G6.4).
- **Concurrent request safety:** `listing` and `define` issued while a
  query is running are answered, in bounded time, without corrupting the
  catalogue. See [ARCHITECTURE.md](ARCHITECTURE.md) §3.1 — this is the
  obligation that forces a subset of ROADMAP 5.1 into scope.
