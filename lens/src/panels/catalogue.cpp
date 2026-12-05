/**
 * @file panels/catalogue.cpp
 *
 * The Catalogue -- G3.1: the world's predicates, grouped by provenance or
 * filtered flat.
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

std::vector<CommandRequest> foldCatalogue( Model& model, const Key& key )
{
    std::vector<CommandRequest> requests;
    CatalogueState& c = model.catalogue();
    const std::vector<CatalogueRow> rows = model.catalogueRows();
    const int total = (int) rows.size();
    const Rect inner = model.innerRectOf( model.layout().focused() );

    /* Filter-as-you-type (G3.5): printable keys are the filter. */
    if( key.code == Key::Code::Char && !key.ctrl && !key.alt && key.ch >= 0x20 ) {
        c.filter += encodeUtf8( key.ch );
        c.selected = 0;
        c.top = 0;
        return requests;
    }
    if( key.code == Key::Code::Backspace ) {
        if( !c.filter.empty() ) {
            c.filter.erase( previousCluster( c.filter, c.filter.size() ) );   /* a whole character */
        }
        c.selected = 0;
        c.top = 0;
        return requests;
    }
    if( key.code == Key::Code::Escape ) {
        if( !c.filter.empty() ) {
            c.filter.clear();
            c.selected = 0;
            c.top = 0;
        }
        return requests;
    }

    const int next = moveListCursor( key, c.selected, total,
                                     catalogueListRows( inner.h, c ) );
    if( next >= 0 ) {
        c.selected = next;
        return requests;
    }
    if( total == 0 || c.selected < 0 || c.selected >= total ) {
        return requests;
    }
    const CatalogueRow& row = rows[ (std::size_t) c.selected ];

    if( row.kind == CatalogueRow::Kind::Group ) {
        const bool toggle = key.code == Key::Code::Enter
                         || ( key.code == Key::Code::Right && !row.open )
                         || ( key.code == Key::Code::Left && row.open );
        if( toggle ) {
            if( c.toggled.count( row.group ) ) { c.toggled.erase( row.group ); }
            else                               { c.toggled.insert( row.group ); }
        }
        return requests;
    }

    if( key.code == Key::Code::Left && c.filter.empty() ) {
        for( int i = c.selected - 1; i >= 0; --i ) {
            if( rows[ (std::size_t) i ].kind == CatalogueRow::Kind::Group ) {
                c.selected = i;
                break;
            }
        }
        return requests;
    }

    if( key.code != Key::Code::Enter || row.entry < 0 ) {
        return requests;
    }

    /*
     * G3.2: selecting a key loads its source, through `source`. The
     * catalogue keeps the keyboard -- the system-browser stance, where you
     * walk the list and the definition follows -- and a Source tile is
     * opened beside it when the layout has none, so the answer has
     * somewhere to be seen.
     */
    const us::CatalogueEntry& e = c.entries[ (std::size_t) row.entry ];
    SourceDefinition& d = model.sourceDefinition();
    d.pending = true;
    d.pendingKey = e.key;

    CommandRequest request;
    request.kind = "source";
    request.text = e.key.name;
    request.index = e.key.arity;
    request.handle = (std::uint64_t) e.key.module;
    requests.push_back( request );

    if( !panelOnScreen( model, PanelKind::Source ) ) {
        const BufferId catalogue = model.layout().bufferOf( model.layout().focused() );
        model.showPanel( PanelKind::Source );
        focusBuffer( model, catalogue );
    }
    return requests;
}

/** G3.1: the catalogue, grouped by provenance, or filtered flat. */
void drawCatalogue( CellGrid& grid, const Model& model, const Rect& inner,
                    bool focused )
{
    const CatalogueState& c = model.catalogue();
    if( !c.loaded ) {
        drawEmpty( grid, inner, "no listing yet",
                   c.listingPending ? "asking the engine\xe2\x80\xa6"
                                    : "the catalogue fills when lens has an engine" );
        return;
    }

    int y = inner.y;
    if( !c.filter.empty() ) {
        Attr filterAttr;
        filterAttr.bold = true;
        grid.drawText( inner.x, y, "filter: " + c.filter, inner.w, filterAttr );
        ++y;
    }

    const std::vector<CatalogueRow> rows = model.catalogueRows();
    const int listRows = catalogueListRows( inner.h, c );
    if( rows.empty() ) {
        Attr dim;
        dim.colour = Colour::Dim;
        grid.drawText( inner.x, y, c.filter.empty() ? "(empty world)" : "(no match)",
                       inner.w, dim );
        return;
    }

    const int total = (int) rows.size();
    const int top = ensureVisible( c.selected, total, listRows, c.top );
    for( int row = 0; row < listRows; ++row ) {
        const int index = top + row;
        if( index >= total ) { break; }
        const CatalogueRow& r = rows[ (std::size_t) index ];

        Attr attr;
        std::string text;
        std::string count;
        if( r.kind == CatalogueRow::Kind::Group ) {
            attr.bold = true;
            text = ( r.open ? "\xe2\x96\xbe " : "\xe2\x96\xb8 " ) + r.label;
            if( !r.open ) {
                std::ostringstream os;
                os << " (" << r.count << ")";
                text += os.str();
            }
        } else {
            text = ( c.filter.empty() ? "    " : "" ) + r.label;
            std::ostringstream os;
            os << r.count;
            count = os.str();
            if( !c.filter.empty() ) {
                text += "  (" + r.group + ")";
            }
        }
        if( index == c.selected ) {
            attr.reverse = focused;
            attr.bold = attr.bold || !focused;
        }
        if( attr.reverse ) {
            grid.fill( inner.x, y + row, inner.w, 1, U' ', attr );
        }
        grid.drawText( inner.x, y + row, text, inner.w, attr );
        if( !count.empty() ) {
            const int cw = displayWidth( count );
            if( cw + 1 < inner.w ) {
                grid.drawText( inner.x + inner.w - cw, y + row, count, cw, attr );
            }
        }
    }
}


class CataloguePanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Catalogue; }
    std::string title() const override { return "Catalogue"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        (void) model; (void) buffer;
        return "catalogue";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        (void) buffer;
        return foldCatalogue( model, key );
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        CatalogueState& c = model.catalogue();
        const int total = (int) model.catalogueRows().size();
        if( c.selected >= total ) { c.selected = total > 0 ? total - 1 : 0; }
        c.top = ensureVisible( c.selected, total, catalogueListRows( inner.h, c ),
                               c.top );
        (void) buffer;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        const int total = (int) model.catalogueRows().size();
        if( total == 0 ) { return false; }
        view.cursorLine = model.catalogue().selected;
        view.topLine = model.catalogue().top;
        view.viewportRows = catalogueListRows( inner.h, model.catalogue() );
        view.totalLines = total;
        (void) buffer;
        return view.viewportRows > 0;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawCatalogue( grid, model, inner, focused );
        (void) buffer;
    }
};


class CatalogueModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "catalogue";
        info.title = "Catalogue";
        info.order = 600;
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "view.catalogue", "Catalogue",
                            "Show the Catalogue: every predicate in the world, "
                            "grouped by where it came from. Type to filter; "
                            "Enter shows the definition in Source." )
                       .category( "Window" )
                       .helpTopic( "catalogue" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Catalogue );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "catalogue", "The catalogue", {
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
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    CataloguePanel m_panel;
};

} // namespace

LENS_MODULE( CatalogueModule );

} // namespace lens
