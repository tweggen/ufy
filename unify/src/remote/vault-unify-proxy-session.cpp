/**
 * @file vault-unify-proxy-session.cpp
 *
 * ProxySession: a Session whose core is a SessionServer on the other end
 * of a TCP connection. See vault-unify-remote.hpp for what it promises.
 *
 * Threads. A caller's request is encoded and queued, and the call returns:
 * nothing a caller does waits on the network, connect() and
 * waitUntilQuiet() excepted, which are not Session calls. A writer sends
 * what is queued, and makes a new connection when the old one is gone and
 * there is something to send. A reader per connection delivers the events
 * to the subscribed sink -- the "session's own thread" the boundary
 * promises a sink is called on.
 *
 * Losing a connection loses nothing. What goes out is one ordered queue,
 * and three kinds of thing are in it:
 *
 *  - Requests (and Close) are numbered, `cseq`, and kept once written until
 *    the server acknowledges them: one written just as the connection
 *    failed may never have arrived. A new connection sends again those
 *    after the last the server says it had (Welcome::received), first.
 *  - A subscription belongs to a connection, so a new connection makes one
 *    again: from the last event delivered, or from where the server said
 *    the subscription began (Subscribed::from) if none was yet -- the
 *    events published while the proxy was away are replayed, or the
 *    server says they are gone.
 *  - Sync points not yet answered are asked again, after the requests, so
 *    that a sync point still comes after everything asked before it.
 */

#include "vault-unify-remote.hpp"
#include "vault-unify-frame.hpp"

#include <boost/asio/connect.hpp>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <type_traits>

namespace vault {
namespace unify {
namespace remote {

namespace {

std::uint64_t randomClientId()
{
    std::random_device rd;
    std::uint64_t id = 0;
    while ( id == 0 ) {
        id = ( static_cast<std::uint64_t>( rd() ) << 32 ) ^ rd();
    }
    return id;
}

/** One thing to send. */
struct Outgoing {
    enum class Kind { Request, Subscribe, Sync, Ping };
    Kind          kind = Kind::Request;
    std::uint64_t number = 0;   //!< a request's cseq, a sync's token
    std::string   frame;
    us::QueryId   query = us::kNoQuery;   //!< a Solve's: the query it begins
};

} // namespace

struct ProxySession::Impl {
    Options          opt;
    asio::io_context io;
    std::uint64_t    client = randomClientId();

    mutable std::mutex      m;
    std::condition_variable cv;
    std::string             error;

    us::Capabilities caps;
    std::uint64_t    sessionId = 0;

    // -- the connection, under m ----------------------------------------------
    std::unique_ptr<Link> socket;
    bool        connected = false;   //!< `socket` is live and its reader reading
    bool        closed = false;      //!< close() was called
    bool        stopping = false;    //!< the destructor runs
    std::thread reader;
    std::thread writer;
    std::thread::id readerId;

    // -- what is to be sent, under m ------------------------------------------
    std::deque<Outgoing> queue;      //!< in order; the writer sends the front
    std::deque<Outgoing> unacked;    //!< requests written, not acknowledged
    /** The last request acknowledged. The reader may see the Ack before the
     *  writer, back from the write, has put the request into `unacked`; one
     *  put there after its Ack would stay, and go to the next daemon too. */
    std::uint64_t ackedUpTo = 0;
    std::set<std::uint64_t> askedSyncs;   //!< sync tokens written, not answered
    std::uint64_t nextCseq = 1;
    /**
     * Request ids and query ids are counted apart, as LocalSession counts
     * them: a query's id is shown to the user ("query 1" in the Trace
     * panel), and a remote session's first query is query 1 as well.
     */
    std::uint64_t nextId = 1;
    std::uint64_t nextQueryId = 1;

    // -- delivery, under m ----------------------------------------------------
    us::EventSink* sink = nullptr;
    int            delivering = 0;
    bool           awaitingMarker = false;   //!< resuming: drop until Subscribed
    std::uint64_t  markerToken = 0;
    std::uint64_t  nextSubscribeToken = 0;
    us::Seq        resumePoint = 0;          //!< where a new connection resumes...
    bool           haveResumePoint = false;  //!< ...if there is one yet...
    bool           provisional = false;      //!< ...or only a guess, until Subscribed
    us::Seq        knownSeq = 0;             //!< the latest seq the server has said

