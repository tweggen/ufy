/**
 * @file panels/help.cpp
 *
 * The Help panel -- UI.md section 5.3: a small hypertext, scrolled to keep
 * the cursor visible. F1 and openHelp() are the shell's; what is in the
 * tile is this.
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

/** The Help panel's keys: a small hypertext browser. */
void foldHelp( Model& model, Buffer& help, const Key& key )
{
    const HelpBook* book = model.helpBook();
    if( !book ) {
        return;
    }
    const HelpTopic* topic = book->topic( help.help.topicId );
    const int lineCount = topic ? (int) topic->lines.size() : 0;

    if( key.code == Key::Code::Down ) {
        if( help.help.cursor + 1 < lineCount ) { ++help.help.cursor; }
        followCursor( model, help );
        return;
    }
    if( key.code == Key::Code::Up ) {
        if( help.help.cursor > 0 ) { --help.help.cursor; }
        followCursor( model, help );
        return;
    }

    if( key.code == Key::Code::Backspace ) {
        if( help.help.history.empty() ) {
            model.setMessage( "no earlier help topic" );
            return;
        }
        help.help.topicId = help.help.history.back();
        help.help.history.pop_back();
        help.help.cursor = 0;
        help.help.top = 0;
        return;
    }

    if( key.code == Key::Code::Enter ) {
        if( !topic || help.help.cursor >= lineCount ) {
            return;
        }
        const std::vector<std::string> links =
            HelpBook::linksOn( topic->lines[ (std::size_t) help.help.cursor ] );
        if( links.empty() ) {
            model.setMessage( "no link on this line" );
            return;
        }
        if( !book->topic( links[0] ) ) {
            /* A dead link is a bug in the help, and says so rather than
             * doing nothing -- silence is how dead links survive. */
            model.setMessage( "help topic '" + links[0] + "' does not exist" );
            return;
        }
        help.help.history.push_back( help.help.topicId );
        help.help.topicId = links[0];
        help.help.cursor = 0;
        help.help.top = 0;
        return;
    }
}

/** The Help panel: a small hypertext, scrolled to keep the cursor visible. */
void drawHelp( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner )
{
    const HelpBook* book = model.helpBook();
    const HelpTopic* topic = book ? book->topic( buffer.help.topicId ) : NULL;

    if( !topic ) {
        grid.drawText( inner.x, inner.y,
                       "no help topic '" + buffer.help.topicId + "'",
                       inner.w, Attr() );
        return;
    }

    /*
     * Wrap first, then scroll, so the cursor is still counted in SOURCE
     * lines -- Up/Down and Enter address the topic's lines, not the
     * accidents of how wide the tile happens to be.
     */
    struct Rendered {
        std::string text;
        int source;
    };
    std::vector<Rendered> rendered;
    int cursorRow = 0;

    for( std::size_t i = 0; i < topic->lines.size(); ++i ) {
        const std::string display = HelpBook::stripLinkMarkup( topic->lines[i] );
        const std::vector<std::string> wrapped = wrapLine( display, inner.w );

        if( (int) i == buffer.help.cursor ) {
            cursorRow = (int) rendered.size();
        }
        for( std::size_t k = 0; k < wrapped.size(); ++k ) {
            Rendered row;
            row.text = wrapped[k];
            row.source = (int) i;
            rendered.push_back( row );
        }
        if( wrapped.empty() ) {
            Rendered row;
            row.text.clear();
            row.source = (int) i;
            rendered.push_back( row );
        }
    }

    /*
     * The viewport is MODEL state (buffer.help.top), maintained by fold.
     * The view only clamps it, so that a resize between keystrokes cannot
     * leave the cursor off screen -- it never decides where the view should
     * be, because that decision needs to know where it was.
     */
    const int scroll = ensureVisible( cursorRow, (int) rendered.size(),
                                      inner.h, buffer.help.top );

    for( int row = 0; row < inner.h; ++row ) {
        const int index = scroll + row;
        if( index >= (int) rendered.size() ) {
            break;
        }

        const Rendered& line = rendered[ (std::size_t) index ];
        const std::string& raw =
            topic->lines[ (std::size_t) line.source ];

        Attr attr;
        if( line.source == buffer.help.cursor ) {
            attr.reverse = true;
        } else if( !HelpBook::linksOn( raw ).empty() ) {
            /*
             * A line carrying a link is marked with an attribute, not only a
             * colour: ARCHITECTURE section 6.2 forbids meaning carried by
             * colour alone, and "you can press Enter here" is meaning.
             */
            attr.underline = true;
            attr.colour = Colour::Accent;
        }

        grid.drawText( inner.x, inner.y + row, line.text, inner.w, attr );
    }

    /*
     * Say when there is more.
     *
     * At 80x24 the welcome page shows its first eight lines, and without
     * this a first-time reader sees three keys, no sign of the rest, and no
     * reason to press Down -- so they never find out how to quit. The
     * marker is drawn over the right edge of the last row, which is the one
     * place guaranteed not to be the start of a sentence.
     */
    const int shown = (int) rendered.size() - scroll;
    if( shown > inner.h ) {
        const std::string marker = " more \xe2\x96\xbe Down ";
        const int markerWidth = displayWidth( marker );
        if( markerWidth < inner.w ) {
            Attr attr;
            attr.reverse = true;
            grid.drawText( inner.x + inner.w - markerWidth,
                           inner.y + inner.h - 1, marker, markerWidth, attr );
        }
    }
    if( scroll > 0 ) {
        const std::string marker = " Up \xe2\x96\xb4 more ";
        const int markerWidth = displayWidth( marker );
        if( markerWidth < inner.w ) {
            Attr attr;
            attr.reverse = true;
            grid.drawText( inner.x + inner.w - markerWidth, inner.y,
                           marker, markerWidth, attr );
        }
    }
}


class HelpPanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Help; }
    std::string title() const override { return "Help"; }

    std::string helpTopic( const Model&, const Buffer& ) const override
    {
        return "help";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        foldHelp( model, buffer, key );
        return std::vector<CommandRequest>();
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        const HelpBook* book = model.helpBook();
        const HelpTopic* topic = book ? book->topic( buffer.help.topicId ) : NULL;
        if( !topic ) { return; }

        /*
         * In SCREEN rows, not source lines: a wrapped line is three rows
         * tall, and a viewport measured in source lines would let the
         * cursor slide off the bottom of a topic full of long paragraphs.
         */
        const WrapMap map = wrapMap( topic->lines, inner.w );
        const int cursorRow =
            ( buffer.help.cursor >= 0
              && buffer.help.cursor < (int) map.rowOfLine.size() )
                ? map.rowOfLine[ (std::size_t) buffer.help.cursor ] : 0;

        buffer.help.top = ensureVisible( cursorRow, map.totalRows, inner.h,
                                         buffer.help.top );
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        const HelpBook* book = model.helpBook();
        const HelpTopic* topic = book ? book->topic( buffer.help.topicId ) : NULL;
        if( !topic ) { return false; }

        /* Rendered rows, matching followCursor() and the renderer. If these
         * three disagreed the tests would assert something the user never
         * sees, which is worse than not testing at all. */
        const WrapMap map = wrapMap( topic->lines, inner.w );
        view.cursorLine =
            ( buffer.help.cursor >= 0
              && buffer.help.cursor < (int) map.rowOfLine.size() )
                ? map.rowOfLine[ (std::size_t) buffer.help.cursor ] : 0;
        view.topLine = buffer.help.top;
        view.viewportRows = inner.h;
        view.totalLines = map.totalRows;
        return true;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawHelp( grid, model, buffer, inner );
        (void) focused;
    }
};


class HelpModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "help";
        info.title = "Help";
        info.order = 900;
        return info;
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "help", "Help", {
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
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    HelpPanel m_panel;
};

} // namespace

LENS_MODULE( HelpModule );

} // namespace lens
