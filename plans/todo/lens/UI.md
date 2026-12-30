# `unify-lens` — the screen

Companion to [`../lens-text-mode-environment.md`](../lens-text-mode-environment.md).
Settles plan requirements (a), (d) and (f): the text-mode environment
itself, its tiling, its help, and how other IDE modules extend it.

> **Revision note (2026-09-06, after architecture review).** The first draft
> disposed of the text editor in one table row and had no undo of world
> operations. Both are now sized and specified (§3.1, §9): the editor is the
> single largest UI item in the plan and the surface users touch most, and
> an environment whose flagship gesture destroys clauses without an undo
> will burn people. §10 adds the smaller omissions the review found —
> concurrent queries, transcript persistence, completion, export, and
> character width.

---

## 1. The frame

Four fixed regions, Borland-shaped, at every geometry:

```
row 0          menu bar          File  Edit  Block  Search  View  Run  Debug  Window  Help
rows 1..h-3    tile area         the panels (section 3)
row h-2        status line       world gen · clauses · query state · session · layout
row h-1        hint line         F1 Help  F2 Save  F3 Insert  F5 Run  F9 Trace  F10 Menu
```

The menu bar is reachable with `F10` (Borland) or `Alt-<letter>`; the hint
line always shows the *currently applicable* function keys, which is the
single feature that made those IDEs learnable without documentation. It is
generated from the command table (§6), so a module's commands appear there
without lens knowing about them.

Everything else is tiles. There are no overlapping windows and no floating
palettes; dialogs are tiles too (§4). The one exception is the menu bar's
drop-downs, below.

### 1.1 The menu bar, and the one overlay

> **Decision (2026-11-23).** The first implementation kept the no-overlay
> rule and gave up the Borland menu: `F10` opened a tile listing every
> heading and its commands. That met the letter of this section and missed
> its point — a menu bar you cannot move along is a picture of one. The
> menu bar now behaves as Borland's did, and its drop-downs are **the one
> sanctioned overlay**. Nothing else may overlap; the rule in §1 and §4
> stands for every other surface.

**Why an exception here and nowhere else.** The case against overlays is
that they can land off-screen, clip at 80×24, and hide work. A drop-down
is exempt from all three by construction: it is anchored under row 0, its
size comes from the command table, it is clamped to the tile area (pushed
left at the right edge, never taller than rows 1..h-3, never over the
status or hint line), and it exists only while the bar holds the keyboard.
It is transient in a way no dialog is, so it cannot accumulate or hide
work.

**State.** The bar is a frame region with state, not a tile: *closed*,
*bar* (a heading is lit, nothing dropped down), or *open* (its drop-down is
showing). Opening it moves no tile and changes no focus, so cancelling it
gives the layout back without having to restore anything.

**Keys.**

| Where | Key | Does |
| --- | --- | --- |
| anywhere | `F10` | light the bar on File |
| anywhere | `M-<letter>` | open that heading's drop-down directly |
| bar | `Left` / `Right` | choose a heading (wraps) |
| bar | `Enter` / `Down` | drop the lit heading down |
| bar | the underlined letter | drop that heading down |
| drop-down | `Up` / `Down` | choose an item (wraps); `Home` / `End` jump |
| drop-down | `Left` / `Right` | move to the neighbouring drop-down, open |
| drop-down | `Enter` | close the menu, then run the item |
| either | `Esc` | step back one level: drop-down → bar → closed |
| either | `C-g`, `F10` | close the menu at once |

**Mnemonics.** Alt and the heading's first letter: no two headings begin with
the same one. Each is an ordinary command (`menu.file`, …, `menu.window`), so
it rebinds in `lens.toml` like anything else, and the bar underlines whatever
letter the binding *in effect* uses — if a
rebinding names no letter of the heading, nothing is underlined rather than
an underline no key answers to.

**What is where.** *(Decision 2026-12-30, after the user got lost in the
first arrangement: File, Edit, World, Query, Image, Debug, Window, Help.)*
Those headings named the parts of lens, so saving was under Image and File
held only Quit and two commands nobody looks for. The bar now names what a
user wants to do, as Borland's did:

