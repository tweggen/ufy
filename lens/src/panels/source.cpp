/**
 * @file panels/source.cpp
 *
 * The Source panel -- G3.2 and G5.3: a definition in the editor, F3 to
 * redefine it, or the place a diagnostic points at.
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

/** The Source panel has the keyboard, on a definition's text (not the selector). */
bool sourceEditorFocused( const Model& model )
{
    const Buffer* focused = model.focusedBuffer();
    return focused && focused->kind == PanelKind::Source
        && model.sourceShows() == Model::SourceShows::Definition
        && model.sourceDefinition().set
        && !model.sourceDefinition().selectorFocused;
}

/**
 * Source has the keyboard but not yet the text it was opened for: says so,
 * and the key does nothing. See SourceDefinition::awaited.
 */
bool stillFetching( Model& model )
{
    const SourceDefinition& d = model.sourceDefinition();
    const Buffer* focused = model.focusedBuffer();
    if( !d.pending || !d.awaited || !focused || focused->kind != PanelKind::Source ) {
        return false;
    }
    model.setMessage( "still fetching " + d.pendingKey.name + "/"
                      + std::to_string( d.pendingKey.arity ) );
    return true;
}

bool isBlank( const std::string& text )
{
    return std::all_of( text.begin(), text.end(),
                        []( char c ) { return std::isspace( (unsigned char) c ) != 0; } );
}

/**
 * `source.new`: a blank definition in the Source panel, with the keyboard --
 * the Smalltalk browser's way to a new method, where the code pane is where
 * you write it and accepting it is what creates it. Never over an unsent
 * edit: that is the user's work, and nothing here asks before dropping it.
 */
void startNewDefinition( Model& model )
{
    SourceDefinition& d = model.sourceDefinition();
    if( d.set && d.dirty ) {
        model.showPanel( PanelKind::Source );
        model.setSourceShows( Model::SourceShows::Definition );
        model.setMessage( "Source holds an unsent edit: F3 sends it, C-z takes it back" );
        return;
    }
    d.set = true;
    d.fresh = true;
    d.key = us::PredicateKey();
    d.editor.setText( "" );
    d.text.clear();
    d.baseline.clear();
    d.origin = us::Origin();
    d.origin.kind = us::Origin::Kind::Transcript;
    d.clauses = 0;
    d.pending = false;          /* a `source` still in flight is now stale */
    d.awaited = false;
    d.top = 0;
    d.dirty = false;
    d.redefinePending = false;
    d.spans.clear();
    d.highlight = -1;
    /* Replace: all or nothing, so a text that does not parse leaves the
     * world as it was. An existing name is caught before it is sent
     * (namesExisting), since replacing it could not be undone. */
    d.policy = kPolicyReplace;
    d.selectorFocused = false;
    d.confirmedReplace.clear();
    model.setSourceShows( Model::SourceShows::Definition );
    model.showPanel( PanelKind::Source );
    model.setMessage( "a new rule: type its clauses, F3 defines it" );
}

/**
 * The predicates `text` would replace that the catalogue already has
 * clauses for, as `name/arity (n clauses)`, comma-separated; empty if none.
 * Builtins and the engine's own helpers are the engine's to refuse.
 */
std::string namesExisting( const Model& model, const std::string& text )
{
    std::string out;
    std::vector<us::PredicateKey> seen;
    for( const us::PredicateKey& head : clauseHeads( text ) ) {
        bool again = false;
        for( const us::PredicateKey& k : seen ) {
            again = again || ( k.name == head.name && k.arity == head.arity );
        }
        if( again ) { continue; }
        seen.push_back( head );
        std::uint32_t clauses = 0;
        for( const us::CatalogueEntry& e : model.catalogue().entries ) {
            if( e.key.name == head.name && e.key.arity == head.arity
                && e.origin.kind != us::Origin::Kind::Builtin
                && e.origin.kind != us::Origin::Kind::Synthesized ) {
                clauses += e.clauseCount;
            }
        }
        if( clauses > 0 ) {
            std::ostringstream os;
            os << ( out.empty() ? "" : ", " ) << head.name << "/" << head.arity << " ("
               << clauses << ( clauses == 1 ? " clause)" : " clauses)" );
            out += os.str();
        }
    }
    return out;
}

/** Every edit command: `run` on the editor when Source has it, otherwise only
 *  the reason nothing happened. */
Command editCommand( const char* id, const char* menu, int position,
                     const char* title, const char* help,
                     std::function<void( Model&, EditBuffer& )> run )
{
    return Command( id, title, help )
        .menu( menu, position )
        .helpTopic( "editing" )
        .onRun( [ run ]( Model& m ) {
            if( stillFetching( m ) ) {
                return std::vector<CommandRequest>();
            }
            if( !sourceEditorFocused( m ) ) {
                m.setMessage( "that edits the text in the Source panel; go there first" );
            } else {
                SourceDefinition& d = m.sourceDefinition();
                run( m, d.editor );
                d.dirty = d.editor.text() != d.baseline;
            }
            return std::vector<CommandRequest>();
        } );
}

const char* const kNoBlock = "no block is marked: see Mark block begin and Mark block end, in the Block menu";

