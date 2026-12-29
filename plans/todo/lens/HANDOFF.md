# Handoff — start here

For the agent picking this up next.

**Revised 2026-09-10.** The original version of this file was written
2026-09-06 by the agent that drafted the plan, on a machine with no Boost
toolchain and therefore no ability to compile or run anything; it opened by
saying "none of it has been executed". That is no longer true, and leaving
it would have sent the next reader down a path that is already built. What
follows is the state of the work. §5's history note keeps the original
caveat, because it still governs the parts nobody has reached yet.

---

## 0. Where this actually stands

**Every gate is CLOSED but G3.7: G0, G1, G2, G4, G5, G6, G7, G8 and G9
(G4 on 2026-12-02, G6 on 2026-12-04, G7 and G8 on 2026-12-05, G9 on
2026-12-06; see items 2, 3 and 6 below). G3 is done but for G3.7, whose
bounds are agreed and whose gate is deferred to the engine's next shape.
Every engine item is done: E11, real demand
(item 4), E15 (item 5), and E8, honest cancel, last (2026-12-05).**

*(Revised 2026-11-28.)* PR #1 (G0's engine items), PR #2 (the menu bar)
and PR #3 (the rest of G2) are merged into `main`. G5 is PR #4
(`lens-g5-inspect`); G3's first five criteria and engine items E3 and E5
are PR #5 (`lens-g3-browser`), built on top of it.

```bash
# The engine
cmake -S unify -B build/unify -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/unify --parallel
ctest --test-dir build/unify --output-on-failure        # 43/43

# lens, which builds the engine as a subproject
cmake -S lens -B build/lens -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/lens --parallel
ctest --test-dir build/lens --output-on-failure         # 121/121 -- see below

# and the thing itself
./build/lens/unify-lens

# or with its engine in another process (G7)
./build/lens/unify-lensd &                     # listens on 127.0.0.1:7411
./build/lens/unify-lens --connect 127.0.0.1:7411
```

On Windows, Boost comes from vcpkg and the build is multi-config:
`lens/README.md`, "Windows 11, with vcpkg".

If either is not green on your machine, stop and fix that first. Every gate
below rests on the suites being the regression net.

The two counts overlap: `lens/CMakeLists.txt` builds the engine as a
subproject, so `build/lens` runs the engine's suite **plus** lens's own (31
golden screens and the rest). Building lens therefore runs both suites,
which is what the `lens-linux` CI job relies on.

The G2.8 cases in `lens-pty-interaction` need `unify-run` built with GNU
readline, since without it `unify-run -i` keeps no history file. Where the
headers are missing they **skip and say so**. CI installs `libreadline-dev`
for this reason.

CI runs both, plus ASan/UBSan, plus **a real MSVC build on Windows**
(`.github/workflows/unify-ci.yml`, four jobs, all green). Its `.forgejo`
twin must be kept in sync; the Windows job is deliberately GitHub-only and
both files say why.

### What is done

| | |
| --- | --- |
| **G0 — Boundary** | Closed 2026-09-06. `vault-unify-session.hpp`, `LocalSession`, `FakeSession`, the contract suite: **57 passed, 0 failed, 3 skipped** over three subjects. The three skips are transport-shaped and an in-process session can never satisfy them. |
| **G1 — Shell** | Closed 2026-09-07. Tiling, four stock layouts, 80×24 degradation, `--script`, the command table, generated help, the `F1` Help panel, the `M-x` palette. |
| **G5 — Inspect** | Closed 2026-11-28. The Solutions table, with Down past the last row asking for the next batch (once, however long the key is held); the Inspector, the selected solution as a tree whose cut nodes are fetched with `inspect` and never by solving again; Diagnostics, whose Enter sends the Source panel to the reported line. lens now retains only the query it shows and releases the rest. |
| **G2 — Transcript** | Closed 2026-11-27. Define, query, see the binding; diagnostics and program output in the transcript; one batch of 10,000 solutions at a time; `C-c` cancel that detaches and says the engine cannot stop; `F5` re-run of a past line; `$HOME/.unify_history` shared with `unify-run -i` both ways; `transcript.write-file` through a minibuffer prompt; `F1` on a builtin opening help extracted from SPEC.md and LANGUAGE.md at build time. |
| **Engine items** | E1, E2, E3, E4, E5, E7, E10, E14, E16 done. |

