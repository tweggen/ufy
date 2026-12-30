/**
 * @file view.cpp
 *
 * The four frame regions of UI.md section 1, and the tiles between them.
 */

#include "view.hpp"
#include "module.hpp"
#include "panel-kit.hpp"

#include "../modreg/help.hpp"
#include "text-wrap.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <sstream>

namespace lens {

namespace {

/**
 * UI.md section 1: the menu bar.
 *
 * Every heading has its mnemonic underlined, always -- not only while the
 * bar has the keyboard -- because the point of a mnemonic is that you can
 * use it without first opening the menu to find out what it is. The active
 * heading is drawn OUT of reverse video, so it stands out in the monochrome
 * tier as well as in colour (ARCHITECTURE section 6.2).
 */
void drawMenuBar( CellGrid& grid, const Model& model )
{
    Attr bar;
    bar.reverse = true;
    grid.fill( 0, 0, model.width(), 1, U' ', bar );

    const std::vector<MenuHeading> headings = menuHeadings();
    for( std::size_t i = 0; i < headings.size(); ++i ) {
        const int column = menuHeadingColumn( i );
        const bool active = model.menuActive()
                         && (int) i == model.menuBar().heading;

        Attr attr = bar;
        if( active ) {
            attr.reverse = false;
            attr.bold = true;
            /* One column of margin either side, so the lit heading reads
             * as a selected cell rather than as recoloured letters. */
            grid.fill( column - 1, 0, (int) headings[i].name.size() + 2, 1,
                       U' ', attr );
        }
        grid.drawText( column, 0, headings[i].name,
                       model.width() - column, attr );

        const int mnemonic = menuMnemonic( headings[i], model.keymap() );
        if( mnemonic >= 0 ) {
            Attr underlined = attr;
            underlined.underline = true;
            grid.drawText( column + mnemonic, 0,
                           headings[i].name.substr( (std::size_t) mnemonic, 1 ),
                           model.width() - column - mnemonic, underlined );
        }
    }
}


/**
 * The open drop-down: the one overlay (UI.md section 1).
 *
 * Drawn after the tiles, over them, inside the rectangle the model computed
 * -- so it is the model, not the renderer, that guarantees it fits.
 */
void drawMenuDropdown( CellGrid& grid, const Model& model )
{
    const Rect box = model.menuDropdownRect();
    if( box.w < 3 || box.h < 3 ) {
        return;
    }
    const MenuBarState& menu = model.menuBar();
    const std::vector<const Command*> items = model.menuItems( menu.heading );

    /* An overlay must erase what is under it, or tile text shows through
     * the gaps between items. */
    grid.fill( box.x, box.y, box.w, box.h, U' ', Attr() );

    Attr border;
    border.bold = true;
    grid.drawBox( box.x, box.y, box.w, box.h, std::string(), border );

    const Rect inner( box.x + 1, box.y + 1, box.w - 2, box.h - 2 );

    if( items.empty() ) {
        Attr empty;
        empty.colour = Colour::Dim;
        grid.drawText( inner.x + 1, inner.y, kMenuEmptyText, inner.w - 2, empty );
        return;
    }

    const std::vector<int> rows = model.menuRows( menu.heading );
    const int scroll = ensureVisible( model.menuSelectedRow(), (int) rows.size(),
                                      inner.h, menu.top );

    for( int row = 0; row < inner.h; ++row ) {
        if( scroll + row >= (int) rows.size() ) { break; }
        const int index = rows[ (std::size_t) ( scroll + row ) ];
        if( index < 0 ) {
            /* A divider, joined to the border on both sides. */
            std::string line = "\xe2\x94\x9c";
            for( int x = 0; x < inner.w; ++x ) { line += "\xe2\x94\x80"; }
            grid.drawText( box.x, inner.y + row, line + "\xe2\x94\xa4", box.w, border );
            continue;
        }
        const Command& command = *items[ (std::size_t) index ];

        Attr attr;
        if( index == menu.selected ) {
            attr.reverse = true;
        } else if( !command.enabled( model ) ) {
            /* Disabled, not hidden -- same rule as the palette. */
            attr.colour = Colour::Dim;
        }

        grid.fill( inner.x, inner.y + row, inner.w, 1, U' ', attr );
        grid.drawText( inner.x + 1, inner.y + row, command.title(),
                       inner.w - 2, attr );

        const std::string keys = model.menuItemKey( command );
        if( !keys.empty() ) {
            const int at = inner.x + inner.w - 1 - displayWidth( keys );
            grid.drawText( at, inner.y + row, keys, displayWidth( keys ), attr );
        }
    }

    /* Say when there is more, on the border, where it covers no item. */
    if( scroll > 0 ) {
        grid.drawText( box.x + box.w - 3, box.y, "\xe2\x96\xb4", 1, border );
    }
    if( scroll + inner.h < (int) rows.size() ) {
        grid.drawText( box.x + box.w - 3, box.y + box.h - 1, "\xe2\x96\xbe", 1,
                       border );
    }
}


void drawStatusLine( CellGrid& grid, const Model& model )
{
    const int y = model.height() - 2;

    Attr attr;
    attr.reverse = true;
    grid.fill( 0, y, model.width(), 1, U' ', attr );

    /*
     * A message displaces the status for as long as it is set. It is the
     * answer to something the user just did, so it wins over standing
     * information they can get back by doing nothing.
     */
    std::string text = model.message().empty() ? model.status()
                                               : model.keymap().respell( model.message() );
    if( model.message().empty() && !model.capabilities().coreName.empty() ) {
        text = model.sessionStatus();
        if( model.sessionDegraded() ) {
            /* G7.3: the one standing state that is a warning. */
            attr.colour = Colour::Warning;
            attr.bold = true;
        }
    }

    /*
     * While a drop-down is open, what the highlighted item DOES -- the
     * status line of the Borland IDEs, which is how their menus explained
     * themselves without a manual. Generated from the command's own help
     * text, so it cannot drift from the command.
     */
    if( model.message().empty() && model.menuOpen() ) {
        const std::vector<const Command*> items =
            model.menuItems( model.menuBar().heading );
        const int selected = model.menuBar().selected;
        if( selected >= 0 && selected < (int) items.size() ) {
            text = model.keymap().respell( items[ (std::size_t) selected ]->help() );
        }
    }
    grid.drawText( 1, y, text, model.width() - 2, attr );
}


void drawHintLine( CellGrid& grid, const Model& model )
{
    const int y = model.height() - 1;

    /*
     * UI.md section 5.1: never blank and never stale, because it is
     * generated from the command table rather than written down. An
     * unfinished chord displaces it -- a prefix that silently swallowed the
     * next keystroke is indistinguishable from a hang.
     */
    std::string text;
    if( model.paletteActive() ) {
        /*
         * UI.md section 4: "the minibuffer occupies the hint line when
         * active". The palette's own tile lists the candidates; this is the
         * line being typed into, which is where the eye already is.
         */
        const Buffer* palette = model.focusedBuffer();
        const bool isPalette = palette && palette->kind == PanelKind::Palette;
        const std::string input = isPalette ? palette->palette.input
                                            : std::string();
        const std::string label =
            ( isPalette && !palette->palette.prompt.empty() )
                ? palette->palette.prompt : model.keymap().respell( "M-x" ) + " ";
        text = label + input + "_";
    } else if( model.menuOpen() ) {
        /* The menu's own keys, which no command table entry describes:
         * they are fixed by foldMenu, not bindings. */
        text = model.menuBar().heading == kLocalMenu
                   ? "Up/Down Choose  Enter Run  Esc Close"
                   : "Up/Down Choose  Left/Right Next menu  Enter Run  Esc Back";
    } else if( model.menuActive() ) {
        text = "Left/Right Choose  Enter Open  Esc Close";
    } else if( !model.pendingKeys().empty() ) {
        text = toString( model.pendingKeys() ) + "-";
    } else {
        const std::vector<Hint> hints =
            functionKeyHints( model.commands(), model.keymap(), &model );
        text = renderHintLine( hints, model.width() );
    }

    grid.fill( 0, y, model.width(), 1, U' ', Attr() );
    grid.drawText( 0, y, text, model.width(), Attr() );
}


/** The command palette: every command, filtered, with its binding. */
void drawPalette( CellGrid& grid, const Model& model, const Buffer& buffer,
                  const Rect& inner )
{
    Attr prompt;
    prompt.bold = true;

    if( !buffer.palette.prompt.empty() ) {
        /* A question: the line being answered, and how to answer it. */
        grid.drawText( inner.x, inner.y,
                       buffer.palette.prompt + buffer.palette.input + "_",
                       inner.w, prompt );
        Attr how;
        how.colour = Colour::Dim;
        grid.drawText( inner.x, inner.y + 1,
                       "Enter accepts \xc2\xb7 Esc cancels \xc2\xb7 C-u clears",
                       inner.w, how );
        return;
    }

    const std::vector<const Command*> matches = model.paletteMatches();

    grid.drawText( inner.x, inner.y,
                   model.keymap().respell( "M-x" ) + " " + buffer.palette.input + "_",
                   inner.w, prompt );

    if( matches.empty() ) {
        Attr none;
        none.colour = Colour::Dim;
        grid.drawText( inner.x, inner.y + 1, "(no command matches)", inner.w,
                       none );
        return;
    }

    /* Scroll so the selection stays visible in a short tile. */
    const int rows = inner.h - 1;
    const int scroll = ensureVisible( buffer.palette.selected,
                                      (int) matches.size(), rows,
                                      buffer.palette.top );

    for( int row = 0; row < rows; ++row ) {
        const int index = scroll + row;
        if( index >= (int) matches.size() ) {
            break;
        }
        const Command& command = *matches[ (std::size_t) index ];
        const KeySeq binding = model.keymap().bindingFor( command.id() );

        std::string line = command.id();
        if( !binding.empty() ) {
            line += "  (" + toString( binding ) + ")";
        }
        line += "  -- " + command.title();

        Attr attr;
        if( index == buffer.palette.selected ) {
            attr.reverse = true;
        } else if( !command.enabled( model ) ) {
            /*
             * Disabled, not hidden: UI.md's rule that discovering a command
             * exists must not require it to be usable at that moment.
             */
            attr.colour = Colour::Dim;
        }

        grid.drawText( inner.x, inner.y + 1 + row, line, inner.w, attr );
    }
}



/**
 * G4.12: the load confirmation. Says what is about to happen, what would
 * be lost, and the three answers -- UI.md section 10 rule 3, "destructive
 * things are named".
 */
void drawConfirm( CellGrid& grid, const Model& model, const Rect& inner )
{
    Attr bold;
    bold.bold = true;
    Attr warn;
    warn.colour = Colour::Warning;
    warn.bold = true;   /* G8.4: what would be lost must show in monochrome */
    Attr dim;
    dim.colour = Colour::Dim;

    /*
     * The question and its answers first, whatever the tile's size: a
     * dialog clipped to what it would lose, with the keys cut off below,
     * asks something nobody can see how to answer. At 80x24 the tile is
     * six rows.
     */
    std::vector<std::pair<std::string, Attr>> lines;
    if( model.confirmKind() == Model::ConfirmKind::Quit ) {
        const Model::QuitLosses losses = model.quitLosses();
        const std::string& journal = model.image().journal;
        const bool kept = !journal.empty() && !losses.world.empty();
        lines.emplace_back( "Leave with changes unsaved?", bold );
        lines.emplace_back( model.keymap().respell( std::string( "y leave \xc2\xb7 " )
            + ( kept ? "d leave and discard \xc2\xb7 " : "" )
            + "n or Esc stay \xc2\xb7 F1 help" ), bold );
        if( kept ) {
            lines.emplace_back( "The next start offers these again, from "
                                + elideFront( journal, std::max( 8, inner.w - 42 ) ) + ":", Attr() );
        } else if( !losses.world.empty() ) {
            lines.emplace_back( model.keymap().respell( "Lost unless saved first (F2):" ), Attr() );
        }
        for( const std::string& loss : losses.world ) {
            lines.emplace_back( "  - " + loss, kept ? Attr() : warn );
        }
        if( !losses.edit.empty() ) {
            lines.emplace_back( model.keymap().respell( "Lost unless sent first (F3):" ), Attr() );
            for( const std::string& loss : losses.edit ) {
                lines.emplace_back( "  - " + loss, warn );
            }
        }
    } else if( model.confirmKind() == Model::ConfirmKind::DropEdit ) {
        const SourceDefinition& d = model.sourceDefinition();
        const auto name = []( const us::PredicateKey& key ) {
            return key.name + "/" + std::to_string( key.arity );
        };
        lines.emplace_back( d.fresh ? std::string( "Drop the new rule you began?" )
                                    : "Drop your edit of " + name( d.key ) + "?", bold );
        lines.emplace_back( "y drop it \xc2\xb7 n or Esc keep editing \xc2\xb7 F1 help", bold );
        lines.emplace_back( "y then opens " + name( model.confirmKey() ) + ".", Attr() );
        lines.emplace_back( model.keymap().respell(
            "To keep the edit: n, then F3 sends it." ), Attr() );
    } else if( model.confirmKind() == Model::ConfirmKind::DeleteRule ) {
        const us::PredicateKey& key = model.confirmKey();
        const SourceDefinition& d = model.sourceDefinition();
        const std::uint32_t clauses = clausesOf( model.catalogue(), key );
        lines.emplace_back( "Delete " + predicateName( key ) + ", " + std::to_string( clauses )
                            + ( clauses == 1 ? " clause?" : " clauses?" ), bold );
        lines.emplace_back( "y delete it \xc2\xb7 n or Esc keep it \xc2\xb7 F1 help", bold );
        if( d.set && d.dirty && !d.fresh && samePredicate( d.key, key ) ) {
            lines.emplace_back( "Your edit of it, never sent, goes too.", warn );
        }
        if( model.confirmObstacle().empty() ) {
            lines.emplace_back( model.keymap().respell( "C-x C-z brings it back." ), Attr() );
        } else {
            lines.emplace_back( "This cannot be undone: " + model.confirmObstacle(), warn );
        }
    } else if( model.confirmKind() == Model::ConfirmKind::NameChanged ) {
        const std::string was = predicateName( model.sourceDefinition().key );
        std::string now;
        for( const us::PredicateKey& key : model.namesInstead() ) {
            now += ( now.empty() ? "" : ", " ) + predicateName( key );
        }
        lines.emplace_back( was + " is now called " + now + ".", bold );
        lines.emplace_back( "r rename it \xc2\xb7 a add a second rule \xc2\xb7 n or Esc back", bold );
        if( model.confirmObstacle().empty() ) {
            lines.emplace_back( "r takes " + was + " away; a keeps it as it was.", Attr() );
        } else {
            lines.emplace_back( "r cannot be undone: " + model.confirmObstacle(), warn );
        }
    } else if( model.confirmKind() == Model::ConfirmKind::Recover ) {
        /* G4.13: a session ended without saving, and left its journal. */
        const us::JournalFound& f = model.image().found;
        lines.emplace_back( "Recover the session that ended without saving?", bold );
        lines.emplace_back( model.keymap().respell(
            "y recovers it \xc2\xb7 n sets it aside \xc2\xb7 F1 help" ), bold );
        std::ostringstream what;
        what << elideFront( f.path, std::max( 8, inner.w - 30 ) );
        if( !f.modified.empty() ) { what << ", written " << f.modified; }
        lines.emplace_back( what.str(), Attr() );
        if( f.readable ) {
            std::ostringstream holds;
            holds << "  holds " << f.modules << ( f.modules == 1 ? " module, " : " modules, " )
                  << f.changes << ( f.changes == 1 ? " change" : " changes" );
            lines.emplace_back( holds.str(), Attr() );
            if( f.droppedBytes > 0 ) {
                std::ostringstream cut;
                cut << "  its last " << f.droppedBytes << " bytes were cut short; "
                    << "the rest is recovered";
                lines.emplace_back( cut.str(), warn );
            }
        } else {
            lines.emplace_back( "  it cannot be read: " + f.why, warn );
        }
        lines.emplace_back( "n keeps it, as " + elideFront( f.path + ".declined",
                                                           std::max( 8, inner.w - 12 ) ), dim );
        if( model.loadWouldLose() ) {
            lines.emplace_back( model.keymap().respell(
                "Recovering replaces this world. Lost unless saved first (F2):" ), Attr() );
            for( const std::string& loss : model.loadLosses() ) {
                lines.emplace_back( "  - " + loss, warn );
            }
        }
    } else {
        lines.emplace_back( "Load " + elideFront( model.image().confirmPath,
                                                  std::max( 8, inner.w - 30 ) )
                            + "? It replaces this world.", bold );
        lines.emplace_back( model.keymap().respell(
            "y load it \xc2\xb7 n or Esc keeps this world \xc2\xb7 F1 help" ), bold );
        lines.emplace_back( model.keymap().respell( "Lost unless saved first (F2):" ), Attr() );
        const std::vector<std::string> losses = model.loadLosses();
        for( std::size_t i = 0; i < losses.size(); ++i ) {
            lines.emplace_back( "  - " + losses[i], warn );
        }
    }

    const int rows = inner.h;
    for( int i = 0; i < rows && i < (int) lines.size(); ++i ) {
        const bool cut = i == rows - 1 && (int) lines.size() > rows;
        if( cut ) {
            std::ostringstream os;
            os << "  (+" << ( lines.size() - (std::size_t) i ) << " more)";
            grid.drawText( inner.x, inner.y + i, os.str(), inner.w, dim );
            break;
        }
        grid.drawText( inner.x, inner.y + i, lines[ (std::size_t) i ].first, inner.w,
                       lines[ (std::size_t) i ].second );
    }
}


/**
 * The number that `window.tile-N` finds this tile by, while a key is bound to
 * that command -- otherwise none: a number no key answers to is clutter.
 */
std::string tileNumber( const Model& model, TileId tile )
{
    const std::vector<TileId> tiles = model.layout().tiles();
    for( std::size_t i = 0; i < tiles.size() && i < 9; ++i ) {
        if( tiles[i] == tile ) {
            const std::string number = std::to_string( i + 1 );
            return model.keymap().bindingFor( "window.tile-" + number ).empty()
                 ? std::string() : number;
        }
    }
    return std::string();
}


/** One tile: a titled box, and what its panel draws inside it. */
void drawTile( CellGrid& grid, const Model& model, const Placement& placement,
               bool focused )
{
    const BufferId bufferId = model.layout().bufferOf( placement.tile );
    const Buffer* buffer = model.buffer( bufferId );
    std::string title = buffer ? buffer->title : std::string( "(empty)" );
    const std::string number = tileNumber( model, placement.tile );

    if( placement.stub ) {
        /*
         * A demoted tile: one row, its title, and a marker saying it is
         * folded rather than empty. Still focusable -- Tab reaches it, and
         * focusing it is what un-demotes it on the next solve.
         */
        Attr attr;
        attr.colour = Colour::Dim;
        if( focused ) {
            attr.reverse = true;
            attr.colour = Colour::Accent;
        }
        grid.fill( placement.rect.x, placement.rect.y, placement.rect.w, 1,
                   U' ', attr );
        grid.drawText( placement.rect.x, placement.rect.y,
                       "\xe2\x96\xb8 " + ( number.empty() ? "" : number + " " ) + title,
                       placement.rect.w, attr );
        return;
    }

    Attr border;
    if( focused ) {
        border.colour = Colour::Accent;
        border.bold = true;
    } else {
        border.colour = Colour::Dim;
    }

    if( model.layout().zoomed() ) {
        /* The others are out of sight, so say that they are there. */
        std::ostringstream os;
        os << title << " \xc2\xb7 zoomed, " << ( model.layout().tileCount() - 1 ) << " behind";
        title = os.str();
    }
    grid.drawBox( placement.rect.x, placement.rect.y,
                  placement.rect.w, placement.rect.h, title, border );

    /* In the frame's corner, where Turbo Pascal had it -- if the title
     * leaves room for it. */
    if( !number.empty() && displayWidth( title ) + 10 <= placement.rect.w ) {
        grid.drawText( placement.rect.x + placement.rect.w - 5, placement.rect.y,
                       " " + number + " ", 3, border );
    }

    if( !buffer ) {
        return;
    }

    const Rect inner( placement.rect.x + 1, placement.rect.y + 1,
                      placement.rect.w - 2, placement.rect.h - 2 );
    if( inner.w <= 0 || inner.h <= 0 ) {
        return;
    }

    /* The shell draws its own dialogs; every other tile is a panel's. */
    if( buffer->kind == PanelKind::Palette ) {
        drawPalette( grid, model, *buffer, inner );
        return;
    }
    if( buffer->kind == PanelKind::Confirm ) {
        drawConfirm( grid, model, inner );
        return;
    }
    if( const Panel* panel = panelFor( buffer->kind ) ) {
        panel->view( grid, model, *buffer, inner, focused );
        return;
    }

    for( int i = 0; i < inner.h && i < (int) buffer->lines.size(); ++i ) {
        grid.drawText( inner.x, inner.y + i, buffer->lines[ (std::size_t) i ],
                       inner.w, Attr() );
    }
}

} // namespace

CellGrid view( const Model& model )
{
    CellGrid grid( model.width(), model.height() );

    if( model.width() <= 0 || model.height() <= 0 ) {
        return grid;
    }

    const Rect area = model.tileArea();
    const Solution solution = solve( model.layout(), area );

    for( std::size_t i = 0; i < solution.placements.size(); ++i ) {
        const Placement& placement = solution.placements[i];
        drawTile( grid, model, placement,
                  placement.tile == model.layout().focused() );
    }

    drawStatusLine( grid, model );
    drawHintLine( grid, model );

    /* Last, because the drop-down is drawn OVER the tiles. */
    drawMenuBar( grid, model );
    drawMenuDropdown( grid, model );

    return grid;
}

} // namespace lens