| Heading | Holds |
| --- | --- |
| File | a rule: new, rename, delete; load, insert, the insert policy; save, compact; write the transcript; check, recover; Quit |
| Edit | undo and redo, of the text and of the world; yank, complete; lines and words |
| Block | mark, copy, move, delete, write, read |
| Search | find, find again, replace |
| View | every panel, Source and Transcript included, which no menu could bring back before |
| Run | redefine; run the line, more, cancel; the startup goal; tests |
| Debug | trace, step, breakpoint |
| Window | split, close, maximise, zoom, next, previous |
| Help | help here; every command |

Block has a menu of its own so that Edit is not twenty lines. A command says
its heading and its place, `Command::menu( "File", 20 )`; places whose tens
differ are divided by a line. A module's command that says neither goes under
the heading its id suggests, after lens's own and before Quit. A line is no
item: the cursor steps over it.

**A panel's own menu.** *(Added 2026-12-30, asked for by the user.)* `S-F10`,
or `C-x m` where the terminal keeps that key, drops down what can be done with
what is selected, beside it: `menu.local`, filled by `Panel::localMenu()`. It is
the same drop-down, drawn and driven by the same code, so it is still the one
overlay. `Left` and `Right` do nothing in it, and `Esc` closes it. It shows the
panel's own keys, which no binding names. Only the Catalogue has one: edit, new,
rename and delete a rule. Elsewhere the key is not available and
not hinted.

**What a drop-down shows.** The commands whose category is that heading,
by place, each with its binding; disabled ones greyed, never hidden.
An empty heading says *(nothing here yet)* rather than vanishing. The
commands that only open the menu (`menu.open`, `menu.*`) are left out — a
"File menu" entry inside the File menu is a door onto itself — and so is
Abort (`C-g`), which means nothing from a menu; they stay in
`M-x` and on the generated keymap page. While a drop-down is open the
status line shows the highlighted command's help text, and the hint line
shows the menu's own keys.

## 2. Tiling

A binary tree of splits with fractional weights, in the Oberon spirit:
non-overlapping, resizable, and always covering the tile area exactly.

- `Ctrl-x 2` / `Ctrl-x 3` split horizontally / vertically (Emacs bindings,
  because they are the ones with muscle memory behind them; fully
  rebindable).
- `Ctrl-x 0` close, `Ctrl-x 1` maximise, `Tab` / `Shift-Tab` cycle focus.
  In the Source editor, and on a line begun in the Transcript, `Tab`
  completes instead (§3.1), so `Ctrl-x o` also moves to the next tile, from
  anywhere.
- `Ctrl-x b` switches which *buffer* a tile shows. Buffers and tiles are
  decoupled exactly as in Emacs: any panel can be shown in any tile, and
  the same buffer can be open in two tiles.
- Minimum tile size is 20×5; the solver drops the least-recently-focused
  tile to a one-line title stub rather than rendering a tile too small to
  be read.

> **Added 2026-12-29: zoom.** `window.zoom` shows the focused tile alone and
> puts the others back when run again: the non-destructive counterpart of
> `C-x 1`, which discards them. It follows the focus, so the next-tile key
> leafs through the tiles one at a time; a split ends it. The zoomed tile's
> title says how many are behind it. `F5` under the Borland profile (section
> 6); no key otherwise.

### 2.1 Stock layouts

Recorded as goldens at both 80×24 and 120×40.

**`browse` (default, 120×40)** — the Smalltalk system-browser stance:

```
┌ Catalogue ─────────┬ Source: play/2 ───────────────────────────────────┐
│ ▾ mediaplayer      │ play( $room, $track ) {                           │
│     play/2       4 │     room( $room );                                │
│     room/1       3 │     device( $room, $dev );                        │
│     volume/2     2 │     send( $dev, "play", $track );                 │
│   ▸ __synth (6)    │ }                                                 │
│ ▾ <transcript>     │                                                   │
│     scratch/1    1 ├ Diagnostics ──────────────────────────────────────┤
│ ▸ builtins (37)    │ (none)                                            │
├────────────────────┴───────────────────────────────────────────────────┤
│ Transcript                                                             │
│ ?- play(hall, "nocturne").                                             │
│    yes.  $dev = amp_hall                                               │
│ ?- █                                                                   │
└────────────────────────────────────────────────────────────────────────┘
 gen 41 · 12 clauses · 4 preds · idle · local · browse
 F1 Help  F2 Save  F3 Insert  F5 Run  F6 Inspect  F9 Trace  F10 Menu
```

