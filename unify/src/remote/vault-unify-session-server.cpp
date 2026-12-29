/**
 * @file vault-unify-session-server.cpp
 *
 * SessionServer: one Session, served over TCP to one ProxySession at a
 * time. See vault-unify-remote.hpp for what it adds to the session it
 * serves; the comments here are about how.
 *
 * Threads. One accepts; each connection it accepts gets a thread of its
 * own, which shakes hands and then reads the client's messages and calls
 * the session, and a writer, which sends what is queued for it. The
 * session delivers its events on a thread of its own, into onEvent(),
 * which numbers them, keeps the last few, and queues them for the current
 * connection if it has subscribed.
 *
 * One connection is current at a time, serving one client -- one front end.
 * Another client is refused while it is connected. The same client, coming
 * back, takes over: its new connection shuts the old one down and takes
 * its place. That is what lets a client return while its old connection
 * is still half open -- the network having failed in a way TCP has not
 * noticed -- and it needs no timeout to be right. (Two clients that both
 * took over would take the session from each other for ever, each
 * reconnecting in turn; hence the refusal.)
 *
 * One lock, `m`, over the id maps, the numbering, the kept events and which
 * connection is current. A request is made to the session WITH it held, and
 * its id recorded before it is let go: the session announces a request
 * (Started) before the call returns, on its own thread, and that event
 * must not be numbered and sent before the server knows whose it is. The
 * session's thread waits in onEvent() meanwhile, holding nothing of the
 * session's, so the wait is short and cannot deadlock -- as long as nothing
 * that waits for the session's thread (its `quiet`) is called with `m` held.
 */

#include "vault-unify-remote.hpp"
#include "vault-unify-frame.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <list>
#include <set>
#include <mutex>
#include <random>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <variant>

namespace vault {
namespace unify {
namespace remote {

namespace {

/** Where the session's events go once the server has let it go. */
class NullSink : public us::EventSink {
public:
    void onEvent( const us::Event& ) override {}
};

NullSink g_nullSink;

/**
 * At most this many connections may be shaking hands at once; one more is
 * closed unanswered. A connection that never says hello holds a thread
 * until the server stops, and this is the bound on how many can.
 */
constexpr std::size_t kMaxHandshakes = 8;

/** At most this many clients' last requests are remembered; see Impl::received. */
constexpr std::size_t kMaxClients = 64;

/** At most this many request ids are remembered; see mapRequest(). */
constexpr std::size_t kMaxMappedRequests = 65536;

/** A query id the session never gave: what an id the client never had becomes. */
constexpr us::QueryId kUnknownQuery = ~std::uint64_t( 0 ) >> 1;

/** Compare without stopping at the first difference: a token is a secret. */
bool sameSecret( const std::string& a, const std::string& b )
{
    unsigned char diff = a.size() == b.size() ? 0 : 1;
    const std::size_t n = a.size() < b.size() ? a.size() : b.size();
    for ( std::size_t i = 0; i < n; ++i ) {
        diff |= static_cast<unsigned char>( a[ i ] ^ b[ i ] );
    }
    return diff == 0;
}

std::uint64_t randomSessionId()
{
    std::random_device rd;
    std::uint64_t id = 0;
    while ( id == 0 ) {
        id = ( static_cast<std::uint64_t>( rd() ) << 32 ) ^ rd();
    }
    return id;
}

} // namespace

/** One client's connection: its socket and what is queued for it. */
struct Connection {
    explicit Connection( tcp::socket s ) : link( std::move( s ) ) {}

    Link link;

    std::mutex              qm;
    std::condition_variable cv;
    std::deque<std::string> out;
    bool                    stopping = false;
    std::thread             writer;

    bool subscribed = false;   //!< under the server's `m`
    bool resumable = false;    //!< its Hello came back to this session
    std::uint64_t client = 0;  //!< the proxy, as its Hello named it

    void enqueue( std::string frame )
    {
        std::lock_guard<std::mutex> g( qm );
        out.push_back( std::move( frame ) );
        cv.notify_one();
    }

    void startWriter()
    {
        writer = std::thread( [ this ]() {
            for ( ;; ) {
                std::string frame;
                {
                    std::unique_lock<std::mutex> g( qm );
                    cv.wait( g, [ this ]() { return stopping || !out.empty(); } );
                    if ( out.empty() ) {
                        return;
                    }
                    frame = std::move( out.front() );
                    out.pop_front();
                }
                std::string error;
                if ( !writeFrame( link, frame, error ) ) {
                    // The reader notices too, and ends the connection.
                    link.cancel();
                    return;
                }
            }
        } );
    }