**Engine item E7 (structured solution values) landed 2026-09-08** in seven
phases — see [E7-STRUCTURED-VALUES.md](E7-STRUCTURED-VALUES.md), which is
kept as a worked example of the method: it records what each phase found
that the plan had wrong, which turned out to be the most useful part of it.
Bindings now cross the boundary as trees rather than as strings.

### What is next, in the order I would do it

1. **G3 is done but for G3.7**, whose bounds are agreed and whose gate
   is deliberately deferred (see section 5). G3.1–G3.6, G3.8 and H pass,
   on engine items E3 and E5. The editor (G3.6) is `EditBuffer`
   (`lens/src/model/editor.hpp`), clusters and width
   (`lens/src/model/unicode.hpp`) and completion
   (`lens/src/model/completion.hpp`). Two key decisions came from the
   maintainer. `C-z` is text undo in Source and world undo elsewhere, and
   `C-x C-z` undoes the world from anywhere. `Tab` completes in the Source
   editor and moves focus everywhere else, and `C-x o` moves focus from
   anywhere. UI.md 3.1's other v1 editor items (selection, auto-indent,
   bracket matching, highlighting, OSC 52) are not gate criteria and are
   not started.

2. **G4, the image** -- the maintainer's choice, 2026-11-29. In steps,
   each its own PR: E6, canonical printing of asserted facts (done,
   2026-11-29, with the parser's negative-literal and `[]` defects); the
   core's ordered change log and `save` (done, 2026-11-29: the World logs
   every mutation, `LocalSession::save` writes it; IMAGE-FORMAT.md §4 is
   now the format as written); E9, world reset (done, 2026-11-29); `load`, with
   imports resolved against the image's own modules (done, 2026-11-30, E13:
   `LocalSession::load` waits for running queries, replays the image into
   a fresh World, answers `Loaded`, and runs the startup goal as a query);
   `insert` on a staged parse (done, 2026-11-30, E12: all or nothing, a
   query refused, and atomic against running queries); lens's commands,
   image panel and confirmation (done, 2026-12-01: F2 saves, the Image
   menu and panel, the startup goal's output in the transcript, and a
   load over unsaved changes asks first in a tile of its own); journal
   recovery (done, 2026-12-01: the core keeps the world's journal beside
   its image, `unify-lens IMAGE` offers to recover one a session left,
   and a SIGKILLed lens comes back with the world it showed); and
   compaction (done, 2026-12-01, G4.14: `save --compact` folds the change
   log into the module text, `c` in the Image panel or `M-x
   image.compact`, and the world loads the same).

3. **G6, the debugger** -- the maintainer's choice, 2026-12-02, with two
   decisions: a query stopped at a breakpoint or a step waits alone (the
   others, and `define`, `listing`, `save`, go on), and engine item E11
   comes after G6 as its own step, built on the same pause. In steps,
   each its own PR: the engine's trace and per-query pause (done,
   2026-12-02: `SolveJob::setTraceHook()` reports CALL/EXIT/REDO/FAIL and
   may pause the job, `Job::PAUSED` and `Engine::resumeJob()`, the goal
   stack, `RuntimeContext::setQueryPreparer()`); the session's `debug`
   verb, with trace steps sent as `demand(Trace)` asks and a query whose
   credit runs out paused (done, 2026-12-03, G6.3 and G6.4: `LocalSession`
   reports `debug: true`; breakpoints, Step, StepOver, Continue, StackAt,
   SetTrace; `load` ends a stopped query rather than wait for it); and
   lens's Trace panel, F9, the Source highlight and the help topic (done,
   2026-12-03, G6.1, G6.2, H: the Trace panel shows one query's goal
   stack, breakpoints and trace; F9 traces the line and Down past the end
   reads the next 50 steps; F7/F8/F4 step, step over and continue, on the
   hint line only while a query is halted; Source marks the halted goal's
   line, for which `SourceText` gained `clauses`; the debug layout has a
   Transcript; help topic `debugging`). xdebug's own engine-wide halt is
   left alone. The maintainer closed G6 on 2026-12-04.

