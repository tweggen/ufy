# unify-lens

A text-mode operating environment for Unify: a tiling, keyboard-driven
environment in the lineage of the Borland IDEs, Oberon and the Smalltalk
system browser, in which a Unify world is something you inhabit rather than
something you invoke.

| Document | What it is |
| --- | --- |
| [`../plans/todo/lens/`](../plans/todo/lens/) | The plan, its acceptance gates, and the design documents this implements. Start at [`HANDOFF.md`](../plans/todo/lens/HANDOFF.md). |
| `README.md` (this file) | How to build, test and run it. |

This module is under construction. See **Status** below for what actually
works today; the short version is that the shell exists, no panel does yet.

---

## Requirements

- **CMake** ≥ 3.16
- **A C++17 compiler.** GCC and Clang on Linux and macOS; MSVC or MinGW-w64
  on Windows (see [Windows 11, with vcpkg](#windows-11-with-vcpkg)).
- **Boost** — inherited from the engine, which lens builds as a subproject.
  See [`../unify/README.md`](../unify/README.md). On Windows this comes from
  vcpkg: the one in `../vcpkg` beside the checkout, or the one `VCPKG_ROOT`
  names.
- **bash** — for the golden-screen and layering harnesses. CMake skips
  those tests with a warning if it is missing; the C++ tests still run. Git
  Bash counts.
- **Network access at configure time**, once, to fetch FTXUI — unless you
  build with `-DLENS_BUILD_TERM=OFF` (see below).

## Building

```sh
cmake -S lens -B build/lens -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/lens --parallel
ctest --test-dir build/lens --output-on-failure
```

lens builds the engine as a subproject, so this one command builds both and
`ctest` runs both suites. There is no top-level CMake file in this
repository; each module builds on its own, the way `unify/` does.

### macOS, by hand

CI does not run on macOS by itself (since 2026-12-29: too slow and too
expensive), so run this on a Mac from time to time, from the repository root:

```sh
brew install boost readline

# The whole suite, engine included, then leaks(1) over the scripted sessions
cmake -S lens -B build/lens -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/lens --parallel 3
ctest --test-dir build/lens --output-on-failure
bash lens/test/check-scripted-leaks.sh build/lens/unify-lens lens/test/screens

# The whole suite again under ASan and UBSan
cmake -S lens -B build/lens-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DUNIFY_SANITIZE=address,undefined
cmake --build build/lens-asan --parallel 3
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
    ctest --test-dir build/lens-asan --output-on-failure
```

These are the steps of the `lens-macos` and `lens-sanitize-macos` jobs,
which are still in `.github/workflows/unify-ci.yml`: start "Unify CI" by hand
with the `macos` box ticked to run them on GitHub.

### Windows 11, with vcpkg

CI's `windows-msvc` job builds and runs the whole suite this way, from Git
Bash, on every push (`.github/workflows/unify-ci.yml`).

Boost comes from vcpkg, and lens looks for it in `../vcpkg`, beside the
checkout — so from the repository root, once:

```sh
git clone https://github.com/microsoft/vcpkg ../vcpkg
../vcpkg/bootstrap-vcpkg.bat
../vcpkg/vcpkg install --triplet x64-windows \
    boost-spirit boost-thread boost-filesystem boost-asio
```

and then, as on any platform:

```sh
cmake -S lens -B build/lens
cmake --build build/lens --config RelWithDebInfo --parallel
ctest --test-dir build/lens -C RelWithDebInfo --output-on-failure
```

A vcpkg elsewhere is found through `VCPKG_ROOT` (`export
VCPKG_ROOT="C:/path/to/vcpkg"`, or set it in Windows' environment), which
wins over `../vcpkg`; `-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake`
wins over both. The configure output says which one it used: `Using vcpkg
from …`. (The vcpkg that ships inside Visual Studio only does manifest mode,
so it cannot `install` the ports above; Developer Command Prompts point
`VCPKG_ROOT` at it, so unset it there.) `CMAKE_BUILD_TYPE` does nothing
here: the Visual Studio generator is multi-config, so the configuration is
chosen by `--config` and `-C`. `boost-asio` is for the remote session (G7).

**A build directory configured without Boost keeps failing after Boost is
installed.** CMake reads the toolchain file only on the first configure of a
directory, so delete it (`rm -rf build/lens`) and configure again.

This works from Git Bash, PowerShell or `cmd`; only the quoting changes. In
Git Bash a Windows-style `VCPKG_ROOT` (`C:\vcpkg`) is fine — CMake accepts
mixed separators — but quote the variable, because a path containing
`Program Files` will otherwise split.

If you pass `-DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/…"` yourself, check
`VCPKG_ROOT` is actually set *in the shell you are using*: a Windows
environment variable does not necessarily reach Git Bash, and if it is empty
the argument becomes `/scripts/buildsystems/vcpkg.cmake`, which Git Bash
rewrites to the Git installation prefix. The error then names a path under
`…/Programs/Git/scripts/…` and says nothing about the variable being unset.
A Windows path with forward slashes sidesteps the translation entirely.

vcpkg's Boost is modular, so if a header turns up missing, install the
matching `boost-<lib>` port rather than reaching for anything larger. The
sledgehammer, `vcpkg install boost`, works and takes a long time.

CMake's warning about policy `CMP0167` ("The FindBoost module is removed")
is harmless: it is addressed to this project's developers, and vcpkg's
Boost is found either way.

Three things specific to this codebase on Windows:

- **Visual Studio installed without its C++ half.** VS 2026 can be present
  and still have no `cl`, no `nmake` and no `vcvarsall.bat` — they all come
  from the *Desktop development with C++* workload, which an upgrade from an
  earlier VS does not necessarily carry over. The symptoms name none of
  this: vcpkg says "Unable to find a valid Visual Studio instance", and
  CMake silently falls back to the NMake generator and then reports that
  `nmake` does not exist. Check with
  `vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`;
  an empty answer means the workload is missing. Note that `which cl` in Git
  Bash proves nothing — `cl` is only ever on PATH inside a Developer Command
  Prompt.

  **Delete the build directory after fixing it.** CMake caches the generator
  and the toolchain file, so a directory configured during the broken state
  keeps failing the same way and the fix appears not to work.

- **`UNIFY_BUILD_XDEBUG` already defaults to `OFF`** off UNIX. The xdebug TCP
  backend has a POSIX `::access()` call, so it is excluded rather than
  patched. Nothing else in the engine needs it.
- **`/utf-8` and `/bigobj` are set for you.** Both CMakeLists pass them
  under MSVC, so neither is something you need to remember. `/utf-8` because
  the sources and their literals are UTF-8 and MSVC otherwise reads them in
  the system codepage — which turns a box-drawing character constant into
  `error C2015: too many characters in constant` and silently corrupts
  non-ASCII string literals that *do* compile. `/bigobj` because Boost.Spirit
  Qi generates enough template instantiations to exceed MSVC's default
  per-object section limit (`C1128`).

- **vcpkg's Boost is modular, and a missing port looks like a broken
  source file.** `boost-format` is only needed for the xdebug backend, which
  is off by default away from UNIX. If a `boost/*.hpp` genuinely cannot be
  found, install the matching `boost-<lib>` port rather than assuming the
  include is wrong — but check first that the include is not simply
  unnecessary, which is what two of them turned out to be.

The engine builds on its own the same way, if that is all you want:
`cmake -S unify -B build/unify`.

#### MSYS2, if you would rather have GCC

Git Bash ships no compiler — it is a cut-down MSYS2 with no `pacman` — so a
GCC build means installing MSYS2 separately and using **its** MINGW64 shell:

```sh
pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake \
                   mingw-w64-x86_64-boost

cmake -S lens -B build/lens -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/lens --parallel
```

No vcpkg, no `/bigobj` question, and a `bash` the test harnesses can use.

#### Running it, which is the part that will not work under Git Bash

Building from Git Bash is fine. *Running* `unify-lens` there is not, and this
was known in advance — [`ARCHITECTURE.md`](../plans/todo/lens/ARCHITECTURE.md)
§6.3: mintty is a pty front end, not a Win32 console, so a native console
application gets no console handle. lens detects that and prints one line
naming the problem and the way round it, rather than drawing a broken screen:

```
unify-lens: no terminal to draw on (Git Bash's mintty is not one) -- run `winpty unify-lens`, or `unify-run -i` for the plain REPL
```

**Windows Terminal, PowerShell and `cmd` are the supported path.** Under Git
Bash, use `winpty unify-lens`, or `unify-run -i` for the plain REPL, or
`--script` for anything headless — or open Git Bash as a Windows Terminal
profile, where it runs in a real console and lens works as anywhere else.

The detection is `GetConsoleMode` on both standard handles, which succeeds
only on a real console — including the hidden one `winpty` runs a program
in. (It was `_isatty` until gate G8, which says yes to any character device:
`unify-lens < /dev/null` from Git Bash got past it.) `lens-no-console` pins
the line; `lens-conpty` runs lens on a pseudo console, the API Windows
Terminal hosts shells through, and requires the screen it draws to be the
golden.

### Colour

Three tiers — truecolour, 256 colours, and monochrome (bold, reverse and
underline only) — chosen from `COLORTERM` and `TERM`, or, on a Windows
console, truecolour, since neither variable is set there. `NO_COLOR` forces
monochrome; `--color=truecolor|256|mono|auto` chooses outright, and
`--no-color` is `--color=mono`. Nothing lens shows depends on colour alone,
and every golden screen checks that: the runner passes `--check-monochrome`,
which fails a run if any frame on the way has a cell whose meaning only its
hue carries.

### FTXUI, and doing without it

The terminal backend uses [FTXUI](https://github.com/ArthurSonzogni/FTXUI),
pinned to `v7.0.3` and fetched by `FetchContent` at configure time. It is
used for three things — a screen buffer, an input decoder and a resize
signal — and deliberately not for a fourth: **its layout engine is not
used**, because lens owns tiling itself (`src/layout/`). That is roughly a
tenth of FTXUI's surface, and the tenth least likely to move under us.

FTXUI appears in exactly one file, `src/term/ftxui-terminal.cpp`, behind
`ITerminal`. A test greps for that (gate G1.5), so replacing it — with
hand-rolled ANSI, or with anything else — is a change to one file and no
caller.

```sh
cmake -S lens -B build/lens -DLENS_BUILD_TERM=OFF
```

builds everything above the terminal seam and runs every gate except the
ones that need a screen. This is not a courtesy: the tiling solver, the
command table, the help generation and all thirteen golden screens are
provable without a terminal, and making them depend on a git fetch would
couple the testable parts of lens to the one part that is not.

## Running

```sh
unify-lens [options]
  --layout NAME         start in a named layout: browse, run, debug, full
  --geometry COLSxROWS  force geometry; required with --script
  --script FILE         replay a key script, dump the screen, exit
  --session             start a Unify engine (default interactively)
  --connect HOST:PORT   use the engine unify-lensd serves there instead
  --token-file FILE     the daemon's token (or $UNIFY_LENSD_TOKEN)
  --welcome             open help at startup (default interactively)
  --history FILE        keep transcript history in FILE
  --no-session / --no-welcome / --no-history
  -h, --help            show this text
```

Below **80×24** lens exits with a message rather than rendering something
illegible.

### Rebinding keys: `lens.toml`

Any key — lens's own, a panel's, a module's — can be rebound in
`$XDG_CONFIG_HOME/unify/lens.toml` (`~/.config/unify/lens.toml` when that is
not set; `%APPDATA%\unify\lens.toml` on Windows), or in the file named with
`--config FILE`:

```toml
# a comment
[keys]
"C-c t" = "window.split-rows"   # this key now runs that command
F6 = "view.catalogue"
"F2" = ""                       # and F2 does nothing
```

Keys are spelled as help and the hint line print them; values are command
names, as `M-x` lists them. A binding replaces what the key ran before. A
mistake costs only its own line: lens starts, and the status line names the
file and the line. Under `--script` no file is read unless `--config` names
one, so a golden screen never depends on yours; `--no-config` reads none.
`F1` → `keys` → `config` has the same in lens.

### The Borland keys

`profile = "borland"` before any table in `lens.toml`, or `--profile borland`,
starts from Turbo Pascal's window keys instead of the usual ones:

| Key | Does | | Key | Does |
| --- | --- | --- | --- | --- |
| `F5` | zoom the tile, and back | | `C-F9` | run the line |
| `F6` / `S-F6` | next / previous tile | | `S-F9` | run the golden tests |
| `M-F3` | close the tile | | `S-F1` | every command (`M-x` otherwise) |
| `M-1` … `M-9` | the tile with that number | | `M-x` | leave lens |

and, in the Source panel, its editor's:

| Key | Does | | Key | Does |
| --- | --- | --- | --- | --- |
| `C-k b` / `C-k k` | mark the block's beginning / end | | `C-q f` / `C-l` | find / find again |
| `C-k t` | mark the word | | `C-q a` | replace, in the block or everywhere |
| `C-k c` / `C-k v` | copy / move the block to the cursor | | `C-y` / `C-t` | delete the line / the word |
| `C-k y` / `C-k h` | delete / hide the block | | `C-q y` | delete to the end of the line |
| `C-k w` / `C-k r` | write the block to a file / read a file in | | `C-n` / `C-u` | insert a line / put back what was deleted |

`C-k C-b` is `C-k b`. All of these are commands in the Edit, Block and Search menus, so without
the profile they are there too, and `[keys]` can bind them. `C-x` still begins
the split keys and `C-x C-z`, so WordStar's cursor diamond is not there: use
the arrows.

It is a switch, not an addition: `C-x 0`, `C-x o` and `C-x C-c` do nothing
under it, and the menus, the hint line, the messages and the help all name
the keys in effect. `[keys]` still wins over the profile, and `--profile`
over the file. `src/modreg/profile.cpp` is the whole table.

Terminals keep some of these for themselves -- Alt and a digit is often their
tab switch. Alt-F3 needs `cmake/patch-ftxui.cmake`, applied to the fetched
FTXUI at configure time, which says why.

### The engine in another process

`unify-lensd` serves one engine on a socket, and `unify-lens --connect`
uses it instead of starting its own:

```sh
unify-lensd                              # listens on 127.0.0.1:7411
unify-lens --connect 127.0.0.1:7411
```

Everything looks and behaves the same; the status line ends in
`remote:127.0.0.1` rather than `local`. Paths you give, an image or a
journal, are the daemon's, relative to the directory it was started in,
and the Image panel says so. The world is the daemon's too: quitting lens
leaves it there for the next `unify-lens --connect`. Stop the daemon with
Ctrl-C.

If the daemon cannot be reached, the status line says **degraded** and
lens goes on; what you ask meanwhile is sent when it is back. A daemon
that was restarted is a new engine: lens ends the query that was running,
shows the new world, and offers to recover the old one from its journal.
F1 while degraded, or the help topic *A remote engine*, says more.

The daemon listens on loopback unless told otherwise. Any other address
needs a token -- the first line of a file given to both programs with
`--token-file`, or `UNIFY_LENSD_TOKEN` -- and even then nothing is
encrypted: TLS is not implemented. For an engine on another machine,
tunnel to it: `ssh -N -L 7411:127.0.0.1:7411 HOST`, then connect to
`127.0.0.1:7411` here.

### The transcript

Type a goal and press Enter to solve it, or a definition (a line ending in
`;` or containing `{`) to add it to the world. `unify-run`'s `? goal;`
shorthand works too.

| Key | |
| --- | --- |
| `Up` / `Down` | walk through earlier input, into the prompt |
| `PageUp` / `PageDown` | put the cursor on an earlier input line |
| `F5` | run the line under the cursor again, exactly as it was submitted |
| `C-c`, `C-g` | stop the running query |
| `F1` | help on the builtin or reserved word under the cursor |
| `M-x transcript.write-file` | save the transcript as plain text |
| `M-x query.more` | the next batch of solutions |

Solutions arrive a batch at a time, so a goal with ten thousand answers does
not freeze the screen. Stopping a query lets go of it at once, and the engine
stops it at its next step, even a goal that would never find an answer. (An
engine that cannot would say `cancel detaches only` on the status line.)

History lives in `$HOME/.unify_history`, the same file in the same format as
`unify-run -i`'s, so `Up` recalls what you typed last time in either
program. Under `--script` no history file is read or written unless
`--history` names one.

### The menus

`F10` lights the bar, and Alt with a heading's first letter opens it. **File**
is what goes in and out: rules, images, files, Quit. **Edit**,
**Block** and **Search** work on the text in Source. **View** brings any panel
on screen, **Run** redefines, runs a line and asks for more, **Debug** steps,
**Window** arranges the tiles. `M-x` still lists everything.

### The catalogue

Every predicate in the world, grouped by where it came from: what you typed
(`<transcript>`), each module file, `asserted`, and two collapsed stubs,
`synthesized` (the helpers `for`, `foreach` and `if` become) and `builtins`.
Type to filter by name; `Esc` clears it. Moving through the list shows each
predicate's definition in the Source tile, as you typed it. `Enter` takes the
keyboard there to edit it, and `Esc` in Source brings it back to the list.
The list refreshes by itself whenever the world changes.

An edit you have not sent is never replaced without asking: moving on leaves
it on show, and `Enter` on another predicate asks whether to drop it.

**New rule**, **Rename rule** and **Delete rule** are in the File menu, and in
the list's own menu: `S-F10` on a rule, or `C-x m` where the terminal keeps
`S-F10` for itself. In the list `Insert` begins a rule and `Delete` deletes
the selected one, after asking. A rename changes the rule's calls to itself;
other rules that call the old name are listed in the transcript and not
changed. `C-x C-z` takes back either in one step. If you change the name in
Source instead, `F3` asks whether to rename the rule or add a second one.

In Source you can edit the definition in place and press `F3` to redefine
it: the predicate's old clauses are replaced, the transcript says
`colour/1 replaced (1 clause)`, and an edit that does not parse changes
nothing. Up from the first line reaches the policy selector (replace,
append, fail); `F1` there explains them. The editor keeps an undo history
of the text (`C-z` undoes a burst of typing, `M-z` redoes) and a kill ring
(`C-k` kills to the end of the line, `C-y` yanks); `C-Left`/`C-Right` move
by word, `C-Up`/`C-Down` by paragraph.

`C-x C-z` undoes the last `F3` in the **world** -- as does `C-z` anywhere
but the Source panel: the old clauses come back in
their old order and to their old module, and a predicate the edit added
goes away. A hundred are kept. A change that cannot be taken back -- its
text ran a query, a query has asserted or retracted since, the predicate
was typed again at the prompt -- is marked when it happens, and `C-z`
stops there and says why.

### Solutions, the Inspector and Diagnostics

The query you ran last is also shown as a **table**, one row per solution,
in the Solutions tile. `Down` on the last row asks for the next batch, once
however long you hold it; the bottom line says whether more are coming.
`Enter` opens the selected solution in the **Inspector**, as a tree:
`Right` opens a node, `Left` closes it, and a node marked `…` was cut short
by the engine and is fetched when you open it, never by running the goal
again.

**Diagnostics** lists every error the engine has reported; `Enter` sends the
**Source** tile to the file, line and column. For now Source shows that one
line and a caret, which is all an error report carries.

`M-x view.solutions`, `view.inspector` and `view.diagnostics` bring any of
them on screen in a layout that lacks it.

### `--script`

Not only a test hook. It makes any lens bug reproducible by a file, which
matters more than usual for a program whose bugs are otherwise reported as
"the screen looked wrong":

```sh
$ cat > repro.keys <<'EOF'
C-x 3        # split side by side
C-x 2        # split the new tile above/below
resize 80x24 # watch it degrade
EOF
$ unify-lens --geometry 120x40 --layout browse --script repro.keys
```

One step per line, spelled exactly as the keymap spells it; `#` comments and
blank lines are ignored; `type <text>` types literal text and
`resize COLSxROWS` is a step too. The final screen goes to stdout.

### `--spec`, test cases written in Unify

```
unify-lens --spec lens/test/spec/interaction.ufy
```

lens is the front end for a logic engine and ships with one linked in, so a
test case — a key sequence and what must hold after each step — is stated in
the language the product exists to run:

```prolog
case( reversal, "reversing direction takes effect on the first press" );

press(  reversal, 1, "F1" );
expect( reversal, 1, panel, "Help" );

press(  reversal, 2, "Down", 25 );
expect( reversal, 2, visible );

press(  reversal, 3, "Up" );
expect( reversal, 3, moved, cursor, up, 1 );
expect( reversal, 3, moved, row, up, 1 );
```

The runner loads the file into the engine, queries for every case, replays
each against the real model, and checks what it observes. The vocabulary is
in `lens/test/spec/interaction.ufy`, which is also the suite; the reasoning
behind it — including why the facts are flat rather than one nested term per
case — is in `src/app/spec.hpp`.

Exit codes: `0` all passed, `1` a case failed, `2` the spec could not run at
all (unreadable, unparsable, or stating no cases — a suite that silently runs
nothing is worse than one that is red).

If you hit a bug in lens, this is the shortest way to hand it over: write the
keys and what you expected, send the file.

### `--trace`, for interaction bugs

The screen dump records characters, not attributes — so a selection that
moves changes nothing you can see in it. `--trace` prints what a user
perceives after *every* step instead of the final frame:

```sh
$ unify-lens --geometry 80x24 --script repro.keys --trace=model
Down           focus=Help line=15 top=13 row=2 rows=3 of=20 tiles=5
Up             focus=Help line=14 top=13 row=1 rows=3 of=20 tiles=5
```

`line` is the selection, `top` the first line shown, `row` where the
highlight lands. A key that should move the selection and leaves `row` and
`top` both unchanged is a key that did nothing. `--trace=screen` prints the
whole grid per step when you need the film rather than the summary.

## Tests

| Suite | What it covers |
| --- | --- |
| `lens-layout` | The tiling tree and the geometry solver, including a seeded property test that asserts the coverage invariant cell by cell over random layouts at five geometries. |
| `lens-modreg` | The command table, keymaps, and the help surfaces generated from them. |
| `lens-grid` | The character grid: UTF-8, display width, clipping, boxes. |
| `lens-shell` | `fold`, the Help panel and the `M-x` palette: contextual help, no dead links, palette modality and filtering. |
| `lens-interaction` | What happens *between* frames: that a keystroke visibly does something, that scrolling is minimal, that a modal panel gives focus back — plus a seeded random walk asserting those invariants after every key. See the file's comment for why the other two categories cannot see these bugs. |
| `lens-browser` | Gate G3 on the model: the catalogue grouped by provenance with counted stubs, `source` for exactly the selected key, refresh on `WorldChanged` without polling, the filter's frame budget over 5,000 keys, in-place editing, F3 under the selected policy, and the policies' help. |
| `lens-inspect` | Gate G5 on the model, from hand-built session events: the Solutions table and its single outstanding `demand`, the Inspector's tree and cut marks, `inspect` asked once and grafted only where asked, Diagnostics to Source, and their help pages. |
| `lens-session` | The transcript and the results panels against a **real engine**, asserted on the model: a 10,000-solution goal delivers one batch and leaves the keyboard serviced, `cancel` reaches `Aborted` and stops even a goal that finds nothing (engine item E8), every builtin the engine reports has a help topic, an 11-deep term is opened to the bottom through `inspect`, and the engine never holds more than one retained query. |
| `lens-pty-interaction` | The real `unify-lens` binary on a real pseudo-terminal: that a keystroke produces a frame *without* a second keystroke, and that `C-x C-c` leaves cleanly. The only test that exercises `src/term/`; POSIX only, skipped where no pty can be opened. Also drives `unify-run -i` there, to check the two front ends share one history file both ways — those cases skip, saying why, when `unify-run` was built without readline. |
| `lens-history` | That the shipped binary reads and writes a history file, and that `--script` leaves `$HOME` alone. |
| `lens-transcript-write` | `M-x transcript.write-file` end to end, with a real engine, into a path with a space in it. |
| `lens-help-extract` | That the build-time extractor of builtin and keyword help still *refuses* a language document it can no longer read, rather than quietly emitting fewer topics. |
| `lens-spec` | The interaction cases lens states in Unify — `test/spec/interaction.ufy`, run through the shipped binary's `--spec`. |
| `lens-spec-runner` | That `--spec` still fails when it should: one fixture per way a spec can be wrong (a false expectation, a misspelled one, an orphan id, no cases, a parse error, keys that are not keys). |
| `lens-screen-*` | Twenty-five golden screens: four stock layouts at 120×40 and 80×24, plus tiling gestures, maximise, a resize round trip, an unfinished chord, help and the welcome page at both geometries, the palette open and filtered, the menu bar, and three transcripts against a real engine. |
| `lens-too-small` | That lens refuses below 80×24 — and renders at exactly 80×24, so the gate is not an off-by-one. |
| `lens-resize-roundtrip` | That shrinking to 80×24 and back restores the screen *exactly*, not merely to something valid. |
| `lens-layering` | That FTXUI stays inside `src/term/`, and that `model/`, `panels/` and `modules/` include no engine header and no header for I/O or waiting. |
| `lens-module` | Gate G9.3 over every module linked in: `view` a function of the model, `fold` deterministic and quick. And a probe module lens has never heard of, getting everything G9.2 lists. |
| `lens-config` | `lens.toml` through the real binary: a rebinding, an unbinding, the hint line following it, and every mistake named with its line. |
| `lens-test-runner*` | The test-runner module (gate G9), from its own directory: what it gets through the interface, its goldens over a fixture corpus, and a run over the real corpus with nothing failing. |

Regenerate the golden screens after a deliberate change:

```sh
UNIFY_UPDATE_GOLDEN=1 ctest --test-dir build/lens -R lens-screen
```

Same convention as the engine's golden tests, deliberately: a CI log reads
the same way whichever suite produced it.

**What the goldens are for, and what they are not for.** They check that a
panel renders, that the stock layouts are what they claim to be, and that
80×24 degrades rather than clips. They are *not* the oracle for behaviour —
that lives in the model tests, so a cosmetic change does not force a dozen
re-recordings.

## Structure

```
src/
  app/      composition root: argv, the model, the loop
  model/    Model, Event, the cell grid, view, the module interface  -- pure
  panels/   the nine panels lens ships, each a module  -- pure
  modules/  modules added since, one directory each  -- pure
  modreg/   command table, keymaps, generated help  -- pure
  layout/   tiling tree and geometry solver  -- pure
  term/     FTXUI, and nothing else in the tree sees it
```

The dependency rule is one arrow: `app → panels → model`, and `app → term`.
`model/` and `panels/` see the session boundary types and their own types
and nothing else — no engine header, no Boost, no FTXUI. `layout/` and
`modreg/` are held to the stricter rule of no dependencies at all.

This is what makes both the golden-screen harness and the framework swap
possible, and it is checked mechanically by `test/check-layering.sh` rather
than by convention.

### Adding a module

Everything a tile shows is a module (`src/model/module.hpp`), the panels lens
ships included. A module gets commands — and through them menu entries,
`M-x` and hint-line keys —, default key bindings, help topics, tiles and every
session event, and owes help text for each command and purity: `view`
performs no I/O, `fold` does not block. Adding one changes no existing source
file:

1. A directory, `src/modules/<name>/`, with the module's sources. One of them
   ends in `LENS_MODULE( TheModule );`.
2. In it, a `CMakeLists.txt` calling `lens_module( <target> <sources>... )` —
   and, if it has golden screens, `add_test` lines using
   `${LENS_SCREEN_RUNNER}` as the others do.
3. One line in `lens/CMakeLists.txt`, under "The modules, one line each":
   `add_subdirectory(src/modules/<name>)`.

Its state lives in the Model, not the module (`makeState()`,
`Model::moduleState()`), so `view` stays a function of the model. It performs
no I/O itself: it returns a `file.read` or `file.list` request with its id in
`CommandRequest::module`, the app performs it, and the answer comes back to
`Module::onLocalAnswer()` — the same interactively and under `--script`. Its
commands can be rebound in `lens.toml` like any other.
`lens-module` holds every linked module to the conformance test, and the
layering gate holds `src/modules/` to `model/`'s rules — no engine header,
no Boost, no FTXUI, and no header for I/O or waiting.

## Status

*Last updated 2026-12-06.*

Gate **G0** (the session boundary) is closed; see
[`../plans/todo/lens/ACCEPTANCE.md`](../plans/todo/lens/ACCEPTANCE.md), and
[`../plans/todo/lens/HANDOFF.md`](../plans/todo/lens/HANDOFF.md) §0 for the
fuller picture.
Gate **G1** (the shell) is closed: tiling, the four stock layouts,
degradation, `--script`, the command table, the generated help surfaces, the
Help panel `F1` opens and the `M-x` command palette.

Gate **G2** (the transcript) is closed: define a fact, ask a question, see
the binding, against a real engine; parse errors and program output in the
transcript rather than on lens's streams; `F5` re-run of a past line;
cancel; one history file shared with `unify-run -i`; the transcript written
to a file; ten thousand solutions without a frozen screen; and `F1` on a
builtin opening the language documents' own words about it.

Since 2026-09-08 a binding arrives as a **term tree** rather than as text —
`point( 1, 2 )` is a compound with two integers, not nine characters —
because engine item E7 landed. A value the engine had to cut to fit the
budget says so, and a truncated compound is rendered as `point( … )` rather
than as the different term `point`.

Gate **G5** (Inspect) is closed: the Solutions table and its demand, the
Inspector's term tree with cut nodes fetched through `inspect`, and
Diagnostics navigating the Source tile. lens now retains only the query it
is showing, and releases each one it stops showing.

Gate **G3** (the browser) is mostly done: the catalogue, definitions into
Source as typed, editing them and redefining with `F3`, refresh on every
world change, and a filter that stays inside a frame over five thousand
keys, world undo, and the editor's text undo and kill ring. The editor's
width handling and completion are still to come; the growth bounds are agreed and their gate deferred (ACCEPTANCE.md
G3.7).

Gates **G4** (the image), **G6** (debugging), **G7** (remote: the engine
in another process, `unify-lensd`), **G8** (Linux, macOS and Windows, with
lens under the sanitizers) and **G9** (extension) are closed. G9's proof is
the test-runner module, `src/modules/test-runner/`: a panel that replays
lens's golden screens inside lens, added as one directory and one line in
`lens/CMakeLists.txt` — see "Adding a module" above. Every gate is closed
but G3.7.

On a fresh start lens opens the **first-steps** help page in the main working
area — the keys that matter, and a worked example to type. `C-x 0` dismisses
it and hands the tile back to whatever it was showing; `--no-welcome` starts
without it.

**Some panels do not exist yet.** What those tiles show is placeholder
text naming what each will show and which gate brings it. That is
deliberate: the shell is gated before the panels so that no panel has to
invent a window manager, and so help exists before there is anything to
explain.