    // -- sync points, under m -------------------------------------------------
    std::uint64_t nextSyncToken = 0;
    std::uint64_t settledUpTo = 0;

    // -- is the server still there, under m --------------------------------------
    std::chrono::steady_clock::time_point lastHeard;    //!< any frame from it
    std::chrono::steady_clock::time_point lastPinged;   //!< our last heartbeat
    std::string silence;   //!< why the writer let the connection go, if it did

    // -- what the front end is told of the connection, under m -----------------
    std::function<void( const LinkChange& )> observer;   //!< called without m
    bool    announcedLost = false;   //!< a Lost was told, and no return yet
    bool    welcomedBack = false;    //!< this connection resumed its session
    us::Seq markerFrom = 0;          //!< the resume point the marker answers
    bool    markerResumes = false;   //!< ...and whether the proxy resumed by itself

    /** Tell the observer, if there is one. Without m. */
    void tell( const LinkChange& change )
    {
        std::function<void( const LinkChange& )> o;
        {
            std::lock_guard<std::mutex> g( m );
            o = observer;
        }
        if ( o ) {
            o( change );
        }
    }

    /**
     * The connection is gone: say so once, unless the proxy is going too.
     * Under m; returns whether to tell, which the caller does without it.
     */
    bool loseLocked()
    {
        connected = false;
        if ( announcedLost || closed || stopping ) {
            return false;
        }
        announcedLost = true;
        return true;
    }

    // ---------------------------------------------------------------------------

    void adoptCapabilities( const us::Capabilities& from )
    {
        caps = from;
        // Where the core is, as the front end should label its paths
        // (SESSION-API.md section 7): not where the core thinks it is.
        caps.location = "remote:" + opt.host;
    }

    /** A Subscribe, which awaits its marker if it resumes. Under m. */
    Outgoing subscription( us::Seq from, bool resume, bool automatic = false )
    {
        Subscribe sub;
        sub.token = ++nextSubscribeToken;
        sub.resumeFrom = from;
        sub.resume = resume;
        markerToken = sub.token;
        markerFrom = from;
        markerResumes = resume && automatic;
        awaitingMarker = resume;
        Outgoing o;
        o.kind = Outgoing::Kind::Subscribe;
        o.number = sub.token;
        o.frame = encode( ClientMessage( sub ) );
        return o;
    }

    Outgoing syncPoint( std::uint64_t token )
    {
        Sync sync;
        sync.token = token;
        sync.quiet = true;
        Outgoing o;
        o.kind = Outgoing::Kind::Sync;
        o.number = token;
        o.frame = encode( ClientMessage( sync ) );
        return o;
    }

