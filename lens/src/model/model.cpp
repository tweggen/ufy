/**
 * @file model.cpp
 */

#include "model.hpp"
#include "completion.hpp"
#include "text-wrap.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace lens {

Model::Model()
    : m_layout( kNoBuffer )
{
}


std::string Model::tooSmallMessage( int width, int height )
{
    std::ostringstream os;
    os << "unify-lens: this terminal is " << width << "x" << height
       << "; lens needs at least " << kMinWidth << "x" << kMinHeight << ".\n"
       << "  Resize the window, or use `unify-run -i` for the plain REPL.";
    return os.str();
}


void Model::setGeometry( int width, int height )
{
    m_width = width;
    m_height = height;
}


Rect Model::tileArea() const
{
    /*
     * UI.md section 1: row 0 is the menu bar, row h-2 the status line, row
     * h-1 the hint line. Everything between is tiles.
     */
    const int h = m_height - 3;
    return Rect( 0, 1, m_width, h > 0 ? h : 0 );
}


BufferId Model::addBuffer( const std::string& title,
                           const std::vector<std::string>& lines,
                           PanelKind kind )
{
    Buffer buffer;
    buffer.id = (BufferId) ( m_buffers.size() + 1 );
    buffer.kind = kind;
    buffer.title = title;
    buffer.lines = lines;
    m_buffers.push_back( buffer );
    return buffer.id;
}


const Buffer* Model::buffer( BufferId id ) const
{
    for( std::size_t i = 0; i < m_buffers.size(); ++i ) {
        if( m_buffers[i].id == id ) {
            return &m_buffers[i];
        }
    }
    return NULL;
}


Buffer* Model::buffer( BufferId id )
{
    for( std::size_t i = 0; i < m_buffers.size(); ++i ) {
        if( m_buffers[i].id == id ) {
            return &m_buffers[i];
        }
    }
    return NULL;
}


const Buffer* Model::focusedBuffer() const
{
    return buffer( m_layout.bufferOf( m_layout.focused() ) );
}


Buffer* Model::focusedBuffer()
{
    return buffer( m_layout.bufferOf( m_layout.focused() ) );
}


void Model::rebuildHelp()
{
    m_helpBook.reset( new HelpBook( m_commands, m_keymap ) );
}


namespace {

/**
 * The identifier the cursor is in or just after, or empty.
 *
 * "Just after" counts, because that is where the cursor is when you have
 * just typed a name and want to know what it does. A `$variable` is not a
 * name anything documents, so the `$` ends the word rather than joining it.
 */
std::string wordAt( const std::string& text, std::size_t cursor )
{
    const auto isWord = []( char c ) {
        return std::isalnum( (unsigned char) c ) || c == '_';
    };
    if( cursor > text.size() ) {
        cursor = text.size();
    }
    std::size_t begin = cursor;
    while( begin > 0 && isWord( text[ begin - 1 ] ) ) {
        --begin;
    }
    std::size_t end = cursor;
    while( end < text.size() && isWord( text[end] ) ) {
        ++end;
    }
    if( begin == end || ( begin > 0 && text[ begin - 1 ] == '$' ) ) {
        return std::string();
    }
    return text.substr( begin, end - begin );
}

} // namespace


std::string Model::contextualTopicId() const
{
    /*
     * UI.md section 5.2: F1 opens the topic for whatever has focus, and
     * "never does nothing and never opens a table of contents when it could
     * open the answer". So a panel's own page wins, and getting-started is
     * the floor rather than the usual answer.
     */
    const Buffer* focused = focusedBuffer();
    if( !focused ) {
        return HelpBook::defaultTopicId();
    }

    /* G7.3: while the engine cannot be reached, that is the question. */
    if( m_degraded && focused->kind != PanelKind::Help
        && focused->kind != PanelKind::Palette ) {
        return "remote";
    }

    switch( focused->kind ) {
    case PanelKind::Help:       return "help";
    case PanelKind::Palette:    return "keys";
    case PanelKind::Transcript: {
        /*
         * UI.md section 5.2: in the transcript, F1 answers for the word
         * under the cursor -- a builtin, a reserved word -- because that is
         * the question being asked when someone presses it mid-line.
         */
        const std::string word = wordAt( focused->transcript.input,
                                         focused->transcript.cursor );
        if( !word.empty() && m_helpBook ) {
            if( m_helpBook->topic( "builtin." + word ) ) {
                return "builtin." + word;
            }
            if( m_helpBook->topic( "keyword." + word ) ) {
                return "keyword." + word;
            }
        }
        return "transcript";
    }
    case PanelKind::Solutions:   return "solutions";
    case PanelKind::Inspector:   return "inspector";
    case PanelKind::Diagnostics: return "diagnostics";
    case PanelKind::Source:
        return m_sourceShows == SourceShows::Definition
                   && m_definition.selectorFocused
               ? "overwrite-policies" : "source";
    case PanelKind::Catalogue:   return "catalogue";
    case PanelKind::Image:       return "image";
    case PanelKind::Trace:       return "debugging";
    /* G4 H: the dialog links to what a load does, which is its question. */
    case PanelKind::Confirm:
        return m_confirmKind == ConfirmKind::Recover ? "image.journal" : "image.load";
    case PanelKind::Placeholder:
        break;
    }

    /*
     * A placeholder panel has a per-panel page once the panel exists; until
     * then the tiling page is the most useful true answer, since what the
     * user can actually do with that tile is move and split it.
     */
    if( m_helpBook ) {
        const std::string byTitle = focused->title;
        std::string lowered;
        for( std::size_t i = 0; i < byTitle.size(); ++i ) {
            lowered += (char) std::tolower( (unsigned char) byTitle[i] );
        }
        if( m_helpBook->topic( lowered ) ) {
            return lowered;
        }
    }
    return "panels";
}


const Buffer* Model::transcript() const
{
    for( std::size_t i = 0; i < m_buffers.size(); ++i ) {
        if( m_buffers[i].kind == PanelKind::Transcript ) {
            return &m_buffers[i];
        }
    }
    return NULL;
}


Buffer* Model::transcript()
{
    for( std::size_t i = 0; i < m_buffers.size(); ++i ) {
        if( m_buffers[i].kind == PanelKind::Transcript ) {
            return &m_buffers[i];
        }
    }
    return NULL;
}


namespace {

/**
 * `defined a/1 b/2 \xc2\xb7 c/3 replaced (4 clauses)`, or empty when the
 * text added and replaced nothing. UI.md section 10 rule 3: a redefinition
 * is named, with what is left -- never silent. A Defined that replaced and
 * added nothing else reads as exactly that: `c/3 replaced (4 clauses)`.
 */
std::string definedSummary( const us::Defined& defined )
{
    const std::size_t added = defined.added.size();
    if( 0 == added && defined.replaced.empty() ) {
        return std::string();
    }
    std::ostringstream os;
    if( added > 0 ) {
        os << "defined";
        for( std::size_t i = 0; i < added; ++i ) {
            os << " " << defined.added[i].name << "/" << defined.added[i].arity;
        }
    }
    for( std::size_t i = 0; i < defined.replaced.size(); ++i ) {
        if( added > 0 || i > 0 ) { os << " \xc2\xb7 "; }
        os << defined.replaced[i].name << "/"
           << defined.replaced[i].arity << " replaced";
        if( i < defined.replacedClauses.size() ) {
            const std::uint32_t n = defined.replacedClauses[i];
            os << " (" << n << ( n == 1 ? " clause)" : " clauses)" );
        }
    }
    return os.str();
}

} // namespace


void Model::foldSession( const us::Event& event )
{
    /* Every event carries the world's generation: G4.12's whole input. */
    trackImageGeneration( m_image, event );

    /*
     * The results panels first, and whatever the layout: the debug layout
     * has an Inspector and no Transcript, and a fold that returned early for
     * want of a transcript would leave it empty for ever.
     */
    foldUndo( event );
    foldResults( event );
    foldDebug( event );
    if( foldImage( event ) ) {
        return;
    }

    Buffer* buffer = transcript();
    if( !buffer ) {
        return;
    }
    TranscriptState& t = buffer->transcript;

    const us::QueryId eventQuery =
        event.header.query ? *event.header.query : us::kNoQuery;
    const std::vector<us::QueryId>::iterator detachedAt =
        std::find( t.detached.begin(), t.detached.end(), eventQuery );
    const bool fromDetached =
        eventQuery != us::kNoQuery && detachedAt != t.detached.end();

    if( const us::Solution* solution = std::get_if<us::Solution>( &event.body ) ) {
        if( fromDetached ) {
            /* The user stopped this query; see TranscriptState::detached. */
            return;
        }
        TranscriptEntry entry;
        entry.kind = TranscriptEntry::Kind::Solution;
        entry.query = eventQuery;
        entry.text = renderBindings( solution->bindings );
        if( entry.text.empty() ) {
            /*
             * A goal with no variables succeeded. `unify-run` prints nothing
             * per solution and only a count; here the row still has to exist
             * or the solutions would be invisible, so it says what happened.
             */
            entry.text = "yes";
        }
        t.entries.push_back( entry );
        ++t.produced;
        return;
    }

    if( const us::QueryStatus* status =
            std::get_if<us::QueryStatus>( &event.body ) ) {
        const bool terminal = status->state != us::QueryStatus::State::Running
                           && status->state != us::QueryStatus::State::Blocked;
        if( !terminal ) {
            /*
             * A batch ended and more are waiting for demand. Said in the
             * transcript, because otherwise the last row of a batch looks
             * exactly like the last row of the answer -- and the status
             * line's "running" alone does not tell anyone how to get the
             * rest, or how to stop.
             */
            if( eventQuery == t.liveQuery && eventQuery != us::kNoQuery
                && status->produced > 0 ) {
                TranscriptEntry entry;
                entry.kind = TranscriptEntry::Kind::Info;
                entry.query = eventQuery;
                std::ostringstream os;
                os << "-- " << status->produced
                   << " so far \xc2\xb7 M-x query.more for more \xc2\xb7 "
                      "C-c stops";
                entry.text = os.str();
                t.entries.push_back( entry );
            }
            return;
        }

        /*
         * Only the LIVE query's end ends the live state. A query that was
         * superseded or detached can still report, and its report belongs in
         * the transcript, but it must not mark the current one finished.
         */
        if( eventQuery == t.liveQuery ) {
            t.finished = true;
            t.liveQuery = us::kNoQuery;
        }
        if( fromDetached ) {
            t.detached.erase( detachedAt );
        }

        TranscriptEntry entry;
        entry.kind = TranscriptEntry::Kind::Status;
        entry.query = eventQuery;

        std::ostringstream text;
        switch( status->state ) {
        case us::QueryStatus::State::Exhausted:
        case us::QueryStatus::State::Complete:
            if( 0 == status->produced ) {
                text << "-- no solutions";
            } else if( 1 == status->produced ) {
                text << "-- 1 solution";
            } else {
                text << "-- " << status->produced << " solutions";
            }
            break;
        case us::QueryStatus::State::Failed:
            text << "-- failed";
            if( !status->detail.empty() ) { text << ": " << status->detail; }
            break;
        case us::QueryStatus::State::Aborted:
            text << "-- aborted";
            if( !status->detail.empty() ) { text << " (" << status->detail << ")"; }
            break;
        default:
            text << "-- done";
            break;
        }
        entry.text = text.str();
        t.entries.push_back( entry );
        return;
    }

    if( const us::Output* output = std::get_if<us::Output>( &event.body ) ) {
        /*
         * Engine item E4's user-visible proof (G2.3): program output arrives
         * as an EVENT and lands here, not on lens's stdout. Split on
         * newlines because `print` ends every line with one and a transcript
         * entry is a line.
         */
        std::string text = output->text;
        std::string line;
        for( std::size_t i = 0; i < text.size(); ++i ) {
            if( text[i] == '\n' ) {
                TranscriptEntry entry;
                entry.kind = TranscriptEntry::Kind::Output;
                entry.query = event.header.query ? *event.header.query : us::kNoQuery;
                entry.text = line;
                t.entries.push_back( entry );
                line.clear();
            } else {
                line += text[i];
            }
        }
        if( !line.empty() ) {
            TranscriptEntry entry;
            entry.kind = TranscriptEntry::Kind::Output;
            entry.query = event.header.query ? *event.header.query : us::kNoQuery;
            entry.text = line;
            t.entries.push_back( entry );
        }

        if( output->droppedBytes > 0 ) {
            TranscriptEntry elided;
            elided.kind = TranscriptEntry::Kind::Info;
            std::ostringstream os;
            os << "… " << output->droppedBytes << " bytes elided";
            elided.text = os.str();
            t.entries.push_back( elided );
        }
        return;
    }

    if( const us::Diagnostic* diagnostic =
            std::get_if<us::Diagnostic>( &event.body ) ) {
        const std::vector<TranscriptEntry> rendered =
            renderDiagnostic( *diagnostic );
        for( std::size_t i = 0; i < rendered.size(); ++i ) {
            TranscriptEntry entry = rendered[i];
            entry.query = event.header.query ? *event.header.query : us::kNoQuery;
            t.entries.push_back( entry );
        }
        return;
    }

    if( const us::Defined* defined = std::get_if<us::Defined>( &event.body ) ) {
        if( defined->errorCount > 0 ) {
            /* The diagnostics themselves already arrived as their own
             * events; this is the summary, so the count is never silent. */
            TranscriptEntry entry;
            entry.kind = TranscriptEntry::Kind::Status;
            std::ostringstream os;
            os << "-- " << defined->errorCount
               << ( defined->errorCount == 1 ? " error" : " errors" );
            entry.text = os.str();
            t.entries.push_back( entry );
            return;
        }

        const std::string summary = definedSummary( *defined );
        if( summary.empty() ) {
            return;
        }
        TranscriptEntry entry;
        entry.kind = TranscriptEntry::Kind::Status;
        entry.text = "-- " + summary;
        t.entries.push_back( entry );
        return;
    }

    if( const us::Failed* failed = std::get_if<us::Failed>( &event.body ) ) {
        TranscriptEntry entry;
        entry.kind = TranscriptEntry::Kind::Diagnostic;
        entry.text = std::string( "-- " ) + failed->reason;
        t.entries.push_back( entry );
        if( failed->fatal ) {
            m_message = "the session has failed: " + failed->reason;
        }
        return;
    }
}


void Model::setCapabilities( const us::Capabilities& caps )
{
    m_caps = caps;

    /*
     * A session has started: the catalogue's first listing. Asked here
     * because this is the one moment every front end passes through once a
     * core exists -- and only then, so a model with no engine behind it
     * asks a bridge with no session for nothing.
     */
    if( !caps.coreName.empty() ) {
        refreshCatalogue();
    }
}


namespace {
CommandRequest journalRequest( const std::string& path, std::uint64_t found );
} // namespace


void Model::sessionLost( const std::string& why )
{
    m_degradedWhy = why;
    if( m_degraded ) {
        return;
    }
    m_degraded = true;
    if( Buffer* buffer = transcript() ) {
        TranscriptEntry entry;
        entry.kind = TranscriptEntry::Kind::Diagnostic;
        entry.text = "-- lost the engine (" + m_caps.location + "): " + why
                   + " \xc2\xb7 lens goes on, and reconnects when it can";
        buffer->transcript.entries.push_back( entry );
    }
    m_message = "lost the engine (" + m_caps.location + "): " + why + " \xc2\xb7 reconnecting";
}