    /** Send what is queued, then stop. */
    void stopWriter()
    {
        {
            std::lock_guard<std::mutex> g( qm );
            stopping = true;
            cv.notify_one();
        }
        if ( writer.joinable() ) {
            writer.join();
        }
    }
};

struct SessionServer::Impl : public us::EventSink {
    us::SessionPtr session;
    Options        opt;
    std::uint64_t  sessionId = randomSessionId();

    asio::io_context               io;
    std::unique_ptr<tcp::acceptor> acceptor;
    std::thread                    acceptThread;
    std::atomic<bool>              stopping{ false };
    std::uint16_t                  boundPort = 0;
    bool                           started = false;

    mutable std::mutex m;
    std::string        error;

    // -- ids, under m ---------------------------------------------------------
    std::unordered_map<std::uint64_t, std::uint64_t> requestToClient;
    std::deque<std::uint64_t>                        requestOrder;
    std::unordered_map<us::QueryId, us::QueryId>     queryToClient;
    std::unordered_map<us::QueryId, us::QueryId>     queryToServer;
    /**
     * Whose ids those are. Every proxy numbers from the same start, so when
     * a different front end connects -- a second `unify-lens --connect`
     * after the first quit -- the last one's are forgotten: its queries'
     * events would otherwise be put down to the new one's queries of the
     * same number. Kept across the same front end's reconnects.
     */
    std::uint64_t                                    mappedClient = 0;

    // -- what each client has sent, under m -----------------------------------
    /**
     * The last request `cseq` had from each client, so that one sent again
     * on a new connection is acknowledged and not passed on twice.
     */
    std::unordered_map<std::uint64_t, std::uint64_t> received;
    std::deque<std::uint64_t>                        clientOrder;

    // -- the stream, under m --------------------------------------------------
    us::Seq               seq = 0;
    std::deque<us::Event> kept;

    // -- the connections, under m ---------------------------------------------
    Connection*             current = nullptr;
    std::condition_variable currentGone;   //!< `current` became null
    std::set<Link*>         handshaking;
    std::list<std::thread>  workers;       //!< one per accepted connection
    std::vector<std::thread::id> finished; //!< workers done, to be joined
    bool                    failNext = false;
    bool                    held = false;    //!< holdConnections()

    // ---------------------------------------------------------------------------
    // Ids
    // ---------------------------------------------------------------------------

    /**
     * Remember whose request `server` is. Bounded: a request's events come
     * soon after it, so an id 65536 requests old is not going to be asked
     * about again; were it, it would arrive with kServerIdBit set rather
     * than mapped, and nothing worse.
     */
    void mapRequest( std::uint64_t server, std::uint64_t client )
    {
        requestToClient[ server ] = client;
        requestOrder.push_back( server );
        if ( requestOrder.size() > kMaxMappedRequests ) {
            requestToClient.erase( requestOrder.front() );
            requestOrder.pop_front();
        }
    }

    std::uint64_t clientRequest( std::uint64_t server ) const
    {
        if ( server == us::kNoRequest ) {
            return us::kNoRequest;
        }
        const auto it = requestToClient.find( server );
        return it != requestToClient.end() ? it->second : ( server | kServerIdBit );
    }

    /** The client's id for a query the session names; one is made up if it has none. */
    us::QueryId clientQuery( us::QueryId server )
    {
        if ( server == us::kNoQuery ) {
            return us::kNoQuery;
        }
        const auto it = queryToClient.find( server );
        if ( it != queryToClient.end() ) {
            return it->second;
        }
        const us::QueryId client = server | kServerIdBit;
        queryToClient[ server ] = client;
        queryToServer[ client ] = server;
        return client;
    }

    us::QueryId serverQuery( us::QueryId client ) const
    {
        if ( client == us::kNoQuery ) {
            return us::kNoQuery;
        }
        const auto it = queryToServer.find( client );
        return it != queryToServer.end() ? it->second : kUnknownQuery;
    }