**`run`** — transcript maximised, solutions table beside it, catalogue as a
stub. The stance for driving a program.

**`debug`** — goal stack, trace, source with the current goal highlighted,
bindings inspector. The stance for finding out why it does that.

**`full`** — everything at once; only sensible above ~150 columns, and
present because someone will have that screen.

At 80×24 each preset degrades to a two-tile arrangement plus stubs, with
transcript always visible. Below 80×24 lens exits with a message rather
than rendering something illegible.

## 3. The ten v1 panels

Each is an IDE module (§7); none is privileged in the code.

| Panel | Shows | Talks to the core via |
| --- | --- | --- |
| **Transcript** | The REPL: input history, echoed goals, results, `Output` events. Past input is re-runnable in place (Oberon: text is executable) — put the cursor on an old line and `F5`. | `define`, `solve` |
| **Catalogue** | module → `(name, arity)` → clause count, with builtins and synthesized clauses collapsed into counted stubs. Filter-as-you-type. | `listing`, `WorldChanged` |
| **Source** | The selected definition's text, in the editor of §3.1. `F3` redefines it in place under `ReplacePredicates`; `Ctrl-z` undoes the *world* change, not just the text (§8). | `source`, `define` |
| **Solutions** | The current query's bindings as a table, one row per solution. Scrolling past the last row issues `demand` — the back-pressure of [ARCHITECTURE.md](ARCHITECTURE.md) §5 made visible. | `demand`, `cancel` |
| **Inspector** | The selected binding as an expandable term tree, `truncated` nodes marked and expandable on request. | (renders `Value`) |
| **Diagnostics** | `Diagnostic` events as a navigable list; Enter jumps the source panel to file/line/column. | (renders events) |
| **Trace** | Goal stack, breakpoints, step controls. Renders "unavailable" when `describe()` reports no debug capability. | `setTrace`, `breakpoint` |
| **Image** | Current image path, startup goal, module list with digest-drift markers, and the save/load/insert actions with their policy selector. | `save`, `load`, `insert` |
| **Queries** | Every query in flight or retained: id, goal, state, solutions produced, and whether it still holds engine memory. `release` and `cancel` act from here. The API permits concurrent queries; without this panel a retained query is invisible and a leak is undiagnosable. | `cancel`, `release` |
| **Help** | §5 — always available, never absent. | — |

*(2026-12-01, gate G4 step 6: the Image panel is built. It shows where the
world was last saved to or loaded from, whether it has changed since, the
startup goal, the insert policy (Left/Right, as the Source panel's
selector), how many predicates and clauses the program holds, what the last
save, load or insert did, and the files the world was built from. Two parts
of this row are not built. The digest-drift markers need a module's digest,
which the boundary does not report, and lens reading the image itself would
be wrong for a remote core. The change list of §8 is the other. Insert is
`i` in the panel, the File menu and `M-x image.insert`, but not `F3`. §2's
hint line pairs `F3` with Insert while the Source row pairs it with
Redefine. One key bound to two commands by focus would make the hint line,
which is generated from the one keymap, wrong in one of the two places, so
`F3` stays Redefine. `F2` is Save, as §2 says.)*

*(2026-12-29: both missing parts are built, on a new session request,
`history` (SESSION-API.md §4). A file the disk has another text of now is
marked `differs on disk`, one that is gone `not on disk`, and these come
first. Below the files are the changes, newest first: the change log, not
the undo stack of §8, because "what was done to this world" includes what
queries asserted and what an image brought. Up and Down go through them.
The core compares when the panel appears and when the world changes; `r`
(`M-x image.check`) after a file does.)*

*(2026-12-03, gate G6: the Trace panel is built. It shows one query, the
one the Solutions panel shows: the goal stack where it halted, the
breakpoints, and the trace F9 reads 50 steps at a time. F9 traces the line,
as the hint line above has always said. From a halt, F7 Steps, F8 Steps
over and F4 Continues, as the Borland IDEs had them. Those three are the
hint line's first keys of the moment (`Command::hintWhenEnabled()`): shown
only while a query is halted, and first, so that at 80 columns they are not
the ones cut off. A breakpoint is `M-x debug.breakpoint`, or `b` in the
panel. A halt sends Source to the goal, its line marked U+25B6. The `debug`
layout has a Transcript across the bottom in place of the Queries
placeholder, since a stance with nowhere to type the goal was a picture of
one. Queries is still to be built.)*