void Model::sessionBack( SessionReturn how, const us::Capabilities& caps,
                         const std::vector<us::QueryId>& starting )
{
    m_caps = caps;
    m_degraded = false;
    m_degradedWhy.clear();

    std::string text;
    switch( how ) {
    case SessionReturn::Resumed:
        text = "-- the engine (" + m_caps.location + ") is back";
        break;
    case SessionReturn::Expired:
        text = "-- what the engine said while lens was away is lost: lens asks again "
               "for what it shows";
        break;
    case SessionReturn::Replaced:
        text = "-- the engine (" + m_caps.location + ") is back, but a new one: the world, "
               "queries and breakpoints of the one lost are gone";
        break;
    }
    if( Buffer* buffer = transcript() ) {
        TranscriptEntry entry;
        entry.kind = how == SessionReturn::Resumed ? TranscriptEntry::Kind::Status
                                                   : TranscriptEntry::Kind::Diagnostic;
        entry.text = text;
        buffer->transcript.entries.push_back( entry );
    }
    m_message = text.substr( 3 );

    if( how != SessionReturn::Resumed ) {
        resyncSession( how == SessionReturn::Replaced, starting );
    }
}


void Model::resyncSession( bool replaced, const std::vector<us::QueryId>& starting )
{
    const auto isStarting = [ &starting ]( us::QueryId q ) {
        return q != us::kNoQuery
               && std::find( starting.begin(), starting.end(), q ) != starting.end();
    };

    /*
     * The live query: what it said while lens was away is not known, and
     * with a new session it is not there at all. Ended as the core would
     * end it, through the one path every query's end takes -- so the
     * transcript, the Solutions panel and the debugger all agree it is over.
     * With the same session it is asked to stop, since lens no longer shows
     * all of it.
     */
    Buffer* buffer = transcript();
    if( buffer && buffer->transcript.liveQuery != us::kNoQuery
        && !buffer->transcript.finished
        && !isStarting( buffer->transcript.liveQuery ) ) {
        const us::QueryId lost = buffer->transcript.liveQuery;
        if( !replaced ) {
            CommandRequest cancel;
            cancel.kind = "cancel";
            cancel.handle = lost;
            m_outbox.push_back( cancel );
        }
        us::QueryStatus status;
        status.state = us::QueryStatus::State::Aborted;
        status.produced = buffer->transcript.produced;
        status.detail = replaced ? "lost with the engine" : "some answers were lost";
        us::Event end;
        end.header.query = lost;
        end.body = status;
        foldSession( end );
    }

    if( replaced ) {
        if( buffer ) {
            buffer->transcript.detached.clear();
        }
        /* Results, the Inspector and the debugger showed the old one's
         * queries -- unless theirs is one the new session is about to run. */
        if( !isStarting( m_results.query ) ) {
            m_results = ResultsState();
            m_inspector = InspectorState();
        }
        if( !isStarting( m_debug.query ) ) {
            m_debug = DebugState();
        }

        /* As a load does (UI.md section 8): undo does not cross worlds. */
        m_undo.entries.clear();
        m_undo.capture = UndoCapture();
        m_undo.knownGeneration = 0;
        if( m_sourceShows == SourceShows::Definition ) {
            m_definition = SourceDefinition();
            m_sourceShows = SourceShows::Nothing;
        }

        /*
         * The image session begins again, as at start: the journal the lost
         * core kept -- where, if it died rather than stopped, its world can
         * be recovered from (G4.13) -- and then the image it had.
         */
        const ImageState old = m_image;
        m_image = ImageState();
        m_image.policy = old.policy;
        m_image.insertPath = old.insertPath;
        m_image.journalHome = old.journalHome;
        const std::string image = !old.path.empty() && !old.pathNew ? old.path
                                                                    : old.startImage;
        if( !old.journal.empty() && m_caps.journal ) {
            m_image.startImage = image;
            m_outbox.push_back( journalRequest( old.journal, 0 ) );
        } else if( !image.empty() && m_caps.images ) {
            CommandRequest load;
            load.kind = "load";
            load.path = image;
            m_image.startLoading = image;
            m_outbox.push_back( load );
        }
    }

    /* What the catalogue lists may have changed unseen; a listing asked of
     * the old session may never be answered. */
    m_catalogue.listingPending = false;
    m_catalogue.incoming.clear();
    refreshCatalogue();
}


std::vector<CommandRequest> Model::takeRequests()
{
    std::vector<CommandRequest> out;
    out.swap( m_outbox );
    return out;
}


void Model::refreshCatalogue()
{
    if( m_catalogue.listingPending ) {
        m_catalogue.dirty = true;
        return;
    }
    m_catalogue.listingPending = true;
    m_catalogue.incoming.clear();

    CommandRequest request;
    request.kind = "listing";
    request.index = 0;   /* the offset of the first page */
    m_outbox.push_back( request );
}


us::QueryId Model::beginQuery( us::QueryId query, std::uint32_t traceCredit )
{
    const us::QueryId previous = m_results.query;

    m_results = ResultsState();
    m_results.query = query;
    syncInspector();

    /*
     * G6: the Trace panel follows the query on show. One it leaves stopped
     * -- halted, or traced and so waiting to be read -- would wait for
     * ever: nobody could step it or read it once the panel had moved on,
     * and `release` frees its solutions, not its job. So it is cancelled,
     * which the session makes a real stop for a query the debugger is
     * attached to, and the status line says so.
     */
    if( m_debug.query != us::kNoQuery && m_debug.query != query
        && !m_debug.finished && ( m_debug.halted || m_debug.traced ) ) {
        CommandRequest cancel;
        cancel.kind = "cancel";
        cancel.handle = (std::uint64_t) m_debug.query;
        m_outbox.push_back( cancel );
        std::ostringstream os;
        os << "query " << m_debug.query
           << " was stopped in the debugger and is cancelled: Trace follows one query";
        m_message = os.str();
    }
    DebugState next;
    next.breakpoints = m_debug.breakpoints;
    next.pending = m_debug.pending;
    next.query = query;
    next.traced = traceCredit > 0;
    next.credit = traceCredit;
    m_debug = next;
    m_definition.highlight = -1;

    Buffer* buffer = transcript();
    if( buffer ) {
        buffer->transcript.liveQuery = query;
    }
    return previous != query ? previous : us::kNoQuery;
}


void Model::syncInspector()
{
    const std::uint64_t selected = (std::uint64_t) std::max( 0, m_results.selected );
    if( m_inspector.forQuery == m_results.query
        && m_inspector.forSolution == selected ) {
        return;
    }
    /* In-flight expansions stay listed: their answers are still recognised,
     * and dropped, rather than grafted into whatever is showing now. */
    std::vector<PendingInspect> pending = m_inspector.pending;
    m_inspector = InspectorState();
    m_inspector.pending = pending;
    m_inspector.forQuery = m_results.query;
    m_inspector.forSolution = selected;
}


std::vector<InspectorRow> Model::inspectorRows() const
{
    const int selected = m_results.selected;
    if( selected < 0 || selected >= (int) m_results.solutions.size() ) {
        return std::vector<InspectorRow>();
    }
    return lens::inspectorRows( m_results.solutions[ (std::size_t) selected ],
                                m_inspector );
}


namespace {

/**
 * Live clauses of a name/arity, over every module. The engine resolves a
 * goal by name and arity, so that is what "how many clauses" means to a
 * reader -- and after a redefinition the clauses may sit under a different
 * module's key than the ones they replaced.
 */
std::uint32_t clausesOf( const CatalogueState& c, const us::PredicateKey& key )
{
    std::uint32_t n = 0;
    for( std::size_t i = 0; i < c.entries.size(); ++i ) {
        if( c.entries[i].key.name == key.name
            && c.entries[i].key.arity == key.arity ) {
            n += c.entries[i].clauseCount;
        }
    }
    return n;
}

} // namespace


// ---------------------------------------------------------------------------
// G3.8: world undo. See undo.hpp for what is undoable and why.
// ---------------------------------------------------------------------------

namespace {

std::string keyName( const us::PredicateKey& key )
{
    std::ostringstream os;
    os << key.name << "/" << key.arity;
    return os.str();
}

bool touches( const UndoEntry& entry, const std::vector<us::PredicateKey>& keys )
{
    for( const us::PredicateKey& k : keys ) {
        for( const us::PredicateKey& t : entry.touched ) {
            if( samePredicate( k, t ) ) { return true; }
        }
    }
    return false;
}

} // namespace


void Model::noteWorldRequest( us::RequestId req, const std::string& kind )
{
    m_undo.outstanding.insert( req );
    if( kind == "redefine" && m_undo.capture.active
        && m_undo.capture.req == us::kNoRequest ) {
        m_undo.capture.req = req;
    } else if( kind == "undo" ) {
        m_undo.undoing.insert( req );
    }
}


void Model::captureRedefinition( const std::string& newText )
{
    const SourceDefinition& d = m_definition;
    UndoCapture& c = m_undo.capture;
    c = UndoCapture();
    c.active = true;
    c.key = d.key;
    c.oldText = d.text;
    c.oldOrigin = d.origin;
    c.newText = newText;

    /*
     * Known not to be enough before anything is sent. An asserted clause
     * has no text of its own (the core sends its debug form), and
     * ReplacePredicates retires the name in EVERY module while the panel
     * holds one module's text: an undo would bring back what it was shown
     * and lose the rest.
     */
    if( d.origin.kind == us::Origin::Kind::Asserted
        || d.origin.kind == us::Origin::Kind::Builtin
        || d.origin.kind == us::Origin::Kind::Synthesized ) {
        c.reason = keyName( d.key ) + "'s clauses have no text of their own to put back";
        return;
    }
    for( const us::CatalogueEntry& e : m_catalogue.entries ) {
        if( samePredicate( e.key, d.key ) && e.key.module != d.key.module
            && e.clauseCount > 0 ) {
            c.reason = keyName( d.key ) + " also has clauses in "
                     + catalogueGroupOf( e ) + ", which the Source panel did not show";
            return;
        }
    }
}


void Model::recordRedefinition( const us::Defined& defined )
{
    UndoCapture c = m_undo.capture;
    m_undo.capture = UndoCapture();
    if( defined.errorCount > 0 && defined.added.empty() && defined.replaced.empty() ) {
        /* Taken back by the core (E3): nothing happened to undo. */
        return;
    }
    if( defined.added.empty() && defined.replaced.empty() ) {
        return;
    }

    UndoEntry entry;
    entry.key = c.key;
    entry.label = keyName( c.key ) + " redefined";
    entry.touched = defined.replaced;
    entry.touched.insert( entry.touched.end(), defined.added.begin(), defined.added.end() );

    bool restored = false;
    std::vector<UndoInverse> undefines;
    for( const us::PredicateKey& k : entry.touched ) {
        if( samePredicate( k, c.key ) ) {
            if( !restored ) {
                UndoInverse inverse;
                inverse.kind = UndoInverse::Kind::Define;
                inverse.text = c.oldText;
                inverse.origin = c.oldOrigin;
                entry.inverse.push_back( inverse );
                restored = true;
            }
            continue;
        }
        /*
         * Another predicate. New -- the catalogue, not yet refreshed,
         * still shows the world before this define -- is undone by taking
         * it away; one that existed had clauses nobody fetched.
         */
        if( clausesOf( m_catalogue, k ) == 0 ) {
            UndoInverse inverse;
            inverse.kind = UndoInverse::Kind::Undefine;
            inverse.key = k;
            undefines.push_back( inverse );
        } else if( entry.undoable ) {
            entry.undoable = false;
            entry.reason = "the edit also redefined " + keyName( k )
                         + ", whose old clauses lens had not fetched";
        }
    }
    /* Removals first, so the restore is the last thing the core does. */
    entry.inverse.insert( entry.inverse.begin(), undefines.begin(), undefines.end() );

    if( !c.reason.empty() && entry.undoable ) {
        entry.undoable = false;
        entry.reason = c.reason;
    }
    if( defined.queriesRun > 0 ) {
        /* Last, so it is the reason given: it is the one nobody can fix. */
        entry.undoable = false;
        entry.reason = "its text ran a query, and what a query did cannot be taken back";
    }

    m_undo.entries.push_back( entry );
    while( m_undo.entries.size() > WorldUndoState::kDepth ) {
        m_undo.entries.pop_front();
    }

    /*
     * The Source panel now shows what the core holds, so the NEXT F3's
     * "old text" is this one. Replaced clauses were typed (the bridge
     * sends a redefinition with a transcript origin) and live under the
     * transcript's key.
     */
    SourceDefinition& d = m_definition;
    if( samePredicate( d.key, c.key ) && !defined.replaced.empty() ) {
        d.text = c.newText;
        d.origin = us::Origin();
        d.origin.kind = us::Origin::Kind::Transcript;
        for( const us::PredicateKey& k : defined.replaced ) {
            if( samePredicate( k, c.key ) ) { d.key = k; }
        }
    } else if( samePredicate( d.key, c.key ) ) {
        d.text = c.oldText + c.newText;   /* appended: old first, as the core tries them */
    }
}


std::vector<CommandRequest> Model::beginUndo()
{
    std::vector<CommandRequest> requests;
    if( m_undo.undoPending ) {
        m_message = "an undo is already on its way";
        return requests;
    }
    if( m_undo.entries.empty() ) {
        m_message = "nothing to undo";
        return requests;
    }
    const UndoEntry& top = m_undo.entries.back();
    if( !top.undoable ) {
        /* Stops here: skipping it would undo older changes beneath it. */
        m_message = "cannot undo " + top.label + ": " + top.reason;
        return requests;
    }
    if( top.inverse.empty() ) {
        /* Nothing to send, so no answer would ever finish it. */
        m_undo.entries.pop_back();
        m_message = "nothing to undo";
        return requests;
    }
    m_undo.undoPending = true;
    m_undo.undoErrors = 0;
    m_message = "undoing " + top.label;
    CommandRequest request;
    request.kind = "undo";
    requests.push_back( request );
    return requests;
}


void Model::finishUndo()
{
    m_undo.undoPending = false;
    if( m_undo.entries.empty() ) { return; }
    UndoEntry& top = m_undo.entries.back();
    if( m_undo.undoErrors > 0 ) {
        top.undoable = false;
        top.reason = "the core would not take the old text back";
        m_message = "undo failed: " + top.label + " stands; " + top.reason;
        return;
    }
    const UndoEntry done = top;
    m_undo.entries.pop_back();
    m_message = "undone: " + done.label;

    /* Show what is back, if the Source panel shows that predicate. */
    SourceDefinition& d = m_definition;
    if( d.set && samePredicate( d.key, done.key ) ) {
        d.pending = true;
        d.pendingKey = done.key;
        CommandRequest request;
        request.kind = "source";
        request.text = done.key.name;
        request.index = done.key.arity;
        request.handle = (std::uint64_t) done.key.module;
        m_outbox.push_back( request );
    }
}


void Model::foldUndo( const us::Event& event )
{
    WorldUndoState& u = m_undo;
    const us::Gen generation = event.header.worldGeneration;

    us::RequestId answered = us::kNoRequest;
    std::uint32_t errors = 0;
    const us::Defined* defined = std::get_if<us::Defined>( &event.body );
    if( defined ) {
        answered = defined->req;
        errors = defined->errorCount;
    } else if( const us::Failed* failed = std::get_if<us::Failed>( &event.body ) ) {
        answered = failed->req;
        errors = 1;
    }

    if( answered != us::kNoRequest && u.outstanding.erase( answered ) ) {
        if( generation > u.knownGeneration ) { u.knownGeneration = generation; }

        if( answered == u.capture.req && u.capture.active ) {
            if( defined ) { recordRedefinition( *defined ); }
            else          { u.capture = UndoCapture(); }
            return;
        }
        if( u.undoing.erase( answered ) ) {
            u.undoErrors += errors;
            if( u.undoing.empty() ) { finishUndo(); }
            return;
        }
        /*
         * A define lens sent that is not on the stack -- a line typed at
         * the prompt. Undoing an entry beneath it that names the same
         * predicate would wipe what was just typed, without a word.
         */
        if( defined ) {
            std::vector<us::PredicateKey> keys = defined->added;
            keys.insert( keys.end(), defined->replaced.begin(), defined->replaced.end() );
            keys.insert( keys.end(), defined->removed.begin(), defined->removed.end() );
            for( UndoEntry& entry : u.entries ) {
                if( entry.undoable && touches( entry, keys ) ) {
                    entry.undoable = false;
                    entry.reason = "it was defined again at the prompt since";
                }
            }
        }
        return;
    }

    if( generation <= u.knownGeneration ) { return; }
    if( u.knownGeneration == 0 || !u.outstanding.empty() ) {
        /* The first generation seen; or lens's own request is moving it. */
        u.knownGeneration = generation;
        return;
    }
    /*
     * The world moved and no request of lens's moved it: a query asserted
     * or retracted. Nothing names what it touched, so nothing beneath it
     * can be trusted -- and the catalogue, which only WorldChanged used to
     * refresh, is now out of date too (G3.4: a runtime assert never sent
     * one).
     */
    u.knownGeneration = generation;
    markAllNotUndoable( u, "the world changed since -- a query asserted or retracted" );
    refreshCatalogue();
}


