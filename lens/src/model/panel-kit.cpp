/**
 * @file panel-kit.cpp
 */

#include "panel-kit.hpp"
#include "module.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace lens {

bool isCancel( const Key& key )
{
    /* UI.md section 4: Esc cancels the innermost thing, C-g aborts. */
    return key.code == Key::Code::Escape
        || ( key.code == Key::Code::Char && key.ctrl && key.ch == U'g' );
}


/**
 * Where a list cursor goes for one movement key, or -1 if the key is not a
 * movement. One definition for the three list panels, so Home, End and the
 * page keys mean the same thing in each.
 */
int moveListCursor( const Key& key, int cursor, int total, int page )
{
    if( total <= 0 ) { return -1; }
    if( page < 1 ) { page = 1; }
    switch( key.code ) {
    case Key::Code::Up:       return std::max( 0, cursor - 1 );
    case Key::Code::Down:     return std::min( total - 1, cursor + 1 );
    case Key::Code::PageUp:   return std::max( 0, cursor - page );
    case Key::Code::PageDown: return std::min( total - 1, cursor + page );
    case Key::Code::Home:     return 0;
    case Key::Code::End:      return total - 1;
    default:                  return -1;
    }
}


/** Focus whichever tile shows `buffer`, if one does. */
void focusBuffer( Model& model, BufferId buffer )
{
    const std::vector<TileId> tiles = model.layout().tiles();
    for( std::size_t i = 0; i < tiles.size(); ++i ) {
        if( model.layout().bufferOf( tiles[i] ) == buffer ) {
            model.layout().focus( tiles[i] );
            return;
        }
    }
}


bool panelOnScreen( const Model& model, PanelKind kind )
{
    const std::vector<TileId> tiles = model.layout().tiles();
    for( std::size_t i = 0; i < tiles.size(); ++i ) {
        const Buffer* shown = model.buffer( model.layout().bufferOf( tiles[i] ) );
        if( shown && shown->kind == kind ) {
            return true;
        }
    }
    return false;
}


/** A tile shows a `kind` panel. */
bool kindOnScreen( const Model& model, PanelKind kind )
{
    const std::vector<TileId> tiles = model.layout().tiles();
    for( std::size_t i = 0; i < tiles.size(); ++i ) {
        const Buffer* shown = model.buffer( model.layout().bufferOf( tiles[i] ) );
        if( shown && shown->kind == kind ) {
            return true;
        }
    }
    return false;
}


/**
 * Put a `kind` panel on screen without taking the keyboard from where it is
 * -- as the catalogue opens Source. A halt arrives while the user is typing
 * somewhere, and the keys they go on typing must not land in another panel.
 */
void revealPanel( Model& model, PanelKind kind )
{
    if( kindOnScreen( model, kind ) ) {
        return;
    }
    const TileId was = model.layout().focused();
    const BufferId wasShowing = model.layout().bufferOf( was );
    model.showPanel( kind );
    const std::vector<TileId> tiles = model.layout().tiles();
    for( std::size_t i = 0; i < tiles.size(); ++i ) {
        if( model.layout().bufferOf( tiles[i] ) == wasShowing ) {
            model.layout().focus( tiles[i] );
            return;
        }
    }
}


/** Run a registered command by id, as its key would. */
std::vector<CommandRequest> runCommand( Model& model, const char* id )
{
    const Command* command = model.commands().find( id );
    if( !command ) {
        model.setMessage( std::string( "no such command: " ) + id );
        return std::vector<CommandRequest>();
    }
    if( !command->enabled( model ) ) {
        model.setMessage( command->title() + " is not available here" );
        return std::vector<CommandRequest>();
    }
    return command->run( model );
}


/** True while the transcript has a query whose rows are still to come. */
bool hasLiveQuery( const Model& model )
{
    const Buffer* buffer = model.transcript();
    return buffer && !buffer->transcript.finished
        && buffer->transcript.liveQuery != us::kNoQuery;
}


/**
 * Detach from the live query and ask the core to cancel it -- G2.6.
 *
 * The UI detaches FIRST and unconditionally, rather than waiting for the
 * core's `Aborted`: a front end that waited would be exactly as stuck as the
 * engine when the goal does not terminate, which is the case cancel is for.
 * The core's answer still arrives and lands in the transcript, because it is
 * the core's own statement of what happened.
 */