4. **E11, real demand** -- done 2026-12-04, as decided, on G6's pause.
   A `SolveJob` tells each solution to a `SolutionHook` as it finds it,
   and may be paused right after it; `LocalSession` sends a solution if
   it is owed and stops the job at the first that is not. The core is
   at most one solution ahead of what was asked for, `describe()` says
   `realDemand`, and lens's status line says `demand`, and `waiting` for
   a query stopped until asked. An endless generator answers twenty and
   waits, where before it never answered. `cancel`, `release` and `load`
   free a job waiting for a demand. E8 is what is left of honest cancel:
   a goal that runs on without finding a solution still cannot be
   stopped.

5. **A cleanup, before the next gate** -- the maintainer's choice,
   2026-12-04. E15 is closed: what it asked for came with E7, and the
   contract suite's G0.10 cases hold it (`unify/ROADMAP.md`, E15). The
   insert leak is fixed -- a staged parse dropped a variable's earlier
   `TermDebugInfo` when the variable came round again, one per repeat on
   every `insert` -- and with it gone the whole engine suite is
   leak-free, so CI's sanitize job now runs it with `detect_leaks=1`.
   `unify-engine-world-reset` had a case that ran a 2000-round `foreach`;
   that took 4–7 s, over a minute now and then under ASan, past the
   test's 60 s wait, and it fails no more at 500 rounds.

6. **G7, the remote session** -- the maintainer's choice, 2026-12-04, in
   three steps, each its own PR: (1) the wire format, `ProxySession` and
   `SessionServer`, passing the unmodified contract suite over loopback
   (done, 2026-12-04, G7.1); (2) `unify-lensd` and `unify-lens --connect`,
   the goldens identical over the socket (G7.2, G7.5, G7.6, G7.8); (3)
   degraded state, daemon restarts, the listen policy and the help topic
   (G7.3, G7.4, G7.7, H). Step 1 lives in `unify/src/remote/`, library
   `vault-unify-remote`, header `unify/include/vault-unify-remote.hpp` --
   not in lens as ARCHITECTURE.md had it, because it links no engine and
   the contract suite that holds it is the engine's. Read ACCEPTANCE.md's
   G7 note before step 2: ids are mapped by the server, `seq` is the
   server's, requests are acknowledged and sent again on a new
   connection, and one front end is served at a time -- another is
   refused, the same one coming back takes over.

   Step 2 (2026-12-05) is `unify-lensd` (`lens/src/daemon/`) and
   `--connect`, which goes through `SessionBridge` and nowhere else. The
   session screens run again through the daemon against the same goldens,
   and lens's three model suites run again with `--remote`. Read its note:
   a lens that quits leaves the daemon's world for the next one rather
   than closing it, which is why the proxy now counts query ids apart
   from request ids (the user sees them) and the server forgets its id
   maps when a different front end connects. What step 3 must add --
   telling the user the daemon went, restarts, a credential, the help
   topic -- is listed at the end of that note.

   Step 3 (2026-12-05) closed G7. The proxy tells a link observer when
   its connection is lost and how it came back -- resumed, expired, or
   replaced by another session -- in order with the events; the bridge
   hands each to `Model::sessionLost` / `sessionBack`, which mark the
   session degraded and, when lens can no longer trust what it shows,
   end the live query and list the catalogue again (and, for a restarted
   daemon, begin the image session again, journal first). The daemon's
   credential is a token in a file or `$UNIFY_LENSD_TOKEN`; beyond
   loopback it is required. The help topic is `remote`. The G7 notes in
   ACCEPTANCE.md list what is known and left.

   A cleanup followed (2026-12-05): a query asked while the daemon was
   away is no longer ended when it comes back; proxy and server each
   notice a peer that vanished without closing (a heartbeat, and a
   client timeout); and `lens-browser`'s frame budget no longer fails on
   a loaded machine.