void Model::foldResults( const us::Event& event )
{
    if( const us::Diagnostic* diagnostic =
            std::get_if<us::Diagnostic>( &event.body ) ) {
        m_diagnostics.items.push_back( *diagnostic );
        return;
    }

    if( const us::Defined* defined = std::get_if<us::Defined>( &event.body ) ) {
        SourceDefinition& d = m_definition;
        /* An insert's answer is not F3's, whatever is outstanding. */
        if( d.redefinePending && !m_image.pending.count( defined->req ) ) {
            d.redefinePending = false;
            std::ostringstream os;
            os << d.key.name << "/" << d.key.arity;
            if( defined->errorCount > 0 ) {
                /* The core took back what the text appended (E3), so the
                 * old definition really does still stand -- and the edit
                 * is kept, because it is the user's work. */
                os << " not redefined: " << defined->errorCount
                   << ( defined->errorCount == 1 ? " error" : " errors" )
                   << "; the old definition stands";
            } else {
                d.dirty = false;
                d.baseline = d.editor.text();
                os << " redefined";
                /* G3.8: said when it happens, not only when C-z finds out. */
                if( !m_undo.entries.empty() && !m_undo.entries.back().undoable
                    && samePredicate( m_undo.entries.back().key, d.key ) ) {
                    os << "; this cannot be undone: " << m_undo.entries.back().reason;
                }
            }
            m_message = os.str();
        }
        return;
    }

    if( const us::Failed* failed = std::get_if<us::Failed>( &event.body ) ) {
        /*
         * A refused define (define does not take the Fail policy) answers
         * with Failed, which carries a request id this model never sees --
         * so a Failed while a redefinition is outstanding is taken to be
         * its answer. The transcript shows the reason either way.
         */
        if( m_definition.redefinePending && !failed->fatal
            && !m_image.pending.count( failed->req ) ) {
            m_definition.redefinePending = false;
            m_message = "not redefined: " + failed->reason;
        }
        return;
    }

    if( std::get_if<us::WorldChanged>( &event.body ) ) {
        /* G3.4: the one signal the catalogue refreshes on. Nothing polls. */
        refreshCatalogue();
        return;
    }

    if( const us::Listing* listing = std::get_if<us::Listing>( &event.body ) ) {
        CatalogueState& c = m_catalogue;
        c.incoming.insert( c.incoming.end(), listing->entries.begin(),
                           listing->entries.end() );
        if( listing->more ) {
            /*
             * Paged: a core may answer in pages of its own size, and
             * `more` is the only thing that says so. Shown only once
             * complete, so the panel never shows half a world as if it were
             * the whole of it.
             */
            c.listingPending = true;
            CommandRequest request;
            request.kind = "listing";
            request.index = (std::uint64_t) c.incoming.size();
            m_outbox.push_back( request );
            return;
        }
        c.entries.swap( c.incoming );
        c.incoming.clear();
        indexCatalogue( c );
        c.loaded = true;
        if( m_definition.set ) {
            m_definition.clauses = clausesOf( c, m_definition.key );
        }
        c.listingPending = false;
        const int rows = (int) lens::catalogueRows( c ).size();
        if( c.selected >= rows ) { c.selected = rows > 0 ? rows - 1 : 0; }
        if( c.dirty ) {
            c.dirty = false;
            refreshCatalogue();
        }
        return;
    }

    if( const us::SourceText* text = std::get_if<us::SourceText>( &event.body ) ) {
        SourceDefinition& d = m_definition;
        if( !d.pending || text->key != d.pendingKey ) {
            /* An answer to a question no longer being asked. */
            return;
        }
        d.pending = false;
        d.set = true;
        d.key = text->key;
        d.origin = text->origin;
        d.text = text->text;
        /* The core ends every clause with a newline; the last is not a line. */
        std::string shown = text->text;
        if( !shown.empty() && shown.back() == '\n' ) { shown.pop_back(); }
        d.editor.setText( shown );
        d.baseline = shown;
        d.clauses = clausesOf( m_catalogue, d.key );
        d.top = 0;
        d.dirty = false;
        d.redefinePending = false;
        d.selectorFocused = false;
        d.spans = text->clauses;
        d.highlight = -1;
        m_sourceShows = SourceShows::Definition;
        applyGoalPlace();
        return;
    }

    const us::QueryId eventQuery =
        event.header.query ? *event.header.query : us::kNoQuery;
    if( eventQuery == us::kNoQuery || eventQuery != m_results.query ) {
        /* Not the query on show -- a superseded one, or none at all. */
        return;
    }

    if( const us::Solution* solution = std::get_if<us::Solution>( &event.body ) ) {
        m_results.demandPending = false;
        if( m_results.detached ) {
            return;
        }
        for( std::size_t i = 0; i < solution->bindings.size(); ++i ) {
            const std::string& name = solution->bindings[i].first;
            if( std::find( m_results.columns.begin(), m_results.columns.end(),
                           name ) == m_results.columns.end() ) {
                m_results.columns.push_back( name );
            }
        }
        m_results.solutions.push_back( *solution );
        return;
    }

    if( const us::QueryStatus* status =
            std::get_if<us::QueryStatus>( &event.body ) ) {
        m_results.demandPending = false;
        const bool running = status->state == us::QueryStatus::State::Running
                          || status->state == us::QueryStatus::State::Blocked;
        m_results.more = running && !m_results.detached;
        m_results.finished = !running;
        return;
    }

    if( const us::Expanded* expanded = std::get_if<us::Expanded>( &event.body ) ) {
        /*
         * Grafted only where it was ASKED for. An expansion is matched to a
         * pending request by query and path; the solution comes from the
         * request, because the event does not carry it. One nobody is
         * waiting for -- a stale answer, a duplicate -- is dropped rather
         * than written over a value the user may be looking at.
         */
        std::vector<PendingInspect>& pending = m_inspector.pending;
        for( std::size_t i = 0; i < pending.size(); ++i ) {
            if( pending[i].query != eventQuery || pending[i].path != expanded->path ) {
                continue;
            }
            const std::uint64_t index = pending[i].solution;
            pending.erase( pending.begin() + (std::ptrdiff_t) i );
            if( index < m_results.solutions.size() ) {
                us::Value* node =
                    valueAt( m_results.solutions[ (std::size_t) index ],
                             expanded->path );
                if( node ) {
                    *node = expanded->value;
                }
            }
            return;
        }
        return;
    }
}


// ---------------------------------------------------------------------------
// The debugger (gate G6)
// ---------------------------------------------------------------------------

namespace {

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

/** Requests answered by nothing but a Failed are forgotten past this many. */
constexpr std::size_t kPendingDebugKept = 64;

std::string queryEnd( const us::QueryStatus& status )
{
    std::string out;
    switch( status.state ) {
    case us::QueryStatus::State::Exhausted: out = "no more solutions"; break;
    case us::QueryStatus::State::Complete:  out = "complete"; break;
    case us::QueryStatus::State::Failed:    out = "failed"; break;
    case us::QueryStatus::State::Aborted:   out = "aborted"; break;
    default:                                out = "done"; break;
    }
    if( !status.detail.empty() ) {
        out += " (" + status.detail + ")";
    }
    return out;
}

} // namespace


void Model::noteDebugRequest( us::RequestId req, const std::string& what,
                              const us::PredicateKey& key )
{
    if( req == us::kNoRequest ) {
        return;
    }
    PendingDebug pending;
    pending.what = what;
    pending.key = key;
    m_debug.pending[ req ] = pending;
    /* A command that worked is answered by what the query does next, not
     * by an event of its own, so the oldest are let go. */
    while( m_debug.pending.size() > kPendingDebugKept ) {
        m_debug.pending.erase( m_debug.pending.begin() );
    }
}


void Model::foldDebug( const us::Event& event )
{
    if( const us::Failed* failed = std::get_if<us::Failed>( &event.body ) ) {
        /*
         * G6.3: a debug command the core refused -- one that does not
         * debug, a step at a query that is not halted, a breakpoint on
         * nothing -- is said, and a breakpoint it did not take comes back
         * off the list. Never a crash, and never a list that lies.
         */
        const std::map<us::RequestId, PendingDebug>::iterator it =
            m_debug.pending.find( failed->req );
        if( it == m_debug.pending.end() ) {
            return;
        }
        const PendingDebug pending = it->second;
        m_debug.pending.erase( it );
        if( pending.what == "add" ) {
            std::vector<us::PredicateKey>& b = m_debug.breakpoints;
            for( std::size_t i = 0; i < b.size(); ++i ) {
                if( b[i].name == pending.key.name && b[i].arity == pending.key.arity ) {
                    b.erase( b.begin() + (std::ptrdiff_t) i );
                    break;
                }
            }
            m_message = "no breakpoint on " + predicateName( pending.key ) + ": "
                      + failed->reason;
        } else if( pending.what == "remove" ) {
            m_message = "breakpoint on " + predicateName( pending.key ) + ": "
                      + failed->reason;
        } else {
            m_message = pending.what + ": " + failed->reason;
        }
        return;
    }

    const us::QueryId query =
        event.header.query ? *event.header.query : us::kNoQuery;
    if( query == us::kNoQuery ) {
        return;
    }

    if( const us::QueryStatus* status = std::get_if<us::QueryStatus>( &event.body ) ) {
        const bool running = status->state == us::QueryStatus::State::Running
                          || status->state == us::QueryStatus::State::Blocked;
        if( query != m_debug.query ) {
            return;
        }
        if( running ) {
            /* E11: the core says Running when it has stopped the query
             * after an answer nobody asked for. Its trace goes on when
             * its answers are asked for, and not before. */
            m_debug.waitingAnswers = status->state == us::QueryStatus::State::Running;
            return;
        }
        m_debug.finished = true;
        m_debug.halted = false;
        m_debug.waitingAnswers = false;
        m_debug.credit = 0;
        m_debug.ended = queryEnd( *status );
        m_debug.place = GoalPlace();
        m_definition.highlight = -1;
        return;
    }

    const us::TraceEvent* trace = std::get_if<us::TraceEvent>( &event.body );
    if( !trace ) {
        if( query == m_debug.query && std::get_if<us::Solution>( &event.body ) ) {
            m_debug.waitingAnswers = false;   /* asked for, and going on */
        }
        return;
    }
    if( query == m_debug.query ) {
        m_debug.waitingAnswers = false;
    }

    if( query != m_debug.query ) {
        if( !trace->halted ) {
            return;   /* the steps of a query not shown */
        }
        const bool busy = m_debug.query != us::kNoQuery && !m_debug.finished
                       && ( m_debug.halted || traceWaiting( m_debug )
                            || m_debug.waitingAnswers );
        if( busy ) {
            /*
             * Another query halted -- one superseded while it ran, which
             * a breakpoint then caught -- while the panel's own is stopped.
             * Left halted nobody could see it, so it is let go on.
             */
            CommandRequest go;
            go.kind = "debug";
            go.text = "continue";
            go.handle = (std::uint64_t) query;
            m_outbox.push_back( go );
            std::ostringstream os;
            os << "query " << query << " reached " << predicateName( trace->key )
               << " and was let go on: query " << m_debug.query << " is stopped here";
            m_message = os.str();
            return;
        }
        /* Nothing is stopped here: the panel takes the query that is. */
        DebugState next;
        next.breakpoints = m_debug.breakpoints;
        next.pending = m_debug.pending;
        next.query = query;
        m_debug = next;
    }

    us::TraceEvent step = *trace;
    step.stack.clear();   /* only the halt's is kept, in `stop` */
    m_debug.steps.push_back( step );
    while( m_debug.steps.size() > kTraceKept ) {
        m_debug.steps.pop_front();
        ++m_debug.dropped;
    }

    if( !trace->halted ) {
        if( m_debug.credit > 0 ) {
            --m_debug.credit;
        }
        return;
    }

    /*
     * G6.1: a halt. The stack is shown with the current goal selected,
     * Source is sent to where that goal is written (G6.2), and the Trace
     * panel is put on screen if it was not -- a halt nobody can see is a
     * query that looks hung.
     */
    m_debug.halted = true;
    m_debug.stop = *trace;
    const std::vector<TraceRow> rows = traceRows( m_debug );
    for( std::size_t i = 0; i < rows.size(); ++i ) {
        if( rows[i].kind == TraceRow::Kind::Frame ) {
            m_debug.cursor = (int) i;
            break;
        }
    }
    revealPanel( *this, PanelKind::Trace );
    m_definition.highlight = -1;
    if( kindOnScreen( *this, PanelKind::Source ) && trace->stack.size() > 1 ) {
        showFrameInSource( 0 );
    }

    if( trace->kind == us::TraceEvent::Kind::BreakpointHit ) {
        Buffer* buffer = transcript();
        if( buffer ) {
            TranscriptEntry entry;
            entry.kind = TranscriptEntry::Kind::Info;
            entry.query = query;
            entry.text = "-- halted at " + renderValue( trace->goal )
                       + " \xc2\xb7 F7 step \xc2\xb7 F8 over \xc2\xb7 F4 continue";
            buffer->transcript.entries.push_back( entry );
        }
    }
}


void Model::showFrameInSource( std::size_t frame )
{
    const std::vector<us::StackFrame>& stack = m_debug.stop.stack;
    if( !m_debug.halted || frame >= stack.size() ) {
        return;
    }
    if( frame + 1 >= stack.size() ) {
        m_message = "the query's own goal: it is written in no definition";
        return;
    }
    const us::StackFrame& goal = stack[frame];
    const us::StackFrame& caller = stack[frame + 1];

    /*
     * The goal is written in a clause of its caller's predicate. A frame
     * names it by name and arity, as the engine resolves it; `source`
     * wants its module too, which the catalogue has.
     */
    us::PredicateKey key;
    bool listed = false;
    for( std::size_t i = 0; i < m_catalogue.entries.size(); ++i ) {
        const us::PredicateKey& k = m_catalogue.entries[i].key;
        if( k.name == caller.key.name && k.arity == caller.key.arity ) {
            key = k;
            listed = true;
            if( m_catalogue.entries[i].clauseCount > 0 ) {
                break;
            }
        }
    }
    if( !listed ) {
        m_message = predicateName( caller.key ) + " is not in the catalogue";
        return;
    }

    GoalPlace place;
    place.set = true;
    place.definition = key;
    place.file = goal.file;
    place.line = goal.line;
    place.goalName = goal.key.name;

    SourceDefinition& d = m_definition;
    const bool shown = d.set && d.key == key && !d.pending;
    if( d.dirty ) {
        /* The user's unsent edit is kept: never thrown away for a halt. */
        std::ostringstream os;
        os << "Source holds an unsent edit; the goal is at " << goal.file << ":"
           << goal.line << " in " << predicateName( key );
        m_message = os.str();
        m_debug.place = GoalPlace();
        return;
    }
    m_debug.place = place;
    if( shown ) {
        m_sourceShows = SourceShows::Definition;
        applyGoalPlace();
        return;
    }
    d.pending = true;
    d.pendingKey = key;
    CommandRequest request;
    request.kind = "source";
    request.text = key.name;
    request.index = key.arity;
    request.handle = (std::uint64_t) key.module;
    m_outbox.push_back( request );
}


