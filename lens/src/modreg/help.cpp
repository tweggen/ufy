/**
 * @file help.cpp
 */

#include "help.hpp"

#include <cctype>
#include <sstream>

namespace lens {

namespace {

const Key::Code kFunctionKeys[] = {
    Key::Code::F1, Key::Code::F2, Key::Code::F3, Key::Code::F4,
    Key::Code::F5, Key::Code::F6, Key::Code::F7, Key::Code::F8,
    Key::Code::F9, Key::Code::F10, Key::Code::F11, Key::Code::F12
};

const std::size_t kFunctionKeyCount =
    sizeof( kFunctionKeys ) / sizeof( kFunctionKeys[0] );

} // namespace

std::vector<Hint> functionKeyHints( const CommandTable& table,
                                    const Keymap& keymap,
                                    const Model* model )
{
    std::vector<Hint> hints;

    /* The plain keys, then the same held with Alt, Ctrl or Shift -- last,
     * because the end of the line is what a narrow screen cuts off. */
    std::vector<Key> keys;
    for( int held = 0; held < 4; ++held ) {
        for( std::size_t i = 0; i < kFunctionKeyCount; ++i ) {
            keys.push_back( Key::named( kFunctionKeys[i], held == 2, held == 1, held == 3 ) );
        }
    }

    /* Twice: the keys of the moment first, then the ones always there. */
    for( int pass = 0; pass < 2; ++pass ) {
        for( std::size_t i = 0; i < keys.size(); ++i ) {
            KeySeq seq;
            seq.push_back( keys[i] );

            const std::string commandId = keymap.lookup( seq );
            if( commandId.empty() ) {
                continue;
            }
            const Command* command = table.find( commandId );
            const bool situational = command && command->hintsWhenEnabled();
            if( situational != ( pass == 0 ) ) {
                continue;
            }
            const bool conditional = situational || ( command && command->hintsOnlyEnabled() );
            if( conditional && !( model && command->enabled( *model ) ) ) {
                continue;
            }
            if( !command ) {
                /*
                 * A binding to a command nobody registered. Shown with the id
                 * rather than skipped, because a silently missing hint is how a
                 * typo in a config file becomes an hour of confusion.
                 */
                Hint hint;
                hint.key = toString( seq );
                hint.title = commandId + " (not registered)";
                hint.commandId = commandId;
                hints.push_back( hint );
                continue;
            }

            Hint hint;
            hint.key = toString( seq );
            hint.title = command->title();
            hint.commandId = commandId;
            hints.push_back( hint );
        }
    }

    return hints;
}


std::string renderHintLine( const std::vector<Hint>& hints, int width )
{
    if( width <= 0 ) {
        return std::string();
    }

    std::string line;
    for( std::size_t i = 0; i < hints.size(); ++i ) {
        std::string entry = hints[i].key + " " + hints[i].title;
        const std::string candidate = line.empty() ? entry : line + "  " + entry;
        if( (int) candidate.size() > width ) {
            break;
        }
        line = candidate;
    }

    if( (int) line.size() > width ) {
        line.resize( (std::size_t) width );
    }
    line.resize( (std::size_t) width, ' ' );
    return line;
}


std::string generateKeymapPage( const CommandTable& table,
                                const Keymap& keymap )
{
    std::ostringstream page;

    page << "# Keys and commands\n\n"
         << "Generated from the live command table, so it cannot disagree\n"
         << "with the bindings actually in effect.\n\n";

    const std::vector<Command>& commands = table.all();
    if( commands.empty() ) {
        page << "(no commands are registered)\n";
        return page.str();
    }

    /* Widest id, so the columns line up without a layout engine. */
    std::size_t idWidth = 0;
    for( std::size_t i = 0; i < commands.size(); ++i ) {
        if( commands[i].id().size() > idWidth ) {
            idWidth = commands[i].id().size();
        }
    }

    for( std::size_t i = 0; i < commands.size(); ++i ) {
        const Command& command = commands[i];
        const KeySeq seq = keymap.bindingFor( command.id() );
        const std::string binding = seq.empty() ? "(unbound)" : toString( seq );

        page << command.id();
        page << std::string( idWidth - command.id().size() + 2, ' ' );
        page << binding << "\n";
        page << "    " << command.title() << "\n";
        page << "    " << keymap.respell( command.help() ) << "\n";
        if( !command.helpTopic().empty() ) {
            page << "    see [[" << command.helpTopic() << "]]\n";
        }
        page << "\n";
    }

    return page.str();
}

std::vector<MenuHeading> menuHeadings()
{
    /*
     * Fixed, and in the bar's order. Deriving them from the registered
     * commands instead would make the menu's headings appear and disappear
     * as modules load, so a user could not learn where anything lives.
     *
     * Named for what a user wants to do, as other editors name them, not for
     * the parts of lens; and no two begin with the same letter, so each
     * opens with its first (UI.md section 1.1).
     */
    static const struct { const char* name; const char* id; char letter; }
        kHeadings[] = {
            { "File",   "menu.file",   'f' },
            { "Edit",   "menu.edit",   'e' },
            { "Block",  "menu.block",  'b' },
            { "Search", "menu.search", 's' },
            { "View",   "menu.view",   'v' },
            { "Run",    "menu.run",    'r' },
            { "Debug",  "menu.debug",  'd' },
            { "Window", "menu.window", 'w' },
            { "Help",   "menu.help",   'h' },
        };

    std::vector<MenuHeading> headings;
    for( std::size_t i = 0; i < sizeof( kHeadings ) / sizeof( kHeadings[0] ); ++i ) {
        MenuHeading heading;
        heading.name = kHeadings[i].name;
        heading.commandId = kHeadings[i].id;
        heading.defaultLetter = kHeadings[i].letter;
        headings.push_back( heading );
    }
    return headings;
}


std::vector<std::string> menuCategories()
{
    std::vector<std::string> categories;
    const std::vector<MenuHeading> headings = menuHeadings();
    for( std::size_t i = 0; i < headings.size(); ++i ) {
        categories.push_back( headings[i].name );
    }
    return categories;
}


int menuHeadingColumn( std::size_t index )
{
    /* " File  Edit  Block ..." -- one space of margin, two between. */
    const std::vector<MenuHeading> headings = menuHeadings();
    int column = 1;
    for( std::size_t i = 0; i < index && i < headings.size(); ++i ) {
        column += (int) headings[i].name.size() + 2;
    }
    return column;
}


int menuMnemonic( const MenuHeading& heading, const Keymap& keymap )
{
    const KeySeq seq = keymap.bindingFor( heading.commandId );
    if( seq.size() != 1 ) {
        return -1;
    }
    const Key& key = seq[0];
    if( key.code != Key::Code::Char || !key.alt || key.ctrl || key.ch >= 0x80 ) {
        return -1;
    }

    const char wanted = (char) std::tolower( (int) key.ch );
    for( std::size_t i = 0; i < heading.name.size(); ++i ) {
        if( (char) std::tolower( (unsigned char) heading.name[i] ) == wanted ) {
            return (int) i;
        }
    }
    return -1;
}

} // namespace lens
