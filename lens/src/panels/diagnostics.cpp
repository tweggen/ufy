/**
 * @file panels/diagnostics.cpp
 *
 * The Diagnostics panel -- G5.3: every diagnostic received, newest last;
 * Enter takes Source to it.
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

std::vector<CommandRequest> foldDiagnostics( Model& model, const Key& key )
{
    DiagnosticsState& d = model.diagnostics();
    const int total = (int) d.items.size();
    const Rect inner = model.innerRectOf( model.layout().focused() );

    const int next = moveListCursor( key, d.selected, total, inner.h );
    if( next >= 0 ) {
        d.selected = next;
        return std::vector<CommandRequest>();
    }
    if( key.code == Key::Code::Enter && d.selected >= 0 && d.selected < total ) {
        const us::Diagnostic& item = d.items[ (std::size_t) d.selected ];
        SourceLocation& at = model.sourceLocation();
        at.set = true;
        at.file = item.file;
        at.line = item.line;
        at.column = item.column;
        at.text = item.sourceLine;
        at.message = diagnosticHeadline( item );
        model.setSourceShows( Model::SourceShows::Location );
        model.showPanel( PanelKind::Source );
    }
    return std::vector<CommandRequest>();
}

/** G5.3: every diagnostic received, newest last. */
void drawDiagnostics( CellGrid& grid, const Model& model, const Rect& inner,
                      bool focused )
{
    const DiagnosticsState& d = model.diagnostics();
    if( d.items.empty() ) {
        grid.drawText( inner.x, inner.y, "(none)", inner.w, Attr() );
        return;
    }
    const int total = (int) d.items.size();
    const int top = ensureVisible( d.selected, total, inner.h, d.top );
    for( int row = 0; row < inner.h; ++row ) {
        const int index = top + row;
        if( index >= total ) { break; }
        Attr attr;
        attr.colour = Colour::Error;
        if( index == d.selected ) {
            attr.reverse = focused;
            attr.bold = !focused;
        }
        grid.drawText( inner.x, inner.y + row,
                       diagnosticHeadline( d.items[ (std::size_t) index ] ),
                       inner.w, attr );
    }
}


class DiagnosticsPanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Diagnostics; }
    std::string title() const override { return "Diagnostics"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        (void) model; (void) buffer;
        return "diagnostics";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        (void) buffer;
        return foldDiagnostics( model, key );
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        DiagnosticsState& d = model.diagnostics();
        d.top = ensureVisible( d.selected, (int) d.items.size(), inner.h, d.top );
        (void) buffer;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        const DiagnosticsState& d = model.diagnostics();
        if( d.items.empty() ) { return false; }
        view.cursorLine = d.selected;
        view.topLine = d.top;
        view.viewportRows = inner.h;
        view.totalLines = (int) d.items.size();
        (void) buffer;
        return true;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawDiagnostics( grid, model, inner, focused );
        (void) buffer;
    }
};


class DiagnosticsModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "diagnostics";
        info.title = "Diagnostics";
        info.order = 700;
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "view.diagnostics", "Diagnostics",
                            "Show the Diagnostics list. Enter on one sends the "
                            "Source panel to where it was reported." )
                       .category( "Window" )
                       .helpTopic( "diagnostics" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Diagnostics );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "diagnostics", "Diagnostics", {
            "Every error and warning the engine has reported, newest last:",
            "parse errors in what you typed, unknown predicates, runtime",
            "failures. The transcript shows each one where it happened too.",
            "",
            "  Up / Down     move between diagnostics",
            "  Enter         send the Source panel to where it was reported",
            "",
            "If no Source tile is on screen, Enter opens one. See [[source]].",
        } );
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    DiagnosticsPanel m_panel;
};

} // namespace

LENS_MODULE( DiagnosticsModule );

} // namespace lens