    /**
     * Connect and shake hands. On success the connection is current, its
     * reader started, and the queue begun again as the file comment says.
     * Called by connect() and by the writer, never with m.
     */
    bool open( std::string& problem )
    {
        std::unique_ptr<Link> s( new Link( tcp::socket( io ) ) );
        boost::system::error_code ec;
        tcp::resolver resolver( io );
        const auto endpoints = resolver.resolve( opt.host, std::to_string( opt.port ), ec );
        if ( !ec ) {
            asio::connect( s->socket(), endpoints, ec );
        }
        if ( ec ) {
            problem = "cannot connect to " + opt.host + ":" + std::to_string( opt.port )
                      + ": " + ec.message();
            return false;
        }
        s->socket().set_option( tcp::no_delay( true ), ec );

        Hello hello;
        hello.token = opt.token;
        hello.client = client;
        {
            std::lock_guard<std::mutex> g( m );
            hello.session = sessionId;
        }
        std::string payload;
        ServerMessage answer;
        if ( !writeFrame( *s, encode( ClientMessage( hello ) ), problem )
             || !readFrame( *s, payload, problem )
             || !decode( payload, answer, problem ) ) {
            problem = "no handshake with " + opt.host + ":" + std::to_string( opt.port )
                      + ": " + problem;
            return false;
        }
        if ( const Refused* refused = std::get_if<Refused>( &answer ) ) {
            problem = "the server refused the connection: " + refused->reason;
            return false;
        }
        const Welcome* welcome = std::get_if<Welcome>( &answer );
        if ( !welcome ) {
            problem = "the server did not answer the handshake";
            return false;
        }

        std::unique_lock<std::mutex> g( m );
        adoptCapabilities( welcome->caps );
        // Back from a loss: to the session it had, or to another one.
        const bool returning = announcedLost;
        const bool replaced = returning && sessionId != 0 && sessionId != welcome->session;
        announcedLost = false;
        welcomedBack = welcome->resumed;
        sessionId = welcome->session;
        knownSeq = welcome->seq;

        // Begin the queue again: the subscription, the requests the server
        // has not had, the sync points not answered -- then what was queued.
        std::deque<Outgoing> fresh;
        if ( sink && !closed ) {
            fresh.push_back( subscription( resumePoint, haveResumePoint, true ) );
        }
        for ( Outgoing& o : unacked ) {
            if ( o.number > welcome->received ) {
                fresh.push_back( std::move( o ) );
            }
        }
        unacked.clear();
        for ( std::uint64_t token : askedSyncs ) {
            fresh.push_back( syncPoint( token ) );
        }
        askedSyncs.clear();
        for ( Outgoing& o : queue ) {
            // A sync point answered meanwhile on the old connection need
            // not be asked again; one not, will be, just above. A queued
            // subscription is the one made first: it is the current sink
            // and resume point, and asking twice would replay twice.
            if ( ( o.kind == Outgoing::Kind::Sync && o.number <= settledUpTo )
                 || o.kind == Outgoing::Kind::Subscribe
                 || o.kind == Outgoing::Kind::Ping ) {   // the old connection's
                continue;
            }
            fresh.push_back( std::move( o ) );
        }
        queue.swap( fresh );
        std::vector<us::QueryId> starting;
        for ( const Outgoing& o : queue ) {
            if ( o.query != us::kNoQuery ) {
                starting.push_back( o.query );
            }
        }

        socket = std::move( s );
        connected = true;
        lastHeard = lastPinged = std::chrono::steady_clock::now();
        silence.clear();
        Link* live = socket.get();
        cv.notify_all();

        // Told before the reader starts, so before any event it delivers.
        if ( returning ) {
            g.unlock();
            LinkChange change;
            change.kind = replaced ? LinkChange::Kind::Replaced : LinkChange::Kind::Resumed;
            change.starting = std::move( starting );
            tell( change );
            g.lock();
        }
        reader = std::thread( [ this, live ]() { readLoop( *live ); } );
        return true;
    }

    /** Let the last connection go: its reader stopped, its socket closed. Without m. */
    void retire()
    {
        std::thread old;
        {
            std::lock_guard<std::mutex> g( m );
            if ( socket ) {
                socket->cancel();
            }
            old = std::move( reader );
        }
        if ( old.joinable() ) {
            old.join();
        }
        std::lock_guard<std::mutex> g( m );
        if ( socket ) {
            boost::system::error_code ignored;
            socket->socket().close( ignored );
            socket.reset();
        }
        connected = false;
    }

    void readLoop( Link& s )
    {
        {
            std::lock_guard<std::mutex> g( m );
            readerId = std::this_thread::get_id();
        }
        std::string payload;
        std::string problem;
        for ( ;; ) {
            ServerMessage message;
            if ( !readFrame( s, payload, problem ) || !decode( payload, message, problem ) ) {
                break;
            }
            {
                std::lock_guard<std::mutex> g( m );
                lastHeard = std::chrono::steady_clock::now();
            }
            if ( us::Event* e = std::get_if<us::Event>( &message ) ) {
                deliver( *e );
            } else if ( const Ack* ack = std::get_if<Ack>( &message ) ) {
                std::lock_guard<std::mutex> g( m );
                ackedUpTo = std::max( ackedUpTo, ack->cseq );
                while ( !unacked.empty() && unacked.front().number <= ack->cseq ) {
                    unacked.pop_front();
                }
            } else if ( const Settled* settled = std::get_if<Settled>( &message ) ) {
                std::lock_guard<std::mutex> g( m );
                adoptCapabilities( settled->caps );
                if ( settled->seq > knownSeq ) {
                    knownSeq = settled->seq;
                }
                if ( settled->token > settledUpTo ) {
                    settledUpTo = settled->token;
                }
                askedSyncs.erase( askedSyncs.begin(), askedSyncs.upper_bound( settledUpTo ) );
                cv.notify_all();
            } else if ( const Subscribed* sub = std::get_if<Subscribed>( &message ) ) {
                bool expired = false;
                {
                    std::lock_guard<std::mutex> g( m );
                    if ( sub->token == markerToken ) {
                        const bool awaitingResume = awaitingMarker;
                        awaitingMarker = false;
                        // A resume the server honoured begins where it was
                        // asked to; one it refused, at its own seq. Told for
                        // the session it had only: one replaced was told so.
                        const bool refused = awaitingResume && sub->from != markerFrom;
                        expired = refused && markerResumes && welcomedBack;
                        // A refused resume begins the subscription where the
                        // server says; the old point is another stream's, or
                        // one it no longer has.
                        if ( !haveResumePoint || provisional || refused ) {
                            resumePoint = sub->from;
                            haveResumePoint = true;
                            provisional = false;
                        }
                    }
                }
                if ( expired ) {
                    LinkChange change;
                    change.kind = LinkChange::Kind::Expired;
                    tell( change );
                }
            } else {
                // A second Welcome, or a Refused, mid-conversation.
                break;
            }
        }
        bool lost = false;
        {
            std::lock_guard<std::mutex> g( m );
            if ( socket.get() == &s ) {
                lost = loseLocked();
                s.cancel();
                if ( !silence.empty() ) {
                    problem = silence;
                }
            }
            cv.notify_all();
        }
        if ( lost ) {
            LinkChange change;
            change.kind = LinkChange::Kind::Lost;
            change.problem = problem;
            tell( change );
        }
    }

