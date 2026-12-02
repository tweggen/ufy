# Images — `save`, `load`, `insert`

Companion to [`../lens-text-mode-environment.md`](../lens-text-mode-environment.md).
Settles plan requirement (b), including what "possibly overwriting
particular previous definitions" means precisely.

> **Revision note (2026-09-06, after architecture review).** The first draft
> had a two-layer image (verbatim module text + printed ground facts) and
> it did not survive contact with the environment's own central gesture.
> Three holes: an in-place redefinition (UI.md G3.3) makes the retained
> module text stale, so `save` had no defined answer; a `retract` of a
> module-defined fact is *unrepresentable* in module text, so `load`
> resurrected it; and clause order — which is trial order in this engine —
> did not survive the facts-in-one-block layout. All three are fixed by one
> mechanism, §3: an ordered change log. That log doubles as the crash
> journal the first draft also lacked (§8).

> **Revision note (2026-11-29, with `save`).** §4 is now the format as
> written, not as sketched. What changed, and why:
>
> - **A loader never runs a query, except `@startup`.** A `query { … }` in
>   module text is an event, not state: what it did to the world is in
>   `@changes` like any other mutation, and replaying the text replays its
>   clauses only. The alternative, re-running it, re-applies its side
>   effects on top of the logged ones and repeats its output on every load.
>   This bears on G4.1; see §10.
> - **Mutations are anchored inside texts.** A module's query runs on the
>   worker while the parser goes on appending that module's later clauses,
>   so its assert can land between two of them, and trial order is
>   definition order. A change made while a text was being parsed says
>   `during module M after K`, and is applied at exactly that point.
> - **A retract names its clause by provenance**, `from module M clause K`,
>   because that names the same clause again after a replay. Matching the
>   clause's text would not when two clauses read the same.
> - **Changes are numbered densely and carry their generation**, `@change 3
>   gen 190`, so references are unique even when two entries share a
>   generation.
> - **Every imported file is its own `@module`**, read where its `import`
>   is, so `load` never reads the disk (§6). The other spellings that reached
>   the same file are recorded as `alias`, for a loader that cannot
>   canonicalise paths.
> - **Text is framed by byte count**, not by its terminator, because a
>   string literal can hold `@end-module` at the start of a line.
> - **`SaveOptions` lost its filters.** An image cannot leave out the
>   transcript or the asserted facts: a later entry can name a clause one of
>   them made, so a partial log does not load to a smaller world but to a
>   wrong one. `SaveOptions` now carries only the startup goal.

> **Revision note (2026-11-30, with `load`).** A loader exists now
> (`readImage()` and `replayImage()`, `unify/src/vault-unify-image.hpp`), and
> building it changed the writer in four places. Each was a case the image
> could not replay faithfully:
>
> - **Every imported text is a module, even one that appended nothing.**
>   Leaving an empty import out made the replayed `import` fail to find it.
>   After the load, an `import` of it read the file again, and ran any
>   queries in it.
> - **`before module N`.** When a change and an import happen at the same
>   point of a text, the clause counts cannot say which came first, and it
>   matters if the imported file defines what the change asserts. Such a
>   change now names the first import that followed it at that point.
> - **A query's assert is not the define's.** `ReplacePredicates` used to
>   count an assert that landed while its text was parsed among the
>   predicates the text defined, and a failed replacement took such an
>   assert back with its own clauses. Whether either happened depended on
>   when the worker ran, so no image could replay it. Both now ignore
>   asserted clauses (`World::replacePredicatesSince()`,
>   `World::retireAppendedSince()`). A failed replacement that appended
>   nothing therefore changed nothing, and is left out like any other
>   empty text.
> - **A retracted clause's text is printed canonically** when a line of it
>   begins with `@`, because that text is not framed and could read as the
>   terminator.
>
> The test that holds all of this together is a round trip:
> `unify-engine-image-load` saves a world, loads it into another session,
> and saves that. The two images are the same, except for generations and
> the clock.

---