    /** Every id in an event, from the session's to the client's. */
    void toClient( us::Event& e )
    {
        if ( e.header.query ) {
            e.header.query = clientQuery( *e.header.query );
        }
        std::visit( [ this ]( auto& body ) {
            using T = std::decay_t<decltype( body )>;
            if constexpr ( std::is_same_v<T, us::Diagnostic> ) {
                if ( body.req ) {
                    body.req = clientRequest( *body.req );
                }
            } else if constexpr ( std::is_same_v<T, us::Solution>
                                  || std::is_same_v<T, us::QueryStatus>
                                  || std::is_same_v<T, us::TraceEvent>
                                  || std::is_same_v<T, us::Output>
                                  || std::is_same_v<T, us::WorldChanged> ) {
                // No id in the body.
            } else {
                body.req = clientRequest( body.req );
                if constexpr ( std::is_same_v<T, us::Loaded> ) {
                    body.startup = clientQuery( body.startup );
                }
            }
        }, e.body );
    }

    /** A debug command's query, from the client's id to the session's. */
    us::DebugCommand toServer( us::DebugCommand c ) const
    {
        std::visit( [ this ]( auto& cmd ) {
            using T = std::decay_t<decltype( cmd )>;
            if constexpr ( !std::is_same_v<T, us::AddBreakpoint>
                           && !std::is_same_v<T, us::RemoveBreakpoint> ) {
                cmd.query = serverQuery( cmd.query );
            }
        }, c );
        return c;
    }

    // ---------------------------------------------------------------------------
    // The stream
    // ---------------------------------------------------------------------------

    /** Number an event, keep it, and send it if the connection is listening. Under m. */
    void publishLocked( us::Event e )
    {
        e.header.seq = ++seq;
        kept.push_back( e );
        while ( kept.size() > opt.resumeBuffer ) {
            kept.pop_front();
        }
        if ( current && current->subscribed ) {
            current->enqueue( encode( ServerMessage( e ) ) );
        }
    }

    /** An event the server makes itself. Under m. */
    void publishOwnLocked( us::EventBody body )
    {
        us::Event e;
        e.body = std::move( body );
        publishLocked( std::move( e ) );
    }

    void onEvent( const us::Event& event ) override
    {
        std::lock_guard<std::mutex> g( m );
        us::Event e = event;
        toClient( e );
        publishLocked( std::move( e ) );
    }

    us::Capabilities capabilities() const
    {
        us::Capabilities caps = session->describe();
        caps.resumeBufferEvents = opt.resumeBuffer;
        return caps;
    }

    // ---------------------------------------------------------------------------
    // Requests
    // ---------------------------------------------------------------------------

    /**
     * Whether request `cseq` from `conn`'s client is new; either way it is
     * acknowledged. Under m.
     */
    bool firstTime( Connection& conn, std::uint64_t cseq )
    {
        auto it = received.find( conn.client );
        if ( it == received.end() ) {
            it = received.emplace( conn.client, 0 ).first;
            clientOrder.push_back( conn.client );
            if ( clientOrder.size() > kMaxClients ) {
                received.erase( clientOrder.front() );
                clientOrder.pop_front();
            }
        }
        conn.enqueue( encode( ServerMessage( Ack{ cseq } ) ) );
        if ( cseq <= it->second ) {
            return false;
        }
        it->second = cseq;
        return true;
    }

