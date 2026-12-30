/**
 * @file panels/solutions.cpp
 *
 * The Solutions panel -- G5.1: the shown query's bindings, one row per
 * solution; scrolling past the last asks for more.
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
 * Ask the shown query for its next batch -- G5.1, and `query.more`.
 *
 * At most ONE demand is ever outstanding: the second ask while the first is
 * unanswered is answered here, with a message, and never reaches the core.
 * That is what makes holding Down at the end of the table safe.
 */
std::vector<CommandRequest> demandMore( Model& model )
{
    std::vector<CommandRequest> requests;
    ResultsState& r = model.results();
    if( r.query == us::kNoQuery || !r.more || r.detached ) {
        model.setMessage( r.finished || r.query == us::kNoQuery
                              ? "no more solutions"
                              : "no query is waiting for more" );
        return requests;
    }
    if( r.demandPending ) {
        model.setMessage( "more solutions already asked for" );
        return requests;
    }
    CommandRequest request;
    request.kind = "demand";
    request.handle = (std::uint64_t) r.query;
    requests.push_back( request );
    r.demandPending = true;
    return requests;
}

std::vector<CommandRequest> foldSolutions( Model& model, const Key& key )
{
    ResultsState& r = model.results();
    const int total = (int) r.solutions.size();
    const Rect inner = model.innerRectOf( model.layout().focused() );

    if( key.code == Key::Code::Enter ) {
        if( total > 0 ) { model.showPanel( PanelKind::Inspector ); }
        return std::vector<CommandRequest>();
    }

    /*
     * Down on the last row is the request for more -- the back-pressure of
     * ARCHITECTURE.md section 5 made something a user does rather than
     * something configured.
     */
    if( key.code == Key::Code::Down && ( total == 0 || r.selected >= total - 1 ) ) {
        if( r.more && !r.detached && !r.demandPending ) {
            return demandMore( model );
        }
        return std::vector<CommandRequest>();
    }

    const int next = moveListCursor( key, r.selected, total,
                                     solutionsListRows( inner.h ) );
    if( next >= 0 ) {
        r.selected = next;
        model.syncInspector();
    }
    return std::vector<CommandRequest>();
}

/** The widest a Solutions column grows before its values are clipped. */
constexpr int kMaxColumnWidth = 32;

/**
 * G5.1: the current query's bindings, one row per solution.
 *
 * A header of variable names, the rows, and a footer that says whether more
 * are coming and how to get them. Without the footer the last row of a
 * batch looks exactly like the last row of the answer.
 */