void Model::applyGoalPlace()
{
    SourceDefinition& d = m_definition;
    const GoalPlace& place = m_debug.place;
    if( !place.set || !d.set || !( d.key == place.definition ) ) {
        return;
    }
    d.highlight = locateSourceLine( d.spans, d.editor.lines(), place.file,
                                    place.line, place.goalName );
    if( d.highlight < 0 ) {
        std::ostringstream os;
        os << "the goal is at " << place.file << ":" << place.line
           << ", which " << predicateName( d.key ) << "'s text does not place";
        m_message = os.str();
        return;
    }
    /* Scrolled to, and the editor's point put there, so the view follows. */
    d.editor.setPoint( d.editor.lineStart( (std::size_t) d.highlight ) );
}


void Model::showPanel( PanelKind kind )
{
    const std::vector<TileId> tiles = m_layout.tiles();
    for( std::size_t i = 0; i < tiles.size(); ++i ) {
        const Buffer* shown = buffer( m_layout.bufferOf( tiles[i] ) );
        if( shown && shown->kind == kind ) {
            m_layout.focus( tiles[i] );
            return;
        }
    }

    BufferId id = kNoBuffer;
    for( std::size_t i = 0; i < m_buffers.size(); ++i ) {
        if( m_buffers[i].kind == kind ) {
            id = m_buffers[i].id;
            break;
        }
    }
    if( kNoBuffer == id ) {
        const char* title = "Panel";
        switch( kind ) {
        case PanelKind::Solutions:   title = "Solutions"; break;
        case PanelKind::Inspector:   title = "Inspector"; break;
        case PanelKind::Diagnostics: title = "Diagnostics"; break;
        case PanelKind::Source:      title = "Source"; break;
        case PanelKind::Catalogue:   title = "Catalogue"; break;
        case PanelKind::Image:       title = "Image"; break;
        case PanelKind::Trace:       title = "Trace"; break;
        default: break;
        }
        id = addBuffer( title, {}, kind );
    }

    /* Beside the work, in the largest tile -- as help opens (openHelp). */
    m_layout.focus( largestTile() );
    m_layout.splitFocused( splitDirectionForNewPanel(), id, 0.45 );
}


// ---------------------------------------------------------------------------
// G4: the image -- save, load, insert, and the confirmation before a load.
// ---------------------------------------------------------------------------

void Model::noteImageRequest( us::RequestId req, const std::string& kind,
                              const std::string& path )
{
    ImageRequest request;
    request.kind = kind;
    request.path = path;
    m_image.pending[ req ] = request;
}


bool Model::loadWouldLose() const
{
    return hasUnsavedChanges( m_image )
        || ( m_sourceShows == SourceShows::Definition && m_definition.set
             && m_definition.dirty );
}


std::vector<std::string> Model::loadLosses() const
{
    std::vector<std::string> lines;
    if( hasUnsavedChanges( m_image ) ) {
        lines = unsavedChangesLines( m_image );
    }
    /*
     * Not the world's, but lost all the same: a load clears the Source
     * panel, because the definition it shows is the old world's, and an
     * F3 of it afterwards would be undone into a world it never came from.
     */
    if( m_sourceShows == SourceShows::Definition && m_definition.set
        && m_definition.dirty ) {
        std::ostringstream os;
        os << "your edit of " << m_definition.key.name << "/"
           << m_definition.key.arity << " in the Source panel, never sent";
        lines.push_back( os.str() );
    }
    return lines;
}


std::vector<CommandRequest> Model::requestLoad( const std::string& path )
{
    std::vector<CommandRequest> requests;
    if( loadWouldLose() ) {
        openLoadConfirm( path );
        return requests;
    }
    CommandRequest request;
    request.kind = "load";
    request.path = path;
    requests.push_back( request );
    m_message = "loading " + path;
    return requests;
}


void Model::openLoadConfirm( const std::string& path )
{
    closeConfirm();
    if( kNoBuffer == m_confirmBuffer ) {
        m_confirmBuffer = addBuffer( "Load image?", {}, PanelKind::Confirm );
    }
    m_confirmKind = ConfirmKind::Load;
    buffer( m_confirmBuffer )->title = "Load image?";
    m_image.confirmPath = path;
    /*
     * A tile, not an overlay (UI.md section 4), split from the focused
     * tile as the palette is -- so closing it hands the space back to
     * exactly the tile it came from, and declining leaves the screen as
     * it was.
     */
    m_confirmTile = m_layout.splitFocused( splitDirectionForNewPanel(),
                                           m_confirmBuffer, 0.5 );
    m_message = "load " + path + "? y loads, n keeps this world, F1 explains";
}


bool Model::confirmActive() const
{
    if( kNoTile == m_confirmTile ) {
        return false;
    }
    const std::vector<TileId> tiles = m_layout.tiles();
    return std::find( tiles.begin(), tiles.end(), m_confirmTile ) != tiles.end();
}


void Model::closeConfirm()
{
    if( confirmActive() && m_layout.focus( m_confirmTile ) ) {
        m_layout.closeFocused();
    }
    m_confirmTile = kNoTile;
    m_image.confirmPath.clear();
}


namespace {

/** `journal` with FoundJournal Ask (0), Recover (1) or SetAside (2). */
CommandRequest journalRequest( const std::string& path, std::uint64_t found )
{
    CommandRequest request;
    request.kind = "journal";
    request.path = path;
    request.index = found;
    return request;
}

} // namespace


void Model::openRecoverConfirm()
{
    closeConfirm();
    if( kNoBuffer == m_confirmBuffer ) {
        m_confirmBuffer = addBuffer( "Recover?", {}, PanelKind::Confirm );
    }
    m_confirmKind = ConfirmKind::Recover;
    buffer( m_confirmBuffer )->title = "Recover?";
    m_confirmTile = m_layout.splitFocused( splitDirectionForNewPanel(),
                                           m_confirmBuffer, 0.5 );
    m_message = "a session ended without saving: y recovers it, n sets it aside";
}


std::vector<CommandRequest> Model::beginImageSession( const std::string& image,
                                                      bool journal )
{
    std::vector<CommandRequest> requests;
    if( !m_caps.images ) {
        if( !image.empty() ) {
            m_message = "no engine that loads images: " + image + " not loaded";
        }
        return requests;
    }
    m_image.journalHome = image.empty() ? std::string( "world.ufyjournal" )
                                        : us::journalPathFor( image );
    if( journal && m_caps.journal ) {
        /* The load waits for the answer: a recovery would replace it. */
        m_image.startImage = image;
        requests.push_back( journalRequest( m_image.journalHome, 0 ) );
        return requests;
    }
    if( !image.empty() ) {
        CommandRequest request;
        request.kind = "load";
        request.path = image;
        requests.push_back( request );
        m_image.startLoading = image;
    }
    return requests;
}


void Model::loadStartImage()
{
    if( m_image.startImage.empty() ) {
        return;
    }
    CommandRequest request;
    request.kind = "load";
    request.path = m_image.startImage;
    m_image.startLoading = m_image.startImage;
    m_image.startImage.clear();
    m_outbox.push_back( request );
    m_message = "loading " + request.path;
}


std::vector<CommandRequest> Model::acceptConfirm()
{
    const ConfirmKind kind = m_confirmKind;
    const std::string path = kind == ConfirmKind::Recover ? m_image.found.path
                                                          : m_image.confirmPath;
    closeConfirm();
    std::vector<CommandRequest> requests;
    if( path.empty() ) {
        return requests;
    }
    if( kind == ConfirmKind::Recover ) {
        m_image.found = us::JournalFound();
        requests.push_back( journalRequest( path, 1 ) );
        m_message = "recovering " + path;
        return requests;
    }
    CommandRequest request;
    request.kind = "load";
    request.path = path;
    requests.push_back( request );
    m_message = "loading " + path;
    return requests;
}


std::vector<CommandRequest> Model::declineConfirm()
{
    const ConfirmKind kind = m_confirmKind;
    const std::string path = kind == ConfirmKind::Recover ? m_image.found.path
                                                          : m_image.confirmPath;
    closeConfirm();
    std::vector<CommandRequest> requests;
    if( kind == ConfirmKind::Recover ) {
        /*
         * Not deleted: a slip of the finger must not cost the session the
         * journal exists to keep. Set aside, it is not asked about again,
         * and it is still there to open by hand.
         */
        m_image.found = us::JournalFound();
        if( !path.empty() ) {
            requests.push_back( journalRequest( path, 2 ) );
            m_message = "setting " + path + " aside as " + path + ".declined";
        }
        return requests;
    }
    m_message = "not loaded: " + path + " -- this world is as it was";
    return requests;
}


bool Model::foldImage( const us::Event& event )
{
    ImageState& im = m_image;
    Buffer* buffer = transcript();

    const auto say = [ & ]( TranscriptEntry::Kind kind, const std::string& text ) {
        if( !buffer ) { return; }
        TranscriptEntry entry;
        entry.kind = kind;
        entry.text = text;
        buffer->transcript.entries.push_back( entry );
    };

    if( const us::Saved* saved = std::get_if<us::Saved>( &event.body ) ) {
        im.pending.erase( saved->req );
        im.path = saved->path;
        im.pathLoaded = false;
        im.pathNew = false;
        im.lastFailed = false;
        im.lastOutcome = "saved " + saved->path + ": " + savedSummary( *saved );
        say( TranscriptEntry::Kind::Status, "-- " + im.lastOutcome );
        m_message = im.lastOutcome;
        im.journal = saved->journal;
        im.recoveredFrom.clear();
        if( !saved->journalSetAside.empty() ) {
            say( TranscriptEntry::Kind::Status,
                 "-- a journal another session left beside it was set aside as "
                 + saved->journalSetAside );
        }
        return true;
    }

    if( const us::Journaling* journaling = std::get_if<us::Journaling>( &event.body ) ) {
        im.pending.erase( journaling->req );
        im.journal = journaling->path;
        if( !journaling->setAside.empty() ) {
            say( TranscriptEntry::Kind::Status,
                 "-- the journal of a session that ended without saving was set aside as "
                 + journaling->setAside );
            m_message = "set aside as " + journaling->setAside;
        }
        loadStartImage();
        return true;
    }

    if( const us::JournalFound* found = std::get_if<us::JournalFound>( &event.body ) ) {
        im.pending.erase( found->req );
        im.found = *found;
        openRecoverConfirm();
        return true;
    }

    if( const us::Loaded* loaded = std::get_if<us::Loaded>( &event.body ) ) {
        im.pending.erase( loaded->req );
        im.startLoading.clear();
        im.pathNew = false;
        im.startupGoal = loaded->startupGoal;
        im.lastFailed = false;
        im.journal = loaded->journal;
        if( loaded->recovered ) {
            /*
             * G4.13. The world the session left, saved nowhere: tied to the
             * image lens was started with, so F2 offers to save it there,
             * and unsaved until it is.
             */
            im.path = im.startImage;
            im.pathLoaded = false;
            im.startImage.clear();
            im.recoveredFrom = loaded->journal;
            std::ostringstream os;
            os << "recovered " << loaded->journal << ": " << loadedSummary( *loaded );
            if( loaded->droppedBytes > 0 ) {
                os << "; its last " << loaded->droppedBytes
                   << ( loaded->droppedBytes == 1 ? " byte was" : " bytes were" )
                   << " cut short and left out";
            }
            im.lastOutcome = os.str();
        } else {
            im.path = loaded->path;
            im.pathLoaded = true;
            im.recoveredFrom.clear();
            im.lastOutcome = "loaded " + loaded->path + ": " + loadedSummary( *loaded );
        }
        if( !loaded->journalSetAside.empty() ) {
            say( TranscriptEntry::Kind::Status,
                 "-- a journal another session left beside it was set aside as "
                 + loaded->journalSetAside );
        }

        /*
         * UI.md section 8: undo does not cross a load. Every entry's
         * inverse names the old world's clauses, and the generations start
         * afresh, so the stack goes -- and the undo bookkeeping's clock
         * with it, or the new world's lower generations would look like
         * nothing happening.
         */
        m_undo.entries.clear();
        m_undo.capture = UndoCapture();
        m_undo.knownGeneration = loaded->generation;

        /* The Source panel showed the old world's text; see loadLosses(). */
        if( m_sourceShows == SourceShows::Definition ) {
            m_definition = SourceDefinition();
            m_sourceShows = SourceShows::Nothing;
        }

        say( TranscriptEntry::Kind::Status, "-- " + im.lastOutcome );
        m_message = im.lastOutcome;

        if( loaded->startup != us::kNoQuery && buffer ) {
            /*
             * G4.10. The startup goal runs "exactly as if typed at the
             * prompt" (Loaded), so it is shown as if typed -- an input line,
             * re-runnable with F5 like any other -- and its query becomes
             * the live one: its solutions, output and end land under it,
             * and a goal that fails says so there, under a load that has
             * happened either way.
             */
            TranscriptState& t = buffer->transcript;
            TranscriptEntry echo;
            echo.kind = TranscriptEntry::Kind::Input;
            echo.text = std::string( kTranscriptPrompt ) + loaded->startupGoal;
            echo.source = loaded->startupGoal;
            echo.query = loaded->startup;
            t.entries.push_back( echo );
            t.finished = false;
            t.produced = 0;
        }
        if( loaded->startup != us::kNoQuery ) {
            const us::QueryId previous = beginQuery( loaded->startup );
            if( previous != us::kNoQuery ) {
                /* Retained for the panels; owed a release, as a solve's is. */
                CommandRequest release;
                release.kind = "release";
                release.handle = (std::uint64_t) previous;
                m_outbox.push_back( release );
            }
        }
        return true;
    }

    if( const us::Failed* failed = std::get_if<us::Failed>( &event.body ) ) {
        const std::map<us::RequestId, ImageRequest>::iterator it =
            im.pending.find( failed->req );
        if( it == im.pending.end() ) {
            return false;
        }
        const ImageRequest request = it->second;
        im.pending.erase( it );
        im.lastFailed = true;
        im.lastOutcome = request.kind + " " + request.path + " failed: "
                       + failed->reason;
        if( request.kind == "load" ) {
            /* The core put the old world back (IMAGE-FORMAT.md section 7). */
            im.lastOutcome += " -- this world is as it was";
        }
        if( request.kind == "journal" ) {
            /* A journal not recovered is left as it was; the start goes on. */
            im.lastOutcome += " -- it is left as it was, and this session keeps no journal";
        }
        if( request.kind == "load" && request.path == im.startLoading ) {
            /* `unify-lens new.ufyimg`: a world to be saved there, not one
             * that was. F2 offers it. */
            im.path = request.path;
            im.pathLoaded = false;
            im.pathNew = true;
            im.lastOutcome += "; F2 saves this world there";
        }
        if( request.kind == "load" ) {
            im.startLoading.clear();
        }
        say( TranscriptEntry::Kind::Diagnostic, "-- " + im.lastOutcome );
        m_message = im.lastOutcome;
        if( request.kind == "journal" ) {
            loadStartImage();
        }
        return true;
    }

    if( const us::Defined* defined = std::get_if<us::Defined>( &event.body ) ) {
        const std::map<us::RequestId, ImageRequest>::iterator it =
            im.pending.find( defined->req );
        if( it == im.pending.end() || it->second.kind != "insert" ) {
            return false;
        }
        const ImageRequest request = it->second;
        im.pending.erase( it );
        im.insertPath = request.path;

        std::ostringstream os;
        if( defined->errorCount > 0 ) {
            /*
             * All or nothing (G4.7): the diagnostics arrived on their own,
             * and this says the part a reader would otherwise have to
             * know -- that nothing of the file is in the world.
             */
            os << request.path << " not inserted: " << defined->errorCount
               << ( defined->errorCount == 1 ? " error" : " errors" )
               << "; the world is unchanged";
            im.lastFailed = true;
        } else {
            const std::string summary = definedSummary( *defined );
            os << "inserted " << request.path << ": "
               << ( summary.empty() ? std::string( "nothing defined" ) : summary );
            im.lastFailed = false;
        }
        im.lastOutcome = os.str();
        say( TranscriptEntry::Kind::Status, "-- " + im.lastOutcome );
        m_message = im.lastOutcome;
        return true;
    }

    return false;
}