*(2026-12-01, G4.14: `c` in the Image panel, and `M-x image.compact`
from anywhere, save the image compacted: each file as the world now has
it, and no change log (IMAGE-FORMAT.md §3). It asks for the file name as
F2 does, offering the same one. The transcript's `-- saved` line ends in
`compacted`. A save stays a save: F2 never compacts.)*

*(2026-12-30, asked for by the user: the list and the editor are one gesture.
Moving in the Catalogue shows each definition in Source, without taking the
keyboard and only when a Source tile is there to show it. `Enter` takes the
keyboard to Source; until then it had stayed in the list, and what was typed
next became the filter. `Esc` in Source goes back. The welcome page, which
borrows the Source tile, gives it back at the first definition looked at. An
unsent edit is never replaced: moving leaves it on show and says so, and
`Enter` on another definition asks in a dialog tile, where `Enter` is not an
answer. Before, the edit was lost without a word. A key typed after `Enter`
and before the text arrives does nothing, since the definition on show is
still the one before.)*

*(2026-12-30, asked for by the user: a rule can be renamed and deleted, from the
list and from the File menu. The session needed nothing new: a rename is
`source`, `define` under the new name and `undefine` of the old, each sent when
the one before was answered, and one undo entry for all of it. The rule's calls
to itself are changed; calls from other rules are looked for and listed, never
changed. Only a head or a goal is a call, `rule-text.hpp`: a term, an atom or a
string of the same name is left alone. A delete always asks, and says before the
answer if undo could not bring the rule back; a rename that could not be undone
is refused. F3 on a text whose name was changed asks which was meant; until
then it added a second rule and reported the first as redefined. A name whose
clauses are all gone is no longer listed, and the selection stays on its rule
when others come and go.)*

### 3.1 The editor — the largest single item in this plan

"Editable" was one word in the first draft and is person-months of work. It
is the surface a user of this environment touches more than any other, so
it is scoped explicitly rather than assumed.

**v1 scope** — a competent single-file text editor, no more:

- Multi-line editing with a gap buffer; movement by character, word, line,
  paragraph, buffer; selection.
- **Undo/redo of text**, unbounded within a session, grouped by
  edit-burst — separate from world undo (§8), which it composes with.
- Kill-ring (`Ctrl-k`/`Ctrl-y`) and system-clipboard bridging where the
  terminal supports OSC 52; a plain "write region to file" everywhere else.
- Auto-indent that matches `{ }` nesting, and bracket matching — Unify's
  surface syntax is C-like, so this is cheap and worth a lot.
- Syntax highlighting from one small tokenizer shared with the transcript:
  keywords, `$vars`, strings, comments, numbers. Degrades to attributes in
  the monochrome tier.
- Correct **grapheme-cluster width** handling: `wcwidth`-class measurement
  for CJK and combining marks, because a wide character in a clause head
  otherwise misaligns every column in every panel — and every golden.
- **Completion** (`Tab`): predicate names from the catalogue, builtins from
  `describe()`, and variables in scope in the buffer. `Tab` keeps cycling focus
  everywhere but the editor; `Ctrl-x o` and `Shift-Tab` leave it.
  *(2026-12-29: at the transcript's prompt too, asked for by the user, and
  there by bash's rules: one name that fits is written out with what follows
  it, several go as far as they agree, and `Tab` twice more lists them in the
  transcript -- after a question above 100. The language's reserved words
  complete there as well. At an empty prompt `Tab` still moves on, where bash
  would list every command: it is how `Tab` gets round the tiles. A panel
  offers completion through `Panel::complete()`.)*

**Explicitly not v1**: multiple cursors, rectangular selection, macros,
regex search-and-replace across the world, LSP-anything, and any attempt to
be Emacs. A modest editor that never loses text beats an ambitious one.

**Gating**: the editor gets its own gate criteria under G3 (see
[ACCEPTANCE.md](ACCEPTANCE.md)) — a property test that random edit
sequences never corrupt the buffer, and a width test over a CJK and
combining-mark corpus.

## 4. Dialogs and the minibuffer

- The **minibuffer** occupies the hint line when active: `M-x` opens the
  command palette over the whole command table (§6), with completion and a
  one-line description per command. Every command is reachable here, bound
  or not.