    void deliver( const us::Event& event )
    {
        us::EventSink* target = nullptr;
        {
            std::lock_guard<std::mutex> g( m );
            if ( closed || awaitingMarker || !sink ) {
                return;
            }
            target = sink;
            resumePoint = event.header.seq;
            haveResumePoint = true;
            provisional = false;
            if ( event.header.seq > knownSeq ) {
                knownSeq = event.header.seq;
            }
            ++delivering;
        }
        // Without the lock: a sink that issues a request from onEvent is
        // the normal case.
        target->onEvent( event );
        std::lock_guard<std::mutex> g( m );
        --delivering;
        cv.notify_all();
    }

    /** Wait, under `g`, until no event is being handed to the old sink. */
    void handOver( std::unique_lock<std::mutex>& g )
    {
        if ( std::this_thread::get_id() != readerId ) {
            cv.wait( g, [ this ]() { return delivering == 0; } );
        }
    }

    /**
     * A lost connection is made again not only for what is queued, but for
     * what is owed: requests not acknowledged and sync points not answered,
     * which went out on it and may never have arrived, and the events of a
     * subscription, which stop until it is back. Under m.
     */
    bool mustReconnect() const
    {
        return !connected && !closed
               && ( sink || !unacked.empty() || !askedSyncs.empty() );
    }

    /**
     * The heartbeat, under m: a sync point asked when nothing has been
     * heard for a while, and the connection let go when nothing has been
     * heard for longer. Not while a quiet sync point is outstanding.
     */
    void heartbeatLocked()
    {
        if ( !connected || opt.heartbeat.count() <= 0 || !askedSyncs.empty() ) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if ( opt.deadAfter.count() > 0 && now - lastHeard >= opt.deadAfter ) {
            silence = "nothing heard from " + opt.host + ":" + std::to_string( opt.port )
                      + " for "
                      + std::to_string( std::chrono::duration_cast<std::chrono::seconds>(
                                            now - lastHeard ).count() )
                      + " s";
            socket->cancel();   // the reader tells it, as Lost
            return;
        }
        if ( now - lastHeard >= opt.heartbeat && now - lastPinged >= opt.heartbeat ) {
            Sync ping;
            ping.token = ++nextSyncToken;
            ping.quiet = false;
            Outgoing o;
            o.kind = Outgoing::Kind::Ping;
            o.number = ping.token;
            o.frame = encode( ClientMessage( ping ) );
            queue.push_back( std::move( o ) );
            lastPinged = now;
        }
    }