std::string Model::sessionStatus() const
{
    const Buffer* buffer = transcript();

    std::ostringstream os;
    os << "gen 0 \xc2\xb7 ";

    if( m_degraded ) {
        /* G7.3: before anything else, since nothing else can be trusted. */
        os << "degraded \xc2\xb7 " << m_caps.location << " unreachable, reconnecting";
        return os.str();
    }

    if( m_debug.halted && !m_debug.finished ) {
        /* G6: a query waiting at a halt is not running, whatever it is. */
        os << "halted \xc2\xb7 query " << m_debug.query;
    } else if( traceWaiting( m_debug ) ) {
        os << "tracing \xc2\xb7 waiting to be read";
    } else if( buffer && !buffer->transcript.finished ) {
        /* E11: a query whose answers have outrun what was asked for is
         * stopped until asked, not running. */
        os << ( m_results.more ? "waiting \xc2\xb7 " : "running \xc2\xb7 " )
           << buffer->transcript.produced << " so far";
    } else {
        os << "idle";
    }

    /*
     * G2.7: say "buffered" for a core without real demand, rather than
     * implying flow control that does not exist. The core reports this
     * itself through describe(); this engine's core has said `demand`
     * since engine item E11 landed, and nobody edited this line for it.
     */
    os << " \xc2\xb7 " << ( m_caps.realDemand ? "demand" : "buffered" );
    if( !m_caps.realCancel ) {
        os << " \xc2\xb7 cancel detaches only";
    }
    os << " \xc2\xb7 " << ( m_caps.coreName.empty() ? "no session"
                                              : m_caps.location );
    return os.str();
}


Rect Model::innerRectOf( TileId tile ) const
{
    const Solution solution = solve( m_layout, tileArea() );
    const Placement* placement = solution.find( tile );
    if( !placement || placement->stub ) {
        return Rect();
    }
    /* One cell of border on every side. */
    return Rect( placement->rect.x + 1, placement->rect.y + 1,
                 placement->rect.w - 2, placement->rect.h - 2 );
}


ScrollView Model::observeFocusedScroll( bool& out_valid ) const
{
    out_valid = false;
    ScrollView view;

    /*
     * While a drop-down is open it has the keyboard, so it is what "the
     * focused panel" means to anyone watching the cursor -- the tile under
     * it is not receiving keys and its viewport is not moving.
     */
    if( menuOpen() ) {
        const Rect box = menuDropdownRect();
        view.cursorLine = m_menu.selected;
        view.topLine = m_menu.top;
        view.viewportRows = box.h - 2;
        view.totalLines = (int) menuItems( m_menu.heading ).size();
        out_valid = view.totalLines > 0 && view.viewportRows > 0;
        return view;
    }

    const Buffer* buffer = focusedBuffer();
    if( !buffer ) {
        return view;
    }

    const Rect inner = innerRectOf( m_layout.focused() );
    if( inner.w <= 0 || inner.h <= 0 ) {
        return view;
    }

    switch( buffer->kind ) {
    case PanelKind::Help: {
        const HelpTopic* topic =
            m_helpBook ? m_helpBook->topic( buffer->help.topicId ) : NULL;
        if( !topic ) { return view; }

        /* Rendered rows, matching followCursor() and the renderer. If these
         * three disagreed the tests would assert something the user never
         * sees, which is worse than not testing at all. */
        const WrapMap map = wrapMap( topic->lines, inner.w );
        view.cursorLine =
            ( buffer->help.cursor >= 0
              && buffer->help.cursor < (int) map.rowOfLine.size() )
                ? map.rowOfLine[ (std::size_t) buffer->help.cursor ] : 0;
        view.topLine = buffer->help.top;
        view.viewportRows = inner.h;
        view.totalLines = map.totalRows;
        out_valid = true;
        return view;
    }
    case PanelKind::Palette: {
        if( !buffer->palette.prompt.empty() ) {
            break;   /* a question, not a list */
        }
        view.cursorLine = buffer->palette.selected;
        view.topLine = buffer->palette.top;
        /* One row is the prompt; the rest is the list. */
        view.viewportRows = inner.h - 1;
        view.totalLines = (int) paletteMatches().size();
        out_valid = true;
        return view;
    }
    case PanelKind::Transcript: {
        /*
         * Only while a past line is selected. At the prompt the transcript
         * is a log pinned to its newest line with the cursor in the input,
         * not a list with a line cursor, and reporting one would make the
         * invariants assert about a cursor nobody can see.
         */
        const TranscriptState& t = buffer->transcript;
        if( t.selected < 0 ) {
            break;
        }
        view.cursorLine = t.selected;
        view.topLine = t.top;
        view.viewportRows = transcriptHistoryRows( inner.h );
        view.totalLines = (int) t.entries.size();
        out_valid = view.viewportRows > 0;
        return view;
    }
    case PanelKind::Solutions:
        if( m_results.solutions.empty() ) { break; }
        view.cursorLine = m_results.selected;
        view.topLine = m_results.top;
        view.viewportRows = solutionsListRows( inner.h );
        view.totalLines = (int) m_results.solutions.size();
        out_valid = view.viewportRows > 0;
        return view;
    case PanelKind::Inspector: {
        const int total = (int) inspectorRows().size();
        if( total == 0 ) { break; }
        view.cursorLine = m_inspector.cursor;
        view.topLine = m_inspector.top;
        view.viewportRows = inner.h;
        view.totalLines = total;
        out_valid = true;
        return view;
    }
    case PanelKind::Diagnostics:
        if( m_diagnostics.items.empty() ) { break; }
        view.cursorLine = m_diagnostics.selected;
        view.topLine = m_diagnostics.top;
        view.viewportRows = inner.h;
        view.totalLines = (int) m_diagnostics.items.size();
        out_valid = true;
        return view;
    case PanelKind::Catalogue: {
        const int total = (int) catalogueRows().size();
        if( total == 0 ) { break; }
        view.cursorLine = m_catalogue.selected;
        view.topLine = m_catalogue.top;
        view.viewportRows = catalogueListRows( inner.h, m_catalogue );
        view.totalLines = total;
        out_valid = view.viewportRows > 0;
        return view;
    }
    case PanelKind::Source:
        if( m_sourceShows != SourceShows::Definition || !m_definition.set ) {
            break;
        }
        view.cursorLine = (int) m_definition.editor.pointLine();
        view.topLine = m_definition.top;
        view.viewportRows = sourceTextRows( inner.h );
        view.totalLines = (int) m_definition.editor.lineCount();
        out_valid = view.viewportRows > 0;
        return view;
    case PanelKind::Trace: {
        const int total = (int) traceRows( m_debug ).size();
        if( total == 0 ) { break; }
        view.cursorLine = m_debug.cursor;
        view.topLine = m_debug.top;
        view.viewportRows = inner.h;
        view.totalLines = total;
        out_valid = true;
        return view;
    }
    case PanelKind::Image:      /* neither scrolls: each fits what it shows */
    case PanelKind::Confirm:
    case PanelKind::Placeholder:
        break;
    }
    return view;
}


Split Model::splitDirectionForNewPanel() const
{
    const Solution solution = solve( m_layout, tileArea() );
    const Placement* focused = solution.find( m_layout.focused() );
    if( !focused ) {
        return Split::Columns;
    }

    /*
     * Chosen for READABILITY, not for fitting.
     *
     * The obvious rule -- split into columns whenever both halves clear the
     * solver's 20-column minimum -- produces panels that are legal and
     * unreadable: help beside a 84-column Source gives 51 columns, and the
     * help text is written for about 70. So a column split has to leave the
     * new panel genuinely wide enough for prose; otherwise a row split gives
     * it the full width and takes the height instead, which for text is the
     * better trade every time.
     */
    static const int kComfortableTextWidth = 60;
    const int wouldGet = (int) ( focused->rect.w * 0.62 );
    if( wouldGet >= kComfortableTextWidth ) {
        return Split::Columns;
    }
    return Split::Rows;
}


TileId Model::largestTile() const
{
    const Solution solution = solve( m_layout, tileArea() );

    TileId best = m_layout.focused();
    int bestArea = -1;
    for( std::size_t i = 0; i < solution.placements.size(); ++i ) {
        const Placement& placement = solution.placements[i];
        if( placement.stub ) {
            continue;
        }
        const int area = placement.rect.area();
        if( area > bestArea ) {
            bestArea = area;
            best = placement.tile;
        }
    }
    return best;
}


bool Model::returnBorrowedTile()
{
    if( kNoTile == m_borrowedTile || kNoBuffer == m_displacedBuffer ) {
        return false;
    }
    if( m_layout.focused() != m_borrowedTile ) {
        return false;
    }

    m_layout.setBuffer( m_borrowedTile, m_displacedBuffer );
    m_borrowedTile = kNoTile;
    m_displacedBuffer = kNoBuffer;
    return true;
}


void Model::openHelp( const std::string& topicId, bool takeLargestTile )
{
    if( kNoBuffer == m_helpBuffer ) {
        m_helpBuffer = addBuffer( "Help", {}, PanelKind::Help );
    }

    Buffer* help = buffer( m_helpBuffer );
    if( help ) {
        if( !help->help.topicId.empty() && help->help.topicId != topicId ) {
            help->help.history.push_back( help->help.topicId );
        }
        help->help.topicId = topicId;
        help->help.cursor = 0;
        help->help.top = 0;
    }

    /* Reuse the tile already showing help, if there is one. */
    const std::vector<TileId> tiles = m_layout.tiles();
    for( std::size_t i = 0; i < tiles.size(); ++i ) {
        if( m_layout.bufferOf( tiles[i] ) == m_helpBuffer ) {
            m_layout.focus( tiles[i] );
            return;
        }
    }

    /*
     * Beside the work rather than over it -- the whole argument for tiling
     * (UI.md section 5.3) -- but BIG. Help that arrives as a sliver is help
     * nobody reads, and the first person to run lens said so.
     *
     * Two decisions make it big and keep it predictable. It splits the
     * LARGEST tile rather than whichever happened to have focus, so opening
     * help from a narrow catalogue does not produce a narrow help; and it
     * takes the larger share of it, so it lands about the size of the main
     * working area rather than half of something small.
     */
    const TileId host = largestTile();

    if( takeLargestTile ) {
        /*
         * Borrow it outright. The welcome page is the main thing on screen
         * when it is on screen, so it gets the main area rather than a share
         * of it -- and C-x 0 hands the tile back (returnBorrowedTile).
         */
        m_displacedBuffer = m_layout.bufferOf( host );
        m_borrowedTile = host;
        m_layout.setBuffer( host, m_helpBuffer );
        m_layout.focus( host );
        return;
    }

    m_layout.focus( host );
    m_layout.splitFocused( splitDirectionForNewPanel(), m_helpBuffer, 0.38 );
}


void Model::openMenu()
{
    /*
     * Borland's F10: the bar takes the keyboard with the first heading lit
     * and nothing dropped down yet. Always the FIRST heading rather than the
     * last one used, so F10 Enter means the same thing every time and can
     * be learnt with the fingers.
     */
    m_menu = MenuBarState();
    m_menu.mode = MenuBarState::Mode::Bar;
}


void Model::openMenuHeading( int heading )
{
    const int count = (int) menuHeadings().size();
    if( heading < 0 || heading >= count ) {
        return;
    }
    m_menu.mode = MenuBarState::Mode::Open;
    m_menu.heading = heading;
    m_menu.selected = 0;
    m_menu.top = 0;
}


void Model::closeMenu()
{
    m_menu = MenuBarState();
}


std::vector<const Command*> Model::menuItems( int heading ) const
{
    std::vector<const Command*> items;

    const std::vector<std::string> categories = menuCategories();
    if( heading < 0 || heading >= (int) categories.size() ) {
        return items;
    }

    const std::vector<Command>& all = m_commands.all();
    for( std::size_t i = 0; i < all.size(); ++i ) {
        if( all[i].inMenu()
            && all[i].category() == categories[ (std::size_t) heading ] ) {
            items.push_back( &all[i] );
        }
    }
    return items;
}


Rect Model::menuDropdownRect() const
{
    if( !menuOpen() ) {
        return Rect();
    }

    const std::vector<MenuHeading> headings = menuHeadings();
    const std::vector<const Command*> items = menuItems( m_menu.heading );

    /*
     * Wide enough for the widest "Title   Key" line plus a column of
     * padding either side, and never narrower than the heading it hangs
     * from, so the box does not look like it belongs to something else.
     */
    int content = displayWidth( headings[ (std::size_t) m_menu.heading ].name );
    if( items.empty() ) {
        content = std::max( content, displayWidth( kMenuEmptyText ) );
    }
    for( std::size_t i = 0; i < items.size(); ++i ) {
        int width = displayWidth( items[i]->title() );
        const KeySeq binding = m_keymap.bindingFor( items[i]->id() );
        if( !binding.empty() ) {
            width += kMenuKeyGap + displayWidth( toString( binding ) );
        }
        content = std::max( content, width );
    }

    int w = content + 2 /* padding */ + 2 /* border */;
    if( w > m_width ) { w = m_width; }

    /* Never taller than the tile area: it may cover tiles, never the
     * status or hint line, which have to stay truthful while it is open. */
    const Rect area = tileArea();
    int h = ( items.empty() ? 1 : (int) items.size() ) + 2;
    if( h > area.h ) { h = area.h; }

    /* The border sits one column left of the heading's first letter, so
     * the item text lines up under the heading text. */
    int x = menuHeadingColumn( (std::size_t) m_menu.heading ) - 1;
    if( x + w > m_width ) { x = m_width - w; }
    if( x < 0 ) { x = 0; }

    return Rect( x, area.y, w, h );
}


void Model::openPalette()
{
    if( paletteActive() ) {
        return;
    }

    if( kNoBuffer == m_paletteBuffer ) {
        m_paletteBuffer = addBuffer( "M-x", {}, PanelKind::Palette );
    }
    Buffer* palette = buffer( m_paletteBuffer );
    if( palette ) {
        palette->palette.input.clear();
        palette->palette.selected = 0;
        palette->palette.top = 0;
        palette->palette.prompt.clear();
        palette->title = "M-x";
    }
    m_promptAccept = PromptAccept();

    /*
     * A tile, not an overlay. It goes below the focused tile so the work
     * stays visible above it, and at a small geometry the solver folds
     * something else rather than clipping the dialog -- which is why UI.md
     * makes dialogs tiles in the first place.
     */
    m_paletteTile =
        m_layout.splitFocused( splitDirectionForNewPanel(), m_paletteBuffer, 0.5 );
}


void Model::openPrompt( const std::string& label, const std::string& initial,
                        PromptAccept accept )
{
    closePalette();
    openPalette();

    Buffer* palette = buffer( m_paletteBuffer );
    if( !palette ) {
        return;
    }
    palette->palette.prompt = label;
    palette->palette.input = initial;
    /* The tile is titled with the question, minus its colon. */
    std::string title = label;
    while( !title.empty()
           && ( title.back() == ' ' || title.back() == ':' ) ) {
        title.pop_back();
    }
    palette->title = title;
    m_promptAccept = accept;
}