void drawSolutions( CellGrid& grid, const Model& model, const Rect& inner,
                    bool focused )
{
    const ResultsState& r = model.results();
    if( r.query == us::kNoQuery ) {
        drawEmpty( grid, inner, "no query yet",
                   "solve a goal in the Transcript" );
        return;
    }

    const int total = (int) r.solutions.size();
    const int listRows = solutionsListRows( inner.h );

    /* Column widths: the index, then each variable, from what is held. */
    std::ostringstream lastIndex;
    lastIndex << std::max( 1, total );
    const int indexWidth = std::max( 1, displayWidth( lastIndex.str() ) );

    std::vector<int> widths;
    for( std::size_t c = 0; c < r.columns.size(); ++c ) {
        int w = displayWidth( r.columns[c] );
        for( std::size_t i = 0; i < r.solutions.size(); ++i ) {
            const us::Solution& sol = r.solutions[i];
            for( std::size_t b = 0; b < sol.bindings.size(); ++b ) {
                if( sol.bindings[b].first == r.columns[c] ) {
                    w = std::max( w, displayWidth( renderValue( sol.bindings[b].second ) ) );
                }
            }
        }
        widths.push_back( std::min( w, kMaxColumnWidth ) );
    }

    Attr header;
    header.bold = true;
    header.underline = true;
    int x = inner.x + indexWidth + 2;
    grid.drawText( inner.x, inner.y, "#", indexWidth, header );
    for( std::size_t c = 0; c < r.columns.size(); ++c ) {
        const int room = inner.x + inner.w - x;
        if( room <= 0 ) { break; }
        grid.drawText( x, inner.y, r.columns[c], std::min( room, widths[c] ), header );
        x += widths[c] + 2;
    }
    if( r.columns.empty() && total > 0 ) {
        grid.drawText( inner.x + indexWidth + 2, inner.y,
                       "(no variables)", inner.w - indexWidth - 2, header );
    }

    const int top = ensureVisible( r.selected, total, listRows, r.top );
    for( int row = 0; row < listRows; ++row ) {
        const int index = top + row;
        if( index >= total ) { break; }
        const us::Solution& sol = r.solutions[ (std::size_t) index ];
        const int y = inner.y + 1 + row;

        Attr attr;
        if( index == r.selected ) {
            attr.reverse = focused;
            attr.bold = !focused;
        }
        if( attr.reverse ) {
            grid.fill( inner.x, y, inner.w, 1, U' ', attr );
        }

        std::ostringstream number;
        number << ( index + 1 );
        const std::string n = number.str();
        grid.drawText( inner.x + indexWidth - displayWidth( n ), y, n,
                       displayWidth( n ), attr );

        int cx = inner.x + indexWidth + 2;
        if( r.columns.empty() ) {
            grid.drawText( cx, y, "yes", inner.x + inner.w - cx, attr );
            continue;
        }
        for( std::size_t c = 0; c < r.columns.size(); ++c ) {
            const int room = inner.x + inner.w - cx;
            if( room <= 0 ) { break; }
            std::string cell;
            for( std::size_t b = 0; b < sol.bindings.size(); ++b ) {
                if( sol.bindings[b].first == r.columns[c] ) {
                    cell = renderValue( sol.bindings[b].second );
                }
            }
            /* The last column may use the rest of the row. */
            const int width = ( c + 1 == r.columns.size() )
                                  ? room : std::min( room, widths[c] );
            grid.drawText( cx, y, cell, width, attr );
            cx += widths[c] + 2;
        }
    }

    std::ostringstream foot;
    if( r.detached ) {
        foot << "-- " << total << " shown \xc2\xb7 detached";
    } else if( r.finished ) {
        if( total == 0 )      { foot << "-- no solutions"; }
        else if( total == 1 ) { foot << "-- 1 solution"; }
        else                  { foot << "-- " << total << " solutions"; }
    } else if( r.demandPending ) {
        foot << "-- " << total << " so far \xc2\xb7 asking for more\xe2\x80\xa6";
    } else if( r.more ) {
        foot << "-- " << total << " so far \xc2\xb7 Down past the end for more";
    } else {
        foot << "-- " << total << " so far";
    }
    if( inner.h >= 2 ) {
        Attr dim;
        dim.colour = Colour::Dim;
        grid.drawText( inner.x, inner.y + inner.h - 1, foot.str(), inner.w, dim );
    }
}


class SolutionsPanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Solutions; }
    std::string title() const override { return "Solutions"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        (void) model; (void) buffer;
        return "solutions";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        (void) buffer;
        return foldSolutions( model, key );
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        ResultsState& r = model.results();
        r.top = ensureVisible( r.selected, (int) r.solutions.size(),
                               solutionsListRows( inner.h ), r.top );
        (void) buffer;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        const ResultsState& r = model.results();
        if( r.solutions.empty() ) { return false; }
        view.cursorLine = r.selected;
        view.topLine = r.top;
        view.viewportRows = solutionsListRows( inner.h );
        view.totalLines = (int) r.solutions.size();
        (void) buffer;
        return view.viewportRows > 0;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawSolutions( grid, model, inner, focused );
        (void) buffer;
    }
};


class SolutionsModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "solutions";
        info.title = "Solutions";
        info.order = 200;
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "query.cancel", "Cancel query",
                            "Stop waiting for the running query's solutions. The "
                            "transcript detaches at once; whether the engine can "
                            "actually stop the goal is shown in the status line." )
                       .menu( "Run", 22 )
                       .helpTopic( "transcript" )
                       .onRun( []( Model& m ) { return cancelLiveQuery( m ); } ) );

        table.add( Command( "query.more", "More solutions",
                            "Ask the running query for its next batch of "
                            "solutions. The transcript shows one batch at a time "
                            "so a goal with thousands of answers cannot freeze "
                            "it." )
                       .menu( "Run", 21 )
                       .helpTopic( "transcript" )
                       .enabledWhen( []( const Model& m ) { return m.results().more; } )
                       .onRun( []( Model& m ) { return demandMore( m ); } ) );

        table.add( Command( "view.solutions", "Solutions",
                            "Show the Solutions table: the current query's "
                            "bindings, one row per solution. Down past the last "
                            "row asks for the next batch." )
                       .menu( "View", 20 )
                       .helpTopic( "solutions" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Solutions );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    void bindKeys( Keymap& keymap ) const override
    {
        bindDefault( keymap, "C-c", "query.cancel" );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "solutions", "Solutions", {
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
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    SolutionsPanel m_panel;
};

} // namespace

LENS_MODULE( SolutionsModule );

} // namespace lens