    void writeLoop()
    {
        for ( ;; ) {
            std::string frame;
            Link* s = nullptr;
            bool reconnect = false;
            {
                std::unique_lock<std::mutex> g( m );
                const auto ready = [ this ]() {
                    return stopping || !queue.empty() || mustReconnect();
                };
                if ( opt.heartbeat.count() > 0 ) {
                    // Woken often enough to notice a silence in time.
                    const auto tick = std::max( std::chrono::milliseconds( 10 ),
                                                std::min( opt.heartbeat, opt.deadAfter ) / 4 );
                    while ( !ready() ) {
                        cv.wait_for( g, tick );
                        heartbeatLocked();
                    }
                } else {
                    cv.wait( g, ready );
                }
                // And while there is always something to send: a server that
                // takes it all and answers nothing is as gone as a silent one.
                heartbeatLocked();
                if ( stopping && ( queue.empty() || !connected ) ) {
                    return;
                }
                if ( connected ) {
                    frame = queue.front().frame;
                    s = socket.get();
                } else {
                    reconnect = true;
                }
            }
            if ( reconnect ) {
                retire();
                std::string problem;
                if ( !open( problem ) ) {
                    std::unique_lock<std::mutex> g( m );
                    error = problem;
                    // Try again shortly, unless told to stop meanwhile.
                    cv.wait_for( g, std::chrono::milliseconds( 100 ),
                                 [ this ]() { return stopping; } );
                }
                continue;
            }
            std::string problem;
            const bool written = writeFrame( *s, frame, problem );
            std::unique_lock<std::mutex> g( m );
            if ( !written ) {
                // Left at the front, and sent again on the next connection.
                const bool lost = loseLocked();
                if ( !silence.empty() ) {
                    problem = silence;
                }
                error = problem;
                if ( lost ) {
                    g.unlock();
                    LinkChange change;
                    change.kind = LinkChange::Kind::Lost;
                    change.problem = problem;
                    tell( change );
                }
                continue;
            }
            Outgoing sent = std::move( queue.front() );
            queue.pop_front();
            if ( sent.kind == Outgoing::Kind::Request ) {
                if ( sent.number > ackedUpTo ) {
                    unacked.push_back( std::move( sent ) );
                }
            } else if ( sent.kind == Outgoing::Kind::Sync && sent.number > settledUpTo ) {
                askedSyncs.insert( sent.number );
            }
        }
    }

    /** Queue a request; nothing is queued once the session is closed. Under m. */
    void queueRequestLocked( const ClientMessage& message, std::uint64_t cseq,
                             us::QueryId query = us::kNoQuery )
    {
        Outgoing o;
        o.kind = Outgoing::Kind::Request;
        o.number = cseq;
        o.query = query;
        o.frame = encode( message );
        queue.push_back( std::move( o ) );
        cv.notify_all();
    }