- **Dialogs** (open file, save image, confirm destructive load) are
  temporary tiles that take focus, not overlays. They obey the same tiling
  solver, so they cannot land off-screen or clip at 80×24 — a class of bug
  that simply does not arise. (The menu bar's drop-downs are the single
  exception, and §1.1 says why it does not reopen that class of bug.)
- `Esc` always cancels the innermost thing; `Ctrl-g` aborts to the
  transcript from anywhere.

*(2026-12-01: the destructive-load confirmation is built, gate G4.12. It is
a tile split from the focused one, as the palette is, so declining hands
the space back to the tile it came from. It says what would be lost: the
definitions, inserts and undefines since the last save or load; facts that
queries asserted, when an event shows one did; the generations; and an
unsent edit in the Source panel. While the dialog has focus, `y` or Enter
loads, and `n`, Esc or `C-g` declines. Inside the dialog, `C-g` declines
rather than aborting a query behind it. Every other key falls through, so
`F1` opens the `load` topic beside the dialog and `C-x o` leaves it open.)*

*(2026-12-01, G4.13: the same tile asks about a journal. `unify-lens
IMAGE` loads IMAGE at start. First, though, it looks for the journal a
session that ended without saving left beside it, or for
`world.ufyjournal` when no image is named. If it finds one, the dialog
says where, when it was written, and what it holds. `y` recovers it: the
world that session left, unsaved, with F2 offering IMAGE. `n`, Esc or
`C-g` sets it aside as `.declined`, and the start goes on. Nothing is
deleted, because a slip of the finger must not cost the session the
journal exists to keep. `M-x image.recover` asks again, and when the
world holds unsaved changes the dialog lists them, as a load's does. The
Image panel has a `journal` row. `--no-journal` keeps no journal, and
none is kept under `--script`.)*

## 5. Online help — present from the first gate

Help is built in from the start, not documented later. It is gated at **G1**
(the shell gate), before any panel that has features to explain, and every
subsequent gate carries "its help exists and is reachable" as an exit
criterion. Concretely, four layers:

### 5.1 The hint line (always)

Row `h-1` always shows the function keys applicable to the *focused* panel,
derived from the command table. It is never blank and never stale — a
module that registers a command with a function-key binding gets a hint for
free, and one that does not register help text fails the module test (§7.2).

### 5.2 `F1` — contextual help (always)

`F1` opens the Help panel on the topic for whatever has focus: the focused
panel's own page, or, in the transcript, the topic for the word under the
cursor — a builtin name, a keyword, a `(name, arity)`. `F1` never does
nothing and never opens a table of contents when it could open the answer.

### 5.3 The Help panel

A tile like any other, so help sits *beside* the work rather than covering
it — which is the whole argument for tiling. It renders a small hypertext:
topics, `[[links]]`, `Backspace` for back, `/` to search full text. Its
content comes from three sources, merged:

| Source | Content | Kept true by |
| --- | --- | --- |
| **Built-in topics** | Compiled-in pages: getting started, the tiling model, each panel, images and the three verbs, the keymap reference | Golden-screen tests render them |
| **Command table** | Auto-generated page listing every registered command, its description and its current binding | Generated at runtime from the live table, so it cannot disagree with the bindings |
| **Language reference** | Builtin/keyword topics extracted at build time from `unify/LANGUAGE.md`'s reference appendix and `SPEC.md` section headings into `lens/help/generated/` | A build step, plus a test that every builtin `describe()` reports has a topic. Note the honest limit: the extractor is itself a parser and can drift from the documents' formatting; the test proves *presence*, not correctness, and the extractor fails loudly on an unrecognised heading rather than silently emitting nothing |

The third row is the important one: the language documentation already
exists and is maintained (`LANGUAGE.md`, ~1000 lines; `SPEC.md`, normative).
Lens **extracts** from it rather than restating it, so `F1` on `findall`
shows what the spec says and cannot fall behind it. A hand-copied help text
would be wrong within a month.

### 5.4 `:help` and `M-x`

The transcript accepts `:help [topic]` (continuous with the existing REPL's
`:help`, so nobody has to unlearn it), and `M-x` shows every command with
its description inline — so the command palette is itself a help surface.

### 5.5 First-run guidance

An empty world on first start shows, in the transcript, four lines: what
this is, `F1` for help, `F10` for the menu, and how to load a file. Not a
tutorial, not a splash screen, and dismissed permanently by any keystroke.