std::string counted( std::size_t n, const char* one, const char* many )
{
    return std::to_string( n ) + " " + ( n == 1 ? one : many );
}

void findNext( Model& m, EditBuffer& e )
{
    const std::string& what = m.searchText();
    if( what.empty() ) {
        m.setMessage( "nothing to find yet: C-s asks what" );
        return;
    }
    switch( e.find( what ) ) {
    case EditBuffer::Found::Yes:     m.setMessage( "found " + what ); break;
    case EditBuffer::Found::Wrapped: m.setMessage( "found " + what + ", from the top again" ); break;
    case EditBuffer::Found::No:      m.setMessage( "no " + what + " in this text" ); break;
    }
}

/** `Find [red]: ` -- Enter alone takes what is in the brackets. */
std::string askWhat( const Model& m, const char* verb )
{
    return verb + ( m.searchText().empty() ? std::string() : " [" + m.searchText() + "]" ) + ": ";
}

void askFind( Model& m )
{
    m.openPrompt( askWhat( m, "Find" ), "", []( Model& model, const std::string& typed ) {
        if( !typed.empty() ) { model.setSearchText( typed ); }
        if( sourceEditorFocused( model ) ) { findNext( model, model.sourceDefinition().editor ); }
        return std::vector<CommandRequest>();
    } );
}

void askReplace( Model& m )
{
    m.openPrompt( askWhat( m, "Replace" ), "", []( Model& model, const std::string& typed ) {
        if( !typed.empty() ) { model.setSearchText( typed ); }
        const std::string what = model.searchText();
        if( what.empty() ) {
            model.setMessage( "nothing to replace" );
            return std::vector<CommandRequest>();
        }
        model.openPrompt( "Replace " + what + " with: ", "",
            [ what ]( Model& in, const std::string& with ) {
                if( !sourceEditorFocused( in ) ) { return std::vector<CommandRequest>(); }
                SourceDefinition& d = in.sourceDefinition();
                const bool block = d.editor.blockVisible();
                const std::size_t n = d.editor.replaceAll( what, with );
                d.dirty = d.editor.text() != d.baseline;
                const std::string where = block ? "the block" : "this text";
                in.setMessage( n == 0 ? "no " + what + " in " + where
                                      : "replaced " + counted( n, "place", "places" ) + " in "
                                            + where + "; C-z takes that back" );
                return std::vector<CommandRequest>();
            } );
        return std::vector<CommandRequest>();
    } );
}

void askWriteBlock( Model& m, EditBuffer& e )
{
    if( !e.blockVisible() ) {
        m.setMessage( kNoBlock );
        return;
    }
    /* The block as it is now: what was marked is what is written. */
    const std::string text = e.blockText();
    m.openPrompt( "Write block to: ", "", [ text ]( Model& model, const std::string& path ) {
        std::vector<CommandRequest> requests;
        if( path.find_first_not_of( " \t" ) == std::string::npos ) {
            model.setMessage( "no file name given; nothing written" );
            return requests;
        }
        CommandRequest request;
        request.kind = "write-file";
        request.path = path;
        request.text = text.back() == '\n' ? text : text + "\n";
        requests.push_back( request );
        return requests;
    } );
}

void askReadBlock( Model& m, EditBuffer& )
{
    m.openPrompt( "Read file into the text: ", "", []( Model& model, const std::string& path ) {
        std::vector<CommandRequest> requests;
        if( path.find_first_not_of( " \t" ) == std::string::npos ) {
            model.setMessage( "no file name given; nothing read" );
            return requests;
        }
        CommandRequest request;
        request.kind = "file.read";
        request.module = "source";
        request.path = path;
        requests.push_back( request );
        return requests;
    } );
}

/** The file askReadBlock() asked for: at the cursor, and marked, as Turbo
 *  Pascal had it -- so that one key takes it out or moves it on. */
void insertReadFile( Model& m, const LocalAnswer& answer )
{
    if( !answer.ok ) {
        m.setMessage( answer.why );
        return;
    }
    if( m.sourceShows() != Model::SourceShows::Definition || !m.sourceDefinition().set ) {
        return;   /* the text it was for is gone */
    }
    if( answer.text.empty() || answer.text.find( '\0' ) != std::string::npos ) {
        m.setMessage( answer.path + ( answer.text.empty() ? " is empty" : " is not text" )
                      + "; nothing read" );
        return;
    }
    /* A file from Windows: the editor's lines end in a newline alone. */
    std::string text;
    for( std::size_t i = 0; i < answer.text.size(); ++i ) {
        if( answer.text[i] == '\r' && i + 1 < answer.text.size() && answer.text[i + 1] == '\n' ) {
            continue;
        }
        text += answer.text[i];
    }
    SourceDefinition& d = m.sourceDefinition();
    d.editor.insertBlock( text );
    d.dirty = d.editor.text() != d.baseline;
    m.setMessage( "read " + answer.path + ", marked as the block; C-z takes it out" );
}