G8's first step (2026-12-05) put CI on all three platforms -- lens on
macOS, lens under ASan/UBSan/LSan on Linux and ASan/UBSan on macOS,
leaks(1) over the scripted sessions there, and Windows running the whole
suite -- and the first macOS run found three portability bugs, all in
test harnesses. (Since 2026-12-29 the macOS jobs run only when started by
hand; `lens/README.md` has the commands for a Mac.) Its second closed it: the Git Bash refusal on
`GetConsoleMode`, VT processing switched on by lens, the C-c of `C-x C-c`
a key rather than a signal on a Windows console, real-terminal screen
tests on a pty and on ConPTY, and every golden frame checked for meaning
carried by colour alone. G9 (2026-12-06) made the nine panels modules on an
interface a new one plugs into without touching lens, added `lens.toml`
and the path a module's I/O takes, and proved it with the test-runner
module -- one new directory and one line in `lens/CMakeLists.txt`
(ACCEPTANCE.md's G9 notes; `lens/README.md`, "Adding a module"). Engine item E8, honest
cancel, is done (2026-12-05): a running goal stops at its next step,
whether or not it ever finds a solution; see ACCEPTANCE.md's E8 note. E9 and E12 both turned out smaller than this file used to warn.
`resetWorld()` needs no Engine shutdown, because jobs own their world. The
staged parse needed no new parse target, only a thread-local staging that
the World's few writing methods record into (`unify/ROADMAP.md`, E9 and
E12).