    void handle( Connection& conn, const Request& request )
    {
        std::lock_guard<std::mutex> g( m );
        const std::uint64_t id = request.id;
        if ( !firstTime( conn, request.cseq ) ) {
            return;
        }

        if ( failNext ) {
            failNext = false;
            publishOwnLocked( us::Failed{
                id, "injected failure: the request was not passed on", false } );
            return;
        }

        std::visit( [ this, id ]( const auto& r ) {
            using T = std::decay_t<decltype( r )>;
            us::Session& s = *session;
            if constexpr ( std::is_same_v<T, Define> ) {
                mapRequest( s.define( r.text, r.origin, r.policy ), id );
            } else if constexpr ( std::is_same_v<T, Undefine> ) {
                mapRequest( s.undefine( r.key, r.scope ), id );
            } else if constexpr ( std::is_same_v<T, ListingQ> ) {
                mapRequest( s.listing( r.filter ), id );
            } else if constexpr ( std::is_same_v<T, Source> ) {
                mapRequest( s.source( r.key ), id );
            } else if constexpr ( std::is_same_v<T, Solve> ) {
                const us::QueryId q = s.solve( r.goalText, r.options );
                queryToClient[ q ] = id;
                queryToServer[ id ] = q;
            } else if constexpr ( std::is_same_v<T, Demand> ) {
                mapRequest( s.demand( serverQuery( r.query ), r.stream, r.n ), id );
            } else if constexpr ( std::is_same_v<T, Cancel> ) {
                mapRequest( s.cancel( serverQuery( r.query ) ), id );
            } else if constexpr ( std::is_same_v<T, Release> ) {
                mapRequest( s.release( serverQuery( r.query ) ), id );
            } else if constexpr ( std::is_same_v<T, Inspect> ) {
                mapRequest( s.inspect( serverQuery( r.query ), r.solutionIndex,
                                       r.path, r.budget ), id );
            } else if constexpr ( std::is_same_v<T, Save> ) {
                mapRequest( s.save( r.path, r.options ), id );
            } else if constexpr ( std::is_same_v<T, Load> ) {
                mapRequest( s.load( r.path ), id );
            } else if constexpr ( std::is_same_v<T, Insert> ) {
                mapRequest( s.insert( r.path, r.policy ), id );
            } else if constexpr ( std::is_same_v<T, Journal> ) {
                mapRequest( s.journal( r.path, r.found ), id );
            } else if constexpr ( std::is_same_v<T, HistoryQ> ) {
                mapRequest( s.history( r.filter ), id );
            } else if constexpr ( std::is_same_v<T, Startup> ) {
                mapRequest( s.startup( r.goal ), id );
            } else {
                static_assert( std::is_same_v<T, Debug>, "a request without a case" );
                mapRequest( s.debug( toServer( r.command ) ), id );
            }
        }, request.body );
    }

    void handle( Connection& conn, const Subscribe& sub )
    {
        std::lock_guard<std::mutex> g( m );
        conn.subscribed = true;
        if ( !sub.resume ) {
            conn.enqueue( encode( ServerMessage( Subscribed{ sub.token, seq } ) ) );
            return;
        }
        // The kept events are seq kept.front() .. seq, so a resume point
        // from seq - kept.size() on can be served.
        const us::Seq oldest = kept.empty() ? seq + 1 : kept.front().header.seq;
        const bool reachable = conn.resumable
                               && sub.resumeFrom <= seq
                               && sub.resumeFrom + 1 >= oldest;
        if ( !reachable ) {
            conn.enqueue( encode( ServerMessage( Subscribed{ sub.token, seq } ) ) );
            publishOwnLocked( us::Failed{ us::kNoRequest, "resume point expired", false } );
            return;
        }
        conn.enqueue( encode( ServerMessage( Subscribed{ sub.token, sub.resumeFrom } ) ) );
        for ( const us::Event& e : kept ) {
            if ( e.header.seq > sub.resumeFrom ) {
                conn.enqueue( encode( ServerMessage( e ) ) );
            }
        }
    }

    void handle( Connection& conn, const Sync& sync )
    {
        // Outside m: the session's quiet waits for its own thread, which may
        // be waiting for m in onEvent().
        if ( sync.quiet && opt.quiet ) {
            opt.quiet();
        }
        const us::Capabilities caps = capabilities();
        std::lock_guard<std::mutex> g( m );
        conn.enqueue( encode( ServerMessage( Settled{ sync.token, seq, caps } ) ) );
    }

    // ---------------------------------------------------------------------------
    // Connections
    // ---------------------------------------------------------------------------

    void refuse( tcp::socket& socket, const std::string& reason )
    {
        std::string ignored;
        writeFrame( socket, encode( ServerMessage( Refused{ reason } ) ), ignored );
    }