void addEditCommands( CommandTable& table )
{
    table.add( editCommand( "edit.kill-line", "Edit", 33, "Delete to end of line",
        "Kill from the cursor to the end of the line; at the end, the newline. "
        "Kills in a row are one, and yank puts them back.",
        []( Model&, EditBuffer& e ) { e.killLine(); } ) );
    table.add( editCommand( "edit.yank", "Edit", 20, "Yank",
        "Put the last kill back: a line, the end of one, a word or a block.",
        []( Model& m, EditBuffer& e ) {
            if( !e.yank() ) { m.setMessage( "nothing to yank: C-k kills a line first" ); }
        } ) );
    table.add( editCommand( "edit.delete-line", "Edit", 31, "Delete line",
        "Kill the whole line the cursor is on.",
        []( Model&, EditBuffer& e ) { e.deleteLine(); } ) );
    table.add( editCommand( "edit.delete-word", "Edit", 32, "Delete word",
        "Kill from the cursor to the next word; at the end of a line, the newline.",
        []( Model&, EditBuffer& e ) { e.deleteWordRight(); } ) );
    table.add( editCommand( "edit.open-line", "Edit", 30, "Insert line",
        "Break the line at the cursor, which stays where it is.",
        []( Model&, EditBuffer& e ) { e.openLine(); } ) );

    table.add( editCommand( "edit.find", "Search", 10, "Find\xe2\x80\xa6",
        "Ask for a text and go to the next place it stands, from the cursor on "
        "and then from the top. Enter alone looks for the last one again.",
        []( Model& m, EditBuffer& ) { askFind( m ); } ) );
    table.add( editCommand( "edit.find-next", "Search", 11, "Find again",
        "Go to the next place the last text looked for stands.",
        findNext ) );
    table.add( editCommand( "edit.replace", "Search", 20, "Replace\xe2\x80\xa6",
        "Ask for a text and what to put in its place, and replace it everywhere "
        "in the marked block, or in the whole text if none is marked. One undo "
        "takes it all back.",
        []( Model& m, EditBuffer& ) { askReplace( m ); } ) );

    table.add( editCommand( "edit.block-begin", "Block", 10, "Mark block begin",
        "The block begins at the cursor. It stays marked while you move on.",
        []( Model& m, EditBuffer& e ) {
            e.setBlockBegin();
            if( !e.blockVisible() ) { m.setMessage( "block begins here; Mark block end, in the Block menu, ends it" ); }
        } ) );
    table.add( editCommand( "edit.block-end", "Block", 11, "Mark block end",
        "The block ends before the cursor.",
        []( Model& m, EditBuffer& e ) {
            e.setBlockEnd();
            if( !e.blockVisible() ) { m.setMessage( "block ends here; Mark block begin, in the Block menu, begins it" ); }
        } ) );
    table.add( editCommand( "edit.block-word", "Block", 12, "Mark word",
        "The word the cursor is on is the block.",
        []( Model& m, EditBuffer& e ) {
            if( !e.markWord() ) { m.setMessage( "no word here to mark" ); }
        } ) );
    table.add( editCommand( "edit.block-copy", "Block", 20, "Copy block",
        "Put a copy of the block at the cursor; the copy is the block then.",
        []( Model& m, EditBuffer& e ) { if( !e.copyBlock() ) { m.setMessage( kNoBlock ); } } ) );
    table.add( editCommand( "edit.block-move", "Block", 21, "Move block",
        "Move the block to the cursor.",
        []( Model& m, EditBuffer& e ) {
            if( !e.moveBlock() ) {
                m.setMessage( e.blockVisible() ? "the cursor is in the block; move it to where "
                                                 "the block should go"
                                               : kNoBlock );
            }
        } ) );
    table.add( editCommand( "edit.block-delete", "Block", 22, "Delete block",
        "Kill the block; yank puts it back.",
        []( Model& m, EditBuffer& e ) { if( !e.deleteBlock() ) { m.setMessage( kNoBlock ); } } ) );
    table.add( editCommand( "edit.block-hide", "Block", 13, "Hide or show block",
        "Unmark the block, or mark it again where it was.",
        []( Model&, EditBuffer& e ) { e.toggleBlockHidden(); } ) );
    table.add( editCommand( "edit.block-write", "Block", 30, "Write block\xe2\x80\xa6",
        "Save the block to a file. Asks for its name.",
        askWriteBlock ) );
    table.add( editCommand( "edit.block-read", "Block", 31, "Read file\xe2\x80\xa6",
        "Put a file's text at the cursor, marked as the block. Asks for its name.",
        askReadBlock ) );
}

/**
 * Tab in the Source editor (G3.6 part 3): complete the name before the
 * point from the catalogue and describe()'s builtins, or a `$name` from
 * its clause. One undo step; the candidates go to the message line.
 */
void completeInSource( Model& model )
{
    SourceDefinition& d = model.sourceDefinition();
    const Completion c = completeAt( d.editor.text(), d.editor.point(),
                                     callablePredicates( model ) );
    if( c.kind == Completion::Kind::Nothing ) {
        model.setMessage( c.why );
        return;
    }
    if( c.candidates.empty() ) {
        model.setMessage( c.kind == Completion::Kind::Variable
                              ? "no variable in this clause begins with " + c.prefix
                              : "no predicate begins with " + c.prefix );
        return;
    }
    if( c.common.size() > c.prefix.size() ) {
        d.editor.insertStep( c.common.substr( c.prefix.size() ) );
        d.dirty = d.editor.text() != d.baseline;
    }

    /* As many as the line holds, and how many it did not. */
    const std::size_t budget = (std::size_t) std::max( 20, model.width() - 2 );
    std::string list;
    std::size_t listed = 0;
    for( ; listed < c.shown.size(); ++listed ) {
        const std::string more = "  (+" + std::to_string( c.shown.size() - listed ) + " more)";
        const std::string next = ( listed ? "  " : "" ) + c.shown[listed];
        if( list.size() + next.size()
                + ( listed + 1 < c.shown.size() ? more.size() : 0 ) > budget ) {
            list += more;
            break;
        }
        list += next;
    }
    model.setMessage( list );
}

