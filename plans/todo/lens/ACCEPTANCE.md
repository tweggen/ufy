# Acceptance gates

Companion to [`../lens-text-mode-environment.md`](../lens-text-mode-environment.md).
Plan requirement (e): development is test-driven, and progress is measured
by gates whose criteria are executable.

> ## Where the gates stand — 2026-12-06
>
> | Gate | | |
> | --- | --- | --- |
> | **G0** Boundary | **CLOSED** 2026-09-06 | contract suite 57 passed / 0 failed / 3 skipped, over three subjects |
> | **G1** Shell | **CLOSED** 2026-09-07 | tiling, four layouts, degradation, `--script`, commands, help, palette |
> | **G2** Transcript | **CLOSED** 2026-11-27 | batches, cancel, `F5` re-run, shared history, write-file, extracted help |
> | **G5** Inspect | **CLOSED** 2026-11-28 | Solutions table and demand, Inspector tree and `inspect`, Diagnostics to Source |
> | **G4** Image | **CLOSED** 2026-12-02 | E6, the change log with `save`, E9, `load` (E13), `insert` (E12), lens's side, the journal and compaction; G4.1–G4.15 and H |
> | **G6** Debug | **CLOSED** 2026-12-04 | all three steps: the engine's trace and per-query pause, the session's `debug` verb and trace demand, lens's Trace panel, step keys, Source mark and help; G6.1–G6.4 and H |
> | **G3** Browser | **PARTIAL** | G3.1–G3.6, G3.8 and H done; G3.7 (growth) bounds agreed, gate deferred to the engine's next shape |
> | **G7** Remote | **CLOSED** 2026-12-05 | all three steps: the wire, `ProxySession`, `SessionServer`, `unify-lensd`, `unify-lens --connect`, degraded state, restarts and the daemon's credential; G7.1–G7.8 and H |
> | **G8** Platform | **CLOSED** 2026-12-05 | both steps: CI on Linux, macOS and Windows with lens under the sanitizers; the Git Bash refusal, VT on, the screen read back on a pty and on ConPTY, monochrome checked on every golden frame; G8.1–G8.5 and H |
> | **G9** Extension | **CLOSED** 2026-12-06 | all three steps: the module interface with the nine panels on it and the conformance test; lens.toml and a module's I/O path; the test-runner module, one directory and one line; G9.1–G9.5 and H |
>
> Every gate is closed but G3.7, whose bounds are agreed and whose gate
> waits on the engine's next shape.
>
> Engine items **E1 to E16** are all done -- E8, honest cancel, the last,
> on 2026-12-05. `ctest` is 43/43 on `build/unify` and
> 121/121 on `build/lens`; CI builds and tests on Linux and
> Windows/MSVC, with lens under the sanitizers on Linux; macOS is checked
> by hand since 2026-12-29 (see G8).
> [HANDOFF.md](HANDOFF.md) §0 is the fuller picture and the place to start.

> **Progress note (2026-09-06, implementation machine). G0 IS CLOSED.**
> The boundary exists, the contract suite runs against three subjects --
> `FakeSession` benign, `FakeSession` reordering, and `LocalSession` over a
> real in-process engine -- and every criterion below is discharged. 56
> passed, 0 failed, 4 skipped. The baseline the gates are measured against
> is in [BASELINE.md](BASELINE.md).
>
> The four skips are all `LocalSession`, all honest, and all printed with
> their reason on every run: three ask for something an in-process session
> has no way to do (fail a transport, drop a connection, deliver on a
> controlled clock). *(2026-09-08: there were four. The fourth needed nested
> values, which engine item E7 has now made possible -- the truncation case
> runs against the real engine and passes, and the retention case takes its
> structured branch rather than its flat one. Three left, all transport-
> shaped.)* None of them is skipped for the fake, so no criterion goes
> unexercised.
>
> Two deviations from the gates as written, both deliberate.
>
> **G0.4's adversity is split.** Reordering and delay are applied to the
> WHOLE suite -- they must never change an outcome, so every case must pass
> identically under both, and a case that secretly depends on reply order
> fails in the reordered run only. Injected failure and disconnection are
> DEDICATED cases instead, because they change outcomes by definition: a
> suite running under them would have to weaken every assertion to "either
> the right answer or a Failed", which is not an assertion. The fake
> reorders logically rather than by sleeping, from a seeded generator, so a
> failing interleaving is reproducible from the seed; one case uses real
> wall-clock delay, the only obligation that is about time rather than
> order.
>
> **Exact counts became invariants where a real core cannot be scripted.**
> G0.7's bad-define case originally asserted "exactly 2 diagnostics", which
> is a property of the fake -- a real parser produces what it produces. It
> now asserts the contract instead: at least one diagnostic, a `Defined`
> alongside it, and `errorCount` equal to the number of diagnostics emitted.
> That is stronger, not weaker: it is the assertion that catches a core
> reporting a boolean dressed up as a count.

