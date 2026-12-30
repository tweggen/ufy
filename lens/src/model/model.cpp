/**
 * @file model.cpp
 */

#include "model.hpp"
#include "module.hpp"
#include "panel-kit.hpp"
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
    /* Every module's pages too: F1 and every [[link]] reach them (G9 H). */
    std::vector<HelpTopic> fromModules;
    for( const Module* module : modules() ) {
        const std::vector<HelpTopic> topics = module->helpTopics();
        fromModules.insert( fromModules.end(), topics.begin(), topics.end() );
    }
    m_helpBook.reset( new HelpBook( m_commands, m_keymap, fromModules ) );
}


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

    /* The shell's own tiles; every other kind's panel says (module.hpp). */
    if( focused->kind == PanelKind::Palette ) {
        return "keys";
    }
    /* G4 H: the dialog links to what a load does, which is its question. */
    if( focused->kind == PanelKind::Confirm ) {
        switch( m_confirmKind ) {
        case ConfirmKind::Recover: return "image.journal";
        case ConfirmKind::Quit:    return "quitting";
        case ConfirmKind::DropEdit:
        case ConfirmKind::NameChanged: return "source";
        case ConfirmKind::DeleteRule: return "rules";
        case ConfirmKind::Load:    break;
        }
        return "image.load";
    }
    if( const Panel* panel = panelFor( focused->kind ) ) {
        return panel->helpTopic( *this, *focused );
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
    foldSessionShell( event );

    /* Then every module sees it -- after the Model, so what they read of
     * the model already reflects it (module.hpp). */
    for( const Module* module : modules() ) {
        module->onSessionEvent( *this, event );
    }
}


