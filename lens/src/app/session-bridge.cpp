/**
 * @file session-bridge.cpp
 */

#include "session-bridge.hpp"

#include "vault-unify-local-session.hpp"
#include "vault-unify-remote.hpp"

#include <chrono>

namespace lens {

/**
 * The sink the session delivers to.
 *
 * Called on the SESSION thread, so it does exactly one thing -- push onto a
 * guarded queue -- and never touches the model. Doing anything more here is
 * how a UI framework ends up being mutated from a background thread.
 */
class SessionBridge::Sink : public us::EventSink {
public:
    explicit Sink( SessionBridge* owner ) : m_owner( owner ) {}

    void onEvent( const us::Event& event ) override
    {
        std::lock_guard<std::mutex> guard( m_owner->m_mutex );
        Item item;
        item.event = event;
        m_owner->m_events.push_back( std::move( item ) );
    }

private:
    SessionBridge* m_owner;
};


SessionBridge::SessionBridge() = default;


SessionBridge::~SessionBridge()
{
    /*
     * A local engine is lens's own, and goes with it. A daemon's is not:
     * the world it holds is why it is a daemon, so quitting lens lets go of
     * the connection and leaves the world for the next front end, rather
     * than closing it (which would release everything, for everyone).
     */
    if( m_session && !m_remote ) {
        m_session->close();
    }
    /* Both hold it; the session goes -- and stops delivering -- before
     * the sink it delivers to does. */
    m_quiet = nullptr;
    m_session.reset();
}


std::string SessionBridge::start()
{
    /*
     * The engine's stderr trace prints several lines per resolution step and
     * is on by default. unify-run's REPL turns it off for exactly this
     * reason: it is invaluable when debugging the engine and it makes any
     * interactive front end unusable. Redirecting stderr instead would take
     * the diagnostics with it -- which is why the engine grew this switch in
     * the first place.
     */
    vault::unify::setDebugTraceEnabled( false );

    auto local = std::make_shared<vault::unify::session::LocalSession>();
    if( 0 != local->start() ) {
        return "cannot start the Unify engine";
    }
    m_quiet = [ local ]() {
        local->waitUntilQuiet();
        return true;
    };
    m_session = local;
    m_remote = false;
    subscribe();
    return std::string();
}


std::string SessionBridge::connect( const std::string& host, std::uint16_t port,
                                    const std::string& token )
{
    auto proxy = std::make_shared<vault::unify::remote::ProxySession>();
    vault::unify::remote::ProxySession::Options options;
    options.host = host;
    options.port = port;
    options.token = token;
    if( 0 != proxy->connect( options ) ) {
        return "cannot connect to " + host + ":" + std::to_string( port ) + ": "
             + proxy->lastError();
    }
    m_quiet = [ proxy ]() {
        return proxy->waitUntilQuiet( std::chrono::seconds( 60 ) );
    };
    /*
     * G7.3/G7.4: what happens to the connection goes into the same queue
     * as the events, at the point it happened -- a session that came back
     * replaced must be known to be before its first event is folded.
     */
    using Change = vault::unify::remote::ProxySession::LinkChange;
    proxy->setLinkObserver( [ this ]( const Change& change ) {
        Item item;
        item.link = true;
        item.lost = change.kind == Change::Kind::Lost;
        item.why = change.problem;
        item.starting = change.starting;
        if( change.kind == Change::Kind::Expired ) {
            item.how = Model::SessionReturn::Expired;
        } else if( change.kind == Change::Kind::Replaced ) {
            item.how = Model::SessionReturn::Replaced;
        }
        std::lock_guard<std::mutex> guard( m_mutex );
        m_events.push_back( std::move( item ) );
    } );
    m_session = proxy;
    m_remote = true;
    subscribe();
    return std::string();
}


void SessionBridge::subscribe()
{
    m_sink.reset( new Sink( this ) );
    m_session->subscribe( *m_sink, 0 );
    m_caps = m_session->describe();
}


void SessionBridge::issue( Model& model, const CommandRequest& request )
{
    if( !m_session ) {
        model.setMessage( "no session: lens was started without an engine" );
        return;
    }

    if( request.kind == "solve" ) {
        us::QueryOptions options;
        /*
         * A screenful, not everything. The transcript shows what fits and
         * asks for more when the user scrolls -- which is the back-pressure
         * of ARCHITECTURE.md section 5 made visible, and the reason a goal
         * with ten thousand solutions does not freeze the UI (G2.4).
         */
        options.initialDemand = 20;
        options.retain = true;

        /*
         * G6: F9. The debugger attached as the query starts -- it cannot be
         * later -- and the first batch of its steps asked for with it; the
         * rest as the Trace panel is read (G6.4).
         */
        const bool traced = request.index == 1 && m_caps.debug;
        if( traced ) {
            options.trace = true;
            options.initialTraceDemand = kTraceBatch;
        }

        const us::QueryId query = m_session->solve( request.text, options );

        /*
         * lens retains exactly one query: the one the Solutions and
         * Inspector panels show, so a truncated value can still be expanded
         * (G5.2). The one they stop showing is released here, or every
         * query run would hold its solutions in the core for the rest of
         * the session (G0.10) -- `retain = true` is a debt, and this is
         * where it is paid.
         */
        const us::QueryId previous =
            model.beginQuery( query, traced ? kTraceBatch : 0 );
        if( previous != us::kNoQuery ) {
            m_session->release( previous );
        }
        return;
    }

    if( request.kind == "inspect" ) {
        /*
         * The default budget again, applied from the node down: enough for
         * one more screenful of tree, and a node deeper than that is cut and
         * marked once more rather than flooding the Inspector.
         */
        m_session->inspect( (us::QueryId) request.handle, request.index,
                            us::ValuePath( request.valuePath.begin(),
                                           request.valuePath.end() ),
                            us::ValueBudget() );
        return;
    }

    if( request.kind == "define" ) {
        us::Origin origin;
        origin.kind = us::Origin::Kind::Transcript;
        model.noteWorldRequest(
            m_session->define( request.text, origin, us::OverwritePolicy::Append ),
            request.kind );
        return;
    }

    if( request.kind == "listing" ) {
        /*
         * Everything, builtins and synthesized clauses included: the
         * catalogue shows those as counted stubs (G3.1), and a stub cannot
         * count what was never listed. Paged at the core's size; the model
         * asks for the next page when `more` says there is one.
         */
        us::ListingFilter filter;
        filter.includeBuiltins = true;
        filter.includeSynthesized = true;
        filter.limit = m_caps.defaultListingPageSize;
        filter.offset = (std::uint32_t) request.index;
        m_session->listing( filter );
        return;
    }

    if( request.kind == "source" ) {
        us::PredicateKey key;
        key.name = request.text;
        key.arity = (std::uint32_t) request.index;
        key.module = (us::ModuleId) request.handle;
        m_session->source( key );
        return;
    }

    if( request.kind == "rule-source" ) {
        us::PredicateKey key;
        key.name = request.text;
        key.arity = (std::uint32_t) request.index;
        key.module = (us::ModuleId) request.handle;
        model.noteRuleRequest( m_session->source( key ), request.kind );
        return;
    }

    if( request.kind == "rule-define" ) {
        /* A rename's new half: all or nothing, so a text that does not parse
         * leaves nothing of it; the old name goes only after this. */
        const RuleChange& change = model.ruleChange();
        model.noteRuleRequest( m_session->define( change.newText, change.newOrigin,
                                                  us::OverwritePolicy::ReplacePredicates ),
                               request.kind );
        return;
    }

    if( request.kind == "rule-undefine" ) {
        const us::PredicateKey key = model.ruleChange().key;
        model.noteRuleRequest( m_session->undefine( key, key.module ), request.kind );
        return;
    }

    if( request.kind == "redefine" ) {
        /*
         * G3.3: the Source panel's edited definition. Under the policy its
         * selector chose -- ReplacePredicates by default, which is engine
         * item E3. The origin is the transcript's: these clauses were typed
         * by a person, whatever file the ones they replace came from.
         */
        us::Origin origin;
        origin.kind = us::Origin::Kind::Transcript;
        us::OverwritePolicy policy = us::OverwritePolicy::ReplacePredicates;
        if( request.index == 0 ) { policy = us::OverwritePolicy::Append; }
        if( request.index == 2 ) { policy = us::OverwritePolicy::Fail; }
        model.noteWorldRequest( m_session->define( request.text, origin, policy ),
                                request.kind );
        return;
    }

    if( request.kind == "undo" ) {
        /*
         * G3.8: the newest entry's inverse, as ordinary requests -- the old
         * text under its OLD origin, so a module's predicate goes back to
         * its module (the core honours a module origin's file and line).
         */
        const WorldUndoState& undo = model.worldUndo();
        if( undo.entries.empty() ) { return; }
        const UndoEntry entry = undo.entries.back();
        for( const UndoInverse& inverse : entry.inverse ) {
            us::RequestId req = us::kNoRequest;
            if( inverse.kind == UndoInverse::Kind::Undefine ) {
                req = m_session->undefine( inverse.key, inverse.key.module );
            } else {
                req = m_session->define( inverse.text, inverse.origin,
                                         us::OverwritePolicy::ReplacePredicates );
            }
            model.noteWorldRequest( req, "undo" );
        }
        return;
    }

    /*
     * G4. Each answer -- Saved, Loaded, Defined, or Failed -- is matched to
     * its request by id, so the transcript can say "load x failed" rather
     * than a bare reason, and an insert's Defined is not taken for F3's.
     * The path goes as typed: it resolves on the core's filesystem
     * (SESSION-API.md section 7) -- lens's own, or, with --connect, the
     * daemon's (G7.5), which the Image panel says.
     */
    if( request.kind == "save" ) {
        us::SaveOptions options;
        options.startupGoal = request.text;
        options.compact = request.index == 1;   // image.compact
        model.noteImageRequest( m_session->save( request.path, options ),
                                request.kind, request.path );
        return;
    }

    if( request.kind == "load" ) {
        model.noteImageRequest( m_session->load( request.path ),
                                request.kind, request.path );
        return;
    }

    if( request.kind == "insert" ) {
        us::OverwritePolicy policy = us::OverwritePolicy::ReplacePredicates;
        if( request.index == 0 ) { policy = us::OverwritePolicy::Append; }
        if( request.index == 2 ) { policy = us::OverwritePolicy::Fail; }
        const us::RequestId req = m_session->insert( request.path, policy );
        model.noteImageRequest( req, request.kind, request.path );
        /*
         * A world request of lens's own, as a define is: the generation it
         * moves is accounted for, and an undo entry for a predicate the
         * file redefines can no longer be trusted (G3.8).
         */
        model.noteWorldRequest( req, request.kind );
        return;
    }

    if( request.kind == "startup" ) {
        m_session->startup( request.text );
        return;
    }

    if( request.kind == "history" ) {
        us::HistoryFilter filter;
        filter.limit = (std::uint32_t) request.index;
        model.image().historyRequest = m_session->history( filter );
        return;
    }

    if( request.kind == "journal" ) {
        /* G4.13: index says what to do with a journal found there. */
        us::FoundJournal found = us::FoundJournal::Ask;
        if( request.index == 1 ) { found = us::FoundJournal::Recover; }
        if( request.index == 2 ) { found = us::FoundJournal::SetAside; }
        model.noteImageRequest( m_session->journal( request.path, found ),
                                request.kind, request.path );
        return;
    }

    if( request.kind == "release" ) {
        /* The query the panels stopped showing when a load's startup goal
         * took its place -- as `solve` releases the one it replaces. */
        m_session->release( (us::QueryId) request.handle );
        return;
    }

    if( request.kind == "cancel" ) {
        m_session->cancel( (us::QueryId) request.handle );
        return;
    }

    /*
     * G6. Each debug command's request id is noted, so the Failed a core
     * answers it with -- `debug: false`, a step at a query not halted, a
     * breakpoint on nothing -- is put down to it (G6.3).
     */
    if( request.kind == "debug" ) {
        const us::QueryId query = (us::QueryId) request.handle;
        us::DebugCommand command = us::Continue{ query };
        if( request.text == "step" ) { command = us::Step{ query }; }
        if( request.text == "over" ) { command = us::StepOver{ query }; }
        model.noteDebugRequest( m_session->debug( command ), request.text );
        return;
    }

    if( request.kind == "breakpoint" ) {
        us::PredicateKey key;
        key.name = request.text;
        key.arity = (std::uint32_t) request.index;
        const bool add = request.handle == 1;
        us::DebugCommand command = us::RemoveBreakpoint{ key };
        if( add ) { command = us::AddBreakpoint{ key }; }
        model.noteDebugRequest( m_session->debug( command ), add ? "add" : "remove",
                                key );
        return;
    }

    if( request.kind == "demand-trace" ) {
        model.noteDebugRequest(
            m_session->demand( (us::QueryId) request.handle, us::Stream::Trace,
                               kTraceBatch ),
            "trace" );
        return;
    }

    if( request.kind == "demand" ) {
        m_session->demand( (us::QueryId) request.handle,
                           us::Stream::Solutions, 20 );
        return;
    }

    /*
     * Reported rather than dropped. A command that asked for something the
     * bridge does not implement is a bug in one of them, and silence makes
     * it look like the engine ignored the user.
     */
    model.setMessage( "unhandled request kind '" + request.kind + "'" );
}


std::size_t SessionBridge::deliver( Model& model )
{
    std::deque<Item> items;
    {
        std::lock_guard<std::mutex> guard( m_mutex );
        items.swap( m_events );
    }
    for( const Item& item : items ) {
        if( !item.link ) {
            model.foldSession( item.event );
        } else if( item.lost ) {
            model.sessionLost( item.why );
        } else {
            /* A replaced core may be another build: ask it again. */
            m_caps = m_session->describe();
            /* An Expired refines the Resumed before it, which said what
             * went to the session on that connection. */
            if( item.how != Model::SessionReturn::Expired ) {
                m_starting = item.starting;
            }
            model.sessionBack( item.how, m_caps, m_starting );
        }
    }
    return items.size();
}


bool SessionBridge::settle()
{
    return !m_quiet || m_quiet();
}

} // namespace lens
