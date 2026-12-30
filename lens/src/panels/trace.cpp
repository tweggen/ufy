/**
 * @file panels/trace.cpp
 *
 * The Trace panel -- G6: the goal stack where a query halted, the
 * breakpoints, and the trace.
 *
 * A module like any other (model/module.hpp): its view and its keys, its
 * commands and their default bindings, and its help pages. What it shows
 * lives in the Model, which folds the session's events into it.
 */

#include "../model/module.hpp"
#include "../model/panel-kit.hpp"
#include "../model/completion.hpp"
#include "../model/text-wrap.hpp"
#include "../model/unicode.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

namespace lens {

namespace {

/**
 * Ask the shown traced query for its next batch of steps -- G6.4.
 *
 * Only when it is waiting: lens knows the credit it gave, so it never asks
 * while steps are still owed, and holding Down at the end of the trace asks
 * once, as it does at the end of the Solutions table.
 */
std::vector<CommandRequest> demandTrace( Model& model )
{
    std::vector<CommandRequest> requests;
    DebugState& d = model.debugger();
    if( !traceWaiting( d ) ) {
        if( d.query == us::kNoQuery || !d.traced ) {
            model.setMessage( "no query is traced \xc2\xb7 F9 traces the line" );
        } else if( d.finished ) {
            model.setMessage( "the trace has ended" );
        } else if( d.halted ) {
            model.setMessage( "halted \xc2\xb7 F7 steps, F4 continues" );
        } else if( d.waitingAnswers ) {
            model.setMessage( "the query waits for its answers to be asked for "
                              "\xc2\xb7 M-x query.more" );
        } else {
            model.setMessage( "more steps are already on their way" );
        }
        return requests;
    }
    CommandRequest request;
    request.kind = "demand-trace";
    request.handle = (std::uint64_t) d.query;
    requests.push_back( request );
    d.credit += kTraceBatch;
    return requests;
}

/** Step, StepOver or Continue from the halt -- `what` is the bridge's word. */
std::vector<CommandRequest> resumeHalted( Model& model, const char* what )
{
    std::vector<CommandRequest> requests;
    DebugState& d = model.debugger();
    if( !d.halted || d.finished ) {
        model.setMessage( "no query is halted" );
        return requests;
    }
    CommandRequest request;
    request.kind = "debug";
    request.text = what;
    request.handle = (std::uint64_t) d.query;
    requests.push_back( request );

    /* Running again until the core says otherwise: the next halt, or the end. */
    d.halted = false;
    d.place = GoalPlace();
    model.sourceDefinition().highlight = -1;
    return requests;
}

/**
 * Set a breakpoint on `key`, or clear the one there is.
 *
 * `key` BY VALUE: the Trace panel passes an element of the very list this
 * erases from, and a reference would read a destroyed string afterwards --
 * which on one standard library happened to still say "p" and on MSVC's
 * did not, sending a RemoveBreakpoint for nothing.
 */
std::vector<CommandRequest> toggleBreakpoint( Model& model, const us::PredicateKey key )
{
    std::vector<CommandRequest> requests;
    std::vector<us::PredicateKey>& b = model.debugger().breakpoints;
    bool had = false;
    for( std::size_t i = 0; i < b.size(); ++i ) {
        if( b[i].name == key.name && b[i].arity == key.arity ) {
            b.erase( b.begin() + (std::ptrdiff_t) i );
            had = true;
            break;
        }
    }
    us::PredicateKey bare;
    bare.name = key.name;
    bare.arity = key.arity;
    if( !had ) {
        b.push_back( bare );
    }
    CommandRequest request;
    request.kind = "breakpoint";
    request.text = key.name;
    request.index = key.arity;
    request.handle = had ? 0 : 1;
    requests.push_back( request );
    model.setMessage( std::string( had ? "breakpoint cleared on " : "breakpoint on " )
                      + predicateName( bare )
                      + ( had ? "" : " \xc2\xb7 a query halts when it calls it" ) );
    return requests;
}

/**
 * The predicate a breakpoint would be offered on: the one under the Trace
 * panel's cursor, else the definition in Source, else the catalogue's
 * selection.
 */
std::string breakpointOffer( const Model& model )
{
    const Buffer* focused = model.focusedBuffer();
    const DebugState& d = model.debugger();
    if( focused && focused->kind == PanelKind::Trace ) {
        const std::vector<TraceRow> rows = traceRows( d );
        if( d.cursor >= 0 && d.cursor < (int) rows.size() ) {
            const TraceRow& row = rows[ (std::size_t) d.cursor ];
            if( row.kind == TraceRow::Kind::Frame ) {
                return predicateName( d.stop.stack[ (std::size_t) row.index ].key );
            }
            if( row.kind == TraceRow::Kind::Breakpoint ) {
                return predicateName( d.breakpoints[ (std::size_t) row.index ] );
            }
            if( row.kind == TraceRow::Kind::Step ) {
                return predicateName( d.steps[ (std::size_t) row.index ].key );
            }
        }
    }
    if( model.sourceDefinition().set ) {
        return predicateName( model.sourceDefinition().key );
    }
    const std::vector<CatalogueRow> rows = model.catalogueRows();
    const int selected = model.catalogue().selected;
    if( selected >= 0 && selected < (int) rows.size()
        && rows[ (std::size_t) selected ].entry >= 0 ) {
        return predicateName(
            model.catalogue().entries[ (std::size_t) rows[ (std::size_t) selected ].entry ].key );
    }
    return std::string();
}

void promptBreakpoint( Model& model )
{
    model.openPrompt( "Breakpoint on (name/arity): ", breakpointOffer( model ),
                      []( Model& m, const std::string& text ) {
                          us::PredicateKey key;
                          if( !parsePredicateName( text, key ) ) {
                              m.setMessage( "not name/arity: '" + text + "'" );
                              return std::vector<CommandRequest>();
                          }
                          return toggleBreakpoint( m, key );
                      } );
}

std::vector<CommandRequest> foldTrace( Model& model, const Key& key )
{
    DebugState& d = model.debugger();
    const std::vector<TraceRow> rows = traceRows( d );
    const int total = (int) rows.size();
    const Rect inner = model.innerRectOf( model.layout().focused() );

    /*
     * G6.4: Down past the end of the trace reads the next batch -- or says
     * why there is none, demandTrace() being the one place that decides
     * whether a query is waiting to be read.
     */
    if( key.code == Key::Code::Down && ( total == 0 || d.cursor >= total - 1 ) ) {
        return demandTrace( model );
    }

    const int next = moveListCursor( key, d.cursor, total, inner.h );
    if( next >= 0 ) {
        d.cursor = next;
        return std::vector<CommandRequest>();
    }

    const bool plain = key.code == Key::Code::Char && !key.ctrl && !key.alt;
    if( plain && key.ch == U'b' ) {
        promptBreakpoint( model );
        return std::vector<CommandRequest>();
    }
    if( d.cursor < 0 || d.cursor >= total ) {
        return std::vector<CommandRequest>();
    }
    const TraceRow& row = rows[ (std::size_t) d.cursor ];

    if( key.code == Key::Code::Enter && row.kind == TraceRow::Kind::Frame ) {
        /* G6.2: where this goal is written, in Source -- opened if need be. */
        revealPanel( model, PanelKind::Source );
        model.showFrameInSource( (std::size_t) row.index );
        return model.takeRequests();
    }
    if( ( key.code == Key::Code::Delete || ( plain && key.ch == U'd' ) )
        && row.kind == TraceRow::Kind::Breakpoint ) {
        return toggleBreakpoint( model, d.breakpoints[ (std::size_t) row.index ] );
    }
    return std::vector<CommandRequest>();
}

/**
 * G6: the Trace panel. "unavailable", with the reason, when the core does
 * not debug (G6.3); otherwise the query's state, the goal stack where it
 * halted, the breakpoints, and the trace as far as it has been read.
 */
void drawTrace( CellGrid& grid, const Model& model, const Rect& inner,
                bool focused )
{
    const us::Capabilities& caps = model.capabilities();
    if( !caps.debug ) {
        drawEmpty( grid, inner, "unavailable",
                   caps.coreName.empty()
                       ? "no engine: lens has --no-session"
                       : "the core reports debug: false" );
        return;
    }

    const DebugState& d = model.debugger();
    const std::vector<TraceRow> rows = traceRows( d );
    if( rows.empty() ) {
        drawEmpty( grid, inner, "nothing traced yet",
                   model.keymap().respell(
                       "F9 traces the line \xc2\xb7 b sets a breakpoint" ).c_str() );
        return;
    }

    const int total = (int) rows.size();
    const int top = ensureVisible( d.cursor, total, inner.h, d.top );
    for( int row = 0; row < inner.h; ++row ) {
        const int index = top + row;
        if( index >= total ) { break; }
        const TraceRow& r = rows[ (std::size_t) index ];

        Attr attr;
        if( r.kind == TraceRow::Kind::Heading ) {
            attr.bold = true;
            attr.underline = true;
        } else if( r.kind == TraceRow::Kind::Note ) {
            attr.colour = Colour::Dim;
        }
        if( index == d.cursor ) {
            attr.reverse = focused;
            attr.bold = attr.bold || !focused;
        }
        if( attr.reverse ) {
            grid.fill( inner.x, inner.y + row, inner.w, 1, U' ', attr );
        }
        /* A note is lens's own words, and may name a key; the rest is the
         * program's. */
        grid.drawText( inner.x, inner.y + row,
                       r.kind == TraceRow::Kind::Note ? model.keymap().respell( r.text ) : r.text,
                       inner.w, attr );
    }
}


class TracePanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Trace; }
    std::string title() const override { return "Trace"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        (void) model; (void) buffer;
        return "debugging";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        (void) buffer;
        return foldTrace( model, key );
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        DebugState& d = model.debugger();
        const int total = (int) traceRows( d ).size();
        if( d.cursor >= total ) { d.cursor = total > 0 ? total - 1 : 0; }
        d.top = ensureVisible( d.cursor, total, inner.h, d.top );
        (void) buffer;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        const int total = (int) traceRows( model.debugger() ).size();
        if( total == 0 ) { return false; }
        view.cursorLine = model.debugger().cursor;
        view.topLine = model.debugger().top;
        view.viewportRows = inner.h;
        view.totalLines = total;
        (void) buffer;
        return true;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawTrace( grid, model, inner, focused );
        (void) buffer;
    }
};


class TraceModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "trace";
        info.title = "Trace";
        info.order = 800;
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        /*
         * Gate G6: the debugger. F9 traces the line, as UI.md's hint line has
         * always promised; F7, F8 and F4 step, step over and continue from a
         * halt, as the Borland IDEs had them -- and appear on the hint line only
         * while a query is halted, which is the only time they mean anything.
         */
        const auto canDebug = []( const Model& m ) { return m.capabilities().debug; };

        const auto isHalted = []( const Model& m ) {
            return m.debugger().halted && !m.debugger().finished;
        };

        table.add( Command( "debug.trace", "Trace",
                            "Run the line at the prompt -- or the earlier line "
                            "PageUp chose -- with its steps reported in the Trace "
                            "panel, a batch at a time: Down past the end of the "
                            "trace reads the next. Its solutions come once its "
                            "trace has been read." )
                       .menu( "Debug", 10 )
                       .helpTopic( "debugging" )
                       .enabledWhen( []( const Model& m ) {
                           return m.capabilities().debug && m.transcript() != NULL;
                       } )
                       .onRun( []( Model& m ) {
                           std::vector<CommandRequest> requests = rerunTranscriptLine( m, true );
                           if( !requests.empty() ) {
                               revealPanel( m, PanelKind::Trace );
                           }
                           return requests;
                       } ) );

        table.add( Command( "debug.step", "Step",
                            "From a halt, go on one step -- into the goal being "
                            "called -- and halt again." )
                       .menu( "Debug", 20 )
                       .helpTopic( "debugging" )
                       .enabledWhen( isHalted )
                       .hintWhenEnabled()
                       .onRun( []( Model& m ) { return resumeHalted( m, "step" ); } ) );

        table.add( Command( "debug.step-over", "Step over",
                            "From a halt, go on to the next step no deeper than "
                            "this one: over everything the goal calls." )
                       .menu( "Debug", 21 )
                       .helpTopic( "debugging" )
                       .enabledWhen( isHalted )
                       .hintWhenEnabled()
                       .onRun( []( Model& m ) { return resumeHalted( m, "over" ); } ) );

        table.add( Command( "debug.continue", "Continue",
                            "From a halt, let the query run on. It halts again "
                            "only at a breakpoint." )
                       .menu( "Debug", 22 )
                       .helpTopic( "debugging" )
                       .enabledWhen( isHalted )
                       .hintWhenEnabled()
                       .onRun( []( Model& m ) { return resumeHalted( m, "continue" ); } ) );

        table.add( Command( "debug.breakpoint", "Breakpoint\xe2\x80\xa6",
                            "Set a breakpoint on a predicate, by name/arity, or "
                            "clear the one there is: a query halts when it calls "
                            "it. Offers the predicate under the cursor in Trace, "
                            "the one in Source, or the catalogue's choice." )
                       .menu( "Debug", 30 )
                       .helpTopic( "debugging" )
                       .enabledWhen( canDebug )
                       .onRun( []( Model& m ) {
                           promptBreakpoint( m );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "view.trace", "Trace panel",
                            "Show the Trace panel: the goal stack where a query "
                            "halted, the breakpoints, and the trace F9 reads." )
                       .menu( "View", 30 )
                       .helpTopic( "debugging" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Trace );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    void bindKeys( Keymap& keymap ) const override
    {
        bindDefault( keymap, "F9", "debug.trace" );
        bindDefault( keymap, "F7", "debug.step" );
        bindDefault( keymap, "F8", "debug.step-over" );
        bindDefault( keymap, "F4", "debug.continue" );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "debugging", "Debugging", {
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
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    TracePanel m_panel;
};

} // namespace

LENS_MODULE( TraceModule );

} // namespace lens