**After the gates: the Borland profile** (the maintainer's choice,
2026-12-13). Its first piece, the IDE window keys, is done (2026-12-29):
`--profile borland`, UI.md section 6's note. Two things it taught. FTXUI
takes Alt-F3's bytes (`ESC [ 1 ; 3 R`) for a cursor position report, so
`lens/cmake/patch-ftxui.cmake` patches the pinned source. And help written
with keys in it is wrong the moment a key moves, so `Keymap::respell` shows
it in the keys in effect; a test fails if a page still names a key the
profile took away. Its second piece, the editor's keys -- blocks, find and
replace, line and word edits -- followed the same day (README, "The Borland
keys"). The cursor diamond is left out (decided 2026-12-29): keyboards have arrow
keys. Not done: asking at each place in a replace. Reading a file into the text (`C-k r`) came on 2026-12-29.

### Loose ends, none of them blocking

- **A `foreach` costs more than linearly in its rounds** (2026-12-04,
  found by the world-reset flake). `foreach ( $i : 1..N ) { $j = $i * 2; }`
  took about 0.1 s at N=200, 0.23 s at 500, 1–2.7 s at 1000 and 4–7 s at
  2000, in a release build, in `UnifyContext::findVarBinding`. This is
  the engine as it is, like G3.7's lookups, and the same answer applies:
  do not optimise it for its own sake without asking.

- **A released query still leaves about 0.8 KB resident**
  (`unify-growth-bench`). About 0.2 KB of it is four retired
  `TermDebugInfo`s per query, kept until the world is destroyed; the rest
  is not yet accounted for. LeakSanitizer finds nothing. See
  `unify/ROADMAP.md`, E15's note.

- **Done 2026-12-29: leaving with unsaved changes asks.** `y` leaves, and
  the journal keeps the changes for the next start; `d` leaves and deletes
  it; `n` stays. A second C-x C-c is `y`. A remote world is not asked about,
  since it stays with its daemon. A startup goal set with `image.startup`
  and never saved is a change like any other, and in the journal: the core
  is told of it by a new request, `startup`.

- **Done 2026-12-29: the Image panel is UI.md section 3's.** It marks the
  files the disk has another text of and lists the changes, newest first,
  through a new request, `history` (SESSION-API.md section 4). The wire
  format is version 2 for it, so lens and its daemon must be of one build.
  `insert` is `i` in the panel, the menu and `M-x`, not `F3`, which stays
  Redefine.

- **The Source panel shows one line.** G5.3 sends it to a diagnostic's
  file, line and column, and all a `Diagnostic` carries is that one line;
  the panel says so. Whole definitions are G3's `source` request.
- **Only lens's own model test can see the one-demand guard.** The
  `lens-session` rig settles the engine after every key, so a demand is
  always answered before the next key arrives. The real-engine case pins
  the path end to end instead, and says why in a comment.

- **Done 2026-12-29: a goal that does not parse is reported as typed**, not
  against the `query {` that `LocalSession` wraps it in
  (`unwrapGoalPosition`). The position is still where the parser gave up on
  the whole goal, its beginning -- not where the mistake is; that needs the
  grammar to report how far it got.

- **Fixed 2026-12-29: a wrong answer from the solver.** Two groups of equal
  variables made equal before either had a value were joined at one variable
  only (SPEC.md section 10). Found by the binding-machinery unit tests the
  roadmap asked for. With it, from the same list: the engine shuts down
  instead of leaking itself and its thread, listeners can be removed, `Job`'s
  state is atomic, and a goal nothing defines is a warning in Diagnostics,
  with the name it may be a slip for. **Left**: the thread fix in
  `include/vault/vault.hpp`, which is the vault repository's file too.

- **Fixed 2026-12-29: a restarted daemon could be sent an old request.** The
  proxy recorded a request as unacknowledged after its Ack had been read.
  Found by chasing a test that failed one run in thirty under load.

- **Done 2026-12-29: the builtin help is written for users.** LANGUAGE.md's
  "Builtins, one by one" has a paragraph and an example for each; the
  extractor puts it first on the page and SPEC.md's text after it, and stops
  the build if either document has a builtin the other lacks. The examples
  are run by `unify-language-examples`.
- **Fixed 2026-11-28: the `-Wdangling-reference` warning was a real bug.**
  `UT_CHECK_EQ` bound `actual` to a `const auto&`, which kept alive only the
  final reference, not the temporary it pointed into. Two menu-bar tests
  (`menuCategories()[ i ]`) read a freed string: it passed under glibc by
  luck and failed under MSVC's debug heap, which made `windows-msvc` red on
  `main` from PR #2 on. The macro now compares inside one function call, and
  the warning is gone. Lesson: a dangling-reference warning in a test
  harness is never "harmless", whatever the reasoning sounds like.

- **Fixed 2026-11-29, with E6: the two parser defects.** A negative
  literal in a data position silently lost its sign (`d([-1])` was stored
  as `d([( 1 )])`), and `f([])` did not parse although `findall` produces
  `[]`. `lens/test/spec/interaction.ufy` was written around both; its
  vocabulary keeps the shape it grew, and its comment says so.
- **Decided 2026-12-29:** `SolveJob::getSolutionList()`, the string form, is
  gone; solutions are terms, and `unify-run`'s prompt prints them as it did.
- **Decided 2026-12-29:** no engine speed work before the redesign.
- The `origin` remote URL embeds a personal access token in plaintext in
  `.git/config`. Rotate it and use SSH or a credential helper.

## 1. Read in this order

1. **This file.**
2. [`ACCEPTANCE.md`](ACCEPTANCE.md) — the gates, with dated notes saying
   what actually happened. Its "Rules of the method" section is the ten rules
   the work is judged by; rules 8, 9 and 10 were added *after* real users
   reported bugs and are the ones that keep earning their keep.
3. [`SESSION-API.md`](SESSION-API.md) — the boundary. Built; read it when
   you touch anything that crosses it.
4. [`ARCHITECTURE.md`](ARCHITECTURE.md) — the layering rule, enforced by
   `lens/test/check-layering.sh`, not by convention.
5. [`../lens-text-mode-environment.md`](../lens-text-mode-environment.md)
   — the original plan. §12 (review record) is still worth reading: it
   lists what the first draft got wrong, and the same mistakes are easy to
   make again.
6. [`UI.md`](UI.md) and [`IMAGE-FORMAT.md`](IMAGE-FORMAT.md) when you reach
   G3 and G4.

## 2. The test suites, and which one your change belongs in

There are four categories, and the reason there are four is that each of
the last three was added *after* a bug got past the ones before it.
[ACCEPTANCE.md](ACCEPTANCE.md) rules 6 and 8–10 tell the story.

| Suite | What it is for |
| --- | --- |
| `unify-golden-*` (23) | The engine's stdout, byte for byte. **Must stay byte-identical** through everything below. |
| `unify-session-*` (3) | The boundary: compile isolation, header hygiene, and the contract suite over three subjects. |
| `unify-engine-*` (15) | Engine items asserted *at* the engine, where they are implemented, so a regression names the engine rather than the adapter. |
| `lens-layout`, `lens-modreg`, `lens-grid`, `lens-shell` (78 cases) | Model tests. Assert on the model, never on pixels. |
| `lens-screen-*` (32) | Golden screens. Layout and degradation only — deliberately *not* the oracle for behaviour, so a cosmetic change does not re-record a dozen files. |
| `lens-interaction` (10) | What happens *between* frames, including a seeded random walk. Written after a user reported that pressing Up after Down did nothing the first time — a bug no single-frame assertion can see. |
| `lens-browser` (19) | Gate G3 on the model: the catalogue's grouping by provenance, its stubs and pages, `source` for exactly the selected key, refresh on `WorldChanged` with coalescing and no polling, and the filter's 50 ms frame budget over 5,000 keys (optimised builds only). |
| `lens-inspect` (17) | Gate G5 on the model: the Solutions table and its one demand, the Inspector's tree, cut marks and `inspect` grafting, Diagnostics to Source, and their help. Hand-built session events, because the interesting truncations are easiest to state as the tree they are. |
| `lens-session` (16) | A Model and a SessionBridge over a **real** LocalSession, driven the way `--script` drives them and asserted on the model. For claims about the pair that no engine-free test can make: 10,000 solutions, cancel, that every builtin `describe()` reports has a help topic, an 11-deep term opened to the bottom through `inspect`, that the core holds at most one retained query, that each definition refreshes the catalogue while walking it asks for nothing, and edit-and-F3 replacing a definition (or, broken, changing nothing). |
| `lens-image` (42) | Gate G4 from lens's side, on a real LocalSession: save, load and insert as a user reaches them (F2, the Image menu, M-x, the Image panel's keys), the startup goal's output in the transcript (G4.10), the confirmation before a load over unsaved changes and that declining it changes nothing (G4.12), 100 confirmed loads leaving one retained query, what the dialog counts as lost (each kind of change, and nothing else) and from where, the start-up journal flow (recover, set aside, `image.recover`), saving compacted (G4.14), and every link in the image help pages. |
| `lens-debug` (22) | Gate G6 from lens's side: the Trace panel "unavailable" and a refused debug command (G6.3), a halt's goal stack (G6.1), F7/F8/F4 with Source marking the goal (G6.2), F9 reading a runaway trace a batch at a time and keeping a bounded number (G6.4), and the help topic. And E11 as lens shows it: an endless generator answering a batch and `waiting`, C-c and the next line letting it go, a traced query stopped for its answers rather than its steps. Hand-built events for what is easiest to state as events, a real LocalSession for the rest. |
| `lens-pty-interaction` (6) | The real binary on a real pseudo-terminal. The only thing that exercises `src/term/`. Written after two bugs lived there unseen. POSIX only. Two cases drive `unify-run -i` too, for the shared history file; they skip without readline. One SIGKILLs lens mid-session and restarts it, for G4.13. |
| `lens-history`, `lens-transcript-write` | The shipped binary and a file on disk: a file is not on the screen, so it cannot be a golden screen. |
| `lens-help-extract` (6 fixtures) | That the build-time help extractor still REFUSES a document it cannot read. The same discipline as `lens-spec-runner`. |
| `lens-spec` (9 cases) | Interaction cases **written in Unify** and run by the shipped binary (`unify-lens --spec`). |
| `lens-spec-runner` (13 fixtures) | That `--spec` still *fails* when it should. A runner that quietly passes everything is worse than none: it looks like coverage. |

