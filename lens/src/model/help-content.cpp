/**
 * @file help-content.cpp
 */

#include "help-content.hpp"
#include "../modreg/help.hpp"

#include <sstream>

namespace lens {

namespace {

void add( std::vector<HelpTopic>& topics, const char* id, const char* title,
          const std::vector<std::string>& lines )
{
    HelpTopic topic;
    topic.id = id;
    topic.title = title;
    topic.lines = lines;
    topics.push_back( topic );
}

} // namespace

HelpBook::HelpBook( const CommandTable& commands, const Keymap& keymap )
{
    addBuiltinTopics();
    addGeneratedTopics( commands, keymap );
    addLanguageTopics();
}


void HelpBook::addLanguageTopics()
{
    /*
     * Generated at build time by tools/help-extract.cpp from unify/SPEC.md
     * and unify/LANGUAGE.md. Not written here: see that file for why lens
     * extracts the language reference rather than restating it.
     */
    static const std::vector<HelpTopic> kLanguage = {
#include "language-help.inc"
    };
    m_topics.insert( m_topics.end(), kLanguage.begin(), kLanguage.end() );
}


void HelpBook::addBuiltinTopics()
{
    add( m_topics, "first-steps", "First steps", {
        "unify-lens -- a place to keep a Unify world open and work inside it.",
        "",
        "THE KEYS THAT MATTER",
        "",
        "  F1          help on whatever has focus. You are here.",
        "  F10         the menu bar.  M-<letter> opens one menu.",
        "  M-x         every command there is, searchable.",
        "",
        "  Tab         move to the next tile     S-Tab   the previous one",
        "  C-x 0       close this tile           C-x 1   make it the only one",
        "  C-x 2       split it top/bottom       C-x 3   split it left/right",
        "",
        "  C-x C-c     leave lens.",
        "",
        "TRY SOMETHING",
        "",
        "Move to the Transcript with Tab, and type at the ?- prompt:",
        "",
        "    colour( red );        define a fact  (note the semicolon)",
        "    colour( $x )          ask a question -- $x is a variable",
        "",
        "The answer appears under what you typed. Up and Down walk back",
        "through what you have typed before.",
        "",
        "WHERE TO GO NEXT",
        "",
        "  [[tutorial]]         a first session, step by step",
        "  [[tiling]]           the windows: splitting, closing, folding",
        "  [[keys]]             every command and its key",
        "  [[panels]]           what each kind of tile shows",
        "",
        "Close this tile with C-x 0 when you are done with it. F1 brings it",
        "back.",
    } );

    add( m_topics, "tutorial", "A first session", {
        "Five minutes, from an empty world to a question answered.",
        "",
        "1. FIND THE PROMPT",
        "",
        "   Press Tab until the Transcript tile has the highlighted border.",
        "   It shows `?-` and a cursor.",
        "",
        "2. TEACH IT SOMETHING",
        "",
        "   Type, pressing Enter after each line:",
        "",
        "       colour( red );",
        "       colour( green );",
        "",
        "   Each line ends in a semicolon, which is how Unify knows you are",
        "   stating a fact rather than asking a question. lens answers",
        "   `-- defined colour/1`: one predicate named colour, taking one",
        "   argument.",
        "",
        "3. ASK A QUESTION",
        "",
        "       colour( $x )",
        "",
        "   No semicolon this time. `$x` is a variable, so this asks: what",
        "   are the colours? You get both answers and a count:",
        "",
        "       $x = red",
        "       $x = green",
        "       -- 2 solutions",
        "",
        "4. ASK A NARROWER ONE",
        "",
        "       colour( blue )",
        "",
        "   No variable, so this is a yes/no question -- and the answer is",
        "   `-- no solutions`, because nothing said blue was a colour.",
        "",
        "5. WRITE A RULE",
        "",
        "       warm( $c ) { colour( $c ); $c = red; }",
        "",
        "   A rule holds when everything inside the braces holds. Ask",
        "   `warm( $c )` and you get red alone.",
        "",
        "That is the whole idea: state facts, write rules over them, ask",
        "questions. The language itself is documented in unify/LANGUAGE.md.",
        "",
        "See [[first-steps]] for the keys, [[panels]] for what else is on",
        "screen.",
    } );

    add( m_topics, "getting-started", "Getting started", {
        "unify-lens is a text-mode environment for Unify: a place to keep a",
        "world open and work inside it, rather than a program you invoke.",
        "",
        "Everything on screen is a tile. There are no overlapping windows and",
        "no floating palettes; even dialogs are tiles, which is why they can",
        "never land off-screen or clip at 80x24. The one exception is the",
        "menu bar's drop-downs, which open over the tiles and close again.",
        "",
        "  F1     help on whatever has focus -- you are here",
        "  F10    the menu bar  (Left/Right, Enter, Esc; or M-<letter>)",
        "  M-x    every command, with its description and binding",
        "  C-x 0  close this tile",
        "",
        "See [[first-steps]] for the keys worth knowing on day one,",
        "[[tutorial]] for a guided first session, [[tiling]] for the window",
        "manager, [[keys]] for every binding, [[panels]] for what each",
        "tile shows, and [[platform]] for terminals, Windows and colour.",
    } );

    add( m_topics, "tiling", "Tiles and splits", {
        "A binary tree of splits with fractional weights: non-overlapping,",
        "resizable, and always covering the tile area exactly.",
        "",
        "  C-x 2   split above/below",
        "  C-x 3   split side by side",
        "  C-x 0   close the focused tile",
        "  C-x 1   maximise -- discards the others, like Emacs",
        "  Tab     next tile        S-Tab  previous tile",
        "  C-x o   next tile, also from the Source editor, where Tab",
        "          completes a name",
        "",
        "Tiles and buffers are decoupled: any panel can be shown in any tile,",
        "and the same buffer can be open in two tiles at once.",
        "",
        "When the terminal is too small to hold every tile at a readable",
        "size, the least recently focused ones fold into one-line stubs",
        "rather than being drawn too small to read. The tile you are working",
        "in is the last to fold. Nothing is lost: growing the terminal back",
        "restores exactly the arrangement you had, because folding is a",
        "property of how the screen was solved and never of the layout",
        "itself.",
        "",
        "Below 80x24 lens stops rather than drawing something illegible.",
        "",
        "See [[keys]] and [[getting-started]].",
    } );

    add( m_topics, "panels", "The panels", {
        "Each tile shows a panel. None of them is privileged in the code --",
        "the shell knows about tiles, not about what is in them.",
        "",
        "  Transcript    the REPL: goals, results, program output",
        "  Catalogue     module -> (name, arity) -> clause count",
        "  Source        the selected definition",
        "  Diagnostics   parse and runtime errors, navigable to source",
        "  Solutions     the current query's bindings, one row per solution",
        "  Inspector     one binding as an expandable term tree",
        "  Trace         goal stack, breakpoints, step controls",
        "  Image         the current image, and save/load/insert",
        "  Queries       every query in flight or retained",
        "  Help          this",
        "",
        "Some are still to come; a tile showing placeholder text says",
        "which gate brings it. See [[transcript]] for the one you type into,",
        "[[catalogue]], [[solutions]], [[inspector]], [[diagnostics]],",
        "[[source]], [[image]], [[debugging]], and",
        "[[getting-started]].",
    } );

    add( m_topics, "debugging", "Debugging", {
        "Why does it do that? Halt a query where it calls a predicate, look",
        "at the goals it is in the middle of, and go on a step at a time.",
        "The Trace panel shows it; the debug layout (--layout debug) puts it",
        "beside Source, the Inspector and the transcript.",
        "",
        "Breakpoints. M-x debug.breakpoint, or b in the Trace panel, asks",
        "for a predicate as name/arity -- offering the one under the cursor,",
        "in Source, or chosen in the Catalogue -- and sets a breakpoint on",
        "it, or clears the one there is. Any query started after that halts",
        "when it CALLS the predicate (not when it backtracks into it). The",
        "panel lists them; d or Delete on one clears it.",
        "",
        "A halt. The transcript says where, and the Trace panel shows the",
        "goal stack, innermost first, each goal with what is bound in it",
        "and where it is written. Source shows the definition the halted",
        "goal is in, its line marked with \xe2\x96\xb6. Enter on another frame shows",
        "where that one is written.",
        "",
        "  F7   Step       go on one step -- into the goal -- and halt",
        "  F8   Step over  go on to the next step no deeper than this one",
        "  F4   Continue   run on; halt again only at a breakpoint",
        "  C-c             stop the query altogether",
        "",
        "These keys are on the hint line only while a query is halted.",
        "Only the halted query waits: other queries, definitions, listing",
        "and save go on. Loading an image ends it -- the world it ran in is",
        "gone -- and the transcript says \"aborted\".",
        "",
        "Tracing. F9 runs the line at the prompt as F5 does, but with every",
        "step reported in the Trace panel, as a tracer prints it: call, exit,",
        "redo and fail, indented by depth. It is read a batch at a time --",
        "Down past the end of the trace asks for the next -- and the query",
        "waits for you in between, so a runaway recursion fills nothing but",
        "what you read. Its solutions come once its trace has been read. The",
        "panel keeps the last 2000 steps and says how many it let go.",
        "",
        "What a trace shows is what the program wrote: a goal inside an",
        "if, a loop or a findall is reported, the clauses the engine made of",
        "them are not, and a findall's own subgoal is one step. A comparison",
        "or arithmetic goal ($x > 1) is not reported: it has no name.",
        "",
        "One query at a time. Running another line moves the panel to it,",
        "and a query left halted or half-read is cancelled -- nobody could",
        "step it any more.",
        "",
        "When it is unavailable. The engine decides whether it can debug,",
        "and says so when lens starts. One whose describe() reports",
        "debug: false gets a Trace panel that says \"unavailable\" and why; F9 and",
        "the breakpoint command are greyed, and a core that refuses a debug",
        "command anyway is answered in the status line, never with a crash.",
        "Lens started with --no-session has no engine to debug at all.",
        "",
        "See [[panels]], [[transcript]] and [[source]].",
    } );

    add( m_topics, "transcript", "The transcript", {
        "The REPL. Type a goal and press Enter to solve it; type a",
        "definition -- a line ending in ; or containing { -- to add it to",
        "the world. What comes back is shown underneath: one row per",
        "solution, the program's own output, and any errors.",
        "",
        "  Enter        solve or define the line",
        "  Up / Down    walk back and forth through earlier input",
        "  PageUp       put the cursor on an earlier input line",
        "  PageDown     a later one; past the newest, back to the prompt",
        "  F5           run the line under the cursor again, exactly as it",
        "               was first submitted; at the prompt, like Enter",
        "  Esc          leave the earlier line, back to the prompt",
        "  C-c          stop the running query",
        "  C-g          abort: stops the running query too",
        "",
        "Text is executable: any line you typed before can be run again",
        "where it stands, without retyping it. Up brings an old line into",
        "the prompt instead, for when you want to change it first. What you",
        "were halfway through typing is kept either way.",
        "",
        "Solutions arrive one batch at a time, so a goal with ten thousand",
        "answers cannot freeze the screen. When a batch ends with more to",
        "come, the transcript says so; M-x query.more fetches the next one.",
        "With \"demand\" on the status line the engine itself stops there,",
        "one answer ahead of the batch, and waits to be asked (\"waiting\"):",
        "a goal with endless answers shows its first twenty and waits.",
        "",
        "C-c stops a query: the transcript lets go of it at once, and the",
        "engine stops it at its next step -- a goal that runs on without",
        "ever finding an answer too -- so the next query does not wait",
        "behind it. An engine that cannot do that says \"cancel detaches",
        "only\" on the status line: there, stopping a query only stops",
        "lens listening to it.",
        "",
        "History is kept in $HOME/.unify_history -- the same file, in the",
        "same format, as unify-run -i -- so Up recalls what you typed last",
        "time in either program. unify-run's query shorthand works here",
        "too: ? colour( $x ); is the goal colour( $x ).",
        "",
        "M-x transcript.write-file saves the transcript as plain text,",
        "exactly the lines on screen, to a file you name.",
        "",
        "F1 with the cursor on a builtin or a reserved word -- print,",
        "findall, foreach -- opens that word's page, taken from the",
        "language's own documents. [[language]] lists them all.",
        "",
        "See [[keys]] for every binding and [[getting-started]].",
    } );

    add( m_topics, "solutions", "Solutions", {
        "The current query's answers as a table: one row per solution, one",
        "column per variable. Each new goal you solve replaces the table.",
        "",
        "  Up / Down        move between solutions",
        "  PageUp/PageDown  a screenful at a time",
        "  Home / End       the first and the last row",
        "  Down at the end  ask for the next batch, when there is one",
        "  Enter            open the selected solution in the Inspector",
        "",
        "Solutions arrive a batch at a time, so a goal with ten thousand",
        "answers cannot freeze the screen. The bottom line says which it is:",
        "",
        "  -- 20 so far \xc2\xb7 Down past the end for more",
        "  -- 20 so far \xc2\xb7 asking for more\xe2\x80\xa6",
        "  -- 37 solutions                      (that is all of them)",
        "",
        "Holding Down at the end asks once, not once per key: the next",
        "batch is asked for when the last one has arrived. M-x query.more",
        "does the same from anywhere.",
        "",
        "A long value is cut to fit its column; the Inspector shows all of",
        "it. See [[inspector]] and [[transcript]].",
    } );

    add( m_topics, "inspector", "The inspector", {
        "The selected solution's bindings as a tree, one node per line. A",
        "value too big to read on one line is easier to read opened up.",
        "",
        "  Up / Down     move between nodes",
        "  Right         open the node",
        "  Left          close it; on a closed node, go to its parent",
        "  Enter         open or close",
        "",
        "  \xe2\x96\xb8 closed      \xe2\x96\xbe open      (no mark) a leaf",
        "",
        "WHAT A NODE CAN BE",
        "",
        "  atom          a bare name:  red, hall",
        "  integer       42",
        "  string        text, from a core that has a string type",
        "  variable      $p -- unbound: the solution holds for any value",
        "  compound      point( 1, 2 ) -- open, it reads point/2",
        "  array         [ 1, 2, 3 ] -- open, it reads array of 3",
        "  map           { a: 1 } -- open, one line per key",
        "",
        "THE CUT MARK",
        "",
        "A big value crosses from the engine in part, so a runaway term",
        "cannot flood the screen. Where something was left out, the node",
        "shows \xe2\x80\xa6 -- f( 1, \xe2\x80\xa6 ) is a term with more arguments than",
        "the two shown, and g( \xe2\x80\xa6 ) is a compound whose arguments were",
        "all left out, NOT the atom g.",
        "",
        "Opening a cut node fetches the rest from the engine; the line says",
        "(fetching\xe2\x80\xa6) until it arrives. The goal is never run again to",
        "get it: a goal can answer differently the second time, or do",
        "something twice. Only the answer to this query can be expanded,",
        "so solving a new goal makes the last one's values final.",
        "",
        "See [[solutions]] for choosing which solution is shown.",
    } );

    add( m_topics, "diagnostics", "Diagnostics", {
        "Every error and warning the engine has reported, newest last:",
        "parse errors in what you typed, unknown predicates, runtime",
        "failures. The transcript shows each one where it happened too.",
        "",
        "  Up / Down     move between diagnostics",
        "  Enter         send the Source panel to where it was reported",
        "",
        "If no Source tile is on screen, Enter opens one. See [[source]].",
    } );

    add( m_topics, "catalogue", "The catalogue", {
        "Every predicate in the world, grouped by where it came from, with",
        "how many clauses each has. It refreshes by itself whenever the",
        "world changes; nothing has to be reloaded.",
        "",
        "  Up / Down     move            PageUp/PageDown, Home/End",
        "  Enter         on a predicate: show its definition in Source",
        "                on a group: open or close it",
        "  Right / Left  open / close a group; Left on a predicate goes to",
        "                its group",
        "  type          filter by name -- anywhere in the name, any case",
        "  Backspace     take a letter off the filter",
        "  Esc           clear the filter",
        "",
        "THE GROUPS",
        "",
        "  <transcript>  what you typed at the ?- prompt",
        "  a file name   what a module file defined",
        "  asserted      what a running program added with assert",
        "  synthesized   helpers the engine made from for, foreach and if",
        "  builtins      what the engine provides",
        "",
        "The last two start closed, as one line with a count, because they",
        "are rarely what you are looking for. A filter searches them too:",
        "it is how you find a builtin.",
        "",
        "Where a predicate goes is decided by where it came from, never by",
        "its name -- a predicate of yours called __cache is yours.",
        "",
        "See [[source]].",
    } );

    add( m_topics, "source", "Source", {
        "The text of a definition, or the place an error points to --",
        "whichever it was last sent to.",
        "",
        "Enter on a predicate in the Catalogue shows its definition here,",
        "as you typed it, comments and loops included. You can edit it in",
        "place and send it back:",
        "",
        "  arrows, Home, End    move; with Ctrl: by word (Left/Right),",
        "                       paragraph (Up/Down), whole text (Home/End)",
        "  type, Backspace,     edit; Enter splits a line, Backspace at",
        "  Delete, Enter        the start of one joins it to the line above",
        "  C-k                  kill to the end of the line (at the end, the",
        "                       newline); kills in a row are one",
        "  C-y                  yank: put the last kill back",
        "  C-z / M-z            undo / redo the TEXT, a burst of typing at",
        "                       a time",
        "  Tab                  complete the name before the cursor: a",
        "                       predicate in the catalogue, a builtin, or a",
        "                       $variable of the clause you are in. Several",
        "                       fit: it goes as far as they agree and lists",
        "                       them. C-x o or S-Tab moves to another tile",
        "  F3                   redefine: send the text to the engine",
        "  Up on the first line the policy selector; Left / Right changes",
        "                       it, Down comes back to the text",
        "",
        "The header says \"modified\" once you have changed something. F3",
        "replaces the predicate by default; the transcript then says",
        "colour/1 replaced (1 clause). If the text does not parse, nothing",
        "changes -- the old definition stands, and your edit stays here for",
        "you to fix. See [[overwrite-policies]].",
        "",
        "A clause a running program asserted has no text of its own, so it",
        "is shown in the engine's own notation.",
        "",
        "Enter on a line in Diagnostics shows the place it reports -- the",
        "file, the line and the column, the line itself and a ^ under the",
        "column -- which is everything an error report carries.",
        "",
        "C-z here undoes the text, never the world: what the engine",
        "answers changes only with F3, and C-x C-z takes an F3 back. See",
        "[[world-undo]]. Not yet: selection, highlighting.",
        "",
        "See [[catalogue]] and [[diagnostics]].",
    } );

    add( m_topics, "overwrite-policies", "Overwrite policies", {
        "What F3 does when the predicate you are sending already has",
        "clauses. The selector under the Source panel's header chooses;",
        "Left and Right change it.",
        "",
        "  replace   Replace -- the default. For each predicate the text",
        "            defines, its old clauses are dropped and the new ones",
        "            are the definition. Edit and save. Other predicates",
        "            are not touched.",
        "",
        "  append    Append -- the new clauses go after the old ones, which",
        "            stay. What typing a definition at the ?- prompt does;",
        "            what loading a file does.",
        "",
        "  fail      Fail -- refuse if any predicate the text defines",
        "            already exists. F3 sends a define, which runs the",
        "            text's queries as it reads it and so cannot check",
        "            first: the engine refuses Fail there, and says why.",
        "            Inserting a file takes it -- see [[image.insert]].",
        "",
        "A replacement that does not parse changes nothing: whatever part",
        "of it the engine had read is taken back, and the old definition",
        "stands.",
        "",
        "F3 can be taken back: see [[world-undo]]. See also [[source]].",
    } );

    add( m_topics, "world-undo", "World undo", {
        "C-x C-z (or M-x world.undo) takes back the last change F3 made",
        "to the world; so does C-z anywhere but the Source panel, where C-z",
        "undoes the text being edited instead. The predicate's old clauses return in their old order,",
        "to the module they came from; a predicate the edit added is taken",
        "away again. A hundred changes are kept, newest first.",
        "",
        "Undo is not the editor's undo: it changes what the engine",
        "answers, not only the text in front of you.",
        "",
        "Some changes cannot be taken back, and are marked when they",
        "happen. Undo stops at one, says why, and goes no further -- it",
        "never skips past a change to undo an older one beneath it:",
        "",
        "  - the text ran a query. What a query printed, asserted or sent",
        "    is not undone by taking clauses away.",
        "  - a query has changed the world since (assert, retract).",
        "  - the same predicate was defined again at the ?- prompt since.",
        "  - the predicate also had clauses somewhere the Source panel did",
        "    not show -- another module, or asserted at run time.",
        "",
        "See [[overwrite-policies]] and [[source]].",
    } );

    add( m_topics, "image", "The image", {
        "A world can be kept: saved to an image file, loaded back later",
        "-- here or in another session -- and added to from source files.",
        "The Image panel (M-x view.image, or the Image menu) shows:",
        "",
        "  image     the file this world was last saved to or loaded from",
        "  state     unsaved, if the world changed since; and since when",
        "  journal   where a crash would leave what is unsaved",
        "  startup   the goal the next save writes, run on every load",
        "  insert    what insert does to a predicate that exists",
        "  world     how many predicates and clauses it holds",
        "  last      what the last save, load or insert did",
        "  modules   the source files the world was built from",
        "",
        "Its keys:",
        "",
        "  s            save              (F2 anywhere)",
        "  c            save compacted",
        "  l            load",
        "  i            insert a source file",
        "  g            set the startup goal",
        "  Left/Right   change the insert policy  (p steps it too)",
        "",
        "An image is text: the files the world was built from, byte for",
        "byte, then every change made since, in order -- definitions typed",
        "at the prompt, F3's redefinitions, facts queries asserted and",
        "retracted. Loading replays it, so the loaded world answers as the",
        "saved one did, in the same order.",
        "",
        "See [[image.save]], [[image.compact]], [[image.load]],",
        "[[image.insert]], [[image.startup]] and [[image.journal]]; with",
        "an engine in another process, [[remote]].",
    } );

    add( m_topics, "image.journal", "The journal, and recovering a session", {
        "While the world holds changes no image has, lens keeps it in a",
        "journal: a file beside the image, written as the world changes.",
        "If lens is killed, or the machine loses power, before you save,",
        "the journal still holds the world -- everything you saw happen.",
        "",
        "Where it is:",
        "",
        "  unify-lens world.ufyimg   world.ufyjournal, beside the image",
        "  unify-lens                world.ufyjournal, here",
        "",
        "After a save or a load the journal is the image's. While the world",
        "is as saved there is no journal file at all, so finding one means",
        "a session ended without saving.",
        "",
        "When lens starts and finds one, it asks:",
        "",
        "  y            recover it: the world is the one that session left,",
        "               unsaved -- F2 saves it, to the image lens was",
        "               started with",
        "  n, Esc, C-g  set it aside as <journal>.declined, replacing an",
        "               older one, and start as usual. Nothing is deleted:",
        "               it can be recovered later by renaming it back.",
        "",
        "A recovered world does not run the image's startup goal: it ran",
        "in the session the journal kept. If lens was killed in the middle",
        "of writing the journal, the part cut short is left out and the",
        "dialog says how much.",
        "",
        "M-x image.recover asks again. A load or save that would put the",
        "journal where another session left one sets that one aside too,",
        "and the transcript says so. unify-lens --no-journal keeps none.",
        "",
        "See [[image]], [[image.save]] and [[image.load]].",
    } );

    add( m_topics, "image.save", "Saving an image", {
        "F2, s in the Image panel, or M-x image.save. Asks for the file;",
        "offers the one this world came from. An image ends in .ufyimg",
        "by convention, though nothing insists.",
        "",
        "The whole world is saved; there is no way to leave part out. A",
        "later change can name a clause an earlier one made, so an image",
        "missing the earlier one would load to a wrong world, not a",
        "smaller one.",
        "",
        "Saving writes to a temporary file and renames it into place, so",
        "the file holds the old image or the new one, never half of",
        "either -- whatever stops lens part way.",
        "",
        "The startup goal is written into the image: see",
        "[[image.startup]]. A query that is running keeps running; what",
        "it changes after the save began is not in the image, and the",
        "Image panel says unsaved again.",
        "",
        "See [[image]], [[image.compact]] and [[image.load]].",
    } );

    add( m_topics, "image.compact", "Saving an image compacted", {
        "c in the Image panel, or M-x image.compact. Saves as F2 does, but",
        "with the changes folded into the files' text, so the image says",
        "what the world is rather than how it got there:",
        "",
        "  - each file the world was built from, as the world now has it:",
        "    a retracted clause gone, a redefined predicate's new clauses",
        "    where its old ones were, an asserted fact after the clauses",
        "    of its predicate -- in the order queries try them",
        "  - comments, imports and the layout around them, as they were",
        "  - what no file ever defined -- typed at the prompt, or only",
        "    asserted -- after the files, one block for each origin",
        "",
        "The image loads to the same world a save's does: the same",
        "predicates answering the same queries in the same order. Only",
        "the history is gone -- which change made what -- so a compacted",
        "image is smaller and reads like source. The files on disk are",
        "not touched.",
        "",
        "If the world cannot be compacted, nothing is written and the",
        "transcript says why; F2 still saves it.",
        "",
        "See [[image.save]] and [[image]].",
    } );

    add( m_topics, "image.load", "Loading an image", {
        "M-x image.load, or l in the Image panel. Asks for the file.",
        "",
        "A load REPLACES the world: everything in it now is gone, and",
        "the image's world takes its place. So if the world has changed",
        "since it was last saved or loaded -- or the Source panel holds an",
        "edit you never sent -- lens asks first, and lists what would be",
        "lost:",
        "",
        "  y            load it",
        "  n, Esc, C-g  keep this world; nothing is sent, nothing changes",
        "",
        "To keep the changes, answer n and save first (F2).",
        "",
        "What else a load does:",
        "",
        "  - It waits for running queries to finish, and requests made",
        "    meanwhile wait for it. A query waiting for more answers to be",
        "    asked for, or halted in the debugger, is ended instead. One",
        "    that runs on without finding an answer holds it up for good:",
        "    this engine cannot stop it (the status line says so).",
        "  - It reads the whole file before changing anything. A file",
        "    that is not an image, or a newer format, is refused, and",
        "    the world stays exactly as it was.",
        "  - It does not read the source files the image was saved from:",
        "    their text is in the image. An import of one of them later is",
        "    answered from the image too.",
        "  - It runs the image's startup goal, as if you had typed it at",
        "    the prompt: its output and answers appear in the",
        "    transcript. If it fails, it says so there -- the load has",
        "    happened all the same. See [[image.startup]].",
        "  - World undo does not reach back across it: C-x C-z has",
        "    nothing to take back in the new world.",
        "",
        "See [[image]], [[image.save]] and [[world-undo]].",
    } );

    add( m_topics, "image.insert", "Inserting a file", {
        "M-x image.insert, or i in the Image panel. Asks for a Unify",
        "source file and adds its definitions to the world -- all of",
        "them, or none:",
        "",
        "  - a parse error anywhere, in the file or in a file it imports,",
        "    and nothing is added and nothing replaced;",
        "  - a query { ... } block, and the same: a query cannot be taken",
        "    back once run. To run a file's queries, type its text at the",
        "    prompt instead;",
        "  - otherwise everything lands at once. A query running",
        "    meanwhile sees the old definitions or the new, never a mix.",
        "",
        "The policy says what happens to a predicate the file defines",
        "that is already in the world. Left and Right in the Image panel",
        "change it:",
        "",
        "  replace   the default: its old clauses go, the file's are the",
        "            definition. Predicates the file does not define are",
        "            not touched.",
        "  append    the file's clauses go after the old ones.",
        "  fail      the file is refused if it defines any predicate",
        "            that already exists.",
        "",
        "The transcript says what was defined and replaced, or why",
        "nothing was; the errors go to Diagnostics.",
        "",
        "See [[image]] and [[overwrite-policies]].",
    } );

    add( m_topics, "image.startup", "The startup goal", {
        "A goal saved with the image and run each time it is loaded --",
        "to start a program, open a device, print a greeting.",
        "",
        "g in the Image panel, or M-x image.startup, sets it; an empty",
        "answer clears it. The NEXT save writes it. Loading an image",
        "takes the image's goal, so saving again keeps it.",
        "",
        "On load it runs exactly as if typed at the prompt: it appears",
        "in the transcript as an input line, its answers and output",
        "under it, and F5 runs it again. A startup goal that fails, or",
        "names a predicate that does not exist, says so there -- and the",
        "world is loaded all the same.",
        "",
        "One line, one goal. Its effects are not part of the image: an",
        "image holds what the world was, and the goal runs afresh.",
        "",
        "See [[image.load]] and [[image]].",
    } );

    add( m_topics, "remote", "A remote engine", {
        "lens can use an engine in another process, even on another",
        "machine: unify-lensd serves one, and lens connects to it.",
        "",
        "  unify-lensd                        listens on 127.0.0.1:7411",
        "  unify-lens --connect 127.0.0.1:7411",
        "",
        "Everything works as with lens's own engine. The status line ends",
        "in remote:<host> rather than local.",
        "",
        "PATHS ARE THE DAEMON'S",
        "",
        "An image you save or load, a file you insert, the journal: each",
        "path is on the machine unify-lensd runs on, relative to the",
        "directory it was started in -- not where lens is. The Image panel",
        "says \"paths are on remote:<host>\". To move an image between",
        "machines, copy it there (scp); lens does not carry files across.",
        "",
        "The world is the daemon's too. Quitting lens leaves it there, and",
        "the next unify-lens --connect finds it as it was.",
        "",
        "WHEN THE ENGINE CANNOT BE REACHED",
        "",
        "If the connection goes -- the daemon stopped, the network failed",
        "-- the transcript says \"lost the engine\" and the status line",
        "says degraded. lens goes on: you can type, read, scroll. What you",
        "ask of the engine meanwhile waits, and is sent when it is back;",
        "lens tries again every moment until it is.",
        "",
        "How it comes back decides what you see:",
        "",
        "  the same session   nothing was missed: everything said meanwhile",
        "                     arrives, and a query goes on where it was.",
        "  the same session,  the daemon no longer had all it said",
        "  but too late       meanwhile. The query that was running is",
        "                     ended -- F5 runs it again -- and the catalogue",
        "                     is listed afresh.",
        "  a new daemon       it was restarted: nothing of the old one is",
        "                     there -- no world, no queries, no breakpoints.",
        "                     The query is ended, undo forgets the old world,",
        "                     and lens starts its image again: if the old",
        "                     daemon left a journal, you are asked whether to",
        "                     recover it (see [[image.journal]]), and then",
        "                     the image it had is loaded.",
        "",
        "SECURITY",
        "",
        "Whoever reaches unify-lensd can define clauses, and a clause can",
        "read any file the daemon can. So it listens on loopback unless told",
        "otherwise, and any other address needs a token: the first line of",
        "a file given to both programs with --token-file, or the variable",
        "UNIFY_LENSD_TOKEN. TLS is not implemented -- the token and all else",
        "cross the network unencrypted -- so the supported way to reach an",
        "engine on another machine is an SSH tunnel:",
        "",
        "  ssh -N -L 7411:127.0.0.1:7411 HOST",
        "  unify-lens --connect 127.0.0.1:7411",
        "",
        "See [[image]] and [[image.journal]].",
    } );

    add( m_topics, "platform", "Platforms and terminals", {
        "lens runs on Linux, macOS and Windows, in any terminal that",
        "speaks the usual escape sequences, and draws the same screen on",
        "each: the same characters in the same places.",
        "",
        "WINDOWS",
        "",
        "Windows Terminal, PowerShell and cmd are the supported path. lens",
        "switches the console to virtual terminal processing as it starts;",
        "a console too old to have it (before Windows 10 1809) is told so",
        "in one line.",
        "",
        "Git Bash is the exception. Its window, mintty, is not a Windows",
        "console, and a console program started there gets none -- so lens",
        "says so in one line and stops, rather than drawing a broken",
        "screen. The ways round it:",
        "",
        "  winpty unify-lens   runs lens in a console of its own",
        "  unify-run -i        the plain REPL, which needs no console",
        "",
        "or open Git Bash as a Windows Terminal profile: there it runs in",
        "a real console, and lens works as anywhere else.",
        "",
        "COLOUR",
        "",
        "lens draws in one of three tiers: truecolour, 256 colours, or",
        "monochrome -- bold, reverse and underline, and no hue. It picks",
        "one from the terminal (COLORTERM and TERM; on Windows, the",
        "console), and NO_COLOR, set to anything, means monochrome.",
        "",
        "  --color=WHEN    truecolor, 256, mono, or auto (the default)",
        "  --no-color      the same as --color=mono",
        "",
        "Nothing lens shows depends on colour alone. A selection is",
        "reversed, the focused tile's border bold, an error underlined or",
        "named in words -- monochrome loses hue, never meaning.",
        "",
        "SIZE",
        "",
        "lens needs at least 80x24. In a smaller window it says so and",
        "stops. See [[tiling]].",
    } );

    add( m_topics, "help", "Help", {
        "F1 opens help on whatever has focus, and never opens a table of",
        "contents when it could open the answer.",
        "",
        "  Up / Down    move the cursor",
        "  Enter        follow the link on the cursor line",
        "  Backspace    go back",
        "",
        "Help is a tile like any other, so it sits BESIDE your work rather",
        "than covering it -- which is the whole argument for tiling.",
        "",
        "See [[keys]] for the generated list of every command.",
    } );
}


void HelpBook::addGeneratedTopics( const CommandTable& commands,
                                   const Keymap& keymap )
{
    /*
     * The keymap page is generated from the live table on every construction,
     * which is what makes UI.md section 5.3's claim -- "so it cannot disagree
     * with the bindings" -- structurally true rather than a promise.
     */
    const std::string page = generateKeymapPage( commands, keymap );

    HelpTopic topic;
    topic.id = "keys";
    topic.title = "Keys and commands";

    std::istringstream in( page );
    std::string line;
    while( std::getline( in, line ) ) {
        topic.lines.push_back( line );
    }
    topic.lines.push_back( "See [[tiling]] and [[getting-started]]." );

    m_topics.push_back( topic );
}


const HelpTopic* HelpBook::topic( const std::string& id ) const
{
    for( std::size_t i = 0; i < m_topics.size(); ++i ) {
        if( m_topics[i].id == id ) {
            return &m_topics[i];
        }
    }
    return NULL;
}


std::vector<std::string> HelpBook::linksOn( const std::string& line )
{
    std::vector<std::string> links;
    std::string::size_type at = 0;

    for( ;; ) {
        const std::string::size_type open = line.find( "[[", at );
        if( open == std::string::npos ) { break; }
        const std::string::size_type close = line.find( "]]", open + 2 );
        if( close == std::string::npos ) { break; }

        links.push_back( line.substr( open + 2, close - open - 2 ) );
        at = close + 2;
    }
    return links;
}


std::string HelpBook::stripLinkMarkup( const std::string& line )
{
    std::string out;
    std::string::size_type at = 0;

    for( ;; ) {
        const std::string::size_type open = line.find( "[[", at );
        if( open == std::string::npos ) {
            out += line.substr( at );
            break;
        }
        const std::string::size_type close = line.find( "]]", open + 2 );
        if( close == std::string::npos ) {
            out += line.substr( at );
            break;
        }
        out += line.substr( at, open - at );
        out += line.substr( open + 2, close - open - 2 );
        at = close + 2;
    }
    return out;
}

} // namespace lens