bool Model::promptActive() const
{
    if( !paletteActive() ) {
        return false;
    }
    const Buffer* palette = buffer( m_paletteBuffer );
    return palette && !palette->palette.prompt.empty();
}


/**
 * Enter at a prompt: close it FIRST, then hand over the text -- for the
 * reason foldPalette closes before running a command: whatever the handler
 * does to the layout must happen to the tile the user was looking at, not
 * to the prompt's own.
 */
std::vector<CommandRequest> acceptPrompt( Model& model )
{
    const Buffer* palette = model.buffer( model.m_paletteBuffer );
    const std::string text = palette ? palette->palette.input : std::string();
    const PromptAccept accept = model.m_promptAccept;

    model.closePalette();
    model.m_promptAccept = PromptAccept();

    if( !accept ) {
        return std::vector<CommandRequest>();
    }
    return accept( model, text );
}


void Model::closePalette()
{
    if( !paletteActive() ) {
        return;
    }
    if( m_layout.focus( m_paletteTile ) ) {
        m_layout.closeFocused();
    }
    m_paletteTile = kNoTile;
}


std::vector<const Command*> Model::paletteMatches() const
{
    std::vector<const Command*> matches;

    const Buffer* palette = buffer( m_paletteBuffer );
    std::string needle = palette ? palette->palette.input : std::string();
    for( std::size_t i = 0; i < needle.size(); ++i ) {
        needle[i] = (char) std::tolower( (unsigned char) needle[i] );
    }

    const std::vector<Command>& all = m_commands.all();
    for( std::size_t i = 0; i < all.size(); ++i ) {
        if( needle.empty() ) {
            matches.push_back( &all[i] );
            continue;
        }

        std::string haystack = all[i].id() + " " + all[i].title();
        for( std::size_t k = 0; k < haystack.size(); ++k ) {
            haystack[k] = (char) std::tolower( (unsigned char) haystack[k] );
        }
        if( haystack.find( needle ) != std::string::npos ) {
            matches.push_back( &all[i] );
        }
    }
    return matches;
}


namespace {

/** Defined below; used by every panel's key handler. */
void followCursor( Model& model, Buffer& buffer );


bool isCancel( const Key& key )
{
    /* UI.md section 4: Esc cancels the innermost thing, C-g aborts. */
    return key.code == Key::Code::Escape
        || ( key.code == Key::Code::Char && key.ctrl && key.ch == U'g' );
}


/**
 * The minibuffer while it is asking a question. One line of text and three
 * keys that mean something: Enter accepts, Esc and C-g cancel, C-u clears --
 * the last because a prompt usually opens with a suggestion in it, and
 * backspacing over a suggestion one character at a time is how people learn
 * to dread a default.
 */
std::vector<CommandRequest> foldPrompt( Model& model, Buffer& palette,
                                        const Key& key )
{
    std::string& input = palette.palette.input;

    if( isCancel( key ) ) {
        model.closePalette();
        return std::vector<CommandRequest>();
    }
    if( key.code == Key::Code::Enter ) {
        return acceptPrompt( model );
    }
    if( key.code == Key::Code::Char && key.ctrl && key.ch == U'u' ) {
        input.clear();
        return std::vector<CommandRequest>();
    }
    if( key.code == Key::Code::Backspace ) {
        /* A whole character, accents and all -- see foldTranscript. */
        if( !input.empty() ) {
            input.erase( previousCluster( input, input.size() ) );
        }
        return std::vector<CommandRequest>();
    }
    if( key.code == Key::Code::Char && !key.ctrl && !key.alt && key.ch >= 0x20 ) {
        input += encodeUtf8( key.ch );
    }
    return std::vector<CommandRequest>();
}


/**
 * The palette's keys. Modal on purpose: while a minibuffer is open, almost
 * every key is input, and a global binding firing out from under someone who
 * is typing a command name is the classic minibuffer bug.
 */
std::vector<CommandRequest> foldPalette( Model& model, Buffer& palette,
                                         const Key& key )
{
    std::vector<CommandRequest> requests;

    if( !palette.palette.prompt.empty() ) {
        return foldPrompt( model, palette, key );
    }

    const std::vector<const Command*> matches = model.paletteMatches();

    if( isCancel( key ) ) {
        model.closePalette();
        return requests;
    }

    if( key.code == Key::Code::Enter ) {
        const Command* chosen = NULL;
        if( palette.palette.selected >= 0
            && palette.palette.selected < (int) matches.size() ) {
            chosen = matches[ (std::size_t) palette.palette.selected ];
        }

        /*
         * Closed BEFORE the command runs. A command that changes the layout
         * -- and most of them do -- would otherwise be operating with the
         * palette's own tile focused, and would split or close that instead
         * of the tile the user was looking at.
         */
        model.closePalette();

        if( chosen ) {
            if( !chosen->enabled( model ) ) {
                model.setMessage( chosen->title() + " is not available here" );
                return requests;
            }
            return chosen->run( model );
        }
        model.setMessage( "no command matches" );
        return requests;
    }

    if( key.code == Key::Code::Up ) {
        if( palette.palette.selected > 0 ) { --palette.palette.selected; }
        followCursor( model, palette );
        return requests;
    }
    if( key.code == Key::Code::Down ) {
        if( palette.palette.selected + 1 < (int) matches.size() ) {
            ++palette.palette.selected;
        }
        followCursor( model, palette );
        return requests;
    }

    if( key.code == Key::Code::Backspace ) {
        if( !palette.palette.input.empty() ) {
            palette.palette.input.resize( palette.palette.input.size() - 1 );
            palette.palette.selected = 0;
            palette.palette.top = 0;
        }
        return requests;
    }

    if( key.code == Key::Code::Tab ) {
        /* Complete to the longest common prefix of the matching ids. */
        if( !matches.empty() ) {
            std::string prefix = matches[0]->id();
            for( std::size_t i = 1; i < matches.size(); ++i ) {
                const std::string& other = matches[i]->id();
                std::size_t k = 0;
                while( k < prefix.size() && k < other.size()
                       && prefix[k] == other[k] ) {
                    ++k;
                }
                prefix.resize( k );
            }
            if( prefix.size() > palette.palette.input.size() ) {
                palette.palette.input = prefix;
                palette.palette.selected = 0;
                palette.palette.top = 0;
            }
        }
        return requests;
    }

    if( key.code == Key::Code::Char && !key.ctrl && !key.alt && key.ch >= 0x20 ) {
        palette.palette.input += encodeUtf8( key.ch );
        palette.palette.selected = 0;
        palette.palette.top = 0;
        return requests;
    }

    return requests;
}


/**
 * Bring the focused panel's viewport back onto its cursor.
 *
 * Called after every key that moves a selection. `top` is model state, not
 * a number the renderer invents, precisely so this can be MINIMAL: it needs
 * to know where the view was in order to decide whether it has to move at
 * all. See scroll.hpp for what happens when it cannot.
 */
void followCursor( Model& model, Buffer& buffer )
{
    const Rect inner = model.innerRectOf( model.layout().focused() );
    if( inner.w <= 0 || inner.h <= 0 ) {
        return;
    }

    switch( buffer.kind ) {
    case PanelKind::Help: {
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
        return;
    }
    case PanelKind::Palette:
        /* One row is the prompt; the rest is the list. */
        buffer.palette.top = ensureVisible( buffer.palette.selected,
                                            (int) model.paletteMatches().size(),
                                            inner.h - 1, buffer.palette.top );
        return;
    case PanelKind::Transcript: {
        TranscriptState& t = buffer.transcript;
        if( t.selected < 0 ) {
            return;
        }
        t.top = ensureVisible( t.selected, (int) t.entries.size(),
                               transcriptHistoryRows( inner.h ), t.top );
        return;
    }
    case PanelKind::Solutions: {
        ResultsState& r = model.results();
        r.top = ensureVisible( r.selected, (int) r.solutions.size(),
                               solutionsListRows( inner.h ), r.top );
        return;
    }
    case PanelKind::Inspector: {
        InspectorState& in = model.inspector();
        const int total = (int) model.inspectorRows().size();
        /* Rows close under the cursor (Left on a parent); keep it on one. */
        if( in.cursor >= total ) { in.cursor = total > 0 ? total - 1 : 0; }
        in.top = ensureVisible( in.cursor, total, inner.h, in.top );
        return;
    }
    case PanelKind::Diagnostics: {
        DiagnosticsState& d = model.diagnostics();
        d.top = ensureVisible( d.selected, (int) d.items.size(), inner.h, d.top );
        return;
    }
    case PanelKind::Catalogue: {
        CatalogueState& c = model.catalogue();
        const int total = (int) model.catalogueRows().size();
        if( c.selected >= total ) { c.selected = total > 0 ? total - 1 : 0; }
        c.top = ensureVisible( c.selected, total, catalogueListRows( inner.h, c ),
                               c.top );
        return;
    }
    case PanelKind::Source: {
        SourceDefinition& d = model.sourceDefinition();
        d.top = ensureVisible( (int) d.editor.pointLine(), (int) d.editor.lineCount(),
                               sourceTextRows( inner.h ), d.top );
        return;
    }
    case PanelKind::Trace: {
        DebugState& d = model.debugger();
        const int total = (int) traceRows( d ).size();
        if( d.cursor >= total ) { d.cursor = total > 0 ? total - 1 : 0; }
        d.top = ensureVisible( d.cursor, total, inner.h, d.top );
        return;
    }
    case PanelKind::Image:
    case PanelKind::Confirm:
    case PanelKind::Placeholder:
        return;
    }
}


/** Keep the open drop-down's selection inside its visible rows. */
void followMenu( Model& model )
{
    if( !model.menuOpen() ) {
        return;
    }
    MenuBarState& menu = model.menuBar();
    const Rect box = model.menuDropdownRect();
    const int count = (int) model.menuItems( menu.heading ).size();
    menu.top = ensureVisible( menu.selected, count, box.h - 2, menu.top );
}


/**
 * The menu bar's keys. Modal while the bar has the keyboard, exactly like
 * the palette: nothing else sees a key until it closes.
 *
 * The keys are Borland's. On the bar, Left/Right choose a heading and
 * Enter or Down drops it; in a drop-down, Up/Down choose an item (wrapping,
 * since the list is short and the top and bottom are one key apart either
 * way), Left/Right move to the neighbouring drop-down, Enter runs. Esc steps
 * back one level; C-g and the menu key itself close everything.
 */
std::vector<CommandRequest> foldMenu( Model& model, const Key& key )
{
    std::vector<CommandRequest> requests;
    MenuBarState& menu = model.menuBar();
    const int headingCount = (int) menuHeadings().size();

    /*
     * The bindings that open the menu still work inside it, read from the
     * live keymap so a rebinding in the config is honoured here too. The
     * key that opens the bar closes it -- a menu key that only opened would
     * make the menu a trap for anyone who pressed it by accident -- and
     * M-<letter> jumps straight to that heading from anywhere in the menu.
     */
    KeySeq single;
    single.push_back( key );
    const std::string bound = model.keymap().lookup( single );
    if( bound == "menu.open"
        || ( key.code == Key::Code::Char && key.ctrl && key.ch == U'g' ) ) {
        model.closeMenu();
        return requests;
    }
    if( bound.compare( 0, 5, "menu." ) == 0 ) {
        const Command* command = model.commands().find( bound );
        if( command ) {
            return command->run( model );
        }
    }

    if( key.code == Key::Code::Escape ) {
        if( model.menuOpen() ) {
            menu.mode = MenuBarState::Mode::Bar;   /* back to the bar */
        } else {
            model.closeMenu();
        }
        return requests;
    }

    if( key.code == Key::Code::Left || key.code == Key::Code::Right ) {
        const int step = ( key.code == Key::Code::Left ) ? -1 : 1;
        const int next = ( menu.heading + step + headingCount ) % headingCount;
        if( model.menuOpen() ) {
            /* Moving sideways keeps the drop-down open, on the neighbour. */
            model.openMenuHeading( next );
        } else {
            menu.heading = next;
        }
        return requests;
    }

    if( !model.menuOpen() ) {
        if( key.code == Key::Code::Enter || key.code == Key::Code::Down ) {
            model.openMenuHeading( menu.heading );
            return requests;
        }

        /*
         * On the bar, the underlined letter alone opens its heading, as in
         * the IDEs this borrows from. Only on the bar: inside a drop-down a
         * letter has no meaning yet, and guessing one would be worse than
         * doing nothing.
         */
        if( key.code == Key::Code::Char && !key.ctrl && !key.alt
            && key.ch < 0x80 ) {
            const std::vector<MenuHeading> headings = menuHeadings();
            const char wanted = (char) std::tolower( (int) key.ch );
            for( std::size_t i = 0; i < headings.size(); ++i ) {
                const int at = menuMnemonic( headings[i], model.keymap() );
                if( at >= 0
                    && (char) std::tolower(
                           (unsigned char) headings[i].name[ (std::size_t) at ] )
                           == wanted ) {
                    model.openMenuHeading( (int) i );
                    return requests;
                }
            }
        }
        return requests;
    }

    /* A drop-down is open. */
    const std::vector<const Command*> items = model.menuItems( menu.heading );
    const int count = (int) items.size();

    if( key.code == Key::Code::Down || key.code == Key::Code::Up ) {
        if( count > 0 ) {
            const int step = ( key.code == Key::Code::Up ) ? -1 : 1;
            menu.selected = ( menu.selected + step + count ) % count;
        }
        followMenu( model );
        return requests;
    }
    if( key.code == Key::Code::Home || key.code == Key::Code::PageUp ) {
        menu.selected = 0;
        followMenu( model );
        return requests;
    }
    if( key.code == Key::Code::End || key.code == Key::Code::PageDown ) {
        menu.selected = count > 0 ? count - 1 : 0;
        followMenu( model );
        return requests;
    }

    if( key.code == Key::Code::Enter ) {
        if( menu.selected < 0 || menu.selected >= count ) {
            model.setMessage( "nothing here yet" );
            return requests;
        }
        const Command* chosen = items[ (std::size_t) menu.selected ];

        /* Closed before the command runs, for the same reason the palette
         * is: a command that opens a dialog or a menu of its own must find
         * the keyboard free, not still held by this one. */
        model.closeMenu();

        if( !chosen->enabled( model ) ) {
            model.setMessage( chosen->title() + " is not available here" );
            return requests;
        }
        return chosen->run( model );
    }

    return requests;
}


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

/** The Input entry before `from`, or -1. */
int previousInput( const TranscriptState& t, int from )
{
    for( int i = from - 1; i >= 0; --i ) {
        if( t.entries[ (std::size_t) i ].kind == TranscriptEntry::Kind::Input ) {
            return i;
        }
    }
    return -1;
}


/** The Input entry after `from`, or -1 -- which is the prompt. */
int nextInput( const TranscriptState& t, int from )
{
    for( int i = from + 1; i < (int) t.entries.size(); ++i ) {
        if( t.entries[ (std::size_t) i ].kind == TranscriptEntry::Kind::Input ) {
            return i;
        }
    }
    return -1;
}


/** Where the view sits when it is pinned to the newest line. */
int pinnedTop( const TranscriptState& t, int rows )
{
    const int top = (int) t.entries.size() - rows;
    return top > 0 ? top : 0;
}

/**
 * The transcript's keys.
 *
 * Most keys in a transcript are text, so this runs for anything the global
 * keymap did not claim -- which is why the shell binds chords and function
 * keys and leaves the alphabet alone.
 */
std::vector<CommandRequest> foldTranscript( Model& model, Buffer& buffer,
                                            const Key& key )
{
    std::vector<CommandRequest> requests;
    TranscriptState& t = buffer.transcript;

    /*
     * G2.5: the cursor over past input. PageUp and PageDown rather than the
     * arrows, because Up and Down already walk the history into the prompt
     * -- which is the other way to get an old line back, for when you want
     * to edit it first.
     */
    if( key.code == Key::Code::PageUp && !key.ctrl && !key.alt ) {
        const int from = t.selected >= 0 ? t.selected
                                         : (int) t.entries.size();
        const int found = previousInput( t, from );
        if( found < 0 ) {
            model.setMessage( t.selected < 0 ? "no earlier input to re-run"
                                             : "this is the oldest input" );
            return requests;
        }
        if( t.selected < 0 ) {
            /* Start from where the eye already is: the pinned bottom. */
            t.top = pinnedTop( t, transcriptHistoryRows(
                model.innerRectOf( model.layout().focused() ).h ) );
        }
        t.selected = found;
        return requests;
    }
    if( key.code == Key::Code::PageDown && !key.ctrl && !key.alt ) {
        if( t.selected >= 0 ) {
            t.selected = nextInput( t, t.selected );
        }
        return requests;
    }
    if( t.selected >= 0 ) {
        if( key.code == Key::Code::Escape ) {
            t.selected = -1;
            return requests;
        }
        /* Anything else is aimed at the prompt: go back there, then do it. */
        t.selected = -1;
    }

    if( key.code == Key::Code::Enter ) {
        const std::string line = t.input;
        if( line.find_first_not_of( " \t" ) == std::string::npos ) {
            t.input.clear();
            t.cursor = 0;
            return requests;
        }

        return submitTranscriptLine( model, buffer, line );
    }

    if( key.code == Key::Code::Backspace ) {
        if( t.cursor > 0 ) {
            /* Back over a whole character, not a byte or a codepoint:
             * half a multi-byte character is invalid UTF-8, and a letter
             * without its accent is a different letter (G3.6). */
            const std::size_t at = previousCluster( t.input, t.cursor );
            t.input.erase( at, t.cursor - at );
            t.cursor = at;
        }
        return requests;
    }

    if( key.code == Key::Code::Delete ) {
        if( t.cursor < t.input.size() ) {
            t.input.erase( t.cursor, nextCluster( t.input, t.cursor ) - t.cursor );
        }
        return requests;
    }

    if( key.code == Key::Code::Left ) {
        t.cursor = previousCluster( t.input, t.cursor );
        return requests;
    }
    if( key.code == Key::Code::Right ) {
        t.cursor = nextCluster( t.input, t.cursor );
        return requests;
    }
    if( key.code == Key::Code::Home ) { t.cursor = 0; return requests; }
    if( key.code == Key::Code::End ) { t.cursor = t.input.size(); return requests; }

    if( key.code == Key::Code::Up ) {
        if( t.historyIndex > 0 ) {
            --t.historyIndex;
            t.input = t.history[ t.historyIndex ];
            t.cursor = t.input.size();
        }
        return requests;
    }
    if( key.code == Key::Code::Down ) {
        if( t.historyIndex < t.history.size() ) {
            ++t.historyIndex;
            t.input = ( t.historyIndex < t.history.size() )
                          ? t.history[ t.historyIndex ]
                          : std::string();
            t.cursor = t.input.size();
        }
        return requests;
    }

    if( key.code == Key::Code::Char && !key.ctrl && !key.alt && key.ch >= 0x20 ) {
        const std::string encoded = encodeUtf8( key.ch );
        t.input.insert( t.cursor, encoded );
        t.cursor += encoded.size();
        return requests;
    }

    return requests;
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

} // namespace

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

namespace {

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

/**
 * G3.3 and G3.6: the Source panel's definition, edited in place.
 *
 * The keys only; the editing is EditBuffer's (editor.hpp), which the
 * property test holds to never losing text. Undo and redo are commands
 * (`edit.undo` on C-z, `edit.redo` on M-z) because the keymap sees them
 * first; everything else unbound reaches here.
 */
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
 * Tab in the Source editor (G3.6 part 3): complete the name before the
 * point from the catalogue and describe()'s builtins, or a `$name` from
 * its clause. One undo step; the candidates go to the message line.
 */
void completeInSource( Model& model )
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