> **Revision note (2026-09-06, after architecture review).** Ten gates, not
> nine (they were always G0–G9; the count was simply wrong). Three
> composition gaps the first draft left open are now gated: edit-then-save
> (G4.4 — the case that exposed the image format's central contradiction),
> request-during-query (G0.9 — the concurrency obligation of
> [ARCHITECTURE.md](ARCHITECTURE.md) §3.1), and database growth under
> repeated redefinition (G3.7). Rule 6 is new and demotes character-grid
> goldens from primary oracle to layout check.

---

## Rules of the method

1. **No production line before a failing test names it.** Every criterion
   below is written so it can be a test before it is a feature.
2. **A gate is closed or open — never "mostly".** A criterion that cannot
   be run is not a criterion; rewrite it or drop it.
3. **The existing engine goldens stay green throughout.** Engine items
   E1–E6 touch shared code (clause append, builtins, parser); the `.ufy`
   golden corpus is the regression net and it must be byte-identical at
   every gate, not just at the end.
4. **Every gate carries a help criterion.** Help is built in from the first
   gate ([UI.md](UI.md) §5), so no gate closes with features that `F1`
   cannot explain. This is listed per gate below as **H**.
5. **Every gate carries a warnings criterion.** Zero warnings under
   `-Wall -Wextra`, matching the engine's existing bar, and clean under
   `UNIFY_SANITIZE=address,undefined`.
6. **Assert on the model; use grids for layout.** Character-grid goldens
   embed content — generation counters, clause counts, solution ordering —
   so making them the primary behavioural oracle turns every cosmetic
   change into a dozen re-recordings. Behaviour is asserted on the model
   (`fold` emitted these requests; the model holds these rows); grids are
   reserved for layout, 80×24 degradation, and "this panel renders".
   [ARCHITECTURE.md](ARCHITECTURE.md) §4.
7. **A gate criterion that cannot fail is deleted.** "Help exists" is
   testable; "help cannot drift" is not, and is not claimed.
8. **Assert on sequences, not only on states.** *(Added 2026-09-07, after
   the first real user.)* Rules 1–7 produce two kinds of test: model tests,
   which assert one state, and golden screens, which assert one final frame.
   Every defect a user has actually reported in lens lived in neither —
   they lived in the TRANSITION between frames. "Pressing Up after Down does
   nothing the first time" leaves a final screen that is perfectly
   self-consistent and would pass any golden; what was wrong was that the
   highlight did not move when the key was pressed.

   So a third category: **interaction tests** (`lens/test/interaction-test.cpp`).
   They still assert on the model rather than on pixels, so rule 6 stands
   — they add the dimension neither other category has. Two obligations
   come with them:

   - **Invariants are written once and applied to every panel.** Three
     copies of the same scroll arithmetic is how the bug happened; one
     shared rule with one set of invariants is how it stops happening, for
     the panels that do not exist yet as much as for the three that do.
   - **A seeded random walk.** The layout suite's property test found a
     real bug no hand-written case would have; the same technique pointed
     at interaction immediately found a second one — splitting a tile
     while a help page was scrolled left the cursor off screen, because
     only cursor movement re-followed the cursor and geometry changes did
     not.

9. **The seam the tests cannot cross is where the next bug lives.**
   *(Added 2026-09-08, after the second and third real user reports.)* Rule
   8's interaction tests drive the model directly, which is what makes a
   thousand key sequences cost milliseconds — and it means `src/term/` was
   the one file nothing exercised. Two user-visible bugs then turned up
   inside exactly that gap: a frame computed and never presented (FTXUI
   skips a redraw when none of its own events fired, and lens changes the
   grid out of band), and Ctrl-C killing the process instead of completing
   the `C-x C-c` chord. Neither was reachable from any test above.

   So a fourth category, deliberately tiny: **terminal tests**
   (`lens/test/pty-interaction-test.cpp`) run the real binary on a real
   pseudo-terminal and read the bytes back. Three cases, seconds to run.
   The rule that keeps it tiny is that it asserts only what no other
   category *can* — that a keystroke produces a frame, and that quitting
   quits — and never behaviour, which belongs one layer down where it is
   cheap. POSIX only; the bug class is not platform-specific, so catching
   it on one platform catches it.

10. **The interaction cases are written in Unify.** *(Added 2026-09-08.)*
    lens is the front end for a logic engine and ships one linked in, so
    the cases that say what a keystroke must do — sequence plus
    expectations, which is data — are stated in the language the product
    exists to run and executed by the shipped binary (`--spec`,
    `lens/test/spec/interaction.ufy`). This is dogfooding that pays twice:
    a user can send a failing case as a file rather than a description, and
    the engine's own gaps become visible to the people who can fix them
    (writing the runner turned up three, now recorded as ROADMAP items —
    the unfilled structured `Value`, a negative literal that loses its
    sign, and an empty list literal that will not parse).

    Two obligations:

    - **The vocabulary is closed.** An expectation the runner does not
      recognise fails the case. A spec language that ignored what it did
      not understand would turn every typo green, which is the one outcome
      a suite must never have — as would a stray case id whose facts are
      silently dropped.
    - **The runner is itself tested for failing.** `test/spec/bad/` holds
      one fixture per way a spec can be wrong and `check-spec-runner.sh`
      asserts each is still caught. A runner that quietly passes everything
      is worse than no runner: it looks like coverage.

Three harnesses, all in the repo's established golden style
(`test/run-golden-test.sh`, regenerate with `UNIFY_UPDATE_GOLDEN=1`):
**contract suite** (D7, parameterised over `Session` implementations),
**golden screens** (D8, key-script + geometry → character grid), and the
**engine goldens** (existing).

---

## G0 — Boundary

*The abstraction exists and is provably not leaky.*

| # | Criterion |
| --- | --- |
| G0.1 **[done]** | `vault-unify-session.hpp` compiles against a translation unit that includes **no other unify header**. Checked by a dedicated compile target, so a stray `Clause*` cannot appear later. |
| G0.2 **[done]** | `grep` over the public session header finds no `Clause`, `UnifyContext`, `World`, `SolveJob`, `Engine`, `boost::`, or any raw pointer type in a signature. Automated. |
| G0.3 **[done]** | The full contract suite ([SESSION-API.md](SESSION-API.md) §7) passes against `LocalSession`. |
| G0.4 **[done, with the deviation noted above]** | The same suite, unmodified, passes against `FakeSession` — which reorders independent replies, delays them up to 500 ms, injects `Failed`, and disconnects mid-query. |
| G0.5 **[done]** | Every test observes strictly increasing, gapless `seq`, and never a `Solution` after its query's terminal `QueryStatus`. |
| G0.6 **[done]** | `solve(goal, initialDemand=3)` on a 10-solution goal delivers exactly 3, then stops until `demand`. |
| G0.7 **[done]** | Engine items E1 (provenance), E2 (catalogue), E4 (output redirection), E10 (structured diagnostics) are in place: `listing` returns correct kinds with no `__` name-prefix heuristic; `print` arrives as an `Output` event with nothing on the process's stdout; a parse error arrives as a `Diagnostic` with structured file/line/column, not as text on stderr. |
| G0.8 **[done]** | **Query attribution.** Two queries run concurrently against `FakeSession`; every `Output` and `Diagnostic` they cause carries the right `QueryId`, and each query's `querySeq` is gapless. |
| G0.9 **[done]** | **Request during query.** `define`, `listing` and `source` issued while a query is running are answered in bounded time and the catalogue stays correct — the obligation of [ARCHITECTURE.md](ARCHITECTURE.md) §3.1. Engine item E14 (the ROADMAP 5.1 subset) is in place; the suite runs under TSan for this case. *(2026-09-06: the behavioural half passes against the fake. E14 is done and took TSan reports over the corpus from 164 to 13 — but the residual 13 are the unlocked clause-list reader racing `appendClause`'s `push_back`, which E14 as written did not cover. It is pre-existing, not introduced here: the same measurement at `39023de` reports 164. Recorded as engine item E16 and now FIXED: the clause list is an append-only segmented store with a snapshot-count read, at no measurable cost. The criterion's own case now runs against a real LocalSession -- a query is left mid-flight with 1 of 50 solutions delivered, `define`, `listing` and `source` are all answered while it is unfinished, and the query then resumes intact. The whole suite is TSan-clean, as is the .ufy corpus.)* |
| G0.10 **[done]** | **Query lifetime.** After a terminal `QueryStatus`, `inspect` works while `retained`; `release` frees it; a subsequent `inspect` answers `Failed`; the core's retained-query count returns to zero. A suite that runs 1,000 queries and releases them ends with the same retained count it started with. |
| G0.11 **[done]** | **Debug is closed over its events.** `debug(SetTrace)` produces `TraceEvent`s; `demand(q, Stream::Trace, n)` bounds them; a core reporting `debug: false` answers `Failed` and never crashes. *(Revised 2026-12-03, G6 step 2: `SetTrace` turns reporting on or off for a query the debugger is attached to -- started traced -- and does not itself produce steps; a traced query's steps come as its trace credit allows. The case now asserts every debug command and a trace demand answered, and "G6.4 a trace is read as it is demanded, never ahead" asserts the bound, on every subject including a fake with `debug: false`.)* |
| **H** | `describe()` reports the core's builtin list; the help extraction step (UI §5.3) consumes it. |

## G1 — Shell

*A window manager and a help system, before any feature needs either.*

> **Progress note (2026-09-07). G1 IS CLOSED.** All seven numbered criteria
> and the "H" criterion pass. FTXUI is in, pinned to v7.0.3, in one file
> behind `ITerminal`. Seventeen golden screens, all recorded through
> `--script` with no terminal involved.
>
> One limitation stated rather than discovered later: the FTXUI backend is
> compile- and link-verified but its INTERACTIVE behaviour is not tested,
> because the machine this was written on has no tty. Everything a golden
> can prove is proved through `--script` with no terminal at all, which is
> why that mechanism was built first; what remains untested is one file,
> deliberately kept as small as it is so that "we could not test it" covers
> as little as possible. **A first run on a real terminal is owed.**

| # | Criterion |
| --- | --- |
| G1.1 **[done]** | Golden screens for all four stock layouts at **120×40** and **80×24**. *(2026-09-07: eight screens, recorded through `--script` so no terminal is involved. The four layouts are stances rather than box arrangements -- browse is the system-browser stance, run drives a program, debug asks why, full is for the person with 200 columns -- and none special-cases the small geometry: at 80×24 each degrades through the ordinary solver, so there is no second set of presets to keep in step.)* |
| G1.2 **[done]** | A key script that splits, cycles focus, closes and maximises tiles reproduces its golden exactly; the tile solver always covers the tile area with no gap and no overlap (asserted structurally, not just visually). *(2026-09-07: three key-script goldens, and the structural half is a seeded property test walking every cell of the area over forty random layouts at five geometries. `checkCoverage()` is exported so the same invariant can be asserted on any frame, not only in the layout tests.)* |
| G1.3 **[done]** | Resize from 120×40 to 80×24 and back restores the **pre-degradation layout tree**, not merely a valid one: the solver keeps demoted tiles' geometry rather than discarding it, and the criterion asserts tree equality. (Stated this way because the naive reading — "the model is identical" — is false for a lossy solver and would have been quietly weakened later.) *(2026-09-07: made true by construction rather than by care -- `solve()` is a pure function and never touches the tree, so degradation is a property of one call. Asserted twice: tree equality in the model tests, and on screen as an equivalence between two runs, since what a user notices is that the round trip leaves EXACTLY the screen they would have had without resizing.)* |
| G1.4 **[done]** | Below 80×24, lens exits with the pinned message and a non-zero status; it does not render. *(2026-09-07: all three halves asserted separately, because each fails differently -- a zero exit makes a script think it worked, a missing message leaves the user with no idea why, and rendering anyway produces the illegible screen the rule exists to prevent. The test also asserts 80×24 itself WORKS, so the gate is not an off-by-one.)* |
| G1.5 **[done]** | FTXUI containment: no file outside `lens/src/term/` includes an FTXUI header. Automated grep, gating. *(2026-09-07: FTXUI v7.0.3, pinned, in one file behind `ITerminal`. Verified the grep can FAIL on a deliberately bad tree, not merely pass on this one.)* |
| G1.6 **[done]** | `model/` and `panels/` include no engine header. Automated grep, gating. *(2026-09-07: with one deliberate exemption -- `vault-unify-session.hpp` IS permitted, since it is the boundary, G0.1 proves it pure, and seeing it is the point of having drawn one. `layout/` and `modreg/` are held to the stricter rule of no dependencies at all.)* |
| G1.7 **[done]** | `--script FILE` runs headless, dumps the final grid and exits — the mechanism every later golden depends on. *(2026-09-07: one step per line, spelled as the keymap spells it. `resize COLSxROWS` is a step too -- G1.3's claim is about what a resize does to a layout, and a script that could only type keys could not express it.)* |
| **H** **[done]** | `F1` opens the Help panel from every focused region; the hint line is non-empty in every golden; `M-x` lists every registered command; the generated keymap page matches the live command table (asserted, not eyeballed); a command registered without help text fails the build. *(2026-09-07: `F1` opens help BESIDE the work rather than over it -- the whole argument for tiling -- reuses its tile rather than filling the screen, and is contextual (from inside help it opens the help topic). `M-x` is a tile, not an overlay, so it obeys the same solver and cannot clip at 80×24; it lists every command including unbound ones, since discovering a command exists must not require it to have a key, and it is modal, so typing `x` filters rather than beginning a `C-x` chord. The command table refuses blank help at registration. Two bugs the tests caught immediately: the help contained the literal text `[[link]]` as prose, which parses as a link to a topic that does not exist -- a dead link in the first help page anyone reads -- and the palette had to be closed BEFORE running a command, or a layout command would split the palette's own tile instead of the user's.)* |

## G2 — Transcript

*The REPL, better.*

> **Progress note (2026-09-07).** G2.1, G2.2, G2.3 and G2.7 are done, against
> a real in-process engine through `LocalSession`. The transcript is a panel
> like any other; the model sees `vault-unify-session.hpp` and nothing else
> of the engine, so it still needs no engine to be tested.
>
> **Closed 2026-11-27.** G2.4, G2.5, G2.6, G2.8, G2.9 and H, each with a
> note below saying what it took. Every one was proven able to fail before
> it was ticked; G2.4 was already true, which is the case that proof exists
> for. Three new test homes came with it: `lens-session` (a Model and a
> SessionBridge over a real engine -- the first lens test that can say
> anything about the pair), the readline cases in `lens-pty-interaction`,
> and `lens-help-extract`.
>
> Two things worth recording from doing it. `print` output really does
> arrive as an `Output` EVENT and land in the transcript -- the screen runner
> asserts it by counting lines, since a leak to lens's own stdout would make
> the screen taller than its geometry, and it separately fails if anything
> reaches stderr. And `LocalSession` was reporting an appended clause as
> `replaced`, which told the user their first clause was gone; `replaced` is
> now reserved for `ReplacePredicates`, which needs engine item E3 and
> answers `Failed` rather than pretending.

| # | Criterion |
| --- | --- |
| G2.1 **[done]** | Against a real engine: define a fact, query it, see the binding. Golden screen. |
| G2.2 **[done]** | A parse error produces a `Diagnostic` rendered with file, line, column and the offending line — matching what `unify-run` already prints. *(2026-09-07: `<session>:1:1: parse error`, the offending line and a caret. Arrives as data through E10's `DiagnosticSink`; lens's stderr stays empty, which the screen runner asserts.)* |
| G2.3 **[done]** | `print`/`emit` output appears in the transcript and **not** on lens's stdout (this is E4's user-visible proof). *(2026-09-07: asserted structurally -- the rendered screen must be exactly as many lines as the geometry has rows, so anything printed past the renderer fails the test.)* |
| G2.4 **[done]** | A query producing 10,000 solutions leaves the UI responsive: the transcript holds `initialDemand` rows and the key-script continues to be serviced. Asserted by the script completing within a wall-clock bound. *(2026-11-27: it already held, which is the one thing a test written after the fact cannot be trusted to show -- so it was proven able to fail: with the bridge's `initialDemand` raised to 100,000 the case reports "expected 20 solution rows, found 10000". The first attempt at that proof failed for the WRONG reason, "the solve was never issued", because a query that delivers everything clears `liveQuery` before anyone can ask how many rows it got; the rig now records the id at issue time. Asserted in a new suite, `lens-session`, a Model and a SessionBridge over a real LocalSession driven the way `--script` drives them -- the first lens test that can say anything about the pair. Two things the criterion did not ask for and the user needs: a batch that ends with more to come now SAYS so in the transcript, since otherwise its last row looks exactly like the last row of the answer, and `query.more` fetches the next batch.)* |
| G2.5 **[done]** | Re-running past input in place (`F5` on an old transcript line) re-issues the identical request. *(2026-11-27: the transcript had no cursor over its past at all -- a `scrollBack` field nothing ever changed -- so most of this was giving it one. PageUp and PageDown move it from input line to input line, never onto a solution row, because a row is not something you can run; the arrows stay with the history, which is the other way to get an old line back when you want to edit it first. `F5` (`transcript.rerun`) goes through `submitTranscriptLine()`, the function Enter uses, so the request is identical by construction. Proven able to fail by re-running the RENDERED line instead of the stored source: `"?- colour( $x )"` against `"colour( $x )"` -- exactly the reconstruction `TranscriptEntry::source` exists to prevent. The cursor scrolls through the shared rule in `scroll.hpp` and reports a viewport to the interaction suite, whose invariants caught a cursor-only offset at once ("scrolled from 27 to 26 although the cursor was already visible"); PageUp, PageDown, F5 and C-c joined the seeded random walk. Two things a user would have hit: a half-typed line survives an F5 side trip, and only one cursor is drawn -- the prompt's block disappears while a past line is highlighted. Binding F5 put `F5 Run line` on the hint line, which is the only change in the 19 re-recorded screens.)* |
| G2.6 **[done]** | `cancel` on a running query always reaches `QueryStatus::Aborted` and the UI detaches — with the status line stating the v1 limitation (plan §6) when the engine cannot actually stop. *(2026-11-27: `query.cancel` on `C-c`, and `C-g` (`app.abort`) now aborts a live query rather than saying "nothing to abort". The UI detaches FIRST, before the core answers -- a front end that waited for `Aborted` would be as stuck as the engine on a goal that never ends, which is the case cancel exists for. Rows that arrive for a detached query are dropped; its terminal status is still shown, as the core's own account of what it did. A defect found on the way: ANY terminal status used to mark the transcript finished, so a superseded query ending would have reported the current one idle. Only the live query's end ends the live state now. The message says "detached · this engine cannot stop a running goal yet" while `realCancel` is false, beside the status line's existing "cancel detaches only".)* |
| G2.7 **[done]** | The status line reports demand as `buffered` while engine item E11 is outstanding, rather than implying flow control that does not exist ([SESSION-API.md](SESSION-API.md) §3.1). *(2026-09-07: read from `describe()` rather than hard-coded, so the day E11 lands the status line stops saying it without anyone editing that line. It also states the cancel limitation: `cancel detaches only`. 2026-12-04: E11 landed and it did -- the status line says `demand`, and nobody edited it for that. A query stopped for want of a demand says `waiting`, not `running`.)* |
| G2.8 **[done]** | History persists to `$HOME/.unify_history` in the existing REPL's format, and a history file written by `unify-run -i` loads in lens and vice versa. *(2026-11-27: the format is readline's `write_history()` as unify-repl.cpp calls it -- one line per entry, no timestamps, the newest 1000 kept to match its `stifle_history( 1000 )` -- parsed and formatted by pure model functions, with the file I/O in `app/`. The save goes to a temporary and is renamed over the file, because the file is shared and truncating it would cost the user the OTHER program's history too. Interactively the default is `$HOME/.unify_history`; under `--script` there is none unless `--history` names one, since a test that wrote the user's real history would be a test that edits the user's data. "Vice versa" is asserted for real, in both directions, by driving `unify-run -i` on a pseudo-terminal -- the only way readline engages -- in `lens-pty-interaction`; proven able to fail by not loading the file, and by writing a format readline does not read. That needed readline, which neither this machine nor CI had: without it `unify-run -i` keeps no history file at all, so the cases SKIP with that reason, and the lens CI job now installs `libreadline-dev`. Two things found on the way. A line recalled from unify-run is in ITS syntax, and `? colour( $x );` would have reached lens's `;` heuristic and been sent as a definition -- so lens now accepts the `?` shorthand. And the pty harness's `waitExit()` spun through its whole budget in milliseconds once the child closed the terminal, because `poll()` reports a hang-up at once; the existing quit case only got away with it because lens exits fast, and unify-run, which writes its history after closing the terminal, did not.)* |
| G2.9 **[done]** | `M-x transcript.write-file` produces the transcript as text. *(2026-11-27: the command needs a file name and lens had no way to ask for one, so the palette's tile gained a prompt mode -- a label, one line of input, Enter accepts, Esc and C-g cancel, C-u clears the suggested `transcript.txt`. UI.md section 4 makes the minibuffer the one place lens asks for text; a second input surface would have behaved slightly differently and been found out later. Writing the file is lens's own I/O, so it does not go through the session: both loops offer each request to `performLocalRequest()` first, which means the command works with no engine and, once G7 moves the engine to another host, will not write the file THERE. Asserted twice: on the model (the request's path and text, byte for byte) and end to end by `check-transcript-write.sh`, which drives the shipped binary with a real engine into a fresh directory whose path has a space in it -- proven able to fail by unhooking the write: "no file was written". Recording the golden exposed an existing G2.2 wart: a goal that does not parse is reported against the engine's wrapper, `query {` with the caret at 1:1, rather than against what the user typed.)* |
| **H** **[done]** | Every transcript command has an `M-x` entry and a help topic; `F1` on a builtin name under the cursor opens that builtin's extracted topic. *(2026-11-27: "extracted" was the real work -- UI.md section 5.3's third source of help did not exist. `tools/help-extract.cpp` runs at build time and makes one topic per builtin from SPEC.md section 9's bold signature paragraphs, one per reserved word from LANGUAGE.md's reference table, and a `language` index; `F1` in the transcript answers for the word the cursor is in or just after, falling back to the transcript's own page. Section 5.3 names the honest limit -- an extractor is a parser and can drift -- so it is strict: a missing section, a paragraph-opening bold line that is not a signature, a short table row, an empty source or a name documented twice stops the build with `file:line`, and `check-help-extract.sh` holds one fixture per refusal so the strictness stays real. It refused the real SPEC.md on its first run, and was wrong to: a wrapped line there starts with `**byte**`, which is text, so only a bold line that OPENS a paragraph is taken for a heading -- the same fixture now pins that. Presence is checked against the one list that cannot be wrong about what exists, the engine's own `describe()`: proven able to fail by renaming `emit` in SPEC.md, which reports "builtin 'emit/1' has no help topic -- document it in unify/SPEC.md section 9". The topics are the documents' words as they stand, and SPEC.md section 9 is written for implementers -- file paths, class names -- so a user pressing F1 on `print` gets the truth at a reader's cost; a user-facing paragraph per builtin in LANGUAGE.md is the fix, and it belongs to the documents, not to lens.)* |

## G3 — Browser

*Smalltalk's system browser, on a clause database.*

> **Progress note (2026-11-28).** G3.1, G3.2, G3.4 and G3.5 are done: the
> read-only browser. They are asserted on the model in a new suite,
> `lens-browser`, and G3.2 and G3.4 are asserted again against the real
> engine in `lens-session`. Every guard was proven by breaking it.
>
> **Later the same day: G3.3 and H too**, which took two engine items
> first. E3 (predicate-scoped retract) was the expected one. E5 (source
> retention) was the surprise. The engine's `source` printed its internal
> debug form (`warm( $c (VT29) ) :- colour( $c (VT29) ), unify( ... ).`),
> which neither reads as the language nor parses back. So "edit it and
> press F3" could not have worked on any definition, however good the
> editor. Both items are recorded in `unify/ROADMAP.md`.
>
> Open: G3.7, see the note below. G3.6 (the editor) and G3.8: done, see
> their notes after G3.7's.
>
> **2026-11-28 — G3.7: bounds agreed, gate deferred.** The maintainer
> chose B1–B3 (in the table) and, in the same breath, chose not to make
> the current engine meet them: a redesign of the execution engine may pay
> off better once the wanted feature set is visible, and narrow bounds
> tuned to today's engine would steer that redesign before it is designed.
> So the bounds are written as behaviour seen through `Session` — nothing
> in them names the clause store, tombstones or an index — and the
> measuring program speaks only `Session` too (one engine call aside, to
> silence the debug trace), so it measures a redesigned core unchanged.
> What they would force today, for whoever picks this up: B1 a real
> `(name, arity)` lookup index (ROADMAP Phase 3, M4); B2 that lookup skip
> retired clauses cheaply; B3 that retired clauses be reclaimed once no
> running query and no undo entry can reach them, which ties G3.7 to G3.8:
> G3.8 must settle the undo depth (100 is provisional, and is the figure
> B3 uses).
>
> The current engine, measured by the bench on this machine (best of
> seven rounds of 100 queries, the machine loaded): after 1,000 edits B1
> 2.2–2.6×, B2 2.0–2.9×; after 10,000, B1 40–60×, B2 30–37×, resident
> memory 72 MB against a 9–11 MB limit — about 6.5 KB per redefinition of
> a 10-clause predicate. All three fail, as expected. **Proved able to
> pass:** with the redefinition removed and everything else equal, all
> three pass at every checkpoint and `--enforce` exits 0; restored, it
> exits 1. At 1,000 edits B2 sits near its bound and flickers between
> runs on a loaded machine; at 10,000 no run is close, which is why the
> criterion names both.
>
> **Found on the way, not G3.7:** running and releasing a query leaves
> about 0.3–0.5 KB resident that is never given back, with no
> redefinition at all. It is not `LocalSession`'s query map (erasing
> released entries was tried and changed nothing), so it is in the
> engine. The bench measures it in a control phase, prints it, and takes
> it out of B3 rather than charging it to the edits. Recorded against
> engine item E9 in `unify/ROADMAP.md`.
>
> **2026-11-28 — G3.8 passes.** `C-z` (or `M-x world.undo`) takes back
> the newest F3. lens keeps the stack (UI.md §8), and every inverse is an
> ordinary Session request: `define( old text, old origin,
> ReplacePredicates )` for the redefined predicate, `undefine` for one the
> edit added. So it needs nothing a different core would not also give,
> and nothing of the clause store's tombstones — which matters given
> G3.7's deferral. Nine cases in `lens-session-test`, against the real
> engine: trial order restored (asked of the engine, red–green–blue);
> a module's predicate back in its module, file and line; two
> redefinitions undone in turn; an added predicate taken away; the stack
> bounded at 100 with the oldest dropped. Marked, with the reason, and
> undo STOPS at the mark rather than skipping past it: a text that ran a
> query; a query that changed the world afterwards; a define at the
> prompt of the same predicate (one of another predicate does not mark —
> also tested); a predicate with clauses in a second module. Thirteen
> mutations, one per mechanism, each caught by its case.
>
> How "an entry spanning a query side effect" is read, since the
> criterion does not say: an entry is marked if its OWN text ran a query
> (`Defined::queriesRun`, new), or if the world changed after it in a way
> lens's own requests do not account for. The second is seen through
> invariant 5 — every event carries the world generation — so a runtime
> `assert` is caught although nothing names it. A query that only prints
> after an entry does not mark it: undoing the redefinition does not
> claim to un-print anything, and it was not the redefinition that
> printed.
>
> Engine and boundary work it needed, each with a failing case first:
> `Defined::queriesRun` (contract suite, all three subjects); `define`
> honouring a `Module` origin's file and line (contract suite; it lands
> in that module via the world's file-to-module map); and the parser's
> first-clause line — a segment opening with a comment or blank lines
> filed its first clause on line 1, in any module file, until now
> (`unify-engine-source-retention`).
>
> Found on the way, fixed: a runtime `assert` or `retract` never
> refreshed the Catalogue, because only `define`/`undefine` emit
> `WorldChanged` (a G3.4 gap: "refresh on every world change"). lens now
> also refreshes when the generation moves without a request of its own.
>
> Not done, and not claimed: redo; an undo history panel (UI.md §8 puts
> it in the Image panel, G4); undo of a line typed at the prompt (it marks
> entries instead). Known imprecisions: a restored module predicate's
> first clause gets its old line, later clauses keep their distance from
> it as the kept text has it, which is the original only if no blank
> lines separated them; and a query that changes the world while one of
> lens's own world requests is still unanswered is credited to lens — a
> single FIFO core makes that window empty today, a concurrent one would
> not. `C-z` is bound globally; when G3.6 brings text undo to the Source
> panel the two will need to be told apart there. *(Settled by the
> maintainer 2026-11-28, with G3.6 part 1: `C-z` undoes the text in the
> Source panel and the world everywhere else; `C-x C-z` undoes the world
> from anywhere; `M-z` redoes text, since terminals cannot send C-S-z.)*
>
> **2026-11-28 — G3.6 part 1 of 3: the buffer, its undo and its kill
> ring.** `EditBuffer` (`lens/src/model/editor.hpp`): a gap buffer, a
> point always on a codepoint boundary, undo/redo unbounded and grouped
> by edit burst (a run of typing, a run of deleting; a newline, a kill and
> a yank are steps of their own; any movement ends a burst), and a kill
> ring of 60 where kills in a row are one entry. The Source panel's line
> editor is gone; it drives an `EditBuffer`. The criterion's property
> test is `lens-editor`: three seeds of 10,000 random operations (insert,
> backspace, delete, kill, yank, undo, redo, twelve movements), with the
> invariants checked after every one, every edit compared with a naive
> std::string model, every undo and redo required to land on a text the
> buffer has held, and full undo / full redo required to return to the
> start and to the last edit. It found one real bug on its first run:
> Up on the first line (Down on the last) returned without ending the
> kill sequence, so the next kill joined the one before. Sixteen
> mutations of the buffer and six of the Source wiring, each caught.
> The text is capped at 4 KB inside the property test (past it, inserts
> and yanks become moves): unchecked, kill-append-and-yank doubles the
> text per cycle and the first version of the test exhausted memory.
>
> Open in G3.6: part 3, completion. UI.md 3.1's other v1 items --
> selection, auto-indent, bracket matching, highlighting, OSC 52 -- are
> not gate criteria and are not started.
>
> **2026-11-29 — G3.6 part 2 of 3: the width corpus.** `lens-width`, over
> thirteen clause heads chosen for what breaks columns: CJK ideographs,
> Hangul syllables and Hangul spelled in jamo, fullwidth and halfwidth
> forms, hiragana, an accent precomposed and the same accent combining,
> two marks on one base, a Thai vowel sign, an emoji with a skin tone.
> Unify's names are ASCII (`[$a-zA-Z_][a-zA-Z_0-9]*`), so the corpus puts
> them where programs do, in string arguments, plus a comment. Every width
> and character count was worked out by hand, not read back from the code.
> Checked: each line's measured width; each line drawn, ending in that
> column with its marks kept (and `toText`, which goldens hold, keeping
> them); the Solutions table, whose next column starts in the same place
> on every row AND whose strings each take exactly their true width (a
> table measuring and drawing by the same wrong rule agrees with itself,
> so agreement alone proves nothing); the Source panel, where the cursor
> steps a whole character, its block holds base and marks, and it sits in
> the column the grid drew; Up/Down keeping the screen column across a
> wide line; and the prompt.
>
> What changed: `lens/src/model/unicode.hpp` -- one module for the screen
> and the editor -- with a clustering rule (a base and what extends it:
> combining marks, variation selectors, skin tones, Hangul medial and
> final jamo, zero-width joiners) and wider tables; a `Cell` holds its
> cluster's marks, and the terminal writes them out (they were dropped);
> `EditBuffer`, the transcript prompt, the palette and the catalogue
> filter step by cluster; Up/Down keep a display column. Found on the
> way: the prompt's cursor block was one BYTE of the input, so on any
> non-ASCII character it drew U+FFFD; fixed, with a case.
>
> The property test now inserts lone accents, jamo and skin tones too,
> and its naive model walks clusters itself (sharing only the table). One
> boundary case it could not reach by chance is a named case: joining a
> line onto a lone accent at the start of the next. Sixteen mutations --
> tables, drawing, views, editor -- each caught; a seventeenth survived
> because the code it removed could never decide anything, and the code
> went instead.
>
> Not done, and not claimed: Unicode's full cluster rule (UAX #29) --
> lens does not join across a ZWJ (an emoji family draws as its members)
> or pair regional indicators (a flag draws as two letters), because both
> let one inserted character move a boundary elsewhere in the line;
> East Asian Ambiguous characters are narrow; and a terminal that draws
> an emoji at a width other than Unicode's will still disagree with lens,
> which no grid-side code can fix.
>
> **2026-11-29 — G3.6 part 3 of 3: completion. G3.6 done.** Tab in the
> Source editor completes the name before the cursor. A plain name
> completes from the catalogue's predicates and the builtins `describe()`
> reports, each name once and shown with every arity (`colour/1
> colour/2`); synthesized helpers are left out, by their Origin, not their
> `__` prefix. A `$name` completes from the variables of the clause the
> cursor is in, after it as well as before, since a clause is a Unify
> variable's whole scope. One candidate is inserted; several extend to
> the prefix they share and are listed on the message line, as many as
> fit and "(+N more)". A completion is one undo step of its own
> (`EditBuffer::insertStep`, which yank now uses too), so C-z takes back
> what Tab added and not the typing before it. Inside a string or a
> comment, in the middle of a name, or after a number, nothing is
> completed and the message line says why.
>
> `lens/src/model/completion.hpp` is pure, text and point in and
> candidates out, and reads a clause's extent as the parser does: a `;`
> or a closing `}` with no parenthesis or brace open, strings, escapes
> and both comment forms skipped. A stray closer in half-typed text does
> not unbalance what follows it.
>
> **Tab, decided by the maintainer 2026-11-29**: UI.md gave Tab both to
> focus cycling (section 2) and to completion (section 3.1). Tab completes
> in the Source editor and moves to the next tile everywhere else,
> including on the policy selector; `C-x o` (Emacs's other-window) moves
> to the next tile from anywhere, and S-Tab still moves back, so Source
> never holds the keyboard.
>
> Checked by `lens-completion`, 17 cases: the scanner over strings,
> escapes, comments, clause ends, nested braces, a map in a head and
> stray closers; Tab in a model with a catalogue and capabilities; and
> one case in `lens-session` against the real engine, completing the
> builtin `startswith` (in no module, so only `describe()` names it), a
> variable and a user predicate, then F3. Forty mutations, all caught.
> One survived at first, the message line's width, because no case sat
> on the boundary. A case now does, a column either side. Four checks
> that a token's middle was the point never decided anything, since the
> byte before such a point is never a name character, so they went. So
> did the bracket depth: a `;` inside brackets but outside parentheses is
> not Unify.
>
> UI.md 3.1's other v1 items (selection, auto-indent, bracket matching,
> highlighting, OSC 52) are not gate criteria and are not started.
>
> One mechanism came with it that later panels will reuse. A session
> event can now ask for something: `Model::takeRequests()` holds what
> `foldSession` decided, and every loop that folds events issues it. That
> is how a `WorldChanged` asks for a listing without anything polling.

| # | Criterion |
| --- | --- |
| G3.1 **[done]** | Catalogue shows module → `(name, arity)` → count, with builtins and synthesized clauses as collapsed, counted stubs, driven by provenance (E1) — never by name prefix. *(2026-11-28: groups are `<transcript>`, one per module file, `asserted`, `synthesized` and `builtins`, read off each entry's `Origin`. A user predicate called `__cache` is listed under `<transcript>`, and the test fails when the group is decided by a `__` prefix instead. The two stubs start closed and open to show what they counted. A paged listing is shown only once its last page arrives, so the panel never presents half a world as the whole.)* |
| G3.2 **[done]** | Selecting a key loads its source into the source panel via `source`. *(2026-11-28: Enter on a predicate asks `source` for exactly that key and keeps the keyboard in the catalogue. That is the system-browser stance: you walk the list and the definition follows. A Source tile opens beside the catalogue when the layout has none. An answer for a key no longer selected is dropped. What arrives is the engine's clauses printed back, not the text as typed: that is engine item E5, and the panel says so on its second line.)* *(2026-12-30: changed at the user's request. Moving in the catalogue now loads the source, and `Enter` takes the keyboard to it; UI.md §3 has the rest.)* |
| G3.3 **[done]** | Editing and `F3` redefines it under `ReplacePredicates`: the catalogue count updates, the old clauses are gone, other predicates are untouched, and the transcript reports `name/arity replaced (n clauses)`. *(2026-11-28: against the real engine. Deleting `colour( green );` from colour/1's definition and pressing F3 leaves colour/1 with one clause in the catalogue AND in the engine's answers, warm/1 untouched, and the transcript line `-- colour/1 replaced (1 clause)`. The count needed a new field on `Defined`, `replacedClauses`, parallel to `replaced`; SESSION-API.md is amended. An edit that does not parse changes nothing: the clauses the parser had already appended are taken back, the old definition stands, the edit stays in the panel, and the status line says so. That case first passed vacuously. The core sent `WorldChanged` only for a clean define, so lens's catalogue never refreshed and kept showing the old count whatever the engine held. The test now asks the engine, and the core announces every change of generation. Seven mutations, each caught.)* |
| G3.4 **[done]** | `WorldChanged` refreshes the catalogue with no panel polling (asserted by request-count on the session). *(2026-11-28: one listing per `WorldChanged`. Changes that arrive while a listing is in flight coalesce into exactly one more. A hundred keystrokes with no change ask for none, in the model test and against the real engine. The first listing is asked for when a session's capabilities arrive, so a model with no engine asks nothing.)* |
| G3.5 **[done]** | Filter-as-you-type over a catalogue of 5,000 keys stays within the frame budget. *(2026-11-28: the budget is 50 ms, the interactive loop's poll interval, measured as the WORST keystroke of fold plus a full render. The first implementation took 51 ms and failed: it re-sorted every key on each of the several calls a keystroke makes. Sorting once per listing brought it to 20 ms. Asserted only in optimised builds; an unoptimised or sanitizer build skips the timing check and says so, since it would measure the build. A filter searches the stubs too, because it is how you find a builtin.)* |
| G3.6 **[done]** | **Editor.** A property test applying 10,000 random edit operations (insert, delete, kill, yank, undo, redo) never corrupts the buffer and always round-trips to the same text under full undo. A width corpus of CJK and combining-mark clause heads renders with correct column alignment. Completion offers catalogue predicates, builtins and in-scope variables. *(2026-11-29: `lens-editor` (three seeds of 10,000 operations against a naive model), `lens-width` (thirteen hand-measured corpus lines, drawn, in Solutions and under the Source cursor) and `lens-completion` plus one `lens-session` case against the real engine; see the three G3.6 notes.)* |
| G3.7 | **Growth under redefinition.** Redefining one predicate under `ReplacePredicates` 1,000 and 10,000 times keeps, against the same world before the first edit: **(B1)** a query on an *unrelated* predicate within 1.5× its starting time; **(B2)** a query on the *redefined* predicate within 2× its starting time; **(B3)** resident memory within the starting figure plus what an undo history of 100 redefinitions may hold (1 KB a clause) plus 1 MB of slack — memory follows the undo depth, not the number of edits. Measured through `Session` only, by `unify-growth-bench` (`unify/test/session/growth-bench.cpp`), so the bounds describe behaviour, not mechanism, and hold for whatever core sits behind the boundary. *(Bounds agreed 2026-11-28; gate **deferred**, see the note below. The bench reports and does not fail the build; `--enforce` makes it fail, for the day the gate is meant to pass.)* |
| G3.8 | **World undo.** `Ctrl-z` after a `ReplacePredicates` redefinition restores the previous clauses in their original trial order; an entry spanning a query side effect is marked non-undoable rather than silently half-applied. *(Passed 2026-11-28 — `lens-session-test`, nine G3.8 cases against the real engine; how "spanning" is read is in the dated note above.)* |
| **H** **[done]** | Help topics for the browser and for the three overwrite policies exist and are reachable by `F1` from the source panel with the policy selector focused. *(2026-11-28: topics `catalogue`, `source` and `overwrite-policies`. The selector is a line of its own under the Source panel's header, reached with Up from the first line. Left and Right change the policy, and F1 there opens the policies page; F1 in the text opens `source`. Fail is explained as refused until engine item E12, which is what the core does.)* |

## G4 — Image

*Requirement (b), completely.* All seven obligations of
[IMAGE-FORMAT.md](IMAGE-FORMAT.md) §7 are gate criteria; restated in short:

> **Progress note (2026-12-02). G4 IS CLOSED.** Every criterion, G4.1–G4.15
> and H, was discharged by 2026-12-01 in seven steps (PRs #12–#19, the last
> two halves of step 7); the maintainer closed the gate on 2026-12-02 once
> the last of them was merged. The dated notes below are the record of
> each step.

> **2026-11-29 — G4 step 2 of 7: the change log and `save`.** The World
> keeps an ordered log of every mutation: texts parsed into it, including
> each imported file nested in the text that imported it; the worker's
> asserts and retracts; undefines. `LocalSession::save` writes the log as
> `#!ufy-image 1` (IMAGE-FORMAT.md §4, revised today), through a
> temporary and a rename. `unify-engine-image-save` has 22 cases:
>
> - exact image text for modules, defines, asserts, retracts, undefines,
>   imports and refusals;
> - the anchoring of a mutation inside a text, driven by hand at the World;
> - a property over 200 runs of the real parser/worker race. In every run
>   the image's anchor predicts the live trial order; the assert landed
>   mid-text in between 27 and 187 of the 200 across runs.
>
> Every guard was mutated, 68 mutations in all, and each was caught. Two
> pieces of code were removed before the run because no mutation of them
> could have been caught: a builtin flag (no text is ever open while
> builtins are made) and an ordinal for asserted clauses that nothing
> read. The list is in the PR.
>
> **G4.15 is discharged.** An interrupted save, simulated by stopping after
> the temporary is on disk, leaves the previous image byte-identical, and
> the next save is not put off by the leftover. G4.2, G4.3, G4.4, G4.5 and
> G4.9 are recorded but not yet loaded, so none of them is claimed until
> `load` exists.
>
> **One question for the maintainer, on G4.1.** A load runs no query but
> `@startup`, because a module's embedded queries are events whose effects
> are already in the log. So `mediaplayer.ufy`'s own output is not
> repeated by a load. Re-running its queries against the loaded world
> would also answer differently, since they change playback state. The
> proposal is to read G4.1's "golden query output" as G4.14 already does:
> a read-only query set asked of both worlds. IMAGE-FORMAT.md §10 item 1
> has the detail.

> **2026-11-30 — G4 step 4 of 7: `load` (engine item E13).** The maintainer
> agreed both open points: G4.1 is read as a golden query set asked of both
> worlds, and `load` waits for a running query, as a synchronisation point.
> `LocalSession::load` reads the image whole (`readImage()`), refusing
> anything that is not exactly the format before it touches the world. It
> then replays it into a fresh World (`replayImage()`) and answers `Loaded`,
> or answers `Failed` with the old world put back. `unify-engine-image-load`
> has 20 cases, all through real sessions except where noted:
>
> - each round trip saves from one session and loads into another, then
>   compares the catalogue, every predicate's source, and the answers in
>   order;
> - the strongest: a loaded world saves to the image it was loaded from,
>   except for generations and the clock;
> - the 200-run parser/worker race: the loaded world tries every clause
>   in the live order;
> - a change made at the point of an import, driven by hand at the World,
>   both ways round;
> - G4.1 on `mediaplayer.ufy` itself: the load prints nothing, and four
>   read-only queries answer byte for byte as in the original world;
> - 41 malformed images, each refused with its reason;
> - 15 images that cannot be replayed, each leaving the world as it was.
>   A load that fails puts the same World object back.
>
> Building the loader changed the writer in four places (IMAGE-FORMAT.md,
> 2026-11-30 note). Each was a world an image could not replay faithfully.
> Every guard was mutated, 83 mutations in all, and each was caught. Two
> survived the first run, and each showed a missing case. The second of
> those cases found a bug. After a load, an import spelled differently
> from the image's spelling of the same file was meant to be recognised
> by canonicalising both. That failed when the image's spelling, such as
> `sub/../deep.ufy`, passes through a directory that no longer exists. It
> now uses `weakly_canonical`. The list is in the PR. Five pieces of code were removed before the run, because no test
> could reach them.
>
> **Discharged: G4.1, G4.2, G4.3, G4.4, G4.5, G4.9 and G4.11.** G4.10 is
> in place at the boundary but stays open. The startup goal runs as a
> query, its output arrives as that query's, and a startup goal that fails
> leaves the load standing; what remains is lens showing it in the
> transcript, which is step 6. G4.12's engine half is now `load` itself:
> 100 loads in one session, the same thread count, the heap flat. Its
> confirmation dialog is lens's, also step 6.

> **2026-11-30 — G4 step 5 of 7: `insert` (engine item E12).**
> `LocalSession::insert` parses the file staged. While a `Staging` is begun
> on a World, everything a parse on that thread would do to the world is
> recorded instead: clauses, texts, import claims, debug info. Then it
> either commits all of it at one generation, published last, or discards
> it. A file that does not parse, holds a query (its own or an imported
> file's), or under Fail defines a predicate that exists inserts nothing.
> A `Diagnostic` says why, and `Defined` adds nothing. `unify-engine-insert`
> has 9 cases. "Nothing" is checked as strictly as a session lets a user
> look:
>
> - the saved image, change log and generation included, byte for byte;
> - the catalogue, with every entry's generation;
> - the once-registry, through an import that must read the file again.
>
> "All at once" is a property: 12,000 findall snapshots taken while files
> replace each other each see one whole definition. A mutation that
> published the generation first was caught by it.
>
> 29 mutations; 23 were caught at once. The six that survived showed
> missing checks: a staging must touch only its own thread and its own
> world, its debug info must be readable by that thread alone until
> commit, the world's import claims must stand during a staged parse,
> every retirement must share the one generation, and a define after an
> insert must reach the world. A direct case at the World and three
> session checks now cover them, and all 29 are caught. Three pieces of
> code were removed before the run because no test could reach them: the
> staged branch of `adoptFileDebugInfo` (the World owns a staged parse's
> FileDebugInfo either way), a filter for clauses that define nothing (a
> staged parse makes no asserted or builtin clause, and synthesized names
> are unique), and a defensive discard in `Staging`'s destructor.
>
> **Discharged: G4.6, G4.7 and G4.8.** `Capabilities::images` is now true.
>
> **2026-12-01 — G4 step 6 of 7: lens's side.** `F2` saves. The Image
> menu, `M-x` and the new Image panel reach save, load, insert, the startup
> goal and the insert policy. The panel shows the image this world came
> from or went to, whether it changed since, the startup goal, the policy,
> the modules, and the outcome of the last save, load or insert. Save, load
> and insert are disabled, not hidden, when the core cannot do them.
>
> A load's startup goal appears as if typed: an input line, re-runnable
> with `F5`, with its output and solutions under it. Its query becomes the
> live one, and the one it replaces is released.
>
> Before a load, lens works out what it would lose from the world
> generation every event carries:
>
> - the definitions, inserts and undefines since the last save or load;
> - whether a query asserted or retracted, which no `Defined` reports;
> - an edit in the Source panel that was never sent.
>
> If anything would be lost, the load asks first, in a tile of its own
> that names what would be lost. `F1` there opens the `load` topic. `y` or
> `Enter` loads; `n`, `Esc` or `C-g` declines, and declining changes
> nothing. World undo is cleared by a load, as UI.md section 8 says.
>
> `lens-image` has 25 cases on a real `LocalSession`, and two golden
> screens show the startup output and the dialog at 80x24. 77 mutations;
> 61 were caught at first. The 16 survivors each showed a missing check,
> and all 16 are caught now:
>
> - what counts as a change: an undefine, a redefinition that only
>   replaces, an answer that changed nothing, and a define that is not a
>   query's;
> - what a load and a save reset: the counts, the query flag, and whether
>   the path was loaded or saved, with the dialog's wording for each;
> - the undo stack's clock after a load;
> - that a startup goal shows as running until its query ends;
> - that an insert's or a load's answer is not taken for `F3`'s;
> - that an insert is lens's own change, so undo entries it did not touch
>   still stand;
> - the panel's unsaved state, and the dialog's "(+N more)" when its tile
>   is too short.
>
> The Image panel did not show the drift markers or the change list from
> UI.md section 3 until 2026-12-29; see the dated notes there. `insert` is `i` in the
> panel and in the menu, and `F3` stays Redefine.
>
> **Discharged: G4.10, G4.12 and H.**
>
> **2026-12-01 — G4 step 7 of 7, first half: the journal (G4.13).** Only
> the core sees every change, a query's asserts among them, so the core
> keeps the journal. lens says where, through a new session request
> (`journal`, SESSION-API.md §4), and what to do about a journal it finds.
> The journal is the world as an image, without its last line. Each change
> renders the world again: an addition to what is on disk is appended and
> flushed, and anything else is written whole by rename. No event reaches
> the front end before the journal holds the world as of that event, so
> what a user saw happen is what a crash leaves. While the world is as
> saved there is no journal file at all.
>
> `unify-lens IMAGE` loads IMAGE at start, journaling beside it
> (`world.ufyjournal` beside `world.ufyimg`); with no IMAGE, the journal is
> `world.ufyjournal` in the working directory. A journal a session left is
> offered first, in the confirmation tile:
>
> - `y` recovers it, unsaved, without running the startup goal again;
> - `n`, Esc or `C-g` sets it aside as `.declined`, and nothing is deleted.
>
> A save or load that would put the journal where another session left
> one sets that one aside too. A journal torn in its last write is read up
> to its last whole block, and the recovery says how much it left out.
>
> Tests:
>
> - `lens-pty-interaction` runs the real binary: four changes made and
>   seen on screen, SIGKILL, restart, `y`, and the answers checked. It
>   then saves with F2 and checks that the journal is gone.
> - `unify-engine-journal` (14 cases) copies the journal after each of
>   twelve changes, covering modules, an import, defines, a replacement,
>   asserts, retracts, an undefine, an insert and a text that did not
>   parse. It recovers every copy in a fresh session and compares it with
>   the world at that point: every predicate's source in trial order, and
>   the answers. The last copy is also compared as the image each world
>   saves.
> - `unify-engine-journal` also cuts a journal at every 7th byte of its
>   last write, and watches the file from the event sink.
> - `lens-image` has 8 more cases, for the start, recovering, setting
>   aside and `image.recover`.
>
> 55 mutations; 42 were caught at first. Of the 13 survivors:
>
> - 10 showed missing checks, and are caught now: a recovered world's own
>   journal asked about again (which would have deleted it), a module added
>   before the first change, a load after a long session, a whole image
>   read as a journal, and lens's start continuing past a failed journal.
> - 2 found dead code, which is removed.
> - 1, a guard that saves a re-render, is a pure optimisation.
>
> **Discharged: G4.13.**

> **2026-12-01 — G4 step 7 of 7, second half: compaction (G4.14).**
> `SaveOptions.compact` asks `save` for the same world with its change log
> folded into the module text. Each module keeps its comments, imports and
> layout. It loses the clauses the world no longer has, and gains the ones
> the log gave its predicates, where trial order puts them. A predicate no
> module ever defined goes in a `define` after the modules. IMAGE-FORMAT.md
> has the rules in its revision note of this date. In lens it is `c` in the
> Image panel, or `M-x image.compact`. F2 never compacts.
>
> The gate's golden query set is read as G4.1's was: read-only queries
> asked of both worlds. Here that is every predicate the world has, with
> all its arguments open, and its answers in order, which is trial order
> made visible. On mediaplayer.ufy it is G4.1's own four queries as well.
> `unify-engine-compact` has 17 cases:
>
> - a world changed in every way the log records: plain, compacted and live
>   answer alike, and the compacted text is pinned exactly;
> - mediaplayer.ufy, whose own queries change it while it is parsed: no
>   change log is left, and the compacted file differs from the source only
>   in the facts those queries changed;
> - 60 random sessions, each over two module texts and 14 colliding steps;
>   each compacted image answers like the plain one and the live world,
>   and is a fixed point of load and save;
> - an assert made at an `import`, either side of it, driven at the World;
> - what a deletion takes with it: its line, its separator, its leading
>   comment (unless the definition goes on), and CRLF line ends.
>
> `lens-image` has 3 more cases: the command and its prompt, the panel
> key, the transcript line, and the command disabled without the
> capability.
>
> 53 mutations; 46 were caught at first. Of the 7 survivors:
>
> - 4 showed missing cases, and are caught now: a redefinition with
>   several old clauses, a module emptied that still imports, a module a
>   define imported, and a comment whose whole definition went.
> - 2 found dead code, which is removed: a guard against a clause with no
>   text, and one against a fact that will not print, which `save`'s own
>   renderer refuses first.
> - 1, a check on reading back the renderer's own output, guards a
>   failure that cannot happen.
>
> **Discharged: G4.14. With it, every G4 criterion is.**

| # | Criterion |
| --- | --- |
| G4.1 **[done]** | Round trip: `mediaplayer.ufy` → save → load in a fresh session → golden query output byte-identical to the original run. *(2026-11-30: read as a golden query set, as agreed; `unify-engine-image-load`, see the G4 step 4 note.)* |
| G4.2 **[done]** | Asserted runtime facts survive save/load (catalogue and answers identical). *(2026-11-30: `unify-engine-image-load`.)* |
| G4.3 **[done]** | A program using `for`/`foreach`/`if` round-trips, and its `@module` block contains the original text, not `__fe__` clauses. *(2026-11-30: `unify-engine-image-load`; the module's embedded query did not run again.)* |
| G4.4 **[done]** | **Edit-then-save composes.** Redefine a predicate in place (G3.3), save, load: the loaded world matches the live one including trial order. *This is the case the first draft of the format could not answer, and it is the reason `@changes` exists.* *(2026-11-30: `unify-engine-image-load`, including a replacement that failed to parse.)* |
| G4.5 **[done]** | **Retraction survives.** Retract a module-defined fact, save, load: it stays gone. *(2026-11-30: `unify-engine-image-load`, a module fact, a define's and an assert's.)* |
| G4.6 **[done]** | `ReplacePredicates` insert replaces exactly the keys the incoming text defines and nothing else. *(2026-11-30: `unify-engine-insert`.)* |
| G4.7 **[done]** | An insert whose text fails to parse leaves the world bit-identical — nothing retracted, nothing added, diagnostics reported. Requires engine item E12 (staged parse); the gate does not pass on a best-effort approximation. *(2026-11-30: on E12's staged parse, `unify-engine-insert`; the image, catalogue and once-registry compared after errors in the file, in a file it imports, and after a desugaring.)* |
| G4.8 **[done]** | An insert containing a top-level `query { … }` block is **rejected** with a diagnostic and nothing applied — the un-rollback-able case ([IMAGE-FORMAT.md](IMAGE-FORMAT.md) §5.1). *(2026-11-30: `unify-engine-insert`, in the file and in a file it imports; the query does not run.)* |
| G4.9 **[done]** | Imports inside module text are not re-followed on load, and a post-load `import` of a module already in the image does not duplicate it — on a machine where the original imported files do **not** exist (engine item E13). *(2026-11-30: `unify-engine-image-load`, with the files deleted, and by a spelling the image never saw once the file is back.)* |
| G4.10 **[done]** | `@startup` runs on load, output reaches the transcript, and a *failing* startup goal reports without aborting the load. *(2026-11-30: in place at the boundary, `unify-engine-image-load`; open until lens shows it, step 6.)* *(2026-12-01: lens shows it, `lens-image`: the goal as an input line, its output and its solutions, and a goal that fails or names no predicate leaves the load standing. See the G4 step 6 note.)* |
| G4.11 **[done]** | `#!ufy-image 2` is refused with a clear message and no partial read. *(2026-11-30: `unify-engine-image-load`.)* |
| G4.12 **[done]** | `load` over a world with unsaved runtime state confirms first; declining changes nothing. Repeated `load` 100 times leaks no threads and no memory (engine item E9). *(2026-11-29: the engine half is in place: 100 `resetWorld()`s, each followed by loading and running a program, keep one Engine and one thread count, destroy every old World, and keep the heap in use flat. See `unify-engine-world-reset`. The criterion stays open until it is `load` that does this, with the confirmation.)* *(2026-11-30: it is `load` now: 100 loads of `mediaplayer.ufy`'s image in one session, `unify-engine-image-load`. Open for the confirmation, step 6.)* *(2026-12-01: the confirmation is in, `lens-image`: it names what would be lost, declining by `n`, `Esc` or `C-g` changes nothing, and 100 loads confirmed through lens leave one retained query. See the G4 step 6 note.)* |
| G4.13 **[done]** | **Journal recovery.** `SIGKILL` lens mid-session; restart; the recovered world equals the pre-kill world. *(2026-12-01: `lens-pty-interaction` kills the real binary with SIGKILL and restarts it, and `unify-engine-journal` recovers the journal as it stood after each of twelve kinds of change. See the G4 step 7 note.)* |
| G4.14 **[done]** | **Compaction preserves behaviour.** `save` and `save --compact` of the same world load to worlds answering the golden query set identically. *(2026-12-01: `unify-engine-compact`, including 60 random sessions and mediaplayer.ufy; see the G4 step 7, second half note.)* |
| G4.15 **[done]** | An interrupted `save` leaves the previous image intact (write-to-temp-and-rename). *(2026-11-29: `unify-engine-image-save`, see the G4 step 2 note.)* |
| **H** **[done]** | Help pages for save/load/insert and for the startup goal, reachable by `F1` from the image panel; the confirm dialog links to the `load` topic. *(2026-12-01: `lens-image`; every link on those pages resolves.)* |

## G5 — Inspect

> **Closed 2026-11-28.** G5.1, G5.2, G5.3 and H, each with a note below. All
> are asserted on the model in a new suite, `lens-inspect`, with hand-built
> session events. G5.1 and G5.2 are asserted again in `lens-session`
> against the real engine, and G5.2's golden screen (`inspect-tree`) is
> recorded from it. Every criterion was proven able to fail by breaking
> the code it names. The mutations, one per guard, are listed against each
> criterion.
>
> Three things outside the panels that doing it turned up:
>
> - **lens was leaking every query it ran.** The bridge has always solved
>   with `retain = true` and never released anything, so the core held
>   every query's solutions for the life of the session. That is exactly
>   the debt G0.10 says retention creates. lens now retains exactly the
>   query the Solutions and Inspector panels show, and releases the one
>   they stop showing (`Model::beginQuery` returns it,
>   `SessionBridge::issue` pays it). `lens-session` asserts the core's
>   `retainedQueries` never exceeds 1 over six queries, and that test fails
>   when the release is removed.
> - **`Expanded` did not name its query.** `EventHeader::query` is
>   documented as "set on every query-attributable event". Neither
>   `LocalSession` nor `FakeSession` set it on an expansion, so a front end
>   could not tell which tree an answer belonged to. The contract suite
>   now asserts it for all three subjects (it failed for all three first),
>   and both sessions set it. No engine golden moved: the event never
>   reaches stdout.
> - **The Source panel is honest about being half there.** G5.3 asks for
>   "Enter moves the source panel to the reported file/line/column", and
>   it does. What it can show there is what a `Diagnostic` carries: the
>   location, the message, the one offending line and a caret. Showing
>   the whole definition needs G3's `source` request, and the panel says
>   so on its last line.

| # | Criterion |
| --- | --- |
| G5.1 **[done]** | Solutions table renders bindings; scrolling past the last row issues exactly one `demand` (not one per keystroke). *(2026-11-28: one row per solution, one column per variable, and a footer that tells "20 so far" from "20 solutions". `ResultsState::demandPending` holds the one outstanding demand. Five Downs past the end ask once, and the next batch's arrival re-arms it. `query.more` goes through the same `demandMore()`, so the two cannot both ask. Proven by removing the guard, which fails both model cases. The real-engine case cannot see the guard: its rig settles the engine after every key, so a demand is always answered before the next key. It pins the end-to-end path instead, and fails when the bridge drops the demand.)* |
| G5.2 **[done]** | Inspector expands a selected binding as a term tree; a `truncated` node is marked and expanded via `inspect(q, index, path, budget)` — **not** by re-running the query, which is nondeterministic and may have side effects. Requires the query to be retained (G0.10). *(2026-11-28: a row's path is the `inspect` path itself — binding index first, then indices into the value — so nothing translates between the two. A cut node keeps the transcript's U+2026 mark, and a compound cut to no arguments is still expandable, because `g( … )` is not the atom `g`. Opening it asks `inspect` once and shows "(fetching…)"; the answer is grafted only where a pending request matches its query and path, and the table sees the graft too, because there is one copy of the values. Against the real engine an 11-deep term is cut at the core's depth of 8 and opened to the bottom with one `solve` in all. Proven by six mutations: cut compounds not expandable, inspect asked twice, inspect turned into solve, a graft without a matching request, no re-rooting on a new selection, and results folded only when a transcript exists. That last one is the trap waiting in the existing `foldSession`, which returned early when the layout had no transcript, and the `debug` layout has an Inspector and no Transcript.)* |
| G5.3 **[done]** | Diagnostics panel navigates: Enter moves the source panel to the reported file/line/column. *(2026-11-28: every `Diagnostic` is listed with the transcript's own headline. Enter sets the Source panel's location and focuses it, opening a Source tile beside the largest one when the layout has none, as the `run` layout does not. See the note above for what the Source panel can and cannot show yet.)* |
| G5.4 | ~~**Floor, stated explicitly:** with the engine's current `map<string,string>` solutions, the inspector renders `Str` leaves and the test asserts *that*.~~ **Floor raised 2026-09-08 — engine item E7 landed.** Bindings arrive as trees (`Cons`, `Array`, `Map`, `Int`, `Atom`, `Var`), `Capabilities::structuredSolutions` is `true`, and the contract suite's truncation case runs against the real engine instead of skipping. The prediction held exactly: **no session API change was required** — only the adapter and the inspector's richness moved, which is what the boundary was drawn for. Two obligations the floor did not mention, both now met: an unbound variable arrives as a `Var` under the caller's own name (SESSION-API §3), asserted unconditionally for every subject; and a value the budget cut is marked, since a compound rendered without its arguments is a *different* term shown as a whole one. See [E7-STRUCTURED-VALUES.md](E7-STRUCTURED-VALUES.md). |
| **H** **[done]** | `F1` in the inspector explains the term kinds and the truncation marker. *(2026-11-28: topics `inspector` (every kind, the U+2026 mark, and why a cut node is fetched rather than re-solved), `solutions`, `diagnostics` and `source`. F1 opens each from its own panel. The test checks the inspector page names all seven kinds and shows the mark itself, and fails when F1 falls back to the panels page.)* |

## G6 — Debug

| # | Criterion |
| --- | --- |
| G6.1 **[done]** | With a debug-capable core, a breakpoint on a predicate halts and the goal stack renders. *(2026-12-03: `M-x debug.breakpoint` or `b` in the Trace panel; the halted query's stack, innermost first, each goal as bound and where it is written, with the current one marked U+25B6. `lens-debug`, against a real engine, and the `debug-halt` goldens at 80x24 and 120x40.)* |
| G6.2 **[done]** | Stepping advances one goal; the source panel highlights the current goal. *(2026-12-03: F7 Step, F8 Step over, F4 Continue. Each F7 adds exactly one step, and Source follows: the definition the goal is written in, its caller's, with the goal's line marked U+25B6 in a gutter and named in the header. To place a goal's line in a definition the session's `SourceText` now says where each clause was written, `clauses`.)* |
| G6.3 **[done]** | With a core reporting `debug: false` in `describe()`, the trace panel renders "unavailable" with a reason, and `setTrace` answering `Failed` is handled, not crashed (contract criterion, exercised via `FakeSession` too). *(Contract half 2026-12-03, step 2; lens's half step 3: "unavailable" and why, F9 and the breakpoint command greyed, and a debug command a core refuses answered in the status line, a refused breakpoint taken off the list.)* |
| G6.4 **[done]** | Trace output is demand-driven — a runaway trace does not exhaust memory. *(Session half step 2. Lens's: F9 asks for 50 steps, and each Down past the end of the trace for 50 more -- one at a time, however Down is held -- and the query waits between; lens keeps the newest 2000 and counts the rest.)* |
| **H** **[done]** | Debugging help topic covering breakpoints, stepping and the capability limitation. *(2026-12-03: topic `debugging`, F1 from the Trace panel: breakpoints, a halt, the step keys, tracing and what a trace does not show, one query at a time, and what "unavailable" means.)* |

> **Progress note (2026-12-04). G6 IS CLOSED.** Every criterion, G6.1–G6.4
> and H, was met by 2026-12-03 in three steps (PRs #21–#23); the
> maintainer closed the gate on 2026-12-04 once the last of them was
> merged. The dated notes below are the record of each step.

> **2026-12-02 — G6 step 1 of 3: the engine's trace and a per-query
> pause.** The maintainer's decisions, taken when G6 was started: a query
> stopped at a breakpoint or a step waits *alone* -- other queries,
> `define`, `listing` and `save` go on (xdebug's engine-wide halt is left
> as it is, for xdebug); and engine item E11 follows G6 as a step of its
> own, on the same pause. The steps: (1) the engine, (2) the session's
> `debug` verb and trace demand, (3) lens's Trace panel, Source highlight
> and help topic.
>
> Step 1 is in the engine, beneath the session. A SolveJob given a
> `TraceHook` reports each goal's four ports -- CALL, EXIT, REDO, FAIL --
> with its depth, its predicate, the goal as bound at that port and where
> it is written, and the hook may pause it at any of them: the job stops
> between two steps of its search (`Job::PAUSED`), is handed to whoever
> asked (`Job::onPaused`), sits on no queue, and goes on from the next
> port when given to `Engine::resumeJob()`. `SolveJob::traceStack()` is
> the goal stack at the last port. `RuntimeContext::setQueryPreparer()` is
> where a session will attach both to each query before it starts.
>
> What the trace shows is what the program wrote. A goal is reported when
> the parser recorded where it is written, which desugaring's goals never
> are -- an `if`'s or a loop's rule, its cuts and its bindings, an
> arithmetic evaluation -- while the user's own goals inside such a body
> now keep their place when the desugaring clones them. The special forms
> appear under their own names (`cut`, `findall`, `assert`, `retract`,
> `not`). REDO is reported only for a goal that succeeded and still has a
> clause of its own predicate to try, so the trace reads like a Byrd-box
> tracer's, not like the linear clause scan underneath. Two limits, both
> stated where they are declared: a `findall`'s subgoal is solved in one
> step by a job of its own and is one goal in the trace; and a comparison
> or arithmetic goal (`$x > 1`) is not reported, having no name the
> program wrote.
>
> `unify-engine-trace`, 11 cases: exact traces for a rule and its facts,
> desugared bodies, cut, a backtracking conjunction, a goal with no
> clause, assert and retract, and when REDO is and is not reported; the
> place and predicate of a port; a query paused at a CALL while another
> query runs to its end, and resumed to the same trace and answers; the
> goal stack at a pause; stepping -- a pause at every port -- giving the
> same trace and answers as running, over six programs including
> mediaplayer.ufy; a runaway recursion held at 1000 ports per read, the
> engine not halted, and freed when let go; a pause with no one to tell
> runs on, and a job not paused is not resumed. Green under ASan (the
> trace test with leak detection on) and TSan; 39/39 and 88/88. Mutations:
> 25, of which 23 caught and 2 were dead guards, now removed (an empty
> rule body does not parse; every clause has a head).

> **2026-12-03 — G6 step 2 of 3: the session's `debug` verb and trace
> demand.** `LocalSession` reports `debug: true`. The debugger is attached
> to a query when it starts -- asked for with `QueryOptions.trace` (or a
> `SetTrace` with no query, the default for queries from then on), or any
> breakpoint is set -- and never later, since a job's hook is set before
> it is queued; `SetTrace` on a query started without it answers Failed.
> Attached and not tracing, a query reports nothing unless it halts.
>
> A query **halts** at a breakpoint -- matched by name and arity, at the
> goal's CALL, not its REDO -- or after `Step` (the next step of any
> kind) or `StepOver` (the next step no deeper than the halt). Each halt
> is one `TraceEvent` with `halted` set and the goal stack, every frame
> with its goal as bound, its predicate and where it is written; a halt is
> not trace credit's to withhold. It waits alone, as the maintainer
> decided: other queries, `define`, `listing`, `save` go on, and output is
> put down to the query that printed it, the halted one having left the
> engine's queue. `StackAt` restates a stopped query's last step with its
> stack. `StackFrame` gained `goal` for this.
>
> **Trace credit (G6.4).** A traced query spends one unit of credit per
> step reported; with none left it stops before the step it cannot report
> and keeps it, and `demand( q, Trace, n )` sends that step and lets it go
> on. A traced query therefore does not finish, nor deliver solutions,
> until its trace is read. A runaway recursion is held at its credit, 1000
> steps, and goes 500 further for a demand of 500.
>
> **`load` with a stopped query -- decided here.** A load waits for the
> queries that are running, but a stopped query is waiting for its user,
> who cannot step it while the load holds every request: waiting would
> never end. So a load that succeeds ends every stopped query, `Aborted`,
> "the world it ran in was replaced by load", and frees its job, as the
> reason a load is a synchronisation point says it must -- whatever it
> did next would land in a world nobody can see. A load that fails leaves
> it as it was; journal recovery does the same as a load. And `cancel`
> really stops a query the debugger is attached to: a stopped one is
> dropped at once, a running one at its next step.
>
> One older defect found on the way and fixed: a `demand` for solutions
> made before a query finished was lost -- the job's callback delivered
> only `initialDemand`. Untraced queries finish fast enough that nothing
> hit it; a traced one is unfinished for as long as its trace is read.
>
> Tests. The contract suite has a fourth subject, `fake-nodebug`, the
> fake reporting `debug: false` (G6.3): every debug command and a trace
> demand answer Failed, not fatal and with a reason, a `trace` option is
> ignored, and the session goes on. G0.11 was rewritten to that, for every
> subject, and "G6.4 a trace is read as it is demanded, never ahead" runs
> on the fake and the real core alike. The fake models trace credit and
> withholds a traced query's solutions until its trace is out.
> `unify-engine-session-debug`, 12 cases against the real core: the whole
> trace with credit to spare; a breakpoint halting with its goal stack,
> StackAt, Continue, RemoveBreakpoint (G6.1); Step and StepOver; stepping
> from the first goal to the end giving the trace, one halt at a time
> (G6.2); a halted query waiting alone while another query prints, a
> define, a listing and a save go on; the runaway held at its credit and
> cancelled; cancel of a halted query and of a running attached one; a
> resumed query's output its own; SetTrace's default and off; a demand
> kept for a query's end; and `load` with stopped queries. Green under
> TSan (debug test x5, contract x3) and ASan with leak detection on; 40/40
> and 89/89. Mutations: 47, of which 43 caught. Four survive, and say what they guard:
> three are the window between the trace hook's two locked steps, a
> demand, a SetTrace off or a Step arriving in it (S10, S11, S16), which
> no deterministic test can open; one is the pending-job count a resumed
> query adds back (S18), which waitUntilQuiet()'s barrier covers as well.
> `LocalSession::stoppedJobs()`, a harness hook, was added so that a
> cancelled or loaded-over query is seen to have its job freed then.

> **2026-12-03 — G6 step 3 of 3: lens's debugger.** The Trace panel is
> built (`PanelKind::Trace`). It shows one query -- the one the Solutions
> and Inspector panels show -- in three parts: the goal stack where it
> halted, innermost first, each goal as bound and where it is written, the
> current one marked U+25B6; the breakpoints; and the trace, a step a line,
> indented by depth as a tracer prints it. A core whose `describe()`
> reports `debug: false` gets "unavailable" and the reason, and lens with
> no engine says that instead (G6.3).
>
> **Keys.** F9 traces the line at the prompt, as F5 runs it -- UI.md's hint
> line has always shown "F9 Trace" -- asking for its first 50 steps as it
> starts. Down past the end of the trace asks for 50 more: lens counts the
> credit it gave, so it asks only when the query is waiting, and holding
> Down asks once (G6.4). It keeps the newest 2000 steps and says how many
> it let go. From a halt, F7 Steps, F8 Steps over and F4 Continues, as the
> Borland IDEs had them, and those three are on the hint line only while a
> query is halted -- and first on it, so at 80 columns it is they that
> show, not F9 and F10. That is a new rule of the hint line,
> `Command::hintWhenEnabled()`: a key of the moment, shown at its moment.
> `M-x debug.breakpoint`, or `b` in the Trace panel, sets or clears a
> breakpoint by name/arity, offering the predicate under the cursor; `d`
> or Delete clears the one under it. The Debug menu, empty until now, has
> them all; the shell test now builds its own empty heading, and the
> `menu-empty` golden became `menu-debug`.
>
> **A halt** puts the Trace panel on screen if it is not, keeping the
> keyboard where it was, says in the transcript where it halted, and sends
> Source to the goal (G6.2): the definition it is written in -- its
> caller's, the frame below it -- with its line marked in a gutter and
> named in the header, "halted at line N". Enter on another frame shows
> where that one is. To find a file's line in a definition's text the
> session's `SourceText` now carries `clauses`, where each clause was
> written: its first line of text, which is the line above the head by as
> many lines as the comments kept with it (E5) take. A definition typed at
> the prompt is numbered from 1, so two can claim one line, and then the
> line that calls the goal is taken. An edit in Source not yet sent is
> never thrown away for a halt: the status line says where the goal is
> instead.
>
> **One query at a time.** Running another line moves the panel to it, and
> a query left halted or half-read there is cancelled, and said to be:
> nobody could step it or read it once the panel had moved on, and
> `release` frees a query's solutions, not its job. A halt from a query the
> panel is not showing -- one superseded while it ran, then caught by a
> breakpoint -- is let go on, and said to be, when the panel's own is
> stopped; otherwise the panel takes it.
>
> **The debug layout** has a Transcript across the bottom now, in place of
> the Queries placeholder: a stance for finding out why a goal does what
> it does had nowhere to type the goal. The Queries panel is still to be
> built.
>
> Tests. `lens-debug`, 18 cases: from events, "unavailable" with its
> reason, the debug commands greyed and asking nothing with `debug:
> false`, and a refused command said and a refused breakpoint taken back
> (G6.3); a halt's stack rendered and the step keys first on the hint line
> (G6.1); one trace demand however Down is held, and 2000 steps kept
> (G6.4); a halt from another query; an unsent edit kept; a goal's line
> found among clauses that claim the same line. Against a real engine: a
> breakpoint halting `r( $y )` with its stack, F4 to the end and the
> breakpoint cleared (G6.1); F7 one step at a time with Source following
> from q's definition to r's and back (G6.2); F8 over q's call; F9 reading
> a short trace whole and a runaway 50 steps a Down, then C-c stopping it
> (G6.4); a halted query cancelled when the next line runs; and F1 in the
> Trace panel (H). The session's own test has a 13th case, the clause
> spans, with comments above a clause and a clause apart from the first.
> Goldens `debug-halt` at 80x24 and 120x40 and `debug-trace-120x40`; the
> rest re-recorded for F9 on the hint line, the debug layout and the menus.
> ASan and UBSan with leak detection clean over `lens-debug`,
> `lens-session`, `lens-inspect` and `lens-shell`; the session test under
> TSan and ASan; 40/40 and 93/93. Mutations: 48, of which 41 caught at
> first. Six of the seven that survived were untested paths, and have
> cases now: a traced query's first batch counted as credit, the Trace
> panel opened by a halt in a layout without one, Source's mark cleared
> when C-c stops a halted query, not put on a definition that is not the
> halted goal's, and not drawn over an unsent edit, and the bridge
> noting a breakpoint's request id. The seventh was a guard that only
> chose which message Down at the end of the trace gave; it is gone, and
> demandTrace() says why there is nothing to read. 47 caught.

> **2026-12-04 — engine item E11: real demand, on G6's pause.** As the
> maintainer decided when G6 was started, E11 came after it, as its own
> step, built on the same per-query pause; Phase 3's bounded slices were
> not needed for it. A `SolveJob` given a `SolutionHook` tells it each
> solution as the search finds it, and the hook may pause the job right
> there -- between two solutions, the same clean place a trace port pauses
> at -- until `Engine::resumeJob()`. `SolveJob::getGroundedSolutions(
> first )` reads out just the new one. A solution is never known to be the
> last when it is told: the search always has somewhere left to go back
> to, if only the query's first goal (a `last` flag was tried, and a probe
> found it never true). So a job paused after its last solution ends when
> it goes on.
>
> `LocalSession` gives every query the hook. A solution owed --
> `initialDemand` and every `demand` so far -- is sent at once; the first
> one that is not stops the job, and the query says `Running`. So the core
> is at most **one** solution ahead of what was asked for, and that one is
> what lets `Running` mean "there is more": a goal with exactly as many
> answers as were asked for still ends `Exhausted` at once, as it did when
> everything was buffered. Each solution is copied out as it is found,
> which is the only time it safely can be, so the copy at the end is gone.
> `describe()` says `realDemand: true`, and lens's status line, which has
> read that since G2.7, says `demand` without anyone editing the line.
>
> What it changes for a user. An endless generator answers the twenty
> asked for and waits (`transcript-endless`); before, it never answered,
> because its solutions were held for an end it never reached. A query
> waiting to be asked is stopped for real: by `cancel` ("stopped"), by
> `release` -- quietly, since the front end has stopped listening, which
> is what lens does to the query its panels stop showing -- and by `load`,
> `Aborted` like a query stopped in the debugger, since the demand could
> not arrive while the load holds every request. A running query stops at
> its next solution. That leaves E8 only a goal that runs on without
> finding one, and `cancel detaches only` stays on the status line for it.
> Lens's status line says `waiting · N so far` for a query stopped until
> asked, not `running`. A traced query can now stop for its answers with
> trace credit to spare, and the Trace panel says so, and Down past the
> end does not pretend more steps are coming (`waitingAnswers`).
>
> Tests. `unify-engine-session-demand`, 15 cases over a real core: an
> endless generator answering what is asked, a demand of nothing; the
> engine one answer ahead and no more, seen in what `print` printed; a
> goal with no more answers than were asked for ending at once, and one
> short of it; nothing asked, a status the only event; a demand made while
> the query runs; a demand made while it is halted in the debugger, which
> is owed and is not a Continue; `cancel` of a waiting query and of an
> endless one mid-search, with no answer after the end, and a cancelled
> query's answers kept for `inspect`; `release` of a waiting query and of
> a running one; `inspect` of a waiting query's answers while other
> queries and a define go on; `load`; `close`. `unify-engine-trace` has
> two more, at the engine: the hook told each solution and reading it, and
> a job paused after each that ends after its last. The contract suite's
> G6.4 case and the session debugger's demand case were written for a
> buffered core; with real demand a traced query's first answer arrives as
> the trace reaches it, and the first not asked for stops it, and they say
> so, for any subject that reports `realDemand`. `lens-debug` gains four
> cases: the endless generator `waiting` and `query.more` (40), the next
> line letting it go; C-c; a traced query stopped for its answers, then
> for its steps, then read to its end; and the same states from hand-built
> events. Golden `transcript-endless`; eight goldens re-recorded, each for
> `buffered` becoming `demand` on the status line and nothing else. Engine
> goldens byte-identical. ASan and UBSan with leak detection clean over
> the session and trace tests and `lens-debug`, `lens-session`,
> `lens-inspect` and `lens-shell`; TSan over the session-demand, debugger,
> contract and trace tests, three runs each; the demand test 150 runs
> under load without a failure, after one that asserted the engine's
> timing was rewritten not to. 41/41 and 95/95. Mutations: 45, of which 24
> were caught at once. Of the 21 that lived, 11 marked code that did
> nothing -- the `last` flag, a cancelled check made twice, a guard, a
> count nobody read, resets a finished query never reads, a status-line
> match already implied -- and it is gone; the other 10 were paths
> untested, a demand while halted and a running query released among them,
> and each has a case now. With one more, all 35 that still apply are
> caught.

> **2026-12-05 — engine item E8: honest cancel.** The maintainer chose it
> after G7. What E11 left -- a goal that runs on without finding a
> solution -- now stops too: `SolveJob::requestStop()` raises a flag the
> search reads once per step, at the place a trace or solution hook
> pauses it, and the job pauses there for good; `LocalSession` lets it go.
> `cancel`, `release` and `close` raise it. A nested `findall` shares the
> flag, and the job stops after it rather than build an answer from half a
> search. Bounded slices, which the plan expected E8 to need, were not
> needed. `describe()` says `realCancel: true`, so the status line's
> "cancel detaches only" is gone from every session golden -- the only
> change to any of the ten -- and C-c's message says "query cancelled".
> The help topic and the README say what C-c does now.
>
> Cost, since the maintainer asked not to be surprised by the engine's
> speed: one relaxed atomic load per step, and nothing measurable -- a
> 3 s search, five runs each way, median 2.917 s with it, 2.912 s
> without.
>
> Tests, using a goal that runs for seconds and finds nothing (a counting
> loop -- this engine's loops are superlinear, some 25 s for 6,000
> rounds -- and a goal that fails after it):
> `unify-engine-session-demand` +5 -- `realCancel`; `cancel` stops it in
> well under 5 s, `Aborted: stopped`, and the next query is answered;
> `release` stops it quietly; a `findall` around it stops and builds
> nothing; a cancel after a query ended restates its end, not "stopped".
> `lens-session` +1: C-c on it, and the next query answered at once. G2.6's
> case, which pinned the old limitation, now pins the new behaviour.
> Each fails if its part is taken out: without the per-step check three
> cases fail; without the shared flag, the `findall` one; without cancel
> raising the flag, lens's (the goal ran on). One mutation lives:
> the check after a nested `findall` returns, since the next step's check
> stops the job one step later; it stays, to build nothing from a partial
> list. A job with no one to take it when paused finishes rather than
> spin; nothing in this engine stops such a job, so no test reaches it.

> **2026-12-04 — a place left behind by a freed term (found by E11's CI).**
> One Windows run of PR #25 failed G6.2's engine case: stepped, the trace
> of a `foreach` showed `cut` steps the plain run did not. The cause was
> G6 step 1's, not E11's. The world records where a goal was written by
> the term's address, and the trace takes a recorded place to mean "the
> program wrote this goal" -- but a term freed left its entry behind, and
> a term the allocator later put at that address inherited it: on
> Windows, now and then, a `cut` the desugaring made, at the address of a
> scratch `print` the parser had freed. The parser's own comment called
> such a key "harmless"; it stopped being so when G6 began reading it.
> `World::forgetTermDebugInfo()` now drops the entry as the term goes:
> for the scratch trees of `if`, `foreach` and `for` bodies, the wrapper
> nodes of `findall`, `concat` and `strlen`, a range's literal bounds,
> and a finished query's goal (`~SolveJob`). glibc never lined the
> addresses up, so the test, in `unify-engine-trace`, counts the entries
> rather than waiting for a collision -- a query leaves none behind, and
> an `if` body only its clones' -- and fails with either half of the fix
> taken out.

## G7 — Remote

*The proof that requirement (c) was met rather than intended.*

| # | Criterion |
| --- | --- |
| G7.1 **[done]** | The **unmodified** contract suite passes against `ProxySession` over loopback. *(2026-12-04, step 1: all 26 cases, the three transport-shaped ones included, which the in-process subject has to skip -- a connection dropped for real, a request the server refuses, a slow settle. See the note below.)* |
| G7.2 **[done]** | Two-process demo: `unify-lensd` on one port, `unify-lens --connect`; the G2, G3 and G4 golden screens reproduce identically over the socket. That the *screens* are identical is the assertion — it means no panel behaves differently when remote. *(2026-12-05, step 2: every screen recorded with an engine -- the G2 transcripts, the G3/G5 Inspector, the G4 image and load confirmation, the G6 debugger -- run again with the engine in `unify-lensd`, against the same golden. The status line's `local` is the one word allowed to differ, and must say `remote:127.0.0.1`. See the note below.)* |
| G7.3 **[done]** | Killing the daemon mid-query marks the session degraded in the status line; lens stays alive and interactive. *(2026-12-05, step 3: `lens-pty-interaction` SIGKILLs a real `unify-lensd` under an interactive lens with a query waiting for more answers -- lens says "lost the engine", the status line "degraded", a line can be typed and entered; `lens-remote` asserts the same on the model, and that what was asked meanwhile is done when the daemon is back. See the note below.)* |
| G7.4 **[done]** | Restarting the daemon and resubscribing either resumes at `seq` or reports expiry, and the world view is consistent either way. *(2026-12-05: three ways back, each its own case in `lens-remote` and told by the proxy in order with the events -- the same session, resumed at `seq` (the query goes on, nothing repeated or missed); the same session, expired (the query ended and asked to stop, the catalogue listed again); another session, a restarted daemon (the query ended, results, debugger and undo forgotten, the catalogue listed again, and the image session begun again -- the lost daemon's journal is offered, and recovering it brings the world back). The restart is also driven for real in `lens-pty-interaction`.)* |
| G7.5 **[done]** | Image paths resolve on the daemon's filesystem, and the image panel labels them `remote:<host>` ([IMAGE-FORMAT.md](IMAGE-FORMAT.md) §6). *(2026-12-05: `lens-remote-daemon` saves an image by a relative path with the daemon and lens in different directories -- it lands beside the daemon only; `lens-remote-image-label` holds the remote Image panel to differing from the local one by the "paths are on remote:127.0.0.1" row and nothing else.)* |
| G7.6 **[done]** | No behavioural difference between local and remote appears anywhere in `model/` or `panels/` — asserted by those directories containing no reference to the session implementation. *(2026-12-05: `check-layering.sh` refuses any mention -- in a comment too -- of `LocalSession`, `ProxySession`, `SessionServer`, `FakeSession`, `ScriptedSession`, `SessionBridge` or `unify-lensd` in those layers, besides the include rule G1.6 already made. Two comments in `model/` named `LocalSession` and now do not. What the model may know is `Capabilities::location`, a fact describe() reports.)* |
| G7.7 **[done]** | **Security.** `unify-lensd` binds loopback by default; a non-loopback `--listen` without a credential refuses to start; an unauthenticated connect is rejected; `--help` documents SSH tunnelling as the supported remote transport and states that TLS is not implemented ([SESSION-API.md](SESSION-API.md) §7). *(2026-12-05: the credential is a token, from `--token-file` or `$UNIFY_LENSD_TOKEN` on both sides -- never an argument. `lens-connect-cli` checks each clause with the shipped binaries, and that a token-holding daemon beyond loopback warns that nothing is encrypted.)* |
| G7.8 **[done]** | G7.2's "identical screens" criterion is asserted at the **model** level as well as the grid level, so it does not silently depend on a total event order that a future concurrent core may relax to per-query order. *(2026-12-05: lens's three model suites -- `lens-session`, `lens-image`, `lens-debug`, 86 cases on the model and none on a grid -- run a second time as `*-remote`, the engine behind a `SessionServer` and the bridge connected as `--connect` connects.)* |
| **H** **[done]** | Help topic for remote sessions covering path resolution and degraded state. *(2026-12-05: `remote`, "A remote engine" -- paths, the degraded state and the three ways back, security; F1 opens it while the engine is out of reach. Asserted in `lens-remote`.)* |

> **2026-12-04 — G7 step 1: a Session over a socket.** The maintainer chose
> G7 after the cleanup, in three steps, each its own PR: (1) the wire
> format, `ProxySession` and a server, passing the unmodified contract
> suite over loopback (G7.1); (2) `unify-lensd` and `unify-lens --connect`
> with identical screens (G7.2, G7.5, G7.6, G7.8); (3) degraded state,
> restarts and security (G7.3, G7.4, G7.7, H). This is step 1.
>
> Where it lives. ARCHITECTURE.md put `ProxySession` in `lens/src/session/`.
> It is in `unify/src/remote/` instead, as the library
> `vault-unify-remote`, with `SessionServer` beside it and the public header
> `unify/include/vault-unify-remote.hpp`: both speak only the boundary and
> link no engine, the contract suite that must run them is the engine's,
> and a BEAM core would be served by the same server. Boost.Asio, which
> the engine's xdebug backend already used, is the socket; it is
> header-only, and the Windows job gains the `boost-asio` port.
>
> The wire (`vault-unify-wire.hpp`): length-prefixed frames, a one-byte
> tag, then the fields in order -- varints, zigzag, IEEE bits, strings with
> a length. Decoding is strict: a short field, a tag or enumerator out of
> range, a bool not 0 or 1, a count longer than the message, trailing
> bytes, or a value nested past 1000 levels is an error with a reason,
> never a misreading; a lying count costs what was actually sent, not what
> it claims. A value deeper than that is cut on the way out and marked
> `truncated`, as a budget would, so `inspect` still reaches below it.
>
> What a socket adds, and how each is handled:
>
> - **Ids.** A request returns its id at once, so the proxy makes it up and
>   the server maps its session's id back in every event. Ids for what the
>   client did not ask for -- a load's startup query, a request made on
>   the core directly -- are the server's, with the top bit set, and a
>   query's can be used like any other. The contract subject starts its
>   ids at 1,000,000 so that an id passed through unmapped cannot match by
>   luck.
> - **Order.** The server numbers what it sends, so an answer it makes
>   itself -- a refused request, an expired resume point -- has its place in
>   the one gapless stream.
> - **Losing a connection loses nothing.** Requests are numbered per proxy
>   and acknowledged; a new connection sends again what was not, and the
>   handshake says what the server already had, so none is done twice. The
>   subscription is made again, by the proxy itself, from the last event
>   delivered -- or from where the server said it began, if none was yet --
>   and the server replays from the 4096 events it keeps, or says the
>   point expired. Unanswered sync points are asked again after the
>   requests. A lost connection is made again for any of these, not only
>   for something new to send. None of this was in the first version: 3
>   runs in 25 of the restart cases lost a request written just as the
>   server went, which TCP had accepted and nobody read; and mutation
>   testing found that a sync point lost that way waited for ever.
> - **Stopping a reader** is done by a flag it looks at between short waits
>   for readability, not by shutting the socket down alone: that wakes a
>   blocked `recv` on Linux but not on Windows, where the first CI run hung
>   in the case that takes over a connection still open.
> - **describe()** answers from the handshake and is refreshed at every
>   sync point; `close()` zeroes the counters at once, since it released
>   everything.
> - **One front end at a time.** A proxy names itself in its handshake; while
>   one is connected another is refused ("another front end is connected").
>   The same one, coming back, takes over -- its new connection shuts the
>   old down -- so it returns past its own half-open connection without a
>   timeout. (The first version let any newest connection win; with a
>   proxy that reconnects by itself, two would have taken the session from
>   each other for ever.) At most eight connections may be shaking hands
>   at once.
>
> One change to the engine: `LocalSession::subscribe()` hands over -- once
> it returns, the old sink is not called again -- so a server can let its
> session go and be destroyed. The boundary header says so.
>
> Tests. The contract suite gains the subject `proxy`: the local subject's
> core, served on a loopback port; 26 cases, none skipped.
> `unify-remote-codec` (10 cases): every message, request, event and debug
> command round trips field for field, checked by a description written in
> the test rather than by bytes re-encoded; extremes of integers and
> doubles; the depth cut; and every refusal above, by its reason, with
> every specimen cut at every length and damaged at every byte, four ways,
> decoded without a crash. `unify-remote-session` (22 cases, a real core):
> replay of exactly what was missed; expiry from before the kept events,
> past the end, and against another session whose seq is in range; a
> resubscribe on a live connection, during a flood of output, repeating
> and skipping nothing; a connection dropped mid-flood, twenty times at
> different moments, the stream arriving whole; events reaching a
> subscriber after a drop without its asking, and none from before its
> subscription; a client taking over its own connection while that is
> still open; a subscribe made while the server was away made once; ids
> mapped both ways, a
> diagnostic's and the startup query's among them, and an id the proxy
> never had reaching no query; the handshake refusing a wrong token, a
> stranger, another protocol version and a ninth idle connection; another
> front end refused, then served; a request sent twice done once; a
> request and a sync point lost with a server that died unheard, sent
> again to the one that replaced it; a frame too large to be one;
> requests made while the server is away; `close`; and a stopped server
> hearing nothing more from a session that goes on. Clean under ASan,
> UBSan and LeakSanitizer and under TSan (three runs each); 40 runs of the
> remote test four at a time and 15 of the suite without a failure.
>
> Mutations: 40, of the server and the proxy. 15 lived at first, and each
> has a case now; all 40 are caught. Three of them were not missing tests
> but bugs: a sync point written onto a connection as it died waited for
> ever, since the proxy made a new connection only for something new to
> send; two front ends would have taken the session from each other for
> ever; and a proxy coming back to a session that had sent nothing yet
> resubscribed "from now on", since 0 meant both that and "from the
> start" -- `Subscribe` says which now. CI found a fourth on its first run,
> once in thirty rounds under ASan: a connection lost before the server had
> confirmed a subscription left the proxy no resume point, and it
> resubscribed from then, missing what came between. Now `subscribe()`
> resumes no earlier than the last seq the server has told it of (in
> `Welcome` and `Settled`), made exact by the confirmation. A harness
> fault is worth a line:
> restoring a mutated file by renaming its copy back left it older than
> the object built from the mutant, so the first run of the proxy's
> mutations ran on the last of the server's as well, and every one looked
> caught.
>
> Not yet, and the next steps': the front end is not told when the
> connection is lost, only served again when it is back (G7.3); there is
> no daemon (G7.2) and no listen policy beyond the server's address
> (G7.7); and a handshake that never comes holds its thread until the
> server stops, bounded at eight.

> **2026-12-05 — G7 step 2: `unify-lensd` and `unify-lens --connect`.**
>
> The daemon is `lens/src/daemon/main.cpp`: a `LocalSession` with a
> `SessionServer` in front, and nothing of lens's -- no model, no terminal.
> It listens on `--listen ADDRESS:PORT` (default `127.0.0.1:7411`; port 0
> takes a free one), says `unify-lensd: listening on ADDRESS:PORT` once it
> is, and serves until SIGINT or SIGTERM. Until a front end can be asked
> for a credential (G7.7, step 3) it refuses an address that is not
> loopback, and its `--help` already says to tunnel with SSH and that TLS
> is not implemented. Paths a front end names are relative to the
> directory it was started in.
>
> lens's side is one place: `SessionBridge` holds a `Session` rather than a
> `LocalSession`, made by `start()` or by `connect()`, and its sync point
> is the session's own (`waitUntilQuiet`, or the proxy's). `--connect
> HOST:PORT` implies an engine and contradicts `--no-session`; nothing
> above the bridge knows which it got but for `describe()`'s `location`,
> which the status line and the Image panel show.
>
> **The world outlives the front end.** lens with `--connect` does not
> `close()` the session when it quits: that would release the daemon's
> world for everyone, and the world is why there is a daemon. It lets go
> of the connection, and the next `unify-lens --connect` finds the world
> as it was left. That made two things wrong that step 1 could not see,
> since its tests had one front end per server:
>
> - **Query ids were shown to the user and were not the same.** The
>   proxy counted requests and queries with one counter, so the first
>   query of a remote lens was "query 11" in the Trace panel where the
>   local one says "query 1" -- found by the debugger's goldens on the
>   first remote run. It counts them apart now, as `LocalSession` does.
> - **A second front end's ids were the first one's.** Every proxy
>   numbers from the same start, and the server's id maps outlived the
>   connection, so a query left running by a lens that quit would have
>   had its answers put down to the next lens's query of the same number.
>   The server forgets the maps when a different front end connects
>   (the same one coming back keeps them); a query of the old one's then
>   arrives with a server id, which the new one does not know. Case in
>   `unify-remote-session`, which fails with either fix taken out.
>
> Tests, 16 new, all in `build/lens`:
>
> - `lens-screen-remote-*` (10): every session screen through
>   `unify-lensd` -- started by the runner in a directory of its own on a
>   free port -- against the same golden, image-startup excepted. Beyond
>   the screen: the daemon writes nothing to stderr and stops cleanly on
>   SIGTERM (POSIX; Git Bash's `kill` cannot ask a Windows process to),
>   nothing appears beside lens, and the status line says
>   `remote:127.0.0.1` where the golden says `local` -- the one word read
>   back as `local` before the comparison, and a remote run that says
>   `local` fails.
> - `lens-remote-image-label`: image-startup's remote golden differs from
>   the local one by the label row alone (the row pushes one blank row
>   out of the tile). Proven able to fail by an edit to either.
> - `lens-remote-daemon`: one daemon, two lens runs. The first saves an
>   image by a relative path (G7.5: it lands beside the daemon, not lens);
>   the second, after the first quit, asks `colour( $x )` and gets the
>   first one's world and its own one answer. Fails if lens closes a
>   remote session on exit.
> - `lens-connect-cli`: what `unify-lensd` and `--connect` refuse, each
>   with its reason -- a non-loopback address, a name that is not an
>   address, a missing port, port 0, `--connect` with `--no-session`,
>   nothing listening -- and the help texts.
> - `lens-session-remote`, `lens-image-remote`, `lens-debug-remote`: G7.8.
>   The rig takes `--remote` and checks the engine says the location it
>   was meant to.
>
> Also checked by hand: an interactive `unify-lens --connect` on a pty
> defines a clause, quits with status 0, and a second lens finds it.
> Clean under ASan, UBSan and LeakSanitizer (the remote tests and every
> session screen), the engine's remote tests under TSan three times, and
> the remote tests ten rounds eight at a time without a failure. Mutated:
> the daemon's loopback refusal, its sync point, the flush of its
> "listening" line and its exit status, the bridge's detach, the proxy's
> query counter and the server's map reset -- each caught.
>
> Not yet, step 3's: the front end is still not told when the daemon goes
> (G7.3 -- with `--script` the run fails saying the engine stopped
> answering; interactively nothing says so yet), restarts (G7.4), a
> credential and the listen policy (G7.7), and the help topic (H). A
> query lens retained when it quit stays retained in the daemon; the
> next lens never knew it, and only the daemon's end frees it.

> **2026-12-05 — G7 step 3: degraded, restarts, the credential. G7 IS CLOSED.**
>
> **Telling the front end (G7.3).** A lost connection is not an event of
> the session -- it comes from no core and has no place in its `seq` order
> -- so the proxy tells it beside the stream: `ProxySession::
> setLinkObserver`, with four kinds of `LinkChange`. `Lost`, once per loss,
> with why. `Resumed`, back to the same session. `Expired`, the same
> session but the resume refused, told when the server's `Subscribed`
> answers a resume the proxy made by itself at a point other than the one
> asked for. `Replaced`, back to a different session -- the server's
> `Welcome` names another. Each is told on a proxy thread without its locks
> held, and ordered with the events: `Resumed` and `Replaced` before the
> new connection's reader starts, `Expired` before anything after the
> refusal. `close()`, the destructor and the first `connect()` tell
> nothing. `SessionBridge` puts each into the same queue as the events, so
> lens learns a session was replaced before it folds that session's first
> event; `deliver( model )` replaces `drain()`.
>
> The model knows nothing of sockets: `Model::sessionLost( why )` and
> `sessionBack( Resumed | Expired | Replaced, caps )`. Lost writes "lost
> the engine (remote:…)" into the transcript and makes the status line
> "degraded · remote:… unreachable, reconnecting", drawn as a warning.
> Every request made meanwhile waits in the proxy and goes when it is back.
> Expired and Replaced make what lens shows consistent with what the
> session now is: the live query is ended through the path a real end
> takes -- a terminal `QueryStatus` folded, so the transcript, Solutions and
> debugger all agree -- and the catalogue is listed again (forgetting a
> listing the old session may never answer). Expired also asks the core to
> cancel the query, whose answers lens no longer all has. Replaced, as a
> load does, forgets results, the Inspector, the debugger and undo, and
> begins the image session again: the journal the lost daemon kept, if
> any -- so a daemon that was killed offers its world for recovery -- then
> the image it had.
>
> **Restarts (G7.4).** A restarted `unify-lensd` is always another session
> (the server's session id is random per server), so its resume is always
> refused; a resume at `seq` is what a connection lost to a daemon that
> lives on gets. The three cases are tested with an in-process server the
> test can hold -- `SessionServer::holdConnections`, a new test hook that
> lets the current connection go and refuses new ones without replacing
> anything -- or replace on the same port.
>
> **The credential (G7.7).** A token, the first line of `--token-file`'s
> file or `$UNIFY_LENSD_TOKEN`, the same on both sides; never an argument,
> since every user of a machine can read a command line. The daemon
> listens beyond loopback only with one, and then says on stderr that TLS
> is not implemented. A connection without a token is refused with "this
> server requires a token", a wrong one with "the token is wrong". And the
> step-1 limit that let eight silent connections hold every place to shake
> hands for as long as the server ran is gone: a connection has
> `handshakeTimeout` (10 s) to say hello, by a deadline on the `Link`.
>
> **H.** The topic `remote` covers running the daemon, whose paths are
> whose, the degraded state and the three ways back, and security. F1
> opens it, from any panel but Help and the palette, while lens is
> degraded. The G7.6 gate no longer forbids the word `unify-lensd` in
> `model/`: the help must name the program; the gate is about the classes.
>
> Tests, all passing: `lens-remote` (new, 4 cases: G7.3, G7.4 twice, H);
> `unify-remote-session` +4 (the link changes in order with the events --
> resumed, expired, replaced, and nothing for `close()` or a resubscribe
> asked for; no token; a silent connection let go and its place free);
> `lens-connect-cli` +11 (G7.7 end to end, and the token files);
> `lens-pty-interaction` +1, the daemon SIGKILLed under a real lens with a
> query waiting, and a new one started on its port. That last case found a
> fault in the pty harness older than G7: it counted every poll as 25 ms,
> though one that found output waiting took none, so a test that typed a
> lot read frames long after lens drew them; reading by the clock instead
> exposed that its needles matched answers already on screen -- lens
> redraws the whole frame -- so the G4.13 case "killed lens after its
> retract", in fact before the retract was done, and passed only because
> the harness lagged. `waitForBelow( input, answer )` now looks for the
> answer under the input it answers.
>
> Mutations: the model's resync left out, Replaced handled as Expired, the
> word "degraded", the cancel on expiry, the bridge not telling Lost -- each
> caught by `lens-remote`; the handshake deadline -- caught (the test hangs
> to its timeout). One lived: forgetting a pending listing on a resync,
> kept as a guard for a listing the old session acknowledged and never
> answered, which no test can stage deterministically.
>
> Clean under ASan, UBSan and LeakSanitizer (every remote, session and
> pty test), and TSan (the engine's remote tests and lens's remote suites).
> `lens-browser`'s frame-budget case failed now and then while this was
> written -- 85 ms against 50, alone too -- on a machine at load 50 shared
> with four other users; it measures nothing G7 touched.
>
> Known, and left: a peer that vanishes without closing (a cable pulled)
> is found only when something is written, as TCP finds it; a query whose
> `Solve` the old daemon never acknowledged is sent again to a replaced
> one, and its answers arrive for a query lens has already ended. *(Both
> fixed the same day; see the next note.)*

> **2026-12-05 — after G7: a cleanup.** The maintainer chose loose ends
> before the next gate, as after G6. Three, each with a case that fails
> without it:
>
> - **A query asked while the daemon was away is not ended when it comes
>   back.** `LinkChange` gains `starting`: the queries whose `solve` goes
>   to the session on the new connection -- asked meanwhile, or written to
>   a connection that died unheard. `sessionBack` leaves those alone, and
>   keeps the Solutions panel and debugger that show one, when it ends
>   what it can no longer trust. Before, a query typed while degraded was
>   marked "lost with the engine" and then answered by the new one.
>   (`lens-remote`, and `unify-remote-session` for `starting` itself.)
> - **A peer that vanishes without closing is found.** The proxy asks for
>   a sync point -- not a quiet one -- when it has heard nothing for
>   `heartbeat` (5 s), and lets the connection go, as Lost "nothing heard
>   from … for N s", after `deadAfter` (15 s); not while a quiet sync point
>   is outstanding, which a busy core may take its time over. The server
>   lets a front end go after `clientTimeout` (30 s) of silence: one that
>   vanished would otherwise stay the one connected and keep every other
>   lens out. (`unify-remote-session`, a deaf server and a silent client,
>   and an idle proxy with a fast heartbeat that stays.)
> - **`lens-browser`'s frame budget** times each keystroke in three runs and
>   keeps its fastest, then asserts on the worst of those: a shared
>   machine's stall is not lens, and a really slow keystroke is slow every
>   time -- shown by a 60 ms sleep on one keystroke, which still fails it.
>   It passed 10 of 10 with every core busy.
>
> Clean under ASan, UBSan, LeakSanitizer and TSan; the remote tests,
> `lens-pty-interaction` and `lens-browser` ran 8 rounds six at a time
> without a failure. Left: a query lens retained when it quit stays
> retained in the daemon.

## G8 — Platform

| # | Criterion |
| --- | --- |
| G8.1 | CI builds and runs the suite on **Linux**, **macOS** and **Windows 11** under GitHub Actions. The `.forgejo/` twin gains the lens job for every platform it has runners for — Linux at minimum — and an explicit comment naming the platforms it cannot cover, so the twins stay legibly in sync rather than silently divergent. (The README's sync requirement assumes parity of available runners; where that is untrue, saying so beats a job that cannot run.) |
| G8.2 | Windows Terminal / PowerShell is the supported path: VT processing enabled at startup, goldens identical to Linux at the same geometry. |
| G8.3 | Git Bash / mintty: the no-real-console detection fires and prints the pinned one-line message naming `winpty` and the `unify-run -i` fallback ([ARCHITECTURE.md](ARCHITECTURE.md) §6.3). Golden-pinned. **A broken screen is a gate failure; a clear refusal is a pass.** |
| G8.4 | Monochrome tier is legible and every selection visible; asserted by the goldens being colour-independent by construction. |
| G8.5 | Clean under `UNIFY_SANITIZE=address,undefined` on Linux and macOS, with zero leaks on a scripted session — matching the engine's zero-leak bar. |
| **H** | Platform notes topic, including the Git Bash limitation, shipped in the built-in help. |

> **Progress note (2026-12-05). G8, step 1: the platforms in CI.**
> G8.1 and G8.5 are done; G8.2–G8.4 and H are step 2.
>
> - **G8.1.** GitHub runs the suite on all three platforms: `lens-linux`,
>   `lens-macos` (Apple clang, Boost and readline from Homebrew) and
>   `windows-msvc`, each building the engine as lens's subproject and so
>   running both suites. Windows now runs the *whole* suite: the engine
>   goldens, informational until now and green on every run, gate there
>   too. "Windows 11" is met as GitHub can meet it -- `windows-latest` is
>   Windows Server 2025, build 10.0.26100, the same build, console host
>   and ConPTY as Windows 11 24H2; there is no hosted Windows 11 client
>   image, and the job comment says so. The Forgejo twin gains
>   `lens-sanitize-linux`, so every Linux job is twinned, and its header
>   names macOS and Windows as the platforms its runners cannot cover.
> - **G8.5.** `lens-sanitize-linux`: ASan+UBSan with `detect_leaks=1`
>   over every lens test. Each golden screen is a scripted session (the
>   session ones with an engine behind them), and `run-screen-test.sh`
>   fails a golden on any stderr, so a leak report fails the golden that
>   leaked. `lens-sanitize-macos`: ASan+UBSan over the whole suite --
>   Apple's toolchain refuses `detect_leaks`, so leaks on macOS are
>   checked by `leaks(1)` instead, in `lens-macos`, over the nine
>   scripted sessions the session goldens use
>   (`lens/test/check-scripted-leaks.sh`): 0 leaks for 0 bytes in each.
>
> **Note (2026-12-29).** The two macOS jobs no longer run on push or on a
> pull request: too expensive in time and budget. G8.1 and G8.5 stay closed
> on the runs up to then; from here macOS is checked by hand
> (`lens/README.md`, "macOS, by hand") or by a manual dispatch with
> `macos=true`.
>
> **What the first macOS run found** -- three bugs, all in test
> harnesses, none in lens: the pty harness set the window size on the
> master only, which macOS drops when the slave is opened (lens laid out
> at 80x24 in a 120x40 case, and the G4.13 case timed out looking for text
> beyond column 80); `check-remote-label.sh` used GNU `diff`'s
> `--*-line-format`; and `check-header-hygiene.sh` used `\b`, which BSD
> `sed` does not know, so `*this` read as a raw pointer. The first
> `lens-sanitize-linux` run was cancelled mid-compile by an unbounded
> `make -j`; the sanitizer and macOS builds now name their `-j`.

> **Progress note (2026-12-05). G8 IS CLOSED -- step 2, the console.**
>
> - **G8.2.** lens switches on virtual terminal processing itself, rather
>   than leaving it to FTXUI -- which switches it on too, but ignores a
>   refusal and then draws escape sequences as text; a console that
>   refuses (before Windows 10 1809) is told so in one line. The claim
>   "goldens identical to Linux at the same geometry" is now a claim about
>   the SCREEN, not the model: the real binary runs on a pty (POSIX,
>   `lens-pty-interaction`) and on a pseudo console (Windows, `lens-conpty`
>   -- ConPTY, which Windows Terminal hosts every shell through), what it
>   writes is folded through a small VT emulator (`test/vt-screen.hpp`),
>   and the screen must be the `browse` golden at 80x24 and at 120x40,
>   character for character, on Linux, macOS and Windows.
>   *Found on the way, by reading FTXUI:* a Windows console in processed-
>   input mode turns Ctrl-C into a CTRL_C_EVENT, so the second key of
>   `C-x C-c` would have killed lens rather than quit it -- the bug the
>   POSIX side fixed long ago with `ForceHandleCtrlC(false)`, which a
>   console never consults. lens switches processed input off;
>   `lens-conpty` types `C-x C-c` and requires exit code 0. And a Windows
>   console with VT processing now gets truecolour: neither conhost nor
>   Windows Terminal sets TERM or COLORTERM, so the POSIX tier test put
>   every Windows user in monochrome.
> - **G8.3.** The test is `GetConsoleMode` on both standard handles, as
>   HANDOFF had flagged: `_isatty` answers "is this a character device?",
>   says yes for NUL, and let `unify-lens < /dev/null` from Git Bash past
>   it. One pinned line, the same on every platform
>   (`test/golden/no-console.expected`); `lens-no-console` runs lens with
>   standard input from the null device and from a pipe and requires
>   that line byte for byte, exit status 2, and nothing on stdout. On the
>   Windows job that runs under Git Bash's own bash -- mintty's situation
>   exactly.
> - **G8.4.** The monochrome rule is the model's now (`monochrome()` and
>   `colourAlone()` in `cell-grid.hpp`, unit-tested), and the terminal
>   uses it -- before, a Selection-coloured cell came out plain in
>   monochrome. "Colour-independent by construction" covered the
>   characters; `--check-monochrome` covers the attributes: under
>   `--script` it fails the run if any frame has a glyph whose meaning
>   only its hue carries (Accent, Warning or Error with no bold, reverse
>   or underline). Every golden screen runs with it, every frame on the
>   way, not just the last. Its first run found the load dialog's list of
>   what would be lost; that, and the Image panel's failed outcome, are
>   now bold. `--color=auto|truecolor|256|mono`, `--no-color` and
>   `NO_COLOR` choose the tier.
> - **H.** The `platform` topic: Windows Terminal as the supported path,
>   the Git Bash limitation and its three ways round, the colour tiers and
>   their flags, the size floor. Linked from `getting-started`.
>
> Also: clang's warnings, which only the macOS build showed -- 83
> `-Wmismatched-tags` (forward declarations as `class` of things defined as
> `struct`), two deprecated implicit copy assignments, an unused field and
> an unused function -- are fixed. One remains, inside Boost.Spirit
> (`char_traits<const char>`), and is Boost's.

## G9 — Extension

*Requirement (f), tested rather than asserted.*

| # | Criterion |
| --- | --- |
| G9.1 | A real module (the test-runner panel over the golden corpus) is added as one new directory plus one line in `lens/CMakeLists.txt`. **`git diff --stat` shows no other existing file modified.** That diff is the gate. |
| G9.2 | It obtains, with no lens change: a menu entry, a hint-line key, an `M-x` entry, a config-file rebinding, help topics, a tile, and session events. |
| G9.3 | Module conformance test: `view` performs no I/O, `fold` does not block, both are pure over their state. |
| G9.4 | Its golden screens at 80×24 and 120×40 are recorded by the standard harness with no harness change. |
| G9.5 | Removing the module's `CMakeLists.txt` line builds cleanly and its commands, menu entries and help topics all disappear. |
| **H** | Its help topics are reachable via `F1` and appear in the generated command page — obtained from the interface, not written into lens. |

> **Progress note (2026-12-05). G9, step 1 of 3: the interface, and the
> nine panels on it.** G9 needs lens to have what a module plugs into
> before a module can be added without touching lens; this step builds it.
> Step 2 is the config file (G9.2's rebinding) and the path a module's I/O
> takes; step 3 is the test-runner module, the gate PR itself.
>
> - **The interface.** `lens/src/model/module.hpp`: a `Module` gives
>   commands, default key bindings, help topics, panels, and sees every
>   session event; a `Panel` is `fold` and `view` plus its title, its F1
>   topic and how its viewport follows its cursor. Registered statically
>   (`LENS_MODULE`), linked as object libraries (`lens_module()` in
>   lens/CMakeLists.txt) so the self-registration cannot be dropped, and
>   ordered by `ModuleInfo::order`. A module of its own keeps state in a
>   slot of the Model (`makeState()`, `Model::moduleState()`), since
>   modules are singletons and `view` must stay a function of the model.
>   UI.md section 7.1 has a dated note on how this differs from its sketch.
> - **The nine panels are modules** (`lens/src/panels/`), as UI.md section
>   3 always said -- "none is privileged in the code". Each owns its view,
>   its keys, its scrolling, its F1 topic, its commands, its default
>   bindings and its help pages; `model.cpp` and `view.cpp` reach every one
>   through the registry, and keep only the shell's own tiles (the palette,
>   the confirmation dialog, the placeholder). `PanelKind` became a name, so
>   a module can add a kind. What the panels show stays in the Model's own
>   members, folded from the session by the Model, because they share it.
>   **All 42 golden screens are byte-identical across the port**, and
>   every model, interaction, session and pty test passed unchanged but for
>   construction: each built its model with the same two lines, which are
>   now one, `installDefaults()`. The default keymap lost the panels'
>   bindings to the panels; its test says so.
> - **G9.3, ahead of the module it is for.** `lens-module` runs the
>   conformance test over every module linked in -- the nine, and any
>   added later, with no edit to the test: the same model draws the same
>   grid and drawing changes nothing; two equal models given the same keys
>   ask for the same things and end equal; no fold takes long enough to be
>   blocking. Checked to fail on a `view` that is not a function of the
>   model. "No I/O" is checked where it can be without running anything:
>   the layering gate now forbids `model/`, `panels/` and `modules/` the
>   headers I/O and waiting need, and knows `modules/` as a layer.
> - **G9.2, rehearsed.** The same test defines a probe module lens has
>   never heard of, in the test binary only. With no lens change it gets a
>   menu entry, a hint-line key (F6, which works), an `M-x` entry, a tile
>   that draws and takes keys, session events, and help topics reachable by
>   F1 and listed on the generated command page. The config-file rebinding
>   is step 2's.

> **Progress note (2026-12-05). G9, step 2 of 3: `lens.toml`, and the
> path a module's I/O takes.**
>
> - **`lens.toml`** (G9.2's rebinding). A `[keys]` table -- `"C-c t" =
>   "tests.run"` binds, `"F2" = ""` unbinds -- in the part of TOML a file
>   this size needs, parsed in `modreg/config.cpp` (pure; the app reads
>   the file). It is read from `$XDG_CONFIG_HOME/unify/lens.toml`
>   (`%APPDATA%` on Windows) or `--config FILE`, after the defaults, so a
>   binding can name any module's command; the help is rebuilt after it,
>   so the generated key page shows the keys in effect. Every mistake is
>   named with its line and costs only that line. Under `--script` only a
>   named file is read -- no golden can depend on a user's config.
>   `lens-modreg` tests the parser and the rules; `lens-config` the wiring
>   through the real binary, including that the hint line follows a
>   rebinding. A `config` help topic, linked from the generated key page.
> - **A module's I/O.** G9.3 forbids `view` and `fold` any; a module that
>   needs a file -- the test runner reads the golden corpus -- returns a
>   `file.read` or `file.list` request carrying its id, the app performs it
>   (`app/local-requests.cpp`), and the answer goes to that module alone,
>   `Module::onLocalAnswer()`. What it asks for in turn is followed until
>   nothing more is asked (`dispatchRequests`), the same interactively and
>   under `--script` -- where, without an engine, it had nowhere to go.
> - **For step 3's replay**, the stock layouts and the key-script parser
>   moved from `app/` to `model/` (`layouts.hpp`, `key-script.hpp`): both
>   were pure, and a module may not reach into `app/`.
> - **The probe** (`lens-module`) now also gets a config-file rebinding of
>   its command and a file read and listed for it -- the whole G9.2 list,
>   for a module lens has never heard of.

> **Progress note (2026-12-06). G9 IS CLOSED: step 3, the test-runner
> module.** `lens/src/modules/test-runner/` -- a "Golden tests" panel that
> replays lens's own golden corpus inside lens and compares each frame with
> its recorded screen. Over the real corpus it reports 22 ok, 0 failed, and
> 10 that need an engine (the transcripts and the like, which `--script
> --no-session` cannot draw either) -- agreeing with ctest on every screen
> it can replay.
>
> - **G9.1.** PR #36 is 11 files, +1098 −0. The one existing file it
>   touches is `lens/CMakeLists.txt`, by one line:
>   `add_subdirectory(src/modules/test-runner)`. No golden, harness, source
>   or document changed; this note is a separate PR so that diff stays
>   exactly the gate.
> - **G9.2.** `lens-test-runner`, in the module's own directory, checks
>   each item through the interface alone: Help > Golden tests and
>   `M-x tests.*`; F6 "Run tests" on the hint line -- while its tile has
>   focus, and only then, since a key on every screen would have changed
>   every golden lens has; a `lens.toml` binding (`"C-x t" =
>   "tests.open"`); a tile that draws and takes keys; and session events,
>   counted on the panel. Its corpus is read through `file.read` requests
>   the app performs (step 2), never by the module.
> - **G9.3.** `lens-module`'s conformance test picked the module up with no
>   edit, as step 1 said it would. The layering gate holds the whole
>   module directory to `model/`'s rules -- its test included, which it
>   caught when that test first included `<cstdio>`.
> - **G9.4.** `lens-screen-tests-80x24` and `-120x40` are recorded by the
>   standard harness (`LENS_SCREEN_RUNNER`, unchanged), over a small
>   fixture corpus that shows each outcome: a pass, a failure with its first
>   differing row, an unreadable screen, and one that needs an engine.
>   `lens-test-runner-corpus` runs it over the real corpus and fails on any
>   failure.
> - **G9.5.** Checked by hand, because no test can live outside the
>   directory whose absence it checks: in a separate build tree with the
>   line removed, lens builds with no warning, `M-x tests` matches nothing,
>   the Help menu has only "Help F1", the binary holds no `tests.corpus`
>   string, and every remaining test passes.
> - **H.** A `tests` topic, F1 on the tile, and `tests.run` on the
>   generated command page -- from `Module::helpTopics()` and the command
>   table, not written into lens.
>
> `ctest` is 121/121 on `build/lens`; ASan-clean; all 14 CI checks pass on
> Linux, macOS and Windows.

---

## Definition of done

All ten gates closed, plus:

- Engine goldens byte-identical to `a20ddda`, on every platform.
- Zero warnings under `-Wall -Wextra`; sanitizer-clean; zero leaks.
- `unify-run`'s batch mode and existing REPL unchanged and still shipped —
  lens is an addition, and the CI harness depends on `unify-run` staying
  exactly as it is.
- `lens/README.md` written in the style of `unify/README.md`, and
  `unify/ROADMAP.md` updated with engine items E1–E14 — several of which
  (E9 world reset, E11 per-solution emission, E14 the 5.1 concurrency
  subset) are Phase 3/5 work this plan pulls forward, and should be
  recorded there as such rather than as tooling.