/**
 * G3.3 and G3.6: the Source panel's definition, edited in place.
 *
 * The keys only; the editing is EditBuffer's (editor.hpp), which the
 * property test holds to never losing text. Whatever a key profile may want
 * on another key is a command instead (addEditCommands), which the keymap
 * sees first; moving, typing and deleting a character reach here.
 */
std::vector<CommandRequest> foldSource( Model& model, const Key& key )
{
    /* Esc: back to the list Enter came from. In the selector, to the text. */
    if( key.code == Key::Code::Escape && !model.sourceDefinition().selectorFocused ) {
        model.sourceDefinition().awaited = false;
        if( panelOnScreen( model, PanelKind::Catalogue ) ) {
            model.showPanel( PanelKind::Catalogue );
        } else {
            model.setMessage( model.keymap().respell(
                "the Catalogue is not on screen; M-x view.catalogue shows it" ) );
        }
        return std::vector<CommandRequest>();
    }
    if( stillFetching( model ) ) {
        return std::vector<CommandRequest>();
    }
    if( model.sourceShows() != Model::SourceShows::Definition ) {
        return std::vector<CommandRequest>();
    }
    SourceDefinition& d = model.sourceDefinition();
    EditBuffer& e = d.editor;
    const Rect inner = model.innerRectOf( model.layout().focused() );
    const int page = std::max( 1, sourceTextRows( inner.h ) );

    if( d.selectorFocused ) {
        if( key.code == Key::Code::Left ) {
            d.policy = ( d.policy + 2 ) % 3;
        } else if( key.code == Key::Code::Right ) {
            d.policy = ( d.policy + 1 ) % 3;
        } else if( key.code == Key::Code::Down || key.code == Key::Code::Escape ) {
            d.selectorFocused = false;
        }
        return std::vector<CommandRequest>();
    }

    switch( key.code ) {
    case Key::Code::Up:
        if( key.ctrl )                   { e.moveParagraphUp(); }
        else if( e.pointLine() == 0 )    { d.selectorFocused = true; }
        else                             { e.moveUp(); }
        break;
    case Key::Code::Down:
        if( key.ctrl ) { e.moveParagraphDown(); } else { e.moveDown(); }
        break;
    case Key::Code::PageUp:
        for( int i = 0; i < page; ++i ) { e.moveUp(); }
        break;
    case Key::Code::PageDown:
        for( int i = 0; i < page; ++i ) { e.moveDown(); }
        break;
    case Key::Code::Left:
        if( key.ctrl ) { e.moveWordLeft(); } else { e.moveLeft(); }
        break;
    case Key::Code::Right:
        if( key.ctrl ) { e.moveWordRight(); } else { e.moveRight(); }
        break;
    case Key::Code::Home:
        if( key.ctrl ) { e.moveBufferStart(); } else { e.moveLineStart(); }
        break;
    case Key::Code::End:
        if( key.ctrl ) { e.moveBufferEnd(); } else { e.moveLineEnd(); }
        break;
    case Key::Code::Enter:     e.insert( "\n" ); break;
    case Key::Code::Backspace: e.backspace(); break;
    case Key::Code::Delete:    e.deleteForward(); break;
    case Key::Code::Char:
        if( !key.ctrl && !key.alt && key.ch >= 0x20 ) {
            e.insert( encodeUtf8( key.ch ) );
        }
        break;
    default:
        break;
    }
    d.dirty = e.text() != d.baseline;
    return std::vector<CommandRequest>();
}

/**
 * Where a diagnostic sent the Source panel.
 *
 * The reported line, numbered, with a caret under the column -- which is all
 * a Diagnostic carries. Showing the whole definition needs gate G3's
 * `source` request, and the panel says so on its last line rather than
 * letting one line pass for the file.
 */