    SourceDefinition& d = model.sourceDefinition();
    const Completion c = completeAt( d.editor.text(), d.editor.point(), predicates );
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


std::vector<CommandRequest> foldSource( Model& model, const Key& key )
{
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
        if( key.ctrl && !key.alt && key.ch == U'k' ) {
            e.killLine();
        } else if( key.ctrl && !key.alt && key.ch == U'y' ) {
            if( !e.yank() ) { model.setMessage( "nothing to yank: C-k kills a line first" ); }
        } else if( !key.ctrl && !key.alt && key.ch >= 0x20 ) {
            e.insert( encodeUtf8( key.ch ) );
        }
        break;
    default:
        break;
    }
    d.dirty = e.text() != d.baseline;
    return std::vector<CommandRequest>();
}

} // namespace

std::vector<CommandRequest> submitTranscriptLine( Model& model, Buffer& buffer,
                                                  const std::string& line,
                                                  bool traced )
{
    ( void ) model;   /* the transcript's own state is all this needs today */

    std::vector<CommandRequest> requests;
    TranscriptState& t = buffer.transcript;

    TranscriptEntry echo;
    echo.kind = TranscriptEntry::Kind::Input;
    echo.text = std::string( kTranscriptPrompt ) + line;
    echo.source = line;
    t.entries.push_back( echo );

    /* Duplicate consecutive entries are not worth remembering. */
    if( t.history.empty() || t.history.back() != line ) {
        t.history.push_back( line );
    }
    t.historyIndex = t.history.size();
    t.input.clear();
    t.cursor = 0;

    /*
     * One ingestion path, two shapes. A line ending in `;` or containing
     * `{` is a definition; anything else is a goal. That is a heuristic, and
     * it is the same one the existing REPL uses -- `define` and `solve` are
     * the same operation with different intent (SESSION-API section 2.1),
     * and getting it wrong costs a diagnostic rather than a wrong answer.
     */
    CommandRequest request;

    /*
     * `? goal;` is unify-run's query shorthand, and the history file is
     * shared with it (G2.8) -- so a line recalled from a unify-run session
     * has to mean here what it meant there. Without this it would end in
     * `;`, be taken for a definition, and fail to parse.
     */
    const std::string::size_type first = line.find_first_not_of( " \t" );
    if( first != std::string::npos && line[first] == '?' ) {
        std::string goal = line.substr( first + 1 );
        std::string::size_type last = goal.find_last_not_of( " \t" );
        if( last != std::string::npos && goal[last] == ';' ) {
            goal.erase( last );
        }
        request.kind = "solve";
        request.text = goal;
        request.index = traced ? 1 : 0;   /* G6: F9 -- with its steps reported */
        requests.push_back( request );
        t.finished = false;
        t.produced = 0;
        return requests;
    }

    const bool looksLikeDefinition =
        line.find( '{' ) != std::string::npos
        || ( !line.empty() && line[ line.size() - 1 ] == ';' );

    request.kind = looksLikeDefinition ? "define" : "solve";
    request.text = line;
    request.index = ( traced && !looksLikeDefinition ) ? 1 : 0;
    requests.push_back( request );

    if( !looksLikeDefinition ) {
        t.finished = false;
        t.produced = 0;
    }
    return requests;
}


namespace {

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


/** The insert policy one step along: replace, append, fail, round again. */
void stepInsertPolicy( Model& model, int step )
{
    static const int kOrder[] = { kPolicyReplace, kPolicyAppend, kPolicyFail };
    int at = 0;
    for( int i = 0; i < 3; ++i ) {
        if( kOrder[i] == model.image().policy ) { at = i; }
    }
    at = ( at + step + 3 ) % 3;
    model.image().policy = kOrder[at];
    model.setMessage( std::string( "insert will " )
                      + ( kOrder[at] == kPolicyReplace
                              ? "replace the predicates the file defines"
                          : kOrder[at] == kPolicyAppend
                              ? "append to the predicates the file defines"
                              : "refuse a file that defines an existing predicate" ) );
}


/**
 * The Image panel's own keys: one letter per action, named on its last
 * line, and Left/Right for the policy as the Source panel's selector has.
 * The same commands the menu and M-x run, so there is one path each.
 */
std::vector<CommandRequest> foldImagePanel( Model& model, const Key& key )
{
    if( key.code == Key::Code::Left )  { stepInsertPolicy( model, -1 ); return {}; }
    if( key.code == Key::Code::Right ) { stepInsertPolicy( model, +1 ); return {}; }
    if( key.code != Key::Code::Char || key.ctrl || key.alt ) {
        return std::vector<CommandRequest>();
    }
    switch( key.ch ) {
    case U's': return runCommand( model, "image.save" );
    case U'c': return runCommand( model, "image.compact" );
    case U'l': return runCommand( model, "image.load" );
    case U'i': return runCommand( model, "image.insert" );
    case U'g': return runCommand( model, "image.startup" );
    case U'p': return runCommand( model, "image.policy" );
    default:   break;
    }
    return std::vector<CommandRequest>();
}


/** A prompt's answer with the blanks round it gone; empty for none. */
std::string trimmed( const std::string& text )
{
    const std::string::size_type first = text.find_first_not_of( " \t" );
    if( first == std::string::npos ) {
        return std::string();
    }
    const std::string::size_type last = text.find_last_not_of( " \t" );
    return text.substr( first, last - first + 1 );
}

/** Where a save or load is offered first: where this world came from. */
std::string offeredImagePath( const Model& model )
{
    return model.image().path.empty() ? std::string( "world.ufyimg" )
                                      : model.image().path;
}


/**
 * The save prompt, for image.save and image.compact: the file, offered as
 * the one this world came from, and a `save` asking to compact or not
 * (`index` 1 or 0) with the startup goal.
 */
void promptSave( Model& m, bool compact )
{
    m.openPrompt( compact ? "Save compacted image to: " : "Save image to: ",
                  offeredImagePath( m ),
        [compact]( Model& model, const std::string& answer ) {
            std::vector<CommandRequest> requests;
            const std::string path = trimmed( answer );
            if( path.empty() ) {
                model.setMessage( "no file name given; nothing saved" );
                return requests;
            }
            CommandRequest request;
            request.kind = "save";
            request.path = path;
            request.text = model.image().startupGoal;
            request.index = compact ? 1 : 0;
            requests.push_back( request );
            model.setMessage( ( compact ? "saving compacted " : "saving " ) + path );
            return requests;
        } );
}

} // namespace


namespace {

// -- the Trace panel (gate G6) --------------------------------------------------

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

} // namespace


std::vector<CommandRequest> Model::foldInner( Model& model,
                                              const Event& event )
{
    std::vector<CommandRequest> requests;

    switch( event.kind ) {
    case Event::Kind::None:
        return requests;

    case Event::Kind::Resize:
        model.setGeometry( event.width, event.height );
        return requests;

    case Event::Kind::Key:
        break;
    }

    model.m_message.clear();

    /*
     * The palette is modal while it is open. Nothing else gets a look at the
     * key -- see foldPalette().
     */
    if( model.paletteActive() ) {
        Buffer* palette = model.buffer( model.m_paletteBuffer );
        if( palette ) {
            return foldPalette( model, *palette, event.key );
        }
    }
    if( model.menuActive() ) {
        return foldMenu( model, event.key );
    }

    /*
     * The load confirmation answers its own three keys while it has focus,
     * before any binding -- so `n` cannot be taken by something else, and
     * C-g declines rather than aborting a query behind the dialog's back.
     * Everything else falls through: F1 explains, C-x o leaves it open.
     */
    {
        const Buffer* focused = model.focusedBuffer();
        if( focused && focused->kind == PanelKind::Confirm
            && model.m_pending.empty() ) {
            const Key& key = event.key;
            const bool plain = key.code == Key::Code::Char && !key.ctrl && !key.alt;
            if( ( plain && ( key.ch == U'y' || key.ch == U'Y' ) )
                || key.code == Key::Code::Enter ) {
                return model.acceptConfirm();
            }
            if( ( plain && ( key.ch == U'n' || key.ch == U'N' ) ) || isCancel( key ) ) {
                return model.declineConfirm();
            }
        }
    }

    KeySeq attempt = model.m_pending;
    attempt.push_back( event.key );

    const std::string commandId = model.m_keymap.lookup( attempt );
    if( !commandId.empty() ) {
        model.m_pending.clear();

        const Command* command = model.m_commands.find( commandId );
        if( !command ) {
            /*
             * Bound to something nobody registered -- a typo in the config.
             * Said out loud, for the same reason the hint line says it: a
             * key that silently does nothing is indistinguishable from a
             * key that is broken.
             */
            model.setMessage( "no such command: " + commandId );
            return requests;
        }
        if( !command->enabled( model ) ) {
            model.setMessage( command->title() + " is not available here" );
            return requests;
        }
        return command->run( model );
    }

    if( model.m_keymap.isPrefix( attempt ) ) {
        /* An unfinished chord. Keep reading; the hint line shows what is held. */
        model.m_pending = attempt;
        return requests;
    }

    if( !model.m_pending.empty() ) {
        model.setMessage( toString( attempt ) + " is not bound" );
        model.m_pending.clear();
        return requests;
    }

    /*
     * Unbound, and no chord in progress: the focused panel gets it. This is
     * the general rule -- the shell binds what is global, and everything
     * else is the panel's input -- rather than a special case for help.
     */
    Buffer* focused = model.focusedBuffer();
    if( focused && focused->kind == PanelKind::Help ) {
        foldHelp( model, *focused, event.key );
        return requests;
    }
    if( focused && focused->kind == PanelKind::Transcript ) {
        return foldTranscript( model, *focused, event.key );
    }
    if( focused && focused->kind == PanelKind::Solutions ) {
        return foldSolutions( model, event.key );
    }
    if( focused && focused->kind == PanelKind::Inspector ) {
        return foldInspector( model, event.key );
    }
    if( focused && focused->kind == PanelKind::Diagnostics ) {
        return foldDiagnostics( model, event.key );
    }
    if( focused && focused->kind == PanelKind::Catalogue ) {
        return foldCatalogue( model, event.key );
    }
    if( focused && focused->kind == PanelKind::Source ) {
        return foldSource( model, event.key );
    }
    if( focused && focused->kind == PanelKind::Image ) {
        return foldImagePanel( model, event.key );
    }
    if( focused && focused->kind == PanelKind::Trace ) {
        return foldTrace( model, event.key );
    }
    if( focused && focused->kind == PanelKind::Confirm ) {
        model.setMessage( "y loads " + model.image().confirmPath
                          + ", n keeps this world, F1 explains" );
        return requests;
    }

    /*
     * An unbound key in an ordinary panel is not an error and gets no
     * message: in a transcript most keys are text, and complaining about
     * every one of them would make the status line useless.
     */
    return requests;
}


std::vector<CommandRequest> fold( Model& model, const Event& event )
{
    const std::vector<CommandRequest> requests =
        Model::foldInner( model, event );

    /*
     * Re-follow the cursor on the way out, whatever the key did.
     *
     * Moving a selection is not the only thing that can put the cursor off
     * screen: splitting a tile halves the viewport, closing one doubles it,
     * a resize changes it, and moving focus lands on a panel whose stored
     * viewport was computed for a different geometry. Handling those
     * one by one is how three of them get forgotten -- so it happens once,
     * here, at the single exit.
     *
     * Found by the interaction suite's random walk: `C-x 2` with the help
     * cursor at row 4 left it off the bottom of a 3-row tile, and no
     * hand-written case would have thought to split a tile while a help
     * page was scrolled.
     */
    Buffer* focused = model.focusedBuffer();
    if( focused ) {
        followCursor( model, *focused );
    }
    /* The drop-down too: a resize can shrink it under its selection. */
    followMenu( model );
    return requests;
}


namespace {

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
std::vector<CommandRequest> rerunTranscriptLine( Model& model, bool traced = false )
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

} // namespace