    void serve( tcp::socket socket )
    {
        Connection conn( std::move( socket ) );
        {
            std::lock_guard<std::mutex> g( m );
            if ( stopping || handshaking.size() >= kMaxHandshakes ) {
                return;
            }
            handshaking.insert( &conn.link );
        }
        std::string payload;
        std::string problem;
        ClientMessage first;
        conn.link.setDeadline( std::chrono::steady_clock::now() + opt.handshakeTimeout );
        const bool read = readFrame( conn.link, payload, problem )
                          && decode( payload, first, problem );
        conn.link.clearDeadline();
        {
            std::lock_guard<std::mutex> g( m );
            handshaking.erase( &conn.link );
        }
        if ( !read ) {
            return;
        }
        const Hello* hello = std::get_if<Hello>( &first );
        if ( !hello || hello->magic != kMagic ) {
            refuse( conn.link.socket(), "this is a unify session server; the connection did not say hello" );
            return;
        }
        if ( hello->version != kProtocolVersion ) {
            refuse( conn.link.socket(), "protocol version " + std::to_string( hello->version )
                                        + " is not spoken here; this server speaks "
                                        + std::to_string( kProtocolVersion ) );
            return;
        }
        if ( !sameSecret( hello->token, opt.token ) ) {
            refuse( conn.link.socket(), hello->token.empty() ? "this server requires a token"
                                                             : "the token is wrong" );
            return;
        }

        conn.client = hello->client;
        // A proxy names the session it last had. This one: what it has seen
        // is this stream. None: it has seen nothing but what it will see
        // here. Another: its seqs are another stream's, and mean nothing.
        conn.resumable = hello->session == sessionId || hello->session == 0;
        {
            boost::system::error_code ignored;
            conn.link.socket().set_option( tcp::no_delay( true ), ignored );
        }

        Welcome welcome;
        welcome.session = sessionId;
        welcome.resumed = hello->session == sessionId;
        welcome.caps = capabilities();   // without m: the session's own call
        {
            std::unique_lock<std::mutex> g( m );
            // The same client, back: its old connection is shut down, and
            // this one waits for it to be gone, so that only one is current.
            // Another client is refused -- asked again after every wait,
            // since the one current may have changed meanwhile.
            if ( held ) {
                g.unlock();
                refuse( conn.link.socket(), "the server is not taking connections" );
                return;
            }
            for ( ;; ) {
                if ( current && current->client != conn.client && !stopping ) {
                    g.unlock();
                    refuse( conn.link.socket(), "another front end is connected to this session" );
                    return;
                }
                if ( !current || stopping ) {
                    break;
                }
                current->link.cancel();
                currentGone.wait( g );
            }
            // stop() shuts down the connection it finds current, so one
            // that becomes current after it has looked must see it stopping.
            if ( stopping ) {
                conn.link.cancel();
            }
            current = &conn;
            if ( conn.client != mappedClient ) {
                requestToClient.clear();
                requestOrder.clear();
                queryToClient.clear();
                queryToServer.clear();
                mappedClient = conn.client;
            }
            welcome.seq = seq;
            const auto it = received.find( conn.client );
            welcome.received = it == received.end() ? 0 : it->second;
        }
        conn.enqueue( encode( ServerMessage( welcome ) ) );
        conn.startWriter();

        for ( ;; ) {
            ClientMessage message;
            // A front end that says nothing for this long vanished without
            // closing; it would otherwise keep every other one out.
            if ( opt.clientTimeout.count() > 0 ) {
                conn.link.setDeadline( std::chrono::steady_clock::now() + opt.clientTimeout );
            }
            if ( !readFrame( conn.link, payload, problem )
                 || !decode( payload, message, problem ) ) {
                break;
            }
            if ( const Request* r = std::get_if<Request>( &message ) ) {
                handle( conn, *r );
            } else if ( const Subscribe* s = std::get_if<Subscribe>( &message ) ) {
                handle( conn, *s );
            } else if ( const Sync* s = std::get_if<Sync>( &message ) ) {
                handle( conn, *s );
            } else if ( const Close* c = std::get_if<Close>( &message ) ) {
                bool first;
                {
                    std::lock_guard<std::mutex> g( m );
                    first = firstTime( conn, c->cseq );
                }
                if ( first ) {
                    session->close();
                }
                break;
            } else {
                // A second Hello: not a conversation this server has.
                break;
            }
        }

        {
            std::lock_guard<std::mutex> g( m );
            current = nullptr;
            currentGone.notify_all();
        }
        conn.stopWriter();
        conn.link.cancel();
        boost::system::error_code ignored;
        conn.link.socket().close( ignored );
    }

    /** Join the workers that have finished. Without m. */
    void reap()
    {
        std::list<std::thread> done;
        {
            std::lock_guard<std::mutex> g( m );
            for ( auto it = workers.begin(); it != workers.end(); ) {
                const auto f = std::find( finished.begin(), finished.end(), it->get_id() );
                if ( f != finished.end() ) {
                    finished.erase( f );
                    done.splice( done.end(), workers, it++ );
                } else {
                    ++it;
                }
            }
        }
        for ( std::thread& t : done ) {
            t.join();
        }
    }

