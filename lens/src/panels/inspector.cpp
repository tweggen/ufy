/**
 * @file panels/inspector.cpp
 *
 * The Inspector -- G5.2: the selected solution as a tree, opened and
 * closed in place.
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

std::vector<CommandRequest> foldInspector( Model& model, const Key& key )
{
    std::vector<CommandRequest> requests;
    InspectorState& in = model.inspector();
    const std::vector<InspectorRow> rows = model.inspectorRows();
    const int total = (int) rows.size();
    const Rect inner = model.innerRectOf( model.layout().focused() );

    const int next = moveListCursor( key, in.cursor, total, inner.h );
    if( next >= 0 ) {
        in.cursor = next;
        return requests;
    }
    if( total == 0 || in.cursor < 0 || in.cursor >= total ) {
        return requests;
    }
    const InspectorRow& row = rows[ (std::size_t) in.cursor ];

    if( key.code == Key::Code::Left ) {
        if( row.open ) {
            in.open.erase( row.path );
            return requests;
        }
        /* Already closed: go to the parent, as every tree view does. */
        if( row.path.size() > 1 ) {
            const us::ValuePath parent( row.path.begin(), row.path.end() - 1 );
            for( int i = in.cursor - 1; i >= 0; --i ) {
                if( rows[ (std::size_t) i ].path == parent ) {
                    in.cursor = i;
                    break;
                }
            }
        }
        return requests;
    }

    const bool opening = key.code == Key::Code::Right
                      || ( key.code == Key::Code::Enter && !row.open );
    const bool closing = key.code == Key::Code::Enter && row.open;
    if( closing ) {
        in.open.erase( row.path );
        return requests;
    }
    if( !opening ) {
        return requests;
    }
    if( !row.expandable ) {
        model.setMessage( "a leaf: there is nothing inside it" );
        return requests;
    }

    in.open.insert( row.path );

    /*
     * G5.2: what the budget cut is fetched with `inspect` -- never by
     * running the goal again, which may answer differently or do something
     * twice. Asked for once; the row says it is being fetched until the
     * answer is grafted in.
     */
    if( row.truncated && !row.fetching ) {
        const ResultsState& r = model.results();
        PendingInspect pending;
        pending.query = r.query;
        pending.solution = (std::uint64_t) r.selected;
        pending.path = row.path;
        in.pending.push_back( pending );

        CommandRequest request;
        request.kind = "inspect";
        request.handle = (std::uint64_t) r.query;
        request.index = (std::uint64_t) r.selected;
        request.valuePath = row.path;
        requests.push_back( request );
    }
    return requests;
}

/**
 * G5.2: the selected solution as a tree.
 *
 * `\xe2\x96\xb8` closed, `\xe2\x96\xbe` open, nothing for a leaf. A node the budget cut
 * keeps the transcript's U+2026 mark in its text and says it is being
 * fetched while an `inspect` is in flight.
 */
void drawInspector( CellGrid& grid, const Model& model, const Rect& inner,
                    bool focused )
{
    const ResultsState& r = model.results();
    if( r.selected < 0 || r.selected >= (int) r.solutions.size() ) {
        drawEmpty( grid, inner, "nothing to inspect",
                   "solve a goal; its solutions open here" );
        return;
    }
    const std::vector<InspectorRow> rows = model.inspectorRows();
    if( rows.empty() ) {
        drawEmpty( grid, inner, "yes",
                   "the goal holds, and binds no variables" );
        return;
    }

    const InspectorState& in = model.inspector();
    const int total = (int) rows.size();
    const int top = ensureVisible( in.cursor, total, inner.h, in.top );
    for( int row = 0; row < inner.h; ++row ) {
        const int index = top + row;
        if( index >= total ) { break; }
        const InspectorRow& line = rows[ (std::size_t) index ];

        std::string text( (std::size_t) line.depth * 2, ' ' );
        text += line.expandable ? ( line.open ? "\xe2\x96\xbe " : "\xe2\x96\xb8 " ) : "  ";
        text += line.text;
        if( line.fetching ) {
            text += "  (fetching\xe2\x80\xa6)";
        }

        Attr attr;
        if( index == in.cursor ) {
            attr.reverse = focused;
            attr.bold = !focused;
        }
        grid.drawText( inner.x, inner.y + row, text, inner.w, attr );
    }
}


class InspectorPanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Inspector; }
    std::string title() const override { return "Inspector"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        (void) model; (void) buffer;
        return "inspector";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        (void) buffer;
        return foldInspector( model, key );
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        InspectorState& in = model.inspector();
        const int total = (int) model.inspectorRows().size();
        /* Rows close under the cursor (Left on a parent); keep it on one. */
        if( in.cursor >= total ) { in.cursor = total > 0 ? total - 1 : 0; }
        in.top = ensureVisible( in.cursor, total, inner.h, in.top );
        (void) buffer;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        const int total = (int) model.inspectorRows().size();
        if( total == 0 ) { return false; }
        view.cursorLine = model.inspector().cursor;
        view.topLine = model.inspector().top;
        view.viewportRows = inner.h;
        view.totalLines = total;
        (void) buffer;
        return true;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawInspector( grid, model, inner, focused );
        (void) buffer;
    }
};


class InspectorModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "inspector";
        info.title = "Inspector";
        info.order = 300;
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "view.inspector", "Inspector",
                            "Show the Inspector: the selected solution's bindings "
                            "as a tree you can open node by node." )
                       .category( "Window" )
                       .helpTopic( "inspector" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Inspector );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "inspector", "The inspector", {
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
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    InspectorPanel m_panel;
};

} // namespace

LENS_MODULE( InspectorModule );

} // namespace lens