> **Revision note (2026-12-01, with compaction).** `save --compact`
> (`SaveOptions.compact`, `renderCompactImage()`) is built, as G4 step 7's
> second half; §3's paragraph on it is now the design as written. It works
> from the same snapshot a `save` does, plus every clause the log's
> entries appended, live or retired, taken in the same critical section.
> No query is waited for. Each predicate the world has is written in one
> place, in trial order:
>
> - **Its home is the module that wrote its first live clause a module
>   wrote.** Those of its clauses stay where they are, with their comments
>   and layout. Its other live clauses -- typed, asserted, or another
>   module's -- are written between them where trial order puts them.
>   An asserted fact usually lands after the last of its module's clauses.
> - **Failing that, where it was.** A predicate whose module clauses are
>   all gone, such as one redefined at the prompt, is written in place of
>   the first clause a module ever wrote for it.
> - **Failing that, after the modules.** A predicate no module ever
>   defined goes in a `define`, one for each origin, `"<session>"` for what
>   was typed or only asserted. Its policy is `replace-predicates`, so a
>   compacted image is a fixed point: loaded and saved, or loaded and
>   compacted, it comes back the same.
>
> A clause is found in its module's text by its own source text
> (`ClauseOrigin::sourceText`, engine item E5), looked for in order. A
> deleted clause takes its line when it had the line to itself. It takes
> the comments in front of it too, unless the next clause kept is of the
> same predicate; then they introduced a definition that is still there.
> Anything that is not a clause -- imports, embedded queries, the rest of a
> module after a parse error -- stays as it was, so each module's `errors`
> holds again. A module left with no clause, importing nothing and imported
> by none, is left out. A module a `define` imported stands on its own,
> since the define is folded away. Desugarings are not written; they are
> made again from the clause they came from, under fresh numbers.
>
> `save` itself is unchanged and never compacts. The journal is a `save`'s
> image too. A clause's text that is not where the log says fails the
> whole compaction rather than guessing; nothing is written. Sessions
> cannot reach that, but a World driven by hand can, and
> `unify-engine-compact` does.

## 1. The three verbs

| Verb | Effect on the world | Analogue |
| --- | --- | --- |
| **save** | Write the current world to a file. World unchanged. | `Smalltalk snapshot`, `qsave_program` |
| **load** | **Replace** the world entirely, then run the startup goal. | Starting from an image |
| **insert** | **Merge** a file in under a stated overwrite policy. | `consult`/`reconsult`, filing in a change set |

`load` is destructive by definition; lens confirms it when the current
world holds unsaved runtime state. `insert` is the incremental verb and
gets used constantly.

## 2. Why the image is text, not a memory dump

The tempting design is to serialise the term graph. Rejected, structurally:

- **A dump cannot cross implementations.** A BEAM Unify has no `ConsTerm`.
  The moment an image is a C++ heap layout, requirement (c) is dead on the
  `save`/`load` axis.
- **A dump versions badly.** Every term-layout change invalidates every
  saved image, and the engine is mid-roadmap.
- **A dump is not diffable.** These files land in git beside the `.ufy`
  sources they came from. Smalltalk's opaque image is the most-criticised
  part of an otherwise excellent model.
- **The world is nearly source already.** A Unify world is a clause
  database plus the text that produced it, and re-parsing is a correct
  restore.

So: **an image is text, and loading it is replay.** No deserialiser exists
to drift out of sync with the parser.

## 3. Three layers: modules, changes, facts

The world is *not* recoverable from module text alone. Three things break
that: predicates redefined in place, clauses retracted at runtime, and
clause order (definition order is trial order, per SPEC). One mechanism
covers all three — an **ordered change log**, exactly the role Smalltalk's
`.changes` file plays beside its image.

| Layer | Written | Restored by |
| --- | --- | --- |
| **`@module`** | the source text of each loaded segment, **as it was loaded**, verbatim | re-parsing (desugarings regenerate identically) |
| **`@changes`** | an ordered log of every world mutation since: `+define`, `-undefine`, `+assert`, `-retract` | replaying in order after all modules are parsed |
| **`@facts`** | *optional compaction* of the log's surviving `+assert` entries | re-parsing |
| synthesized | *nothing* | regenerated by the parser |
| builtins | *nothing* | `World::init()` |

Module text is never rewritten, so "verbatim" stays true and `digest`
stays meaningful. A predicate edited in place appears once in its module
and once, later, as a `+define … policy=replace` entry in the log; replay
order reproduces the live world exactly, including trial order. A retracted
fact appears in its module and then as a `-retract` entry.