void registerShellCommands( Model& model )
{
    CommandTable& table = model.commands();

    table.add( Command( "window.split-rows", "Split above/below",
                        "Divide the focused tile into two tiles, one above "
                        "the other, both showing the same buffer." )
                   .onRun( []( Model& m ) {
                       const BufferId current =
                           m.layout().bufferOf( m.layout().focused() );
                       m.layout().splitFocused( Split::Rows, current );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.split-columns", "Split side by side",
                        "Divide the focused tile into two tiles side by "
                        "side, both showing the same buffer." )
                   .onRun( []( Model& m ) {
                       const BufferId current =
                           m.layout().bufferOf( m.layout().focused() );
                       m.layout().splitFocused( Split::Columns, current );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.close", "Close tile",
                        "Close the focused tile and give its space to its "
                        "neighbour. The last tile cannot be closed." )
                   .onRun( []( Model& m ) {
                       /* A borrowed tile is given back, not destroyed. */
                       if( m.returnBorrowedTile() ) {
                           return std::vector<CommandRequest>();
                       }
                       if( !m.layout().closeFocused() ) {
                           m.setMessage( "the last tile cannot be closed" );
                       }
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.maximise", "Maximise tile",
                        "Discard every other tile, leaving the focused one "
                        "alone. The arrangement is gone, not hidden." )
                   .onRun( []( Model& m ) {
                       if( !m.layout().maximiseFocused() ) {
                           m.setMessage( "already the only tile" );
                       }
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.focus-next", "Next tile",
                        "Move focus to the next tile, wrapping at the end." )
                   .onRun( []( Model& m ) {
                       m.layout().focusNext();
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.focus-prev", "Previous tile",
                        "Move focus to the previous tile, wrapping at the "
                        "start." )
                   .onRun( []( Model& m ) {
                       m.layout().focusPrev();
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "help.contextual", "Help",
                        "Open help on whatever currently has focus. Never "
                        "does nothing, and never opens a table of contents "
                        "when it could open the answer." )
                   .helpTopic( "getting-started" )
                   .onRun( []( Model& m ) {
                       m.openHelp( m.contextualTopicId() );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "menu.open", "Menu",
                        "Move to the menu bar. Left and Right choose a "
                        "heading, Enter opens it, Esc steps back. Every menu "
                        "entry is a command from this same table." )
                   .notInMenu()
                   .onRun( []( Model& m ) {
                       m.openMenu();
                       return std::vector<CommandRequest>();
                   } ) );

    /* One command per heading, so M-<letter> is an ordinary rebindable
     * binding rather than a key the menu special-cases. */
    const std::vector<MenuHeading> headings = menuHeadings();
    for( std::size_t i = 0; i < headings.size(); ++i ) {
        const int index = (int) i;
        table.add( Command( headings[i].commandId, headings[i].name + " menu",
                            "Open the " + headings[i].name + " menu on the "
                            "menu bar." )
                       .notInMenu()
                       .onRun( [ index ]( Model& m ) {
                           m.openMenuHeading( index );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    table.add( Command( "command.palette", "Commands…",
                        "Show every registered command with its description "
                        "and binding, bound or not." )
                   .onRun( []( Model& m ) {
                       m.openPalette();
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "app.abort", "Abort",
                        "Cancel the innermost thing and return to the "
                        "transcript." )
                   .onRun( []( Model& m ) {
                       /* Esc and C-g both reach the palette directly while
                        * it is open. Outside it, the innermost thing that
                        * can be aborted is a live query (UI.md section 4). */
                       if( hasLiveQuery( m ) ) {
                           return cancelLiveQuery( m );
                       }
                       m.setMessage( "nothing to abort" );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "transcript.rerun", "Run line",
                        "Run the past input line under the transcript cursor "
                        "again -- PageUp and PageDown move it -- exactly as it "
                        "was first submitted. With no past line selected, run "
                        "what is typed at the prompt." )
                   .helpTopic( "transcript" )
                   .onRun( []( Model& m ) { return rerunTranscriptLine( m ); } ) );

    table.add( Command( "transcript.write-file", "Write transcript\xe2\x80\xa6",
                        "Save the transcript as plain text, one line per "
                        "line on screen: what was typed, what came back, and "
                        "what went wrong. Asks for the file name." )
                   .helpTopic( "transcript" )
                   .enabledWhen( []( const Model& m ) { return m.transcript() != NULL; } )
                   .onRun( []( Model& m ) {
                       m.openPrompt( "Write transcript to: ", "transcript.txt",
                           []( Model& model, const std::string& path ) {
                               std::vector<CommandRequest> requests;
                               if( path.find_first_not_of( " \t" )
                                   == std::string::npos ) {
                                   model.setMessage( "no file name given; "
                                                     "nothing written" );
                                   return requests;
                               }
                               const Buffer* transcript = model.transcript();
                               if( !transcript ) {
                                   return requests;
                               }
                               CommandRequest request;
                               request.kind = "write-file";
                               request.path = path;
                               request.text =
                                   transcriptText( transcript->transcript );
                               requests.push_back( request );
                               return requests;
                           } );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "query.cancel", "Cancel query",
                        "Stop waiting for the running query's solutions. The "
                        "transcript detaches at once; whether the engine can "
                        "actually stop the goal is shown in the status line." )
                   .helpTopic( "transcript" )
                   .onRun( []( Model& m ) { return cancelLiveQuery( m ); } ) );

    table.add( Command( "query.more", "More solutions",
                        "Ask the running query for its next batch of "
                        "solutions. The transcript shows one batch at a time "
                        "so a goal with thousands of answers cannot freeze "
                        "it." )
                   .helpTopic( "transcript" )
                   .enabledWhen( []( const Model& m ) { return m.results().more; } )
                   .onRun( []( Model& m ) { return demandMore( m ); } ) );

    table.add( Command( "view.solutions", "Solutions",
                        "Show the Solutions table: the current query's "
                        "bindings, one row per solution. Down past the last "
                        "row asks for the next batch." )
                   .category( "Window" )
                   .helpTopic( "solutions" )
                   .onRun( []( Model& m ) {
                       m.showPanel( PanelKind::Solutions );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "view.inspector", "Inspector",
                        "Show the Inspector: the selected solution's bindings "
                        "as a tree you can open node by node." )
                   .category( "Window" )
                   .helpTopic( "inspector" )
                   .onRun( []( Model& m ) {
                       m.showPanel( PanelKind::Inspector );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "source.redefine", "Redefine",
                        "Send the definition in the Source panel to the "
                        "engine under the policy its selector shows: replace "
                        "(the default) drops the predicate's old clauses, "
                        "append adds beside them, fail refuses if it exists." )
                   .category( "World" )
                   .helpTopic( "overwrite-policies" )
                   .enabledWhen( []( const Model& m ) {
                       return m.sourceShows() == Model::SourceShows::Definition
                           && m.sourceDefinition().set;
                   } )
                   .onRun( []( Model& m ) {
                       SourceDefinition& d = m.sourceDefinition();
                       CommandRequest request;
                       request.kind = "redefine";
                       request.text = d.editor.text() + "\n";
                       request.index = (std::uint64_t) d.policy;
                       d.redefinePending = true;
                       m.captureRedefinition( request.text );
                       std::ostringstream os;
                       os << "redefining " << d.key.name << "/" << d.key.arity
                          << " (" << policyName( d.policy ) << ")";
                       m.setMessage( os.str() );
                       std::vector<CommandRequest> requests;
                       requests.push_back( request );
                       return requests;
                   } ) );

    table.add( Command( "edit.undo", "Undo",
                        "In the Source panel, take back the last edit to the "
                        "text: a burst of typing, a deletion, a kill or a "
                        "yank. Anywhere else, undo the last change to the "
                        "world, as C-x C-z does everywhere." )
                   .category( "Edit" )
                   .helpTopic( "source" )
                   .onRun( []( Model& m ) {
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
                        "In the Source panel, complete the name before the "
                        "cursor: a predicate from the catalogue or a builtin, "
                        "or a $variable of the clause you are in. Anywhere "
                        "else, move to the next tile, as C-x o does "
                        "everywhere." )
                   .category( "Edit" )
                   .helpTopic( "source" )
                   .onRun( []( Model& m ) {
                       if( !sourceEditorFocused( m ) ) {
                           m.layout().focusNext();
                       } else {
                           completeInSource( m );
                       }
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "edit.redo", "Redo",
                        "In the Source panel, put back the edit C-z took "
                        "away. A new edit forgets what could be redone." )
                   .category( "Edit" )
                   .helpTopic( "source" )
                   .onRun( []( Model& m ) {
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

    table.add( Command( "world.undo", "Undo world change",
                        "Take back the last change F3 made to the world: the "
                        "redefined predicate's old clauses return, in their "
                        "old order and their old module. Stops, and says why, "
                        "at a change that cannot be taken back." )
                   .category( "World" )
                   .helpTopic( "world-undo" )
                   .onRun( []( Model& m ) {
                       return m.beginUndo();
                   } ) );

    /*
     * G4: the image. Under the Image heading, in the order a session uses
     * them; the panel first, since it is where the rest are explained.
     */
    const auto imagesUsable = []( const Model& m ) { return m.capabilities().images; };

    table.add( Command( "view.image", "Image",
                        "Show the Image panel: the image this world was "
                        "saved to or loaded from, whether it has changed "
                        "since, the startup goal and the insert policy." )
                   .category( "Image" )
                   .helpTopic( "image" )
                   .onRun( []( Model& m ) {
                       m.showPanel( PanelKind::Image );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "image.save", "Save image\xe2\x80\xa6",
                        "Write the whole world to an image file: the texts "
                        "it was built from and every change since, with the "
                        "startup goal. Asks for the file name." )
                   .helpTopic( "image.save" )
                   .enabledWhen( imagesUsable )
                   .onRun( []( Model& m ) {
                       promptSave( m, false );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "image.compact", "Save image compacted\xe2\x80\xa6",
                        "Save the world with its changes folded into the "
                        "files' text: each file as the world now has it, "
                        "and no change log. Loads to the same world as a "
                        "save. Asks for the file name." )
                   .helpTopic( "image.compact" )
                   .enabledWhen( []( const Model& m ) {
                       return m.capabilities().images && m.capabilities().compact;
                   } )
                   .onRun( []( Model& m ) {
                       promptSave( m, true );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "image.load", "Load image\xe2\x80\xa6",
                        "Replace the world with an image's. Asks for the "
                        "file name, and first asks whether to go on when the "
                        "world holds changes no image has. Waits for running "
                        "queries; runs the image's startup goal." )
                   .helpTopic( "image.load" )
                   .enabledWhen( imagesUsable )
                   .onRun( []( Model& m ) {
                       m.openPrompt( "Load image: ", offeredImagePath( m ),
                           []( Model& model, const std::string& answer ) {
                               const std::string path = trimmed( answer );
                               if( path.empty() ) {
                                   model.setMessage( "no file name given; nothing loaded" );
                                   return std::vector<CommandRequest>();
                               }
                               return model.requestLoad( path );
                           } );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "image.insert", "Insert file\xe2\x80\xa6",
                        "Add a Unify source file to the world under the "
                        "insert policy -- all of it or, if it has an error "
                        "or a query, none of it. Asks for the file name." )
                   .helpTopic( "image.insert" )
                   .enabledWhen( imagesUsable )
                   .onRun( []( Model& m ) {
                       m.openPrompt( "Insert file: ", m.image().insertPath,
                           []( Model& model, const std::string& answer ) {
                               std::vector<CommandRequest> requests;
                               const std::string path = trimmed( answer );
                               if( path.empty() ) {
                                   model.setMessage( "no file name given; nothing inserted" );
                                   return requests;
                               }
                               CommandRequest request;
                               request.kind = "insert";
                               request.path = path;
                               request.index = (std::uint64_t) model.image().policy;
                               requests.push_back( request );
                               model.setMessage( "inserting " + path + " ("
                                                 + policyName( model.image().policy ) + ")" );
                               return requests;
                           } );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "image.startup", "Startup goal\xe2\x80\xa6",
                        "Set the goal the next save writes into the image, "
                        "to be run each time it is loaded. Empty for none." )
                   .helpTopic( "image.startup" )
                   .onRun( []( Model& m ) {
                       m.openPrompt( "Startup goal: ", m.image().startupGoal,
                           []( Model& model, const std::string& answer ) {
                               model.image().startupGoal = trimmed( answer );
                               model.setMessage( model.image().startupGoal.empty()
                                   ? std::string( "no startup goal; the next save writes none" )
                                   : "the next save runs " + model.image().startupGoal
                                         + " on load" );
                               return std::vector<CommandRequest>();
                           } );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "image.policy", "Insert policy",
                        "Choose what insert does with a predicate the file "
                        "defines that already exists: replace it (the "
                        "default), append to it, or refuse the file." )
                   .helpTopic( "image.insert" )
                   .onRun( []( Model& m ) {
                       stepInsertPolicy( m, +1 );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "image.recover", "Recover a session\xe2\x80\xa6",
                        "Ask again about the journal a session left when it "
                        "ended without saving -- the one beside the image "
                        "lens was started with, or world.ufyjournal -- and "
                        "recover it or set it aside." )
                   .helpTopic( "image.journal" )
                   .enabledWhen( []( const Model& m ) { return m.capabilities().journal; } )
                   .onRun( []( Model& m ) {
                       std::vector<CommandRequest> requests;
                       const std::string home = m.image().journalHome.empty()
                           ? std::string( "world.ufyjournal" ) : m.image().journalHome;
                       CommandRequest request;
                       request.kind = "journal";
                       request.path = home;
                       requests.push_back( request );
                       m.setMessage( "looking for " + home );
                       return requests;
                   } ) );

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

    table.add( Command( "view.diagnostics", "Diagnostics",
                        "Show the Diagnostics list. Enter on one sends the "
                        "Source panel to where it was reported." )
                   .category( "Window" )
                   .helpTopic( "diagnostics" )
                   .onRun( []( Model& m ) {
                       m.showPanel( PanelKind::Diagnostics );
                       return std::vector<CommandRequest>();
                   } ) );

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
                   .helpTopic( "debugging" )
                   .enabledWhen( isHalted )
                   .hintWhenEnabled()
                   .onRun( []( Model& m ) { return resumeHalted( m, "step" ); } ) );

    table.add( Command( "debug.step-over", "Step over",
                        "From a halt, go on to the next step no deeper than "
                        "this one: over everything the goal calls." )
                   .helpTopic( "debugging" )
                   .enabledWhen( isHalted )
                   .hintWhenEnabled()
                   .onRun( []( Model& m ) { return resumeHalted( m, "over" ); } ) );

    table.add( Command( "debug.continue", "Continue",
                        "From a halt, let the query run on. It halts again "
                        "only at a breakpoint." )
                   .helpTopic( "debugging" )
                   .enabledWhen( isHalted )
                   .hintWhenEnabled()
                   .onRun( []( Model& m ) { return resumeHalted( m, "continue" ); } ) );

    table.add( Command( "debug.breakpoint", "Breakpoint\xe2\x80\xa6",
                        "Set a breakpoint on a predicate, by name/arity, or "
                        "clear the one there is: a query halts when it calls "
                        "it. Offers the predicate under the cursor in Trace, "
                        "the one in Source, or the catalogue's choice." )
                   .helpTopic( "debugging" )
                   .enabledWhen( canDebug )
                   .onRun( []( Model& m ) {
                       promptBreakpoint( m );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "view.trace", "Trace panel",
                        "Show the Trace panel: the goal stack where a query "
                        "halted, the breakpoints, and the trace F9 reads." )
                   .category( "Window" )
                   .helpTopic( "debugging" )
                   .onRun( []( Model& m ) {
                       m.showPanel( PanelKind::Trace );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "app.quit", "Quit",
                        "Leave lens. Retained queries are released and the "
                        "session is closed." )
                   .onRun( []( Model& m ) {
                       m.requestQuit();
                       return std::vector<CommandRequest>();
                   } ) );
}

} // namespace lens