    std::uint64_t request( RequestBody body )
    {
        std::lock_guard<std::mutex> g( m );
        Request r;
        r.id = std::holds_alternative<Solve>( body ) ? nextQueryId++ : nextId++;
        if ( closed ) {
            return r.id;
        }
        r.cseq = nextCseq++;
        const bool solve = std::holds_alternative<Solve>( body );
        r.body = std::move( body );
        queueRequestLocked( r, r.cseq, solve ? r.id : us::kNoQuery );
        return r.id;
    }
};

ProxySession::ProxySession() : m_impl( new Impl() ) {}

ProxySession::~ProxySession()
{
    Impl& p = *m_impl;
    {
        std::lock_guard<std::mutex> g( p.m );
        p.stopping = true;
        p.cv.notify_all();
    }
    if ( p.writer.joinable() ) {
        p.writer.join();
    }
    p.retire();
}

int ProxySession::connect( const Options& options )
{
    Impl& p = *m_impl;
    p.opt = options;
    p.nextId = options.firstId == 0 ? 1 : options.firstId;
    p.nextQueryId = p.nextId;
    std::string problem;
    if ( !p.open( problem ) ) {
        std::lock_guard<std::mutex> g( p.m );
        p.error = problem;
        return -1;
    }
    p.writer = std::thread( [ &p ]() { p.writeLoop(); } );
    return 0;
}

std::string ProxySession::lastError() const
{
    std::lock_guard<std::mutex> g( m_impl->m );
    return m_impl->error;
}

bool ProxySession::waitUntilQuiet( std::chrono::milliseconds timeout )
{
    Impl& p = *m_impl;
    std::unique_lock<std::mutex> g( p.m );
    if ( p.closed ) {
        return false;
    }
    const std::uint64_t token = ++p.nextSyncToken;
    p.queue.push_back( p.syncPoint( token ) );
    p.cv.notify_all();
    return p.cv.wait_for( g, timeout, [ &p, token ]() {
        return p.settledUpTo >= token || p.closed;
    } ) && p.settledUpTo >= token;
}

void ProxySession::setLinkObserver( std::function<void( const LinkChange& )> observer )
{
    std::lock_guard<std::mutex> g( m_impl->m );
    m_impl->observer = std::move( observer );
}

bool ProxySession::connected() const
{
    std::lock_guard<std::mutex> g( m_impl->m );
    return m_impl->connected;
}

void ProxySession::dropConnection()
{
    std::lock_guard<std::mutex> g( m_impl->m );
    if ( m_impl->socket ) {
        m_impl->socket->cancel();
    }
}

us::Capabilities ProxySession::describe() const
{
    std::lock_guard<std::mutex> g( m_impl->m );
    return m_impl->caps;
}

void ProxySession::close()
{
    Impl& p = *m_impl;
    std::unique_lock<std::mutex> g( p.m );
    if ( p.closed ) {
        return;
    }
    Close c;
    c.cseq = p.nextCseq++;
    p.queueRequestLocked( c, c.cseq );
    p.closed = true;
    p.handOver( g );
    p.sink = nullptr;
    // Closing releases every retained query (Session::close); the counters
    // say so now, not at a sync point that will never come.
    p.caps.retainedQueries = 0;
    p.caps.liveRequests = 0;
    p.cv.notify_all();
}

void ProxySession::subscribe( us::EventSink& sink, us::Seq resumeFrom )
{
    Impl& p = *m_impl;
    std::unique_lock<std::mutex> g( p.m );
    if ( p.closed ) {
        return;
    }
    p.handOver( g );
    p.sink = &sink;
    // From now on begins no earlier than the last seq the server has said:
    // a guess, made exact when the server confirms (Subscribed::from), but
    // a safe one -- a connection lost before then resumes there and misses
    // nothing, at worst bringing an event or two from just before.
    p.resumePoint = resumeFrom != 0 ? resumeFrom : p.knownSeq;
    p.haveResumePoint = true;
    p.provisional = resumeFrom == 0;
    p.queue.push_back( p.subscription( resumeFrom, resumeFrom != 0 ) );
    p.cv.notify_all();
}

us::RequestId ProxySession::define( std::string text, us::Origin origin,
                                    us::OverwritePolicy policy )
{
    return m_impl->request( Define{ std::move( text ), origin, policy } );
}

us::RequestId ProxySession::undefine( us::PredicateKey key, us::ModuleId scope )
{
    return m_impl->request( Undefine{ std::move( key ), scope } );
}

us::RequestId ProxySession::listing( us::ListingFilter filter )
{
    return m_impl->request( ListingQ{ std::move( filter ) } );
}

us::RequestId ProxySession::source( us::PredicateKey key )
{
    return m_impl->request( Source{ std::move( key ) } );
}

us::QueryId ProxySession::solve( std::string goalText, us::QueryOptions options )
{
    return m_impl->request( Solve{ std::move( goalText ), options } );
}

us::RequestId ProxySession::demand( us::QueryId query, us::Stream stream, std::uint32_t n )
{
    return m_impl->request( Demand{ query, stream, n } );
}

us::RequestId ProxySession::cancel( us::QueryId query )
{
    return m_impl->request( Cancel{ query } );
}

us::RequestId ProxySession::release( us::QueryId query )
{
    return m_impl->request( Release{ query } );
}

us::RequestId ProxySession::inspect( us::QueryId query, std::uint64_t solutionIndex,
                                     us::ValuePath path, us::ValueBudget budget )
{
    return m_impl->request( Inspect{ query, solutionIndex, std::move( path ), budget } );
}

us::RequestId ProxySession::save( std::string path, us::SaveOptions options )
{
    return m_impl->request( Save{ std::move( path ), std::move( options ) } );
}

us::RequestId ProxySession::load( std::string path )
{
    return m_impl->request( Load{ std::move( path ) } );
}

us::RequestId ProxySession::insert( std::string path, us::OverwritePolicy policy )
{
    return m_impl->request( Insert{ std::move( path ), policy } );
}

us::RequestId ProxySession::journal( std::string path, us::FoundJournal found )
{
    return m_impl->request( Journal{ std::move( path ), found } );
}

us::RequestId ProxySession::startup( std::string goal )
{
    return m_impl->request( Startup{ std::move( goal ) } );
}

us::RequestId ProxySession::history( us::HistoryFilter filter )
{
    return m_impl->request( HistoryQ{ filter } );
}

us::RequestId ProxySession::debug( us::DebugCommand command )
{
    return m_impl->request( Debug{ std::move( command ) } );
}

} // namespace remote
} // namespace unify
} // namespace vault