    void acceptLoop()
    {
        while ( !stopping ) {
            tcp::socket socket( io );
            boost::system::error_code ec;
            acceptor->accept( socket, ec );
            if ( stopping ) {
                break;
            }
            reap();
            if ( ec ) {
                continue;
            }
            std::lock_guard<std::mutex> g( m );
            workers.emplace_back( [ this, s = std::make_shared<tcp::socket>( std::move( socket ) ) ]() {
                serve( std::move( *s ) );
                std::lock_guard<std::mutex> done( m );
                finished.push_back( std::this_thread::get_id() );
            } );
        }
    }
};

SessionServer::SessionServer( us::SessionPtr session, Options options )
    : m_impl( std::make_shared<Impl>() )
{
    m_impl->session = std::move( session );
    m_impl->opt = std::move( options );
}

SessionServer::~SessionServer()
{
    stop();
}

int SessionServer::start()
{
    Impl& s = *m_impl;
    try {
        const tcp::endpoint endpoint( asio::ip::make_address( s.opt.address ), s.opt.port );
        s.acceptor.reset( new tcp::acceptor( s.io ) );
        s.acceptor->open( endpoint.protocol() );
        s.acceptor->set_option( tcp::acceptor::reuse_address( true ) );
        s.acceptor->bind( endpoint );
        s.acceptor->listen();
        s.boundPort = s.acceptor->local_endpoint().port();
    } catch ( const std::exception& e ) {
        std::lock_guard<std::mutex> g( s.m );
        s.error = std::string( "cannot listen on " ) + s.opt.address + ":"
                  + std::to_string( s.opt.port ) + ": " + e.what();
        s.acceptor.reset();
        return -1;
    }
    s.session->subscribe( s, 0 );
    s.started = true;
    s.acceptThread = std::thread( [ &s ]() { s.acceptLoop(); } );
    return 0;
}

void SessionServer::stop()
{
    Impl& s = *m_impl;
    if ( !s.started ) {
        return;
    }
    s.started = false;
    s.stopping = true;
    {
        std::lock_guard<std::mutex> g( s.m );
        if ( s.current ) {
            s.current->link.cancel();
        }
        for ( Link* h : s.handshaking ) {
            h->cancel();
        }
        s.currentGone.notify_all();
    }
    // Wake a blocked accept() the portable way: connect to it.
    {
        boost::system::error_code ignored;
        tcp::socket poke( s.io );
        poke.connect( tcp::endpoint( s.acceptor->local_endpoint().address().is_unspecified()
                                         ? asio::ip::make_address( "127.0.0.1" )
                                         : s.acceptor->local_endpoint().address(),
                                     s.boundPort ), ignored );
        if ( s.acceptThread.joinable() ) {
            s.acceptThread.join();
        }
    }
    // No more are accepted; let those there are finish. A worker that took
    // its handshake's lock after the shutdowns above sees `stopping`.
    std::list<std::thread> workers;
    {
        std::lock_guard<std::mutex> g( s.m );
        workers.swap( s.workers );
        s.finished.clear();
        if ( s.current ) {
            s.current->link.cancel();
        }
        for ( Link* h : s.handshaking ) {
            h->cancel();
        }
    }
    for ( std::thread& t : workers ) {
        t.join();
    }
    boost::system::error_code ignored;
    s.acceptor->close( ignored );
    // Let the session go; once subscribe() returns it calls this server no more.
    s.session->subscribe( g_nullSink, 0 );
}

std::uint16_t SessionServer::port() const
{
    return m_impl->boundPort;
}

std::string SessionServer::lastError() const
{
    std::lock_guard<std::mutex> g( m_impl->m );
    return m_impl->error;
}

void SessionServer::failNextRequest()
{
    std::lock_guard<std::mutex> g( m_impl->m );
    m_impl->failNext = true;
}

void SessionServer::holdConnections( bool held )
{
    std::lock_guard<std::mutex> g( m_impl->m );
    m_impl->held = held;
    if ( held && m_impl->current ) {
        m_impl->current->link.cancel();
    }
}

} // namespace remote
} // namespace unify
} // namespace vault