## 6. Commands, keymaps and the hint line

One table underlies all four help surfaces and every binding:

```cpp
struct Command {
    std::string id;            // "world.insert-file", "query.cancel"
    std::string title;         // "Insert file…"
    std::string help;          // one paragraph, shown in M-x and F1
    std::string helpTopic;     // optional link into the help hypertext
    Predicate   enabled;       // (const Model&) -> bool
    Handler     run;           // (Model&) -> std::vector<Request>
};
```

Keymaps bind **command ids**, never functions, and live in config
(`lens.toml`), so rebinding needs no rebuild. Menus, the hint line, `M-x`
and the generated help page are four renderings of this one table. A
command with no `help` text is a build-time failure, which is the mechanism
that keeps §5 true as the environment grows.

`Handler` returns requests rather than issuing them, per
[ARCHITECTURE.md](ARCHITECTURE.md) §4 — so "what does this key do?" is an
assertable value in a test.

> **Added 2026-12-29: key profiles.** `profile = "borland"` in `lens.toml`, or
> `--profile borland`, lays Turbo Pascal 5.5's window keys over the stock ones
> -- the maintainer's decision of 2026-12-13, a selectable profile rather than
> a mixture, because the two traditions want the same keys for different
> things (`M-x`). The table is `modreg/profile.cpp`; `[keys]` wins over it.
> Texts that name a key are still written in the stock keys, and shown through
> `Keymap::respell`, which replaces each key whose command has moved: help
> pages, messages, command descriptions and the panels' own lines follow a
> profile, and any rebinding in `lens.toml`, without a second copy.
>
> **Later the same day: the editing keys.** Blocks, find and replace, and line
> and word edits are commands (`edit.*`, the Edit menu), and the profile gives
> them WordStar's keys. A block is Turbo Pascal's, two marks that stay on their
> text, not a selection that typing replaces. Replace does every place at once,
> in the block or the whole text, as one undo step, rather than asking at each.
> The cursor diamond is left out: it wants `C-x`, which the split keys, `C-x 1`
> and world undo still use under the profile.

## 7. Extensibility — other IDE modules (requirement (f))

### 7.1 The interface

```cpp
class Module {
public:
    virtual ~Module() = default;
    virtual ModuleInfo  info() const = 0;              // id, title, help topic
    virtual void        registerCommands( CommandTable& ) = 0;
    virtual PanelPtr    createPanel( PanelKind ) = 0;
    virtual void        onEvent( const SessionEvent&, ModelWriter& ) = 0;
    virtual std::vector<HelpTopic> helpTopics() const = 0;
};
```

A panel implements the same pure pair as everything else:

```cpp
    Fold  fold( PanelState&, const Event& ) -> std::vector<Request>;
    void  view( const PanelState&, Canvas& ) const;
```

Registration is static, at link time, via a self-registering translation
unit. Adding a module means adding a directory and one line to
`lens/CMakeLists.txt` — and touching **no existing lens source file**. That
"no existing file" property is the actual extensibility claim, and gate G9
tests it as such, by adding a real module and diffing the tree.

Dynamic (`dlopen`) plugins are out of scope for v1: a C++ ABI across a
plugin boundary is a maintenance trap, and the interface above is
deliberately not designed for one. The forward path, if it is ever wanted,
is a module implemented *in Unify* driving the command table through the
session — which is additive and is why the command table is data.

*(2026-12-05, gate G9 step 1: built, as `lens/src/model/module.hpp`, and
the nine panels are modules on it, in `lens/src/panels/`. Four things differ
from the sketch above. `Module::panels()` returns the module's own `Panel`
objects rather than creating one per tile: modules hold no state, so a
panel's state lives in the Model -- in the Model's own members for the
panels lens ships, which share it (results, the catalogue, the debugger),
and in a slot of its own for any other module (`makeState()`,
`Model::moduleState()`). `onEvent` is `onSessionEvent( Model&, event )`,
called after the Model has folded the event, and a module that wants
something issued queues it (`Model::queueRequest`). A Panel is the pure pair
plus what the shell has to ask of any tile: its title, the topic F1 opens on
it, and how its viewport follows its cursor. And `bindKeys( Keymap& )` gives a
module its default bindings, assembled with the shell's by
`installDefaults()`. Registration is `LENS_MODULE( Type )`; the directory's
CMakeLists.txt calls `lens_module()`, which makes it an object library so the
linker cannot drop the self-registering translation unit. `PanelKind` is a
name rather than an enumerator, so a module can add one. The command order --
and so the menus, `M-x` and the generated key page -- is the modules'
`ModuleInfo::order`, which kept every golden screen byte-identical across the
port.)*