void drawDefinition( CellGrid& grid, const Model& model, const Rect& inner,
                     bool focused )
{
    const SourceDefinition& d = model.sourceDefinition();
    Attr bold;
    bold.bold = true;
    Attr dim;
    dim.colour = Colour::Dim;

    std::ostringstream head;
    if( d.fresh ) {
        head << "new rule";
        if( d.redefinePending )  { head << " \xc2\xb7 defining\xe2\x80\xa6"; }
        else if( d.dirty )       { head << " \xc2\xb7 modified"; }
        else                     { head << " \xc2\xb7 not yet defined"; }
    } else {
        head << d.key.name << "/" << d.key.arity << " \xc2\xb7 " << d.clauses
             << ( d.clauses == 1 ? " clause" : " clauses" );
        if( d.redefinePending )  { head << " \xc2\xb7 redefining\xe2\x80\xa6"; }
        else if( d.dirty )       { head << " \xc2\xb7 modified"; }
    }
    /* G6.2: said in words, beside the mark, so it is not colour alone. */
    const bool marked = d.highlight >= 0 && !d.dirty;
    if( marked ) { head << " \xc2\xb7 halted at line " << ( d.highlight + 1 ); }
    grid.drawText( inner.x, inner.y, head.str(), inner.w, bold );

    /*
     * The policy selector, on its own line so it can have its own focus
     * (Up from the first line) and F1 on it can explain the policies.
     * Reverse video while it has the keyboard, and the arrows say how to
     * change it -- a selector that looked like a label would never be used.
     */
    if( inner.h > 1 ) {
        Attr selector = dim;
        if( focused && d.selectorFocused ) {
            selector = Attr();
            selector.reverse = true;
        }
        const std::string text = model.keymap().respell( d.fresh ? "F3 defines" : "F3 redefines" )
                               + " \xc2\xb7 policy: \xe2\x97\x82 "
                               + policyName( d.policy ) + " \xe2\x96\xb8";
        grid.drawText( inner.x, inner.y + 1, text, inner.w, selector );
    }

    const int rows = sourceTextRows( inner.h );
    const int total = (int) d.editor.lineCount();
    const int cursorLine = (int) d.editor.pointLine();
    const int top = ensureVisible( cursorLine, total, rows, d.top );
    const bool editing = focused && !d.selectorFocused;

    /*
     * G6.2: while a halted goal is marked, every line gets a two-column
     * gutter and the goal's line a U+25B6 in it -- a mark a monochrome
     * terminal shows, and the line itself bold and underlined besides.
     */
    /*
     * A blank new predicate shows what goes in it, dimmed, below the cursor
     * -- the Smalltalk template, without putting text in the buffer that
     * F3 would send.
     */
    if( d.fresh && d.editor.text().empty() ) {
        static const char* const kTemplate[] = {
            "",
            "a fact:   colour( red );",
            "a rule:   warm( $c ) { colour( $c ); $c = red; }",
            "",
            "F3 defines it; C-x C-z takes it back.",
        };
        for( int i = 1; i < rows && i < 5; ++i ) {
            grid.drawText( inner.x, inner.y + 2 + i, model.keymap().respell( kTemplate[i] ),
                           inner.w, dim );
        }
    }

    const bool block = d.editor.blockVisible();
    const std::size_t blockBegin = d.editor.blockBegin();
    const std::size_t blockEnd = d.editor.blockEnd();

    const int gutter = marked ? 2 : 0;
    const int textX = inner.x + gutter;
    const int textW = inner.w - gutter;
    for( int row = 0; row < rows; ++row ) {
        const int index = top + row;
        if( index >= total ) { break; }
        const std::string line = d.editor.line( (std::size_t) index );
        const int y = inner.y + 2 + row;
        Attr plain;
        if( marked && index == d.highlight ) {
            Attr mark;
            mark.bold = true;
            mark.colour = Colour::Accent;
            grid.drawText( inner.x, y, "\xe2\x96\xb6", 1, mark );
            plain.bold = true;
            plain.underline = true;
        }
        if( textW <= 0 ) { continue; }
        /*
         * The block in reverse, as Turbo Pascal had it, and shown whichever
         * tile has the keyboard. The part of it on this line, in bytes.
         */
        const std::size_t lineAt = d.editor.lineStart( (std::size_t) index );
        std::size_t from = 0;
        std::size_t to = 0;
        if( block && blockBegin < lineAt + line.size() && blockEnd > lineAt ) {
            from = blockBegin > lineAt ? blockBegin - lineAt : 0;
            to = std::min( blockEnd - lineAt, line.size() );
        }
        const auto drawPart = [ & ]( int at, std::size_t begin, std::size_t end ) {
            const std::size_t cuts[] = { begin, std::min( std::max( from, begin ), end ),
                                         std::max( std::min( to, end ), begin ), end };
            int drawn = 0;
            for( int part = 0; part < 3; ++part ) {
                if( cuts[part] >= cuts[part + 1] ) { continue; }
                Attr attr = plain;
                attr.reverse = part == 1;
                drawn += grid.drawText( textX + at + drawn, y,
                                        line.substr( cuts[part], cuts[part + 1] - cuts[part] ),
                                        textW - at - drawn, attr );
            }
            return drawn;
        };
        if( !editing || index != cursorLine ) {
            drawPart( 0, 0, line.size() );
            continue;
        }
        /* The editing line: a block cursor at the column, as the prompt has. */
        const std::size_t column = std::min( d.editor.pointColumn(), line.size() );
        int at = drawPart( 0, 0, column );
        /* In the block the cursor is the one cell that is not reversed. */
        Attr cursor;
        cursor.reverse = !( column >= from && column < to );
        cursor.underline = !cursor.reverse;
        std::string under = " ";
        std::size_t next = column;
        if( column < line.size() ) {
            next = nextCluster( line, column );   /* the whole character, marks and all */
            under = line.substr( column, next - column );
        }
        at += grid.drawText( textX + at, y, under, textW - at, cursor );
        if( next < line.size() ) {
            drawPart( at, next, line.size() );
        }
    }
}