**Compaction** (`save --compact`) folds the log into module text where it
can — replacing the superseded clause spans, dropping retracted ones — and
is the operation that keeps long-lived images readable. It requires
per-clause source spans, which engine item E1 (provenance) provides anyway.
It is *optional*: a correct implementation of `save` never compacts, and G4
gates the uncompacted path first. *(2026-12-01: built; the spans are found
from E5's per-clause source text. See the revision note of that date.)*

### 3.1 Why source text is retained rather than re-printed

`if`, `for` and `foreach` **desugar at parse time** into synthesized
recursive clauses named `__fe__N`, `__feb__N`, `__for__N`, `__if__N`
(`vault-unify-parser.cpp:722,1099,1354`; the REPL's `:list` filters them
out by name prefix at `unify-repl.cpp:497`). Re-printing the clause
database would emit the desugarings, not the program: a user who saved an
image and reopened it would find their `foreach` had become two mutually
recursive machine-named predicates — semantically faithful, useless to
edit. Hence module text is retained (engine item E5) rather than
regenerated, and only ground asserted facts, which never had source text,
need a canonical printer (E6).

## 4. Format

A single UTF-8 text file, `.ufyimg`, line-oriented. Directives begin with `@`
at column 0. Everything between a block's header and its terminator is
ordinary `.ufy` source, byte for byte. Written by `renderImage()`
(`unify/src/vault-unify-image.hpp`); every element below is pinned by
`unify-engine-image-save`.

```
#!ufy-image 1
@meta engine "vault-unify-core 0"
@meta created "2026-11-29T14:22:10Z"
@meta generation 212
@startup boot( fast )

@module 1 origin "mediaplayer.ufy" line 1 bytes 5123 lines 214 digest "sha256:1f3c…" imports 2
room( hall );
play( $room, $track ) { ... }
@end-module
@module 2 origin "audio-lib.ufy" line 1 bytes 812 lines 51 digest "sha256:77b2…" imported-by module 1
...
@end-module

@changes
@change 1 gen 180 assert keys volume/2 during module 1 after 12
volume( hall, 9 );
@end-change
@change 2 gen 190 define origin "mediaplayer.ufy" kind module policy replace-predicates line 40 bytes 81 lines 1
play( $room, $track ) { device( $room, $dev ); send( $dev, "play", $track ); }
@end-change
@change 3 gen 191 retract keys volume/2 from module 1 clause 7
volume( hall, 7 );
@end-change
@change 4 gen 200 undefine keys pause/1
@end-change
@end-changes
```

- **`#!ufy-image 1`**: the magic and format version, on line 1. A loader
  refuses an unknown version outright rather than guessing at it.
- **`@meta generation`**: the world generation the image is complete up to
  (§9). `engine` and `created` are for a reader.
- **`@startup`**: the **startup entity** of requirement (b). It is a goal,
  exactly as typed at the prompt and on one line, and it runs after load
  completes, its output reaching the transcript as a typed query's would.
  It is set through `SaveOptions.startupGoal`. It is the only query a load
  runs.
- **`@module`**: the texts the world was built from before anything else
  changed it, in load order, plus every file any text imported. A module
  without `imported-by` is parsed at top level, in order. One with
  `imported-by` is parsed where its `import` statement is, and never on
  its own.
  - `origin` is the URI its clauses report.
  - `digest` is the SHA-256 of the bytes written, which lets lens say *the
    file on disk has changed since this image was saved*.
  - `imports` and `imported-by` record the import graph as it was resolved
    at save time (§6).
  - `alias` gives another spelling an `import` reached this file by.
- **`@change`**: everything after, in the order it happened. A loader
  applies changes in order. A change marked `during X after K` is applied
  at the moment text X has appended its K-th clause instead; K counts the
  clauses its desugaring made too, since a replay makes those again in the
  same order. `before module N` adds that it happened before X's import
  of module N, which X reached at the same point. A change without it
  happened after every import X reached at that point.
  - `define` is a text applied under its `policy`, `append` or
    `replace-predicates`, from a prompt (`kind transcript`) or a module
    file (`kind module`). A file loaded after the world was first changed
    is a `define` too, because its place among the changes is its trial
    order.
  - `assert` is a fact, printed canonically (E6).
  - `retract` names its clause `from module M clause K`, `from change C
    clause K` (a define's K-th clause) or `from change C` (an assert). The
    text below it is the clause as written, for a reader; a loader checks
    `keys`.
  - `undefine` retired every clause of `keys`.
- **Framing.** A block's text is exactly `bytes` bytes. After it comes a
  newline if the text lacks one, then the terminator. Leading blank lines
  are not written: `line` says where the text starts instead, so a define
  given a module origin's line does not carry two hundred empty lines.
  `lines` and `errors` (parse errors the text had) are for a reader.
- **Header strings** are quoted, with `\"`, `\\` and `\xHH` (exactly two
  hex digits) for bytes below 0x20 and for 0x7f. A predicate name in
  `keys` is bare when it is an identifier and quoted otherwise.

Module ids and change numbers are file-local and dense; they are not
session `ModuleId`s.

**Left out, because a replay gives the same world without it:**
- a text that appended nothing and imported nothing, such as a line that
  was only a comment or only a query, unless an `import` read it. Its
  query's effects are still logged;
- a retirement a text's own policy made;
- the builtins;
- the clauses a typed query's own desugaring makes, which serve only that
  query.

**Read, by `readImage()`, all of it before anything is done with it.**
A version other than 1 is refused on line 1. So is anything else that is
not exactly this format: a digest that does not match, a text that runs
past the end, a terminator that is not where `bytes` says, numbering that
is not dense, and a reference to a module or change that does not exist or
is of the wrong kind. Each refusal says where. `@meta` keys a reader does
not know are skipped, because `@meta` is for readers.

**Replayed, by `replayImage()`, into a fresh World.** The old world is put
back if the replay fails. A replay runs no query. A query in replayed text
is still built, because building it makes the clauses its desugaring needs,
and the image counts those. Where the replay differs from what the image
recorded but can go on, the load stands and warns: a text with a different
number of parse errors, an undefine of nothing, or a module imported by a
different text. Where it cannot go on, the load fails and says why: a
change anchored past the end of its text, a retract of a clause the
replay did not make, or an assert that does not hold one fact of its
keys.

**Refused, with the reason, rather than written approximately:**
- a fact E6 cannot print;
- a retract of a clause no recorded text appended;
- a startup goal of more than one line.

## 5. Overwrite policies

`OverwritePolicy` is shared by `define` and `insert`, because they are the
same operation ([SESSION-API.md](SESSION-API.md) §2.1).

| Policy | Meaning | Analogue |
| --- | --- | --- |
| `Append` | Add clauses; existing ones remain; clause order is definition order. | `assertz`; today's `unify-run` |
| `ReplacePredicates` | For every `(name, arity)` **defined in the incoming text**, retract all existing clauses of that key first, then add. Keys not mentioned are untouched. | `reconsult` |
| `ReplaceModule` | Retract everything previously loaded under the same origin, then add. | Filing in a new change-set version |

*(2026-11-30: a clause a query asserted while the incoming text was being
parsed is not one the text defined, and a failed replacement does not take
it back. See the revision note of this date.)*

`ReplacePredicates` is the default for `insert` and for redefining from the
source panel: it is what "overwriting particular previous definitions"
asks for, and it is what makes an incremental session survivable — you fix
`route/3`, insert, and the old clauses do not linger to be tried first.
`Append` stays the default for a transcript line, because typing a fact at
a prompt must add a fact.

`Defined` reports `added`, `replaced` and `removed` separately, so the
transcript can say `route/3 replaced (4 clauses)` instead of falling silent
about a destructive operation.

### 5.1 Atomicity — and why it is not free

`insert` must be **all-or-nothing with respect to parse errors**: parse
first, and if there were errors, retract nothing and add nothing.
Half-applying a `ReplacePredicates` insert would silently delete working
code, which is the one failure an incremental environment must not have.

The first draft claimed this was "implementable on the current engine:
parse into a staging `ExecutionState`, then splice". That was wrong, and
the reason matters:

- `parseExecuteSegment()` is an **interleaved parse-and-execute loop**
  (`vault-unify-runtime-context.cpp:158-222`). Each top-level item is
  appended to the hardwired `m_esRoot` as it is parsed; a `query { … }`
  block **launches a `SolveJob` on the spot**, mid-parse; an `import`
  reads and recursively parses inline.
- `ExecutionState::fork()` exists but the header calls it and
  `m_listChildStates` "unused, dead code" (`vault-unify.hpp:414,444`).
- Even a staging parse writes into the live `World`
  (`setTermDebugInfo`, `adoptFileDebugInfo`).

So atomicity requires real engine work, tracked as **E12**: parameterise
the parse target, defer clause installation to an explicit commit, and
route debug-info registration through the staging target. The splice
itself is easy (append-only list, tombstone retract) — the staged parse is
the 80%.

*(2026-11-30: done, as `Staging`, and the 80% turned out small. The parse
target needed no parameter. The World's writing methods — the append, the
debug-info map, the once-registry, the change log — each record into a
staging begun on the calling thread, and change nothing otherwise. The
commit is the part that mattered. It appends every staged clause and makes
every retirement a replacement makes at ONE generation, under the
clause-db lock, and publishes that generation last. So a query sees the
old definition or the new one, never both and never neither, and the E3
window is closed for `insert`. A failed insert's debug records go to the
lists `~World()` frees; nothing a reader sees changes. Pinned by
`unify-engine-insert`.)*

**Embedded queries cannot be staged at all.** A `query { … }` in inserted
text may `assert`/`retract` against the live world; there is no rollback
for that and there will not be one. Defined behaviour: `insert` **rejects**
text containing a top-level `query` block, with a diagnostic saying so, and
directs the user to `define` (transcript semantics) if they meant to run
it. Silently executing half a file's side effects and then failing to
install its clauses would be the worst available outcome. *(2026-11-30: as
built, a query anywhere in the inserted file or in a file it imports is
refused. The Diagnostic names the query's file and line and quotes its
source line, and nothing is inserted.)*

## 6. Imports are not re-followed — and that costs a parser mode

An image is self-contained: every imported file was itself captured as its
own `@module` block at save time, so `load` must **not** re-follow
`import` statements inside module text. This keeps an image reproducible on
a machine that does not have the imported sources — most of the point of
having one.

The mechanism is not free, and the first draft glossed it:

- The parser executes imports inline (`processImport`,
  `vault-unify-runtime-context.cpp:129+`), so suppression needs a parse
  mode, not a convention. Engine item **E13**.
- The once-registry is keyed by `boost::filesystem::canonical()` absolute
  paths (`vault-unify.hpp`, `m_importedFiles`), which **cannot be computed
  on a machine lacking the files**. So on load, the registry is pre-seeded
  by the image's `origin` strings rather than by canonicalising them, and
  a post-load `import "audio-lib.ufy"` typed in the transcript resolves
  against that seeded set — otherwise it would silently duplicate a module
  already present. Also E13.

*(2026-11-30: done, as engine item E13. While an image is replayed, the
World being replayed into carries `ReplayHooks`. An `import` asks the
replay for the module whose `origin` or `alias` is the import's resolved
spelling, the same string the save recorded, so no path is canonicalised
and no file is touched. The once-registry is the World's now, so the
loaded world has its imports in it, keyed by the module's origin, with
every recorded spelling noted against it. After the load, an `import`
whose spelling the image recorded is answered without the disk. One with
another spelling is canonicalised as before. The image's spellings are
canonicalised too, weakly, now that the load is done, because a
directory a spelling passed through need not exist any more. So
`dir/x/../lib.ufy` is still found to be the same file. Spellings are compared in their generic form,
with `/` between names, because on Windows a joined path mixes both
separators. Pinned by `unify-engine-image-load`, on a
machine where the imported files have been deleted, and with a file
created after the save where a failed import pointed, which the load must
not read.)*

Mutually dependent modules are fine: clause resolution is late-bound, so
module order within an image never matters for correctness, only for trial
order — which the log preserves.

## 7. `load` needs something the engine does not have

`load` replaces the world. A `RuntimeContext` binds one Engine and one
World for its lifetime, `m_esRoot` is fixed at `setupDone()`, and
`~RuntimeContext` deliberately leaks the Engine because there is no
shutdown path (`vault-unify.hpp:2253` comment; ROADMAP 5.1 open).
Implementing `load` as "tear down and rebuild a `RuntimeContext`" therefore
leaks a worker thread per load — unacceptable in a session where load is a
normal gesture.

This is engine item **E9** (world reset), and it was missing from the first
draft's list entirely. Minimum viable form: a `RuntimeContext::resetWorld()`
that drains the engine's queues, releases the old `WorldPtr`, installs a
fresh `World` and root `ExecutionState`, and reuses the existing worker
thread. It is a subset of ROADMAP 5.1's shutdown work, not a replacement
for it.

*(2026-11-29: done, as `RuntimeContext::resetWorld()`, and smaller than
this section feared. Nothing needs draining: the Engine holds no World,
and every job holds a `WorldPtr` to its own world. A query running across a
reset finishes on the old world and keeps it alive until it does. What
`load` must still decide is whether to wait for such a query or refuse
while one runs, since its effects land in a world nobody can see. That is
step 4's call.)*

*(2026-11-30: the maintainer's call: `load` waits, as a synchronisation
point. `LocalSession` holds every later request behind a barrier job,
which the engine reaches only once every job queued before it has
finished. The load then runs first. Events keep flowing meanwhile, so the
running query's output still arrives, and arrives before `Loaded`. The
replay goes into a World installed with `RuntimeContext::installWorld()`.
If it fails, the old World is installed again, the very same object.)*

## 8. Journal and crash recovery

The `@changes` log is the same data a session accumulates as it runs, so
lens writes it continuously to a sidecar `<image>.ufyjournal` as changes
happen, `fsync`-batched. On start, an image with a non-empty journal offers
recovery: replay the journal on top of the image and continue.

This is Smalltalk's `.changes` file, and it is the mechanism that made the
image loop *safe* — an environment whose pitch is "a world you can keep"
must not lose a session to a power cut between saves. The first draft
invoked the image and omitted the journal; that was the largest conceptual
gap in it.

`save` compacts the journal into the image and truncates it.

*(2026-12-01: built, as G4 step 7. Three things differ from the sketch
above, all for the same reason: only the core sees every change. A
query's assert never crosses the boundary as anything but a generation.
So the **core** writes the journal, at the front end's request (`journal`,
SESSION-API.md §4), and lens decides only where and what to do about a
journal it finds.*

*The journal **is an image**: the world rendered by `renderImage()`,
without its final `@end-changes`. Each change renders the world again; when
the new text only adds to the old one, the addition is appended and
flushed to disk; otherwise the whole is written by rename. A recovery is
therefore a `load` (`readJournal()` puts the end back), and "the
recovered world equals the pre-kill world" is the same claim as G4.1's
round trip. A journal cut short mid-append is read up to the last block
that ends whole, and the recovery says how many bytes it left out.*

*"Truncates it" became: while the world is as saved there is **no**
journal file, so finding one always means a session ended without
saving. After a save or load the journal is the image's,
`world.ufyjournal` beside `world.ufyimg`, or `world.ufyjournal` in the
working directory for a world with no image yet. One left by a session
that ended without saving is offered for recovery when lens starts. If
declined, it is set aside as `.declined`, never deleted.*

*The cost, stated: rendering the whole world on every change is O(world)
per change. That is fine at the sizes a REPL session reaches. A world
with very many asserted facts would want an incremental renderer, and the
append-only file format already allows one.)*

## 9. `save` atomicity

`save` snapshots at a single world generation: it takes
`World::currentGeneration()` and reads the clause database as of that
generation, using the same mechanism `ExecutionState::ClauseIterator`
already uses for the logical update view. A concurrent `assert` therefore
lands either wholly inside or wholly outside the image, never half. The
file is written to a temporary and renamed, so an interrupted save never
destroys the previous image.

## 10. Acceptance obligations

Gate G4 in [ACCEPTANCE.md](ACCEPTANCE.md); listed here because they define
the format as much as §4 does:

1. **Round trip.** `mediaplayer.ufy` → save → load in a fresh session →
   golden query output byte-identical to the original run. *(2026-11-29:
   open question for the maintainer. Since a load runs no query but
   `@startup` (§4), the output of `mediaplayer.ufy`'s own embedded queries
   is not repeated by a load, and re-running them against the loaded world
   would answer differently, because they change playback state. The
   proposal is that the "golden query set" be read-only queries asked of
   both worlds: every predicate's solutions, in order. That is what G4.14
   already says.)* *(2026-11-30: agreed by the maintainer, and that is how
   it is tested.)*
2. **Runtime state survives.** Assert three facts, save, load: identical
   catalogue and identical answers.
3. **Desugaring survives.** A program using `for`/`foreach`/`if`
   round-trips, and its `@module` block contains the original text, not
   `__fe__` clauses.
4. **Edit-then-save composes.** Redefine a predicate in place (G3.3), save,
   load: the world matches the live one, including trial order. *This is
   the case the first draft could not answer.*
5. **Retraction survives.** Retract a module-defined fact, save, load: it
   stays gone.
6. **`ReplacePredicates` is precise.** Exactly the incoming keys change.
7. **Failed insert changes nothing.** A parse error under
   `ReplacePredicates` leaves the world bit-identical; diagnostics reported.
8. **Embedded query is rejected**, with the diagnostic, and nothing applied.
9. **Startup goal runs**, its output reaches the transcript, and a failing
   startup goal reports without aborting the load.
10. **Version refusal.** `#!ufy-image 2` is refused, not partially read.
11. **Journal recovery.** Kill lens mid-session; restart; the recovered
    world equals the pre-kill world.
12. **Compaction is behaviour-preserving.** `save` and `save --compact` of
    the same world load to worlds that answer the golden query set
    identically.