### 7.2 What a module gets, and owes

**Gets**, without lens changing: menu entries, hint-line keys, `M-x`
entries, config-file rebinding, help pages, tiles, session events, and the
ability to issue any of the 15 requests.

**Owes**: help text for every command, at least one help topic, a golden
screen at 80×24 and 120×40, and purity — a module that performs I/O in
`view` or blocks in `fold` fails the module conformance test.

### 7.3 Modules the design anticipates

Not built in v1; listed because they are the check on whether the interface
is wide enough. A profiler panel (needs a new event kind — the honest test
case for extending the boundary), a test-runner panel over the golden
corpus, a graph view of the predicate call graph, a diff panel for image
versus source drift, and a notebook-style panel that keeps queries and
their outputs as re-runnable cells.

## 8. Undo of world operations

The environment's flagship gesture — redefine a predicate in place under
`ReplacePredicates` — destroys clauses. A confirmation dialog is not a
substitute for undo, and this engine makes undo unusually cheap: clauses
are tombstoned rather than removed (`Clause::retire()`), and every mutation
is stamped with a world generation.

So lens keeps a bounded **world undo stack** of inverse operations, built
from the same `@changes` entries the journal already records
([IMAGE-FORMAT.md](IMAGE-FORMAT.md) §3):

- `Ctrl-z` in the source panel, or `M-x world.undo`, reverts the last
  world mutation — re-asserting retracted clauses in their original order,
  retracting newly added ones.
- The Image panel shows the undo stack as a change list, so "what did I do
  to this world?" is answerable, which is half of why the journal exists.
- **Bounded and honest**: side effects of queries (`emit`, an actuator
  call) are *not* undoable, and the stack marks any entry that spans one.
  Undo that silently fails to un-ring a bell is worse than no undo.
- Not undoable across a `load`. `load` is the one bright line, which is why
  it confirms.

*(2026-11-28: built for F3 -- gate G3.8. The inverses are Session requests
rather than journal entries, since the journal (G4) does not exist yet;
the change list in the Image panel waits for G4 too -- built 2026-12-29,
see §3. See ACCEPTANCE.md's
G3.8 note for exactly what is marked and why.)*

## 9. Smaller things a real environment needs

Each is small; each is the kind of omission that makes an otherwise good
tool feel unfinished:

- **Transcript persistence.** The existing REPL keeps `$HOME/.unify_history`
  (`unify-repl.cpp:143`). Lens keeps the same file, in the same format, so
  history carries across the two front ends rather than being lost by the
  upgrade.
- **Export.** `M-x transcript.write-file`, and `M-x solutions.export-csv`
  from the solutions table. A TUI with no mouse and no way to get text out
  is a dead end; this is the way out.
- **Search.** Incremental search within a panel (`Ctrl-s`), and
  `M-x world.grep` over clause source across the catalogue.
- **Character width**, as §3.1 — it belongs to the whole `CellGrid`, not
  only to the editor.
- **A dirty indicator** on the source panel and in the status line, so an
  unsubmitted edit is never mistaken for a redefined predicate.

## 10. Interaction principles

Stated as rules because they are what makes the four influences one
environment instead of four:

1. **Nothing blocks.** No spinner, no modal wait. A running query shows in
   the status line while the rest of the environment stays live.
2. **Nothing is hidden.** Every state change that alters the world is
   reported in the transcript, including ones made from panels. The
   transcript is the log of the session, not just the prompt.
3. **Destructive things are named.** `load` and `ReplaceModule` confirm and
   say what will be lost. `Defined` events are reported as
   `route/3 replaced (4 clauses)`, never silently.
4. **Colour is never the only signal.** See [ARCHITECTURE.md](ARCHITECTURE.md) §6.2.
5. **The screen at 80×24 is a supported product**, not a degraded
   afterthought — it is golden-tested for every layout.
6. **`F1` always answers**, and answers about what is focused (§5.2).