void drawSource( CellGrid& grid, const Model& model, const Rect& inner,
                 bool focused )
{
    if( model.sourceShows() == Model::SourceShows::Definition
        && model.sourceDefinition().set ) {
        drawDefinition( grid, model, inner, focused );
        return;
    }
    const SourceLocation& at = model.sourceLocation();
    if( !at.set || model.sourceShows() != Model::SourceShows::Location ) {
        drawEmpty( grid, inner, "no definition selected",
                   "in the Catalogue, Up/Down shows one, Enter edits it" );
        return;
    }

    Attr dim;
    dim.colour = Colour::Dim;

    std::ostringstream where;
    where << ( at.file.empty() ? "<input>" : at.file ) << ":" << at.line;
    if( at.column > 0 ) { where << ":" << at.column; }
    Attr bold;
    bold.bold = true;
    grid.drawText( inner.x, inner.y, where.str(), inner.w, bold );
    if( inner.h > 1 ) {
        grid.drawText( inner.x, inner.y + 1, at.message, inner.w, dim );
    }

    if( inner.h > 3 && !at.text.empty() ) {
        std::ostringstream number;
        number << at.line;
        const std::string gutter = " " + number.str() + " \xe2\x94\x82 ";
        const int gutterWidth = displayWidth( gutter );
        grid.drawText( inner.x, inner.y + 3, gutter, inner.w, dim );
        grid.drawText( inner.x + gutterWidth, inner.y + 3, at.text,
                       inner.w - gutterWidth, Attr() );
        if( inner.h > 4 ) {
            const std::string pad( (std::size_t) std::max( 0, gutterWidth - 2 ), ' ' );
            grid.drawText( inner.x, inner.y + 4, pad + "\xe2\x94\x82 ", inner.w, dim );
            const int caret = inner.x + gutterWidth
                            + ( at.column > 1 ? (int) at.column - 1 : 0 );
            if( caret < inner.x + inner.w ) {
                Attr mark;
                mark.colour = Colour::Error;
                mark.bold = true;
                grid.drawText( caret, inner.y + 4, "^", 1, mark );
            }
        }
    }

    if( inner.h > 6 ) {
        grid.drawText( inner.x, inner.y + inner.h - 1,
                       "this line is all the report carries",
                       inner.w, dim );
    }
}


class SourcePanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Source; }
    std::string title() const override { return "Source"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        (void) buffer;
        return model.sourceShows() == Model::SourceShows::Definition
                   && model.sourceDefinition().selectorFocused
               ? "overwrite-policies" : "source";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        (void) buffer;
        return foldSource( model, key );
    }

    bool complete( Model& model, Buffer& buffer ) const override
    {
        (void) buffer;
        if( stillFetching( model ) ) {
            return true;
        }
        if( !sourceEditorFocused( model ) ) {
            return false;
        }
        completeInSource( model );
        return true;
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        SourceDefinition& d = model.sourceDefinition();
        d.top = ensureVisible( (int) d.editor.pointLine(), (int) d.editor.lineCount(),
                               sourceTextRows( inner.h ), d.top );
        (void) buffer;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        const SourceDefinition& d = model.sourceDefinition();
        if( model.sourceShows() != Model::SourceShows::Definition || !d.set ) {
            return false;
        }
        view.cursorLine = (int) d.editor.pointLine();
        view.topLine = d.top;
        view.viewportRows = sourceTextRows( inner.h );
        view.totalLines = (int) d.editor.lineCount();
        (void) buffer;
        return view.viewportRows > 0;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawSource( grid, model, inner, focused );
        (void) buffer;
    }
};


class SourceModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "source";
        info.title = "Source";
        info.order = 400;
        return info;
    }

    void onLocalAnswer( Model& model, const LocalAnswer& answer ) const override
    {
        if( answer.kind == "file.read" ) { insertReadFile( model, answer ); }
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "source.redefine", "Redefine",
                            "Send the definition in the Source panel to the "
                            "engine under the policy its selector shows: replace "
                            "(the default) drops the predicate's old clauses, "
                            "append adds beside them, fail refuses if it exists." )
                       .menu( "Run", 10 )
                       .helpTopic( "overwrite-policies" )
                       .enabledWhen( []( const Model& m ) {
                           return m.sourceShows() == Model::SourceShows::Definition
                               && m.sourceDefinition().set
                               && !m.sourceDefinition().awaited;
                       } )
                       .onRun( []( Model& m ) {
                           SourceDefinition& d = m.sourceDefinition();
                           if( m.ruleChange().changing() && m.ruleChangeWaits() ) {
                               return std::vector<CommandRequest>();
                           }
                           if( d.fresh && isBlank( d.editor.text() ) ) {
                               m.setMessage( "nothing to define yet: type a clause, then F3" );
                               return std::vector<CommandRequest>();
                           }
                           /*
                            * The name was edited too: another rule, or this
                            * one under another name? Only the user knows.
                            */
                           if( !m.namesInstead().empty() ) {
                               const std::string existing = namesExisting( m, d.editor.text() );
                               if( existing.empty() ) {
                                   m.askNameChanged();
                                   return std::vector<CommandRequest>();
                               }
                               if( d.policy == kPolicyReplace
                                   && d.confirmedReplace != d.editor.text() ) {
                                   d.confirmedReplace = d.editor.text();
                                   m.setMessage( "already defined: " + existing
                                                 + ". F3 again replaces that, for good; "
                                                 + predicateName( d.key ) + " stays" );
                                   return std::vector<CommandRequest>();
                               }
                               m.beginAsNewRule();
                           }
                           if( d.fresh && d.policy == kPolicyReplace
                               && d.confirmedReplace != d.editor.text() ) {
                               const std::string existing = namesExisting( m, d.editor.text() );
                               if( !existing.empty() ) {
                                   d.confirmedReplace = d.editor.text();
                                   m.setMessage( "already defined: " + existing
                                                 + ". F3 again replaces, for good -- or "
                                                   "Up, then Left: append" );
                                   return std::vector<CommandRequest>();
                               }
                           }
                           CommandRequest request;
                           request.kind = "redefine";
                           request.text = d.editor.text() + "\n";
                           request.index = (std::uint64_t) d.policy;
                           d.redefinePending = true;
                           m.captureRedefinition( request.text );
                           std::ostringstream os;
                           if( d.fresh ) {
                               os << "defining (" << policyName( d.policy ) << ")";
                           } else {
                               os << "redefining " << d.key.name << "/" << d.key.arity
                                  << " (" << policyName( d.policy ) << ")";
                           }
                           m.setMessage( os.str() );
                           std::vector<CommandRequest> requests;
                           requests.push_back( request );
                           return requests;
                       } ) );

        table.add( Command( "view.source", "Source",
                            "Show the Source panel: the selected definition, to "
                            "read and to edit, or the place an error points to." )
                       .menu( "View", 11 )
                       .helpTopic( "source" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Source );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "source.new", "New rule\xe2\x80\xa6",
                            "Open a blank definition in the Source panel: type "
                            "the clauses of a predicate that does not exist yet, "
                            "and F3 defines it. If its name already exists, F3 "
                            "says so first, and replaces it only when pressed "
                            "again." )
                       .menu( "File", 5 )
                       .helpTopic( "rules" )
                       .onRun( []( Model& m ) {
                           startNewDefinition( m );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "edit.undo", "Undo",
                            "In the Source panel, take back the last edit to the "
                            "text: a burst of typing, a deletion, a kill or a "
                            "yank. Anywhere else, undo the last change to the "
                            "world, as C-x C-z does everywhere." )
                       .menu( "Edit", 10 )
                       .helpTopic( "source" )
                       .onRun( []( Model& m ) {
                           if( stillFetching( m ) ) {
                               return std::vector<CommandRequest>();
                           }
                           if( !sourceEditorFocused( m ) ) {
                               return m.beginUndo();
                           }
                           SourceDefinition& d = m.sourceDefinition();
                           if( !d.editor.undo() ) {
                               m.setMessage( "no edit to undo here -- C-x C-z undoes the world" );
                           }
                           d.dirty = d.editor.text() != d.baseline;
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "edit.complete", "Complete",
                            "In the Source panel and at the transcript's prompt, "
                            "complete the name before the cursor: a predicate "
                            "from the catalogue or a builtin, or a $variable of "
                            "the clause you are in. Anywhere else, and at an "
                            "empty prompt, move to the next tile, as C-x o does "
                            "everywhere." )
                       .menu( "Edit", 21 )
                       .helpTopic( "source" )
                       .onRun( []( Model& m ) {
                           Buffer* focused = m.focusedBuffer();
                           const Panel* panel = focused ? panelFor( focused->kind ) : NULL;
                           if( !panel || !panel->complete( m, *focused ) ) {
                               m.layout().focusNext();
                           }
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "edit.redo", "Redo",
                            "In the Source panel, put back the edit C-z took "
                            "away. A new edit forgets what could be redone." )
                       .menu( "Edit", 11 )
                       .helpTopic( "source" )
                       .onRun( []( Model& m ) {
                           if( stillFetching( m ) ) {
                               return std::vector<CommandRequest>();
                           }
                           if( !sourceEditorFocused( m ) ) {
                               m.setMessage( "redo is for the Source panel's text" );
                               return std::vector<CommandRequest>();
                           }
                           SourceDefinition& d = m.sourceDefinition();
                           if( !d.editor.redo() ) {
                               m.setMessage( "nothing to redo" );
                           }
                           d.dirty = d.editor.text() != d.baseline;
                           return std::vector<CommandRequest>();
                       } ) );

        addEditCommands( table );

        table.add( Command( "world.undo", "Undo world change",
                            "Take back the last change F3, a rename or a delete "
                            "made to the world: the old clauses return, in their "
                            "old order and their old module. Stops, and says why, "
                            "at a change that cannot be taken back." )
                       .menu( "Edit", 12 )
                       .helpTopic( "world-undo" )
                       .onRun( []( Model& m ) {
                           return m.beginUndo();
                       } ) );
    }

    void bindKeys( Keymap& keymap ) const override
    {
        bindDefault( keymap, "F3", "source.redefine" );
        bindDefault( keymap, "Tab", "edit.complete" );
        bindDefault( keymap, "C-z", "edit.undo" );
        bindDefault( keymap, "M-z", "edit.redo" );
        bindDefault( keymap, "C-k", "edit.kill-line" );
        bindDefault( keymap, "C-y", "edit.yank" );
        bindDefault( keymap, "C-s", "edit.find" );
        bindDefault( keymap, "C-x C-z", "world.undo" );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "source", "Source", {
            "The text of a definition, or the place an error points to --",
            "whichever it was last sent to.",
            "",
            "Moving in the Catalogue shows each definition here, as you typed",
            "it, comments and loops included. Enter there brings the keyboard",
            "here, to edit it in place and send it back:",
            "",
            "  arrows, Home, End    move; with Ctrl: by word (Left/Right),",
            "                       paragraph (Up/Down), whole text (Home/End)",
            "  type, Backspace,     edit; Enter splits a line, Backspace at",
            "  Delete, Enter        the start of one joins it to the line above",
            "  C-k                  kill to the end of the line (at the end, the",
            "                       newline); kills in a row are one",
            "  C-y                  yank: put the last kill back",
            "  C-s                  find; Enter alone finds the last one again",
            "  C-z / M-z            undo / redo the TEXT, a burst of typing at",
            "                       a time",
            "  Tab                  complete the name before the cursor: a",
            "                       predicate in the catalogue, a builtin, or a",
            "                       $variable of the clause you are in. Several",
            "                       fit: it goes as far as they agree and lists",
            "                       them. C-x o or S-Tab moves to another tile",
            "  F3                   redefine: send the text to the engine",
            "  Esc                  back to the Catalogue; the edit stays",
            "  Up on the first line the policy selector; Left / Right changes",
            "                       it, Down comes back to the text",
            "",
            "The header says \"modified\" once you have changed something. F3",
            "replaces the predicate by default; the transcript then says",
            "colour/1 replaced (1 clause). If the text does not parse, nothing",
            "changes -- the old definition stands, and your edit stays here for",
            "you to fix. See [[overwrite-policies]].",
            "",
            "An edit you have not sent is never replaced behind your back:",
            "moving in the Catalogue leaves it on show, and Enter on another",
            "predicate asks whether to drop it.",
            "",
            "A clause a running program asserted has no text of its own, so it",
            "is shown in the engine's own notation.",
            "",
            "M-x source.new (File > New rule) opens a blank definition",
            "here for a predicate that does not exist yet: type its clauses",
            "and F3 defines it -- all of it, or, if it does not parse,",
            "nothing. If a name in it already exists, F3 says so and sends",
            "nothing; F3 again replaces that predicate, and that cannot be",
            "undone. Append, on the selector, adds to it instead. Once",
            "defined, it is shown as the core holds it, like any other.",
            "",
            "If you change the rule's name here, F3 asks whether to rename it",
            "or to add a second one. See [[rules]].",
            "",
            "Enter on a line in Diagnostics shows the place it reports -- the",
            "file, the line and the column, the line itself and a ^ under the",
            "column -- which is everything an error report carries.",
            "",
            "C-z here undoes the text, never the world: what the engine",
            "answers changes only with F3, and C-x C-z takes an F3 back. See",
            "[[world-undo]]. Not yet: highlighting.",
            "",
            "Blocks, replacing, lines and words: [[editing]]. See also",
            "[[catalogue]] and [[diagnostics]].",
        } );

        addTopic( topics, "editing", "Editing: blocks, find and replace", {
            "In the Source panel, and all in the Edit, Block and Search menus.",
            "[[keys]] lists the ones that have a key; [[borland]] gives every",
            "one of them Turbo Pascal's.",
            "",
            "A block is marked by its two ends: Mark block begin at one, Mark",
            "block end at the other. It stays marked, in reverse, while you",
            "move away and edit elsewhere. Then:",
            "",
            "  Copy block       puts a copy at the cursor",
            "  Move block       moves it there",
            "  Delete block     removes it; Yank puts it back",
            "  Write block      saves it to a file",
            "  Read file        puts a file's text at the cursor, as the block",
            "  Hide or show     unmarks it, and marks it again",
            "  Mark word        makes the word at the cursor the block",
            "",
            "It is not a selection: typing does not replace it.",
            "",
            "Find looks from the cursor on, then from the top, for exactly",
            "the text you type, capitals included. Enter with nothing typed",
            "takes the last one, shown in brackets.",
            "",
            "Replace asks for both texts and changes every place at once: in",
            "the block if one is marked, in the whole text otherwise. It says",
            "how many, and C-z takes them all back together.",
            "",
            "Delete line, Delete word and Delete to end of line keep what they",
            "removed; several in a row are kept as one. Yank puts it back.",
        } );

        addTopic( topics, "overwrite-policies", "Overwrite policies", {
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

        addTopic( topics, "world-undo", "World undo", {
            "C-x C-z (or M-x world.undo) takes back the last change that F3,",
            "a rename or a delete made to the world. So does C-z anywhere but",
            "in the Source panel, where it undoes the text being edited. The",
            "predicate's old clauses return in their old order, to the module",
            "they came from; a predicate the change added is taken away",
            "again. A hundred changes are kept, newest first.",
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
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    SourcePanel m_panel;
};

} // namespace

LENS_MODULE( SourceModule );

} // namespace lens