## 3. Rules the work is judged by

Unchanged from the original handoff, and all of them have now been tested
in anger:

- **No production line before a failing test names it.** If a criterion
  resists being written as a test first, the criterion is wrong — fix it in
  [ACCEPTANCE.md](ACCEPTANCE.md) rather than skipping it.
- **Engine goldens stay byte-identical** at every step.
- **Zero warnings under `-Wall -Wextra`**; sanitizer-clean; zero leaks.
- **`unify-run` keeps working, unchanged.** Batch mode and the existing
  REPL ship as they are; lens is an addition.
- **Do not ship a control that lies.** `cancel` and `demand` are still
  partly aspirational; the UI says so in the status line. Apply the same
  rule to anything else you find yourself half-implementing.

One rule the work added, worth stating explicitly because it caught three
real defects: **prove the test can fail.** Every phase of E7 reverted its
own fix and recorded the failing output before committing. Two of the bugs
found that way — a use-after-free the obvious test could not have caught,
and an assertion that had never once executed — were invisible to a green
suite.

## 4. Traps, with citations

Each was found by reading the source. The resolved ones are kept because
the reasoning behind a design decision is still the reasoning.

| Trap | Where | State |
| --- | --- | --- |
| `parseExecuteSegment()` **interleaves parse and execute** — appends clauses as it parses and launches a `SolveJob` mid-parse for a `query` block. Staged parsing is real work (E12), not a refactor. | `vault-unify-runtime-context.cpp:158-222` | live |
| `ExecutionState::fork()` and `m_listChildStates` are **documented dead code**. Do not build staging on them without reviving them properly. | `vault-unify.hpp:414,444` | live |
| `RuntimeContext` binds one Engine and World for life; `~RuntimeContext` **deliberately leaks the Engine**. `load` needs E9. | `vault-unify.hpp:2253` | live |
| The clause-DB **reader side is unlocked on purpose**, justified by "exactly one reader today". | `clauseDbMutex()` comment | live, but see E16 |
| `waitForEngineIdle()` queues a **barrier job** and depends on a single FIFO worker in one address space. | `unify-tool-support.hpp:28-53` | live |
| Clauses are **tombstoned, never removed**; lookup is a linear scan. G3.7 exists to catch the degradation and may force Phase 3 indexing earlier than planned. | `vault-unify.hpp:424` | live |
| `for`/`foreach`/`if` desugar at parse time into `__fe__N`/`__for__N`/`__if__N`. This is why images store source, not printed clauses. | `vault-unify-parser.cpp:722,1099,1354` | live |
| The import once-registry keys on `boost::filesystem::canonical()` — **uncomputable on a machine lacking the files**, which is the case images exist for (E13). | `RuntimeContext::m_importedFiles` | live |
| **The engine has no types at term level.** `1`, `red` and `"red"` all parse to the same 0-arity `ConsTerm`. Anything that needs Int-vs-Atom must *decide* it, not recover it. | `vault-unify-parser.hpp:690`; `SPEC.md:50,70` | live, and now load-bearing — see E7 §2 |
| `.github/` and `.forgejo/` workflows are twins and **must be kept in sync**. | repo README | live |
| `print` emits `"print: " << s` to `std::cout`; a sink must reproduce it byte for byte. | `vault-unify-clause-builtin-print.cpp:28` | **resolved** by E4, and the goldens prove it |
| Diagnostics exist only as formatted stderr text; callers get an error *count*. | `vault-unify-solvejob.hpp:161` | **resolved** by E10 |
| Solutions are `map<string,string>` and their term trees are freed with the job. | `vault-unify-solvejob.hpp:92` | **resolved** by E7 — `getGroundedSolutions()` hands out clones that outlive the arena |