void Model::foldSessionShell( const us::Event& event )
{
    /* Every event carries the world's generation: G4.12's whole input. */
    trackImageGeneration( m_image, event );

    /*
     * The results panels first, and whatever the layout: the debug layout
     * has an Inspector and no Transcript, and a fold that returned early for
     * want of a transcript would leave it empty for ever.
     */
    foldUndo( event );
    if( foldRuleChange( event ) ) {
        return;
    }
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
                entry.text = m_keymap.respell( os.str() );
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
    /* An answer it waited for may be among what is lost. */
    m_rule = RuleChange();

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
        m_definition = SourceDefinition();
        if( m_sourceShows == SourceShows::Definition ) {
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


namespace {

/** The Image panel is there to show the history, and has none of this world. */
bool historyDue( const Model& model )
{
    const ImageState& im = model.image();
    return im.historyStale && !im.historyPending && model.capabilities().history
        && kindOnScreen( model, PanelKind::Image );
}

} // namespace


bool Model::hasRequests() const
{
    return !m_outbox.empty() || historyDue( *this );
}


std::vector<CommandRequest> Model::takeRequests()
{
    /*
     * Here, where every key and event passes on its way out, because there
     * are many ways to bring the Image panel on screen and one to need this.
     */
    if( historyDue( *this ) ) {
        m_image.historyStale = false;
        m_image.historyPending = true;
        CommandRequest request;
        request.kind = "history";
        request.index = kHistoryShown;
        m_outbox.push_back( request );
    }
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
    c.fresh = d.fresh;
    if( c.fresh ) {
        /* Nothing was there: what it defines, undo takes away (below). */
        return;
    }

    /*
     * ReplacePredicates retires the name in EVERY module while an undo can
     * put its text back in one, and some clauses have no text at all.
     */
    c.reason = undoObstacle( d.key, d.origin );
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
    if( c.fresh ) {
        std::string names;
        for( const us::PredicateKey& k : entry.touched ) {
            names += ( names.empty() ? "" : ", " ) + keyName( k );
        }
        entry.label = names + " defined";
    }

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
            entry.reason = c.fresh
                ? keyName( k ) + " already had clauses, which lens had not fetched"
                : "the edit also redefined " + keyName( k )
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
    if( m_rule.changing() && ruleChangeWaits() ) {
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
    if( done.ruleChange ) { m_catalogue.follow = done.key; }
    if( d.set && ( samePredicate( d.key, done.key )
                   || ( done.ruleChange && samePredicate( d.key, done.renamedTo ) ) ) ) {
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
        if( m_rule.busy() && answered == m_rule.req ) {
            return;   /* foldRuleChange's; its entry is made when it is done */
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


/**
 * The core's answer to F3 on `source.new`'s text. A predicate it defined is
 * then fetched, as Enter in the Catalogue fetches one: shown as the core
 * holds it -- which, for a name that already had clauses, is more than was
 * typed -- and an ordinary definition from then on.
 */
void Model::foldNewDefinition( const us::Defined& defined )
{
    SourceDefinition& d = m_definition;
    std::ostringstream os;
    std::vector<us::PredicateKey> keys = defined.replaced;
    keys.insert( keys.end(), defined.added.begin(), defined.added.end() );
    if( defined.errorCount > 0 ) {
        os << "not defined: " << defined.errorCount
           << ( defined.errorCount == 1 ? " error" : " errors" );
        if( keys.empty() ) {
            os << "; nothing changed, and the text stays here to fix";
        } else {
            /* Append is not all-or-nothing: the parser appends as it reads. */
            os << "; under append, what came before the first was defined anyway:";
            for( std::size_t i = 0; i < keys.size(); ++i ) {
                os << ( i ? ", " : " " ) << keyName( keys[i] );
            }
        }
        m_message = os.str();
        return;
    }
    if( keys.empty() ) {
        m_message = "nothing defined: the text has no clause";
        return;
    }

    d.baseline = d.editor.text();
    d.dirty = false;
    if( keys.size() == 1 ) {
        const us::PredicateKey& key = keys.front();
        const bool existed = !defined.replaced.empty() || clausesOf( m_catalogue, key ) > 0;
        if( !existed ) {
            os << "defined " << keyName( key );
        } else if( d.policy == kPolicyAppend ) {
            os << keyName( key ) << " already existed: your clauses follow its own";
        } else {
            os << keyName( key ) << " already existed, and this is its definition now";
        }
        d.pending = true;
        d.pendingKey = key;
        m_catalogue.follow = key;
        CommandRequest request;
        request.kind = "source";
        request.text = key.name;
        request.index = key.arity;
        request.handle = (std::uint64_t) key.module;
        m_outbox.push_back( request );
    } else {
        os << "defined ";
        for( std::size_t i = 0; i < keys.size(); ++i ) {
            os << ( i ? ", " : "" ) << keyName( keys[i] );
        }
        os << " -- Enter on one in the Catalogue to edit it";
    }
    /* G3.8: said when it happens. recordRedefinition ran first (foldUndo). */
    if( !m_undo.entries.empty() && !m_undo.entries.back().undoable
        && m_undo.entries.back().key.name.empty() ) {
        os << "; this cannot be undone: " << m_undo.entries.back().reason;
    }
    m_message = os.str();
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
            if( d.fresh ) {
                foldNewDefinition( *defined );
                return;
            }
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
        m_definition.awaited = false;   /* perhaps that answer: never lock the editor */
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
        /* The row that is selected stays selected: a rule defined or taken
         * away above it moves the row, not what the user chose. */
        const std::vector<CatalogueRow> before = lens::catalogueRows( c );
        CatalogueRow was;
        us::PredicateKey selected;
        if( c.selected >= 0 && c.selected < (int) before.size() ) {
            was = before[ (std::size_t) c.selected ];
            if( was.entry >= 0 ) { selected = c.entries[ (std::size_t) was.entry ].key; }
        }

        c.entries.swap( c.incoming );
        c.incoming.clear();
        /* The core keeps a name whose clauses are all gone. The catalogue
         * is of what there is. */
        c.entries.erase( std::remove_if( c.entries.begin(), c.entries.end(),
                             []( const us::CatalogueEntry& e ) {
                                 return e.clauseCount == 0
                                     && e.origin.kind != us::Origin::Kind::Builtin;
                             } ),
                         c.entries.end() );
        indexCatalogue( c );
        c.loaded = true;
        if( m_definition.set ) {
            m_definition.clauses = clausesOf( c, m_definition.key );
        }
        c.listingPending = false;
        const std::vector<CatalogueRow> now = lens::catalogueRows( c );
        const auto select = [ & ]( const us::PredicateKey& key ) {
            /* The very entry if it is there: a name with clauses in two
             * places has two. Else the name, wherever it is now. */
            int found = -1;
            for( std::size_t i = 0; i < now.size(); ++i ) {
                if( now[i].entry < 0 ) { continue; }
                const us::PredicateKey& k = c.entries[ (std::size_t) now[i].entry ].key;
                if( k == key ) { found = (int) i; break; }
                if( found < 0 && samePredicate( k, key ) ) { found = (int) i; }
            }
            if( found >= 0 ) { c.selected = found; }
        };
        if( !c.follow.name.empty() && clausesOf( c, c.follow ) > 0 ) {
            /* Listed -- or hidden by a filter or a closed group, and then
             * the selection is no business of a later listing's. */
            select( c.follow );
            c.follow = us::PredicateKey();
        } else if( !selected.name.empty() ) {
            select( selected );
        } else if( c.selected > 0 ) {
            /* A group -- but the first row is where nobody has chosen yet. */
            for( std::size_t i = 0; i < now.size() && !was.label.empty(); ++i ) {
                if( now[i].entry < 0 && now[i].group == was.group ) { c.selected = (int) i; }
            }
        }
        const int rows = (int) now.size();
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
        d.awaited = false;
        if( d.dirty ) {
            /*
             * Typed since it was asked for. The user's text stays; what the
             * core holds is noted when it is of the same predicate (a world
             * undo asks for it again), so F3 and C-z know what they start from.
             */
            if( !d.fresh && d.key == text->key ) {
                d.text = text->text;
                d.origin = text->origin;
                d.baseline = d.text;
                if( !d.baseline.empty() && d.baseline.back() == '\n' ) { d.baseline.pop_back(); }
                d.clauses = clausesOf( m_catalogue, d.key );
                d.dirty = d.editor.text() != d.baseline;
                d.spans = text->clauses;
                d.highlight = -1;
            } else {
                m_message = "Source keeps " + unsentEditLine();
            }
            return;
        }
        d.set = true;
        d.fresh = false;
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
                       + m_keymap.respell(
                             " \xc2\xb7 F7 step \xc2\xb7 F8 over \xc2\xb7 F4 continue" );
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

    /* The welcome page is in its place: that is where it goes back to. */
    const TileId borrowed = m_borrowedTile;
    if( returnTileTo( kind ) ) {
        m_layout.focus( borrowed );
        return;
    }

    BufferId id = kNoBuffer;
    for( std::size_t i = 0; i < m_buffers.size(); ++i ) {
        if( m_buffers[i].kind == kind ) {
            id = m_buffers[i].id;
            break;
        }
    }
    if( kNoBuffer == id ) {
        const Panel* panel = panelFor( kind );
        const std::string title = panel ? panel->title() : std::string( "Panel" );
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
    request.startupGoal = m_image.startupGoal;
    m_image.pending[ req ] = request;
}


bool Model::loadWouldLose() const
{
    return hasUnsavedChanges( m_image )
        || ( m_definition.set && m_definition.dirty );
}


std::string Model::unsentEditLine() const
{
    if( !m_definition.set || !m_definition.dirty ) {
        return std::string();
    }
    if( m_definition.fresh ) {
        return "a new rule in the Source panel, never sent";
    }
    std::ostringstream os;
    os << "your edit of " << m_definition.key.name << "/"
       << m_definition.key.arity << " in the Source panel, never sent";
    return os.str();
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
    const std::string edit = unsentEditLine();
    if( !edit.empty() ) {
        lines.push_back( edit );
    }
    return lines;
}


Model::QuitLosses Model::quitLosses() const
{
    QuitLosses losses;
    /* A remote engine's world stays where it is; the next lens finds it. */
    const bool remote = m_caps.location.compare( 0, 7, "remote:" ) == 0;
    if( !remote && hasUnsavedChanges( m_image ) ) {
        losses.world = unsavedChangesLines( m_image );
    }
    const std::string edit = unsentEditLine();
    if( !edit.empty() ) {
        losses.edit.push_back( edit );
    }
    return losses;
}


void Model::askQuit()
{
    const QuitLosses losses = quitLosses();
    if( ( losses.world.empty() && losses.edit.empty() )
        || ( confirmActive() && m_confirmKind == ConfirmKind::Quit ) ) {
        requestQuit();
        return;
    }
    openConfirmTile( ConfirmKind::Quit, "Leave lens?" );
}


void Model::openConfirmTile( ConfirmKind kind, const std::string& title )
{
    closeConfirm();
    if( kNoBuffer == m_confirmBuffer ) {
        m_confirmBuffer = addBuffer( title, {}, PanelKind::Confirm );
    }
    m_confirmKind = kind;
    buffer( m_confirmBuffer )->title = title;
    m_confirmTile = m_layout.splitFocused( splitDirectionForNewPanel(),
                                           m_confirmBuffer, 0.5 );
    m_message = confirmAnswers();
}


bool Model::quitDiscarding()
{
    if( m_confirmKind != ConfirmKind::Quit || m_image.journal.empty()
        || quitLosses().world.empty() ) {
        return false;
    }
    m_discardJournal = true;
    requestQuit();
    return true;
}


std::string Model::confirmAnswers() const
{
    switch( m_confirmKind ) {
    case ConfirmKind::Quit:
        return std::string( "y leaves, " )
             + ( !m_image.journal.empty() && !quitLosses().world.empty()
                     ? "d leaves and discards the changes, " : "" )
             + "n stays, F1 explains";
    case ConfirmKind::DropEdit:
        return "y drops the edit and opens " + predicateName( m_confirmKey )
             + ", n goes back to it, F1 explains";
    case ConfirmKind::DeleteRule:
        return "y deletes " + predicateName( m_confirmKey ) + ", n keeps it, F1 explains";
    case ConfirmKind::NameChanged:
        return "r renames " + predicateName( m_definition.key )
             + ", a adds a second rule, n goes back to the text, F1 explains";
    case ConfirmKind::Recover:
        return "y recovers " + m_image.found.path + ", n sets it aside, F1 explains";
    case ConfirmKind::Load:
        break;
    }
    return "y loads " + m_image.confirmPath + ", n keeps this world, F1 explains";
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
        if( kNoTile != m_confirmFrom ) { m_layout.focus( m_confirmFrom ); }
    }
    m_confirmTile = kNoTile;
    m_confirmFrom = kNoTile;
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


std::vector<CommandRequest> Model::openDefinition( const us::PredicateKey& key, bool edit )
{
    std::vector<CommandRequest> requests;
    SourceDefinition& d = m_definition;
    if( d.set && d.dirty ) {
        if( !edit ) {
            m_message = "Source keeps " + unsentEditLine();
            return requests;
        }
        showPanel( PanelKind::Source );
        m_sourceShows = SourceShows::Definition;
        if( !d.fresh && d.key == key ) {
            m_message = "your edit, not sent yet";
            return requests;
        }
        /* Asked beside the edit it is about, not in the Catalogue's column. */
        m_confirmKey = key;
        openConfirmTile( ConfirmKind::DropEdit, "Drop the edit?" );
        return requests;
    }

    d.pending = true;
    d.pendingKey = key;
    d.awaited = edit;
    if( edit ) {
        showPanel( PanelKind::Source );
    }
    CommandRequest request;
    request.kind = "source";
    request.text = key.name;
    request.index = key.arity;
    request.handle = (std::uint64_t) key.module;
    requests.push_back( request );
    return requests;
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
    if( kind == ConfirmKind::Quit ) {
        closeConfirm();
        requestQuit();
        return std::vector<CommandRequest>();
    }
    if( kind == ConfirmKind::DropEdit ) {
        closeConfirm();
        m_definition.editor.setText( m_definition.baseline );
        m_definition.dirty = false;
        m_message.clear();
        return openDefinition( m_confirmKey, true );
    }
    if( kind == ConfirmKind::DeleteRule ) {
        closeConfirm();
        std::vector<CommandRequest> requests;
        if( !ruleChangeWaits() ) {
            requests.push_back( startRuleChange( RuleChange::Kind::Delete, m_confirmKey ) );
            m_message = "deleting " + predicateName( m_confirmKey );
        }
        return requests;
    }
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
    if( kind == ConfirmKind::Quit ) {
        closeConfirm();
        m_message = "still here; F2 saves the world";
        return std::vector<CommandRequest>();
    }
    if( kind == ConfirmKind::DropEdit ) {
        closeConfirm();
        showPanel( PanelKind::Source );
        m_message = "your edit is still here; F3 sends it";
        return std::vector<CommandRequest>();
    }
    if( kind == ConfirmKind::NameChanged ) {
        closeConfirm();
        showPanel( PanelKind::Source );
        m_message = "nothing sent; your edit is still here";
        return std::vector<CommandRequest>();
    }
    if( kind == ConfirmKind::DeleteRule ) {
        closeConfirm();
        m_message = predicateName( m_confirmKey ) + " is still here";
        return std::vector<CommandRequest>();
    }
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

    if( std::get_if<us::WorldChanged>( &event.body ) ) {
        im.historyStale = true;
        return false;   /* the catalogue wants it too */
    }

    if( std::get_if<us::StartupSet>( &event.body ) ) {
        return true;   /* the panel shows it since it was set */
    }

    if( const us::History* history = std::get_if<us::History>( &event.body ) ) {
        takeHistory( im, *history );
        return true;
    }

    if( const us::Saved* saved = std::get_if<us::Saved>( &event.body ) ) {
        const std::map<us::RequestId, ImageRequest>::iterator asked = im.pending.find( saved->req );
        if( asked != im.pending.end() ) {
            im.savedStartup = asked->second.startupGoal;
            im.pending.erase( asked );
        }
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
        im.savedStartup = loaded->startupGoal;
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
        m_rule = RuleChange();
        m_undo.knownGeneration = loaded->generation;

        /* The Source panel held the old world's text; see loadLosses(). */
        m_definition = SourceDefinition();
        if( m_sourceShows == SourceShows::Definition ) {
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
        if( im.historyPending && failed->req == im.historyRequest ) {
            /* What is shown stays; the next change, or r, asks again. */
            im.historyPending = false;
            m_message = "the changes cannot be shown: " + failed->reason;
            return true;
        }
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
            im.lastOutcome += m_keymap.respell( "; F2 saves this world there" );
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
        view.cursorLine = menuSelectedRow();
        view.topLine = m_menu.top;
        view.viewportRows = box.h - 2;
        view.totalLines = (int) menuRows( m_menu.heading ).size();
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

    if( buffer->kind == PanelKind::Palette ) {
        if( !buffer->palette.prompt.empty() ) {
            return view;   /* a question, not a list */
        }
        view.cursorLine = buffer->palette.selected;
        view.topLine = buffer->palette.top;
        /* One row is the prompt; the rest is the list. */
        view.viewportRows = inner.h - 1;
        view.totalLines = (int) paletteMatches().size();
        out_valid = true;
        return view;
    }
    if( const Panel* panel = panelFor( buffer->kind ) ) {
        ScrollView seen;
        if( panel->observeScroll( *this, *buffer, inner, seen ) ) {
            out_valid = true;
            return seen;
        }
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


bool Model::returnTileTo( PanelKind kind )
{
    const Buffer* displaced = buffer( m_displacedBuffer );
    if( kNoTile == m_borrowedTile || !displaced || displaced->kind != kind
        || m_layout.bufferOf( m_borrowedTile ) != m_helpBuffer ) {
        return false;
    }
    const TileId was = m_layout.focused();
    m_layout.focus( m_borrowedTile );
    returnBorrowedTile();
    m_layout.focus( was );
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


void Model::openLocalMenu( const LocalMenu& menu )
{
    m_menu = MenuBarState();
    m_menu.mode = MenuBarState::Mode::Open;
    m_menu.heading = kLocalMenu;
    m_menu.local = menu;
}


void Model::closeMenu()
{
    m_menu = MenuBarState();
}


std::string Model::menuItemKey( const Command& command ) const
{
    if( m_menu.heading == kLocalMenu ) {
        for( const LocalMenu::Item& item : m_menu.local.items ) {
            if( item.command == command.id() && !item.key.empty() ) {
                return item.key;
            }
        }
    }
    const KeySeq binding = m_keymap.bindingFor( command.id() );
    return binding.empty() ? std::string() : toString( binding );
}


std::vector<const Command*> Model::menuItems( int heading ) const
{
    std::vector<const Command*> items;

    if( heading == kLocalMenu ) {
        for( const LocalMenu::Item& item : m_menu.local.items ) {
            if( const Command* command = m_commands.find( item.command ) ) {
                items.push_back( command );
            }
        }
        return items;
    }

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
    std::stable_sort( items.begin(), items.end(), []( const Command* a, const Command* b ) {
        return a->menuPosition() < b->menuPosition();
    } );
    return items;
}


std::vector<int> Model::menuRows( int heading ) const
{
    std::vector<int> rows;
    const std::vector<const Command*> items = menuItems( heading );
    for( std::size_t i = 0; i < items.size(); ++i ) {
        if( i > 0 && heading != kLocalMenu
            && items[i]->menuGroup() != items[i - 1]->menuGroup() ) {
            rows.push_back( -1 );
        }
        rows.push_back( (int) i );
    }
    return rows;
}


int Model::menuSelectedRow() const
{
    const std::vector<int> rows = menuRows( m_menu.heading );
    const auto at = std::find( rows.begin(), rows.end(), m_menu.selected );
    return at == rows.end() ? 0 : (int) ( at - rows.begin() );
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
    const bool local = m_menu.heading == kLocalMenu;
    int content = local ? 0 : displayWidth( headings[ (std::size_t) m_menu.heading ].name );
    if( items.empty() ) {
        content = std::max( content, displayWidth( kMenuEmptyText ) );
    }
    for( std::size_t i = 0; i < items.size(); ++i ) {
        int width = displayWidth( items[i]->title() );
        const std::string key = menuItemKey( *items[i] );
        if( !key.empty() ) {
            width += kMenuKeyGap + displayWidth( key );
        }
        content = std::max( content, width );
    }

    int w = content + 2 /* padding */ + 2 /* border */;
    if( w > m_width ) { w = m_width; }

    /* Never taller than the tile area: it may cover tiles, never the
     * status or hint line, which have to stay truthful while it is open. */
    const Rect area = tileArea();
    int h = ( items.empty() ? 1 : (int) menuRows( m_menu.heading ).size() ) + 2;
    if( h > area.h ) { h = area.h; }

    /* The border sits one column left of the heading's first letter, so
     * the item text lines up under the heading text. A panel's own menu
     * hangs under its row, or stands on it where there is no room below. */
    int x = local ? m_menu.local.x : menuHeadingColumn( (std::size_t) m_menu.heading ) - 1;
    int y = area.y;
    if( local ) {
        y = m_menu.local.y + 1;
        if( y + h > area.y + area.h ) { y = m_menu.local.y - h; }
        if( y < area.y )              { y = area.y + area.h - h; }
    }
    if( x + w > m_width ) { x = m_width - w; }
    if( x < 0 ) { x = 0; }

    return Rect( x, y, w, h );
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
        palette->title = m_keymap.respell( "M-x" );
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


} // namespace


/**
 * Bring the focused panel's viewport back onto its cursor.
 *
 * Called after every key that moves a selection. `top` is model state, not
 * a number the renderer invents, precisely so this can be MINIMAL: it needs
 * to know where the view was in order to decide whether it has to move at
 * all. See scroll.hpp for what happens when it cannot. The palette is the
 * shell's; every other tile's panel follows its own cursor (module.hpp).
 */
void followCursor( Model& model, Buffer& buffer )
{
    const Rect inner = model.innerRectOf( model.layout().focused() );
    if( inner.w <= 0 || inner.h <= 0 ) {
        return;
    }

    if( buffer.kind == PanelKind::Palette ) {
        /* One row is the prompt; the rest is the list. */
        buffer.palette.top = ensureVisible( buffer.palette.selected,
                                            (int) model.paletteMatches().size(),
                                            inner.h - 1, buffer.palette.top );
        return;
    }
    if( const Panel* panel = panelFor( buffer.kind ) ) {
        panel->followCursor( model, buffer, inner );
    }
}

namespace {


/** Keep the open drop-down's selection inside its visible rows. */
void followMenu( Model& model )
{
    if( !model.menuOpen() ) {
        return;
    }
    MenuBarState& menu = model.menuBar();
    const Rect box = model.menuDropdownRect();
    const int count = (int) model.menuRows( menu.heading ).size();
    menu.top = ensureVisible( model.menuSelectedRow(), count, box.h - 2, menu.top );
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
    if( bound == "menu.open" || ( bound == "menu.local" && menu.heading == kLocalMenu )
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
        if( model.menuOpen() && menu.heading != kLocalMenu ) {
            menu.mode = MenuBarState::Mode::Bar;   /* back to the bar */
        } else {
            model.closeMenu();
        }
        return requests;
    }

    if( key.code == Key::Code::Left || key.code == Key::Code::Right ) {
        if( menu.heading == kLocalMenu ) {
            return requests;   /* it has no neighbours */
        }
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

// -- the Trace panel (gate G6) --------------------------------------------------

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
    ++model.m_keyCount;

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
            const Model::ConfirmKind asked = model.m_confirmKind;
            if( asked == Model::ConfirmKind::NameChanged ) {
                /* Two ways on, and neither is "yes". */
                const bool rename = plain && ( key.ch == U'r' || key.ch == U'R' );
                const bool add = plain && ( key.ch == U'a' || key.ch == U'A' );
                if( ( rename || add ) && model.answerNameChanged( rename, requests ) ) {
                    return requests;
                }
            } else if( ( plain && ( key.ch == U'y' || key.ch == U'Y' ) )
                /* Not for DropEdit: Enter is the key that opened it, and
                 * pressed twice it must not cost the user their text. Nor
                 * for a rule: Enter is for going to it. */
                || ( key.code == Key::Code::Enter
                     && asked != Model::ConfirmKind::DropEdit
                     && asked != Model::ConfirmKind::DeleteRule ) ) {
                return model.acceptConfirm();
            }
            if( ( plain && ( key.ch == U'n' || key.ch == U'N' ) ) || isCancel( key ) ) {
                return model.declineConfirm();
            }
            if( plain && ( key.ch == U'd' || key.ch == U'D' ) && model.quitDiscarding() ) {
                return requests;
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
    if( focused ) {
        if( const Panel* panel = panelFor( focused->kind ) ) {
            return panel->fold( model, *focused, event.key );
        }
    }
    if( focused && focused->kind == PanelKind::Confirm ) {
        model.setMessage( model.confirmAnswers() );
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

/** The focused panel, if it has a menu of its own; else null. */
const Panel* panelWithMenu( const Model& model )
{
    const Buffer* focused = model.focusedBuffer();
    const Panel* panel = focused ? panelFor( focused->kind ) : NULL;
    return panel && panel->hasLocalMenu() ? panel : NULL;
}

/** Splitting is for seeing two tiles, so it ends a zoom that shows one. */
void unzoom( Model& model )
{
    if( model.layout().zoomed() ) {
        model.layout().toggleZoom();
    }
}

} // namespace


void registerShellCommands( Model& model )
{
    CommandTable& table = model.commands();

    table.add( Command( "window.split-rows", "Split above/below",
                        "Divide the focused tile into two tiles, one above "
                        "the other, both showing the same buffer." )
                   .menu( "Window", 10 )
                   .onRun( []( Model& m ) {
                       const BufferId current =
                           m.layout().bufferOf( m.layout().focused() );
                       unzoom( m );
                       m.layout().splitFocused( Split::Rows, current );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.split-columns", "Split side by side",
                        "Divide the focused tile into two tiles side by "
                        "side, both showing the same buffer." )
                   .menu( "Window", 11 )
                   .onRun( []( Model& m ) {
                       const BufferId current =
                           m.layout().bufferOf( m.layout().focused() );
                       unzoom( m );
                       m.layout().splitFocused( Split::Columns, current );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.close", "Close tile",
                        "Close the focused tile and give its space to its "
                        "neighbour. The last tile cannot be closed." )
                   .menu( "Window", 20 )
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
                   .menu( "Window", 21 )
                   .onRun( []( Model& m ) {
                       if( !m.layout().maximiseFocused() ) {
                           m.setMessage( "already the only tile" );
                       }
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.zoom", "Zoom tile",
                        "Show the focused tile alone, over the whole screen, "
                        "or put the others back. Nothing is closed, and "
                        "moving to the next tile shows that one instead." )
                   .menu( "Window", 22 )
                   .helpTopic( "tiling" )
                   .onRun( []( Model& m ) {
                       const bool was = m.layout().zoomed();
                       if( !m.layout().toggleZoom() && !was ) {
                           m.setMessage( "already the only tile" );
                       }
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.focus-next", "Next tile",
                        "Move focus to the next tile, wrapping at the end." )
                   .menu( "Window", 30 )
                   .onRun( []( Model& m ) {
                       m.layout().focusNext();
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "window.focus-prev", "Previous tile",
                        "Move focus to the previous tile, wrapping at the "
                        "start." )
                   .menu( "Window", 31 )
                   .onRun( []( Model& m ) {
                       m.layout().focusPrev();
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "help.contextual", "Help",
                        "Open help on whatever currently has focus. Never "
                        "does nothing, and never opens a table of contents "
                        "when it could open the answer." )
                   .menu( "Help", 10 )
                   .helpTopic( "getting-started" )
                   .onRun( []( Model& m ) {
                       m.openHelp( m.contextualTopicId() );
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "menu.local", "Context menu",
                        "Open the menu of what is selected, beside it: in the "
                        "Catalogue, what can be done with a rule." )
                   .notInMenu()
                   .helpTopic( "rules" )
                   .hintOnlyEnabled()
                   .enabledWhen( []( const Model& m ) { return panelWithMenu( m ) != NULL; } )
                   .onRun( []( Model& m ) {
                       m.closeMenu();
                       if( const Panel* panel = panelWithMenu( m ) ) {
                           m.openLocalMenu( panel->localMenu(
                               m, m.innerRectOf( m.layout().focused() ) ) );
                       }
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
                   .menu( "Help", 11 )
                   .onRun( []( Model& m ) {
                       m.openPalette();
                       return std::vector<CommandRequest>();
                   } ) );

    table.add( Command( "app.abort", "Abort",
                        "Cancel the innermost thing and return to the "
                        "transcript." )
                   .notInMenu()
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

    /*
     * Then every module's -- the nine panels lens ships among them -- in
     * ModuleInfo::order, which is what keeps the menus, `M-x` and the
     * generated key page in the order they had when the panels were part
     * of the shell (module.hpp).
     */
    for( const Module* module : modules() ) {
        module->registerCommands( table );
    }

    /* A tile by its number, Borland's Alt-1 to Alt-9. Nine commands rather
     * than one, so that each is an ordinary binding; after everyone else's,
     * so that they do not bury the rest of `M-x`. */
    for( int n = 1; n <= 9; ++n ) {
        const std::string number = std::to_string( n );
        table.add( Command( "window.tile-" + number, "Tile " + number,
                            "Move focus to tile " + number + ", counting from "
                            "the top left. Tiles show their numbers while a "
                            "key is bound to this." )
                       .helpTopic( "tiling" )
                       .notInMenu()
                       .onRun( [ n ]( Model& m ) {
                           const std::vector<TileId> tiles = m.layout().tiles();
                           if( n > (int) tiles.size() ) {
                               m.setMessage( "there is no tile " + std::to_string( n ) );
                           } else {
                               m.layout().focus( tiles[ (std::size_t) ( n - 1 ) ] );
                           }
                           return std::vector<CommandRequest>();
                       } ) );
    }

    table.add( Command( "app.quit", "Quit",
                        "Leave lens. Retained queries are released and the "
                        "session is closed. Asks first if anything is "
                        "unsaved." )
                   .menu( "File", 90 )
                   .helpTopic( "quitting" )
                   .onRun( []( Model& m ) {
                       m.askQuit();
                       return std::vector<CommandRequest>();
                   } ) );
}

} // namespace lens