std::vector<CommandRequest> cancelLiveQuery( Model& model )
{
    std::vector<CommandRequest> requests;
    Buffer* buffer = model.transcript();
    if( !hasLiveQuery( model ) ) {
        model.setMessage( "no query is running" );
        return requests;
    }

    TranscriptState& t = buffer->transcript;
    CommandRequest request;
    request.kind = "cancel";
    request.handle = (std::uint64_t) t.liveQuery;
    requests.push_back( request );

    t.detached.push_back( t.liveQuery );
    if( model.results().query == t.liveQuery ) {
        model.results().detached = true;
        model.results().more = false;
    }
    t.liveQuery = us::kNoQuery;
    t.finished = true;

    /*
     * Plan section 6: do not ship a cancel that silently lies. A core that
     * cannot stop a goal still computing (realCancel false) gets a message
     * that says what actually happened rather than "cancelled". This
     * engine's can, since item E8.
     */
    model.setMessage( model.capabilities().realCancel
                          ? "query cancelled"
                          : "query detached \xc2\xb7 this engine cannot stop "
                            "a running goal yet" );
    return requests;
}


/**
 * `F5` -- G2.5. Re-run the selected past line through the SAME function
 * Enter uses, so the request is identical by construction rather than by a
 * reconstruction that happens to agree today.
 */
std::vector<us::PredicateKey> callablePredicates( const Model& model )
{
    std::vector<us::PredicateKey> predicates;
    for( const us::CatalogueEntry& e : model.catalogue().entries ) {
        /* A desugaring helper is the engine's, not something to call. */
        if( e.origin.kind != us::Origin::Kind::Synthesized ) {
            predicates.push_back( e.key );
        }
    }
    const std::vector<us::PredicateKey>& builtins = model.capabilities().builtins;
    predicates.insert( predicates.end(), builtins.begin(), builtins.end() );
    return predicates;
}


std::vector<CommandRequest> rerunTranscriptLine( Model& model, bool traced )
{
    std::vector<CommandRequest> requests;
    Buffer* buffer = model.transcript();
    if( !buffer ) {
        model.setMessage( "this layout has no transcript" );
        return requests;
    }
    TranscriptState& t = buffer->transcript;

    if( t.selected >= 0 && t.selected < (int) t.entries.size()
        && t.entries[ (std::size_t) t.selected ].kind
               == TranscriptEntry::Kind::Input ) {
        const std::string source = t.entries[ (std::size_t) t.selected ].source;

        /*
         * Whatever was half-typed at the prompt survives. Re-running an old
         * line is a side trip; losing the line you were in the middle of
         * writing would make it an expensive one.
         */
        const std::string keptInput = t.input;
        const std::size_t keptCursor = t.cursor;
        requests = submitTranscriptLine( model, *buffer, source, traced );
        t.input = keptInput;
        t.cursor = keptCursor;
        t.selected = -1;
        return requests;
    }

    t.selected = -1;
    if( t.input.find_first_not_of( " \t" ) == std::string::npos ) {
        model.setMessage( "nothing to run \xc2\xb7 PageUp picks an earlier line" );
        return requests;
    }
    const std::string line = t.input;
    return submitTranscriptLine( model, *buffer, line, traced );
}


/** Two lines saying what an empty panel is for and how to fill it. */
void drawEmpty( CellGrid& grid, const Rect& inner, const char* what,
                const char* how )
{
    Attr dim;
    dim.colour = Colour::Dim;
    grid.drawText( inner.x, inner.y, what, inner.w, Attr() );
    if( inner.h > 1 ) {
        grid.drawText( inner.x, inner.y + 1, how, inner.w, dim );
    }
}


/**
 * `text` cut to `width` columns from the FRONT, marked with an ellipsis:
 * for a path, whose end is the part that names it.
 */
std::string elideFront( const std::string& text, int width )
{
    if( width <= 0 || displayWidth( text ) <= width ) {
        return text;
    }
    const std::vector<Cluster> parts = clusters( text );
    std::string tail;
    int used = 1;   /* the ellipsis */
    for( std::size_t i = parts.size(); i-- > 0; ) {
        const std::string piece = text.substr( parts[i].begin, parts[i].end - parts[i].begin );
        const int w = parts[i].width;
        if( used + w > width ) { break; }
        tail = piece + tail;
        used += w;
    }
    return "\xe2\x80\xa6" + tail;
}


void bindDefault( Keymap& keymap, const char* keys, const char* commandId )
{
    KeySeq seq;
    if( parseKeySeq( keys, seq ) ) {
        keymap.bind( seq, commandId );
    }
}


void addTopic( std::vector<HelpTopic>& topics, const char* id, const char* title,
               const std::vector<std::string>& lines )
{
    HelpTopic topic;
    topic.id = id;
    topic.title = title;
    topic.lines = lines;
    topics.push_back( topic );
}

} // namespace lens