## 5. History, and what it still governs

The original handoff was written by an agent that could not compile. Its
claims were hypotheses with citations. Most have since been executed and
either confirmed or corrected — and the corrections are recorded next to
the claims, in [ACCEPTANCE.md](ACCEPTANCE.md)'s dated notes and in
[E7-STRUCTURED-VALUES.md](E7-STRUCTURED-VALUES.md)'s per-phase findings.

**The caveat still applies to everything nobody has reached.** G3.7 is
still described by
documents written from reading. Treat those claims the way the first
handoff asked: as hypotheses with a `file:line`, not as facts.

Two design questions the original flagged for re-litigation, now answered:

- **FTXUI** was chosen from documentation rather than use. It has now been
  used, on Linux, macOS and Windows. It works, and the containment rule
  (G1.5) earned its keep twice: both terminal-layer bugs were fixed in one
  file. Keep it.
- **E14's scope** was "an estimate made without running TSan". The estimate
  was too small: TSan reported 164 races, E14 took it to 13, and the
  remaining 13 needed E16 (a race-free clause store) to reach zero.

**G3.7's bound** was the third, and is answered too (2026-11-28): a
baseline was measured, bounds B1–B3 were agreed, and the gate was then
*deferred* on purpose. The maintainer expects a redesign of the execution
engine to pay off better than optimising this one, so the bounds speak only
of behaviour through `Session`, and `unify-growth-bench` measures any core
behind it. Do not start a lookup index or tombstone reclamation for G3.7's
sake without asking; see [ACCEPTANCE.md](ACCEPTANCE.md) G3.7 and its note.

## 6. Housekeeping

- Tick gates in [ACCEPTANCE.md](ACCEPTANCE.md) as they pass, **with a dated
  parenthetical saying what actually happened, including what turned out to
  be harder than expected.** That style is the most useful thing in this
  repository. Every note added since 2026-09-06 follows it; keep it up.
- Amend these documents in place with a dated revision note when you find
  them wrong. A stale plan is worse than none — this file is the proof.
- Move the plan `plans/todo/` → `plans/done/` when the gates close.
- `unify/ROADMAP.md` carries E1–E16 and the two parser defects. Add
  anything new there rather than only in a commit message.
