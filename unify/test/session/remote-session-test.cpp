/**
 * @file remote-session-test.cpp
 *
 * What a remote session does that the contract suite leaves open (lens
 * gate G7). The suite holds ProxySession to the boundary; where the
 * boundary allows two answers -- a resume replays, or says the point
 * expired -- or says nothing at all -- a handshake, a token, ids the
 * client never gave -- these cases say which, against a real core on a
 * loopback port.
 */

#include "test-harness.hpp"

#include "vault-unify-local-session.hpp"
#include "vault-unify-remote.hpp"
#include "vault-unify-wire.hpp"
#include "vault-unify-frame.hpp"

#include <boost/asio/connect.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/write.hpp>
#include <boost/filesystem.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <thread>

namespace {

using namespace unify_test;
namespace ur = vault::unify::remote;
namespace us = vault::unify::session;
namespace bfs = boost::filesystem;
using tcp = boost::asio::ip::tcp;

/** Records events; read from the test's thread, written from the proxy's. */
class Rec : public us::EventSink {
public:
    void onEvent( const us::Event& e ) override
    {
        std::lock_guard<std::mutex> g( m_m );
        m_events.push_back( e );
    }
    std::vector<us::Event> events() const
    {
        std::lock_guard<std::mutex> g( m_m );
        return m_events;
    }
    us::Seq lastSeq() const
    {
        std::lock_guard<std::mutex> g( m_m );
        return m_events.empty() ? 0 : m_events.back().header.seq;
    }
    template <typename T>
    std::vector<std::pair<us::EventHeader, T>> all() const
    {
        std::vector<std::pair<us::EventHeader, T>> out;
        for ( const us::Event& e : events() ) {
            if ( const T* b = std::get_if<T>( &e.body ) ) {
                out.push_back( { e.header, *b } );
            }
        }
        return out;
    }
    bool expired() const
    {
        for ( const auto& f : all<us::Failed>() ) {
            if ( f.second.reason == "resume point expired" ) {
                return true;
            }
        }
        return false;
    }

private:
    mutable std::mutex     m_m;
    std::vector<us::Event> m_events;
};

/**
 * Events and link changes, in the one order a front end sees them: each
 * event as "event", or "failed: <reason>"; each change as its kind.
 */
class Log : public us::EventSink {
public:
    void onEvent( const us::Event& e ) override
    {
        std::lock_guard<std::mutex> g( m_m );
        const us::Failed* f = std::get_if<us::Failed>( &e.body );
        m_lines.push_back( f ? "failed: " + f->reason : std::string( "event" ) );
    }
    std::function<void( const ur::ProxySession::LinkChange& )> observer()
    {
        return [ this ]( const ur::ProxySession::LinkChange& c ) {
            static const char* names[] = { "Lost", "Resumed", "Expired", "Replaced" };
            std::lock_guard<std::mutex> g( m_m );
            m_lines.push_back( names[ static_cast<int>( c.kind ) ] );
            for ( us::QueryId q : c.starting ) {
                m_starting.push_back( q );
            }
            if ( c.kind == ur::ProxySession::LinkChange::Kind::Lost && c.problem.empty() ) {
                m_lines.push_back( "(a Lost without a reason)" );
            }
        };
    }
    std::vector<std::string> lines() const
    {
        std::lock_guard<std::mutex> g( m_m );
        return m_lines;
    }
    /** The link changes alone, joined: "Lost Resumed". */
    std::string changes() const
    {
        std::string out;
        for ( const std::string& l : lines() ) {
            if ( l != "event" && l.compare( 0, 7, "failed:" ) != 0 ) {
                out += ( out.empty() ? "" : " " ) + l;
            }
        }
        return out;
    }
    /** Every query told as starting, in order. */
    std::vector<us::QueryId> starting() const
    {
        std::lock_guard<std::mutex> g( m_m );
        return m_starting;
    }

    /** Where `what` first is, or -1. */
    int find( const std::string& what ) const
    {
        const std::vector<std::string> l = lines();
        for ( std::size_t i = 0; i < l.size(); ++i ) {
            if ( l[ i ] == what ) {
                return static_cast<int>( i );
            }
        }
        return -1;
    }

private:
    mutable std::mutex       m_m;
    std::vector<std::string> m_lines;
    std::vector<us::QueryId> m_starting;
};

us::Origin transcript()
{
    us::Origin o;
    o.kind = us::Origin::Kind::Transcript;
    return o;
}

/** A real core, served on a loopback port, and a proxy connected to it. */
struct Rig {
    std::shared_ptr<us::LocalSession>  local;
    std::unique_ptr<ur::SessionServer> server;
    std::unique_ptr<ur::ProxySession>  proxy;
    std::uint16_t                      port = 0;

    explicit Rig( std::uint32_t resumeBuffer = 4096, const std::string& token = "" )
        : local( std::make_shared<us::LocalSession>() )
    {
        if ( local->start() != 0 ) {
            UT_FAIL( "LocalSession::start() failed" );
        }
        serve( resumeBuffer, token );
        this->token = token;
        if ( connect() != 0 ) {
            UT_FAIL( "connect: " << proxy->lastError() );
        }
    }

    std::string token;

    /** A new proxy, connected; 0 or -1. */
    int connect()
    {
        proxy.reset( new ur::ProxySession() );
        ur::ProxySession::Options o;
        o.port = port;
        o.token = token;
        o.firstId = 5000;
        return proxy->connect( o );
    }

    /** (Re)start a server for `local`; the same port once one was chosen. */
    void serve( std::uint32_t resumeBuffer = 4096, const std::string& token = "" )
    {
        ur::SessionServer::Options o;
        o.port = port;
        o.token = token;
        o.resumeBuffer = resumeBuffer;
        auto core = local;
        o.quiet = [ core ]() { core->waitUntilQuiet(); };
        server.reset( new ur::SessionServer( local, o ) );
        if ( server->start() != 0 ) {
            UT_FAIL( "serve: " << server->lastError() );
        }
        port = server->port();
    }

    ~Rig()
    {
        proxy.reset();
        server.reset();
    }

    void settle()
    {
        if ( !proxy->waitUntilQuiet( std::chrono::seconds( 30 ) ) ) {
            UT_FAIL( "no sync point: " << proxy->lastError() );
        }
    }

    /** flood( n ): prints 1..n, for n of 200 and 300. Through the proxy. */
    void defineFlood()
    {
        proxy->define( "flood( 200 ) { foreach ( $i : 1..200 ) { print( $i ); } }\n"
                       "flood( 300 ) { foreach ( $i : 1..300 ) { print( $i ); } }\n",
                       transcript(), us::OverwritePolicy::Append );
    }

    /** nat( 0 ) .. nat( n - 1 ), through the proxy. */
    void defineNat( int n )
    {
        std::string text;
        for ( int i = 0; i < n; ++i ) {
            text += "nat( " + std::to_string( i ) + " );\n";
        }
        proxy->define( text, transcript(), us::OverwritePolicy::Append );
    }
};

/** Wait, a bounded time, for something another thread will make true. */
template <typename Pred>
bool eventually( Pred pred )
{
    for ( int i = 0; i < 500; ++i ) {
        if ( pred() ) {
            return true;
        }
        std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
    }
    return pred();
}

std::size_t solutionsFor( const Rec& rec, us::QueryId q )
{
    std::size_t n = 0;
    for ( const auto& s : rec.all<us::Solution>() ) {
        if ( s.first.query && *s.first.query == q ) {
            ++n;
        }
    }
    return n;
}

/** Send raw bytes as one frame, and read one frame back, or fail. */
bool rawExchange( std::uint16_t port, const std::string& payload,
                  ur::ServerMessage& answer, std::string& error )
{
    boost::asio::io_context io;
    tcp::socket s( io );
    boost::system::error_code ec;
    s.connect( tcp::endpoint( boost::asio::ip::make_address( "127.0.0.1" ), port ), ec );
    if ( ec ) {
        error = ec.message();
        return false;
    }
    const std::uint32_t n = static_cast<std::uint32_t>( payload.size() );
    const unsigned char header[ 4 ] = { static_cast<unsigned char>( n ),
                                        static_cast<unsigned char>( n >> 8 ),
                                        static_cast<unsigned char>( n >> 16 ),
                                        static_cast<unsigned char>( n >> 24 ) };
    boost::asio::write( s, boost::asio::buffer( header, 4 ), ec );
    boost::asio::write( s, boost::asio::buffer( payload ), ec );
    unsigned char back[ 4 ];
    boost::asio::read( s, boost::asio::buffer( back, 4 ), ec );
    if ( ec ) {
        error = ec.message();
        return false;
    }
    const std::uint32_t m = back[ 0 ] | back[ 1 ] << 8 | back[ 2 ] << 16
                            | static_cast<std::uint32_t>( back[ 3 ] ) << 24;
    std::string body( m, '\0' );
    boost::asio::read( s, boost::asio::buffer( &body[ 0 ], m ), ec );
    if ( ec ) {
        error = ec.message();
        return false;
    }
    return ur::decode( body, answer, error );
}

/** A client speaking frames by hand, for what a proxy never does wrong. */
class RawClient {
public:
    explicit RawClient( std::uint16_t port ) : m_socket( m_io )
    {
        m_socket.connect( tcp::endpoint( boost::asio::ip::make_address( "127.0.0.1" ), port ) );
    }
    void send( const ur::ClientMessage& m )
    {
        const std::string payload = ur::encode( m );
        const std::uint32_t n = static_cast<std::uint32_t>( payload.size() );
        const unsigned char header[ 4 ] = { static_cast<unsigned char>( n ),
                                            static_cast<unsigned char>( n >> 8 ),
                                            static_cast<unsigned char>( n >> 16 ),
                                            static_cast<unsigned char>( n >> 24 ) };
        boost::asio::write( m_socket, boost::asio::buffer( header, 4 ) );
        boost::asio::write( m_socket, boost::asio::buffer( payload ) );
    }
    ur::ServerMessage receive()
    {
        unsigned char h[ 4 ];
        boost::asio::read( m_socket, boost::asio::buffer( h, 4 ) );
        const std::uint32_t n = h[ 0 ] | h[ 1 ] << 8 | h[ 2 ] << 16
                                | static_cast<std::uint32_t>( h[ 3 ] ) << 24;
        std::string body( n, '\0' );
        boost::asio::read( m_socket, boost::asio::buffer( &body[ 0 ], n ) );
        ur::ServerMessage m;
        std::string error;
        if ( !ur::decode( body, m, error ) ) {
            UT_FAIL( "the server sent what does not decode: " << error );
        }
        return m;
    }
    /** Whether the server has closed this connection: a read ends. */
    bool closedByPeer()
    {
        for ( ;; ) {
            unsigned char h[ 4 ];
            boost::system::error_code ec;
            boost::asio::read( m_socket, boost::asio::buffer( h, 4 ), ec );
            if ( ec ) {
                return true;
            }
            const std::uint32_t n = h[ 0 ] | h[ 1 ] << 8 | h[ 2 ] << 16
                                    | static_cast<std::uint32_t>( h[ 3 ] ) << 24;
            std::string body( n, '\0' );
            boost::asio::read( m_socket, boost::asio::buffer( &body[ 0 ], n ), ec );
            if ( ec ) {
                return true;
            }
        }
    }

    /** Read until a message of type T arrives. */
    template <typename T>
    T receiveA()
    {
        for ( int i = 0; i < 1000; ++i ) {
            ur::ServerMessage m = receive();
            if ( T* t = std::get_if<T>( &m ) ) {
                return *t;
            }
        }
        UT_FAIL( "the expected message never came" );
    }

    /** Its first answer to `hello`: the Welcome, or nothing if refused. */
    std::optional<ur::Welcome> greet( const ur::Hello& hello )
    {
        send( hello );
        const ur::ServerMessage m = receive();
        if ( const ur::Welcome* welcome = std::get_if<ur::Welcome>( &m ) ) {
            return *welcome;
        }
        UT_CHECK_MSG( std::holds_alternative<ur::Refused>( m ),
                      "the answer to a hello is a Welcome or a Refused" );
        return std::nullopt;
    }

private:
    boost::asio::io_context m_io;
    tcp::socket             m_socket;
};

/**
 * A connection as a client the server has not met, once it has room for one.
 *
 * It serves one front end at a time, and learns that the rig's proxy has gone
 * when its own thread reads the end of that connection -- a moment after
 * proxy.reset() returns. Until then a stranger is refused, rightly.
 */
std::unique_ptr<RawClient> connectWhenFree( std::uint16_t port, const ur::Hello& hello,
                                            ur::Welcome& welcome )
{
    std::unique_ptr<RawClient> client;
    UT_CHECK_MSG( eventually( [ & ]() {
        client.reset( new RawClient( port ) );
        const std::optional<ur::Welcome> answer = client->greet( hello );
        if ( answer ) { welcome = *answer; }
        return answer.has_value();
    } ), "the server never had room for another client" );
    return client;
}

/**
 * Shakes hands, then reads until a message `last` says is the one, and
 * goes without answering -- on a port the real server can take after it.
 */
struct DeafServer {
    boost::asio::io_context io;
    tcp::acceptor           acceptor;
    std::uint16_t           port;
    std::thread             thread;

    explicit DeafServer( std::function<bool( const ur::ClientMessage& )> last )
        : acceptor( io, tcp::endpoint( boost::asio::ip::make_address( "127.0.0.1" ), 0 ) ),
          port( acceptor.local_endpoint().port() )
    {
        thread = std::thread( [ this, last ]() {
            tcp::socket s( io );
            acceptor.accept( s );
            std::string payload;
            std::string error;
            ur::readFrame( s, payload, error );   // the Hello
            ur::Welcome w;
            w.session = 1;
            ur::writeFrame( s, ur::encode( ur::ServerMessage( w ) ), error );
            for ( ;; ) {
                ur::ClientMessage m;
                if ( !ur::readFrame( s, payload, error ) || !ur::decode( payload, m, error )
                     || last( m ) ) {
                    break;
                }
            }
            boost::system::error_code ignored;
            s.close( ignored );
            acceptor.close( ignored );
        } );
    }
    void join()
    {
        if ( thread.joinable() ) {
            thread.join();
        }
    }
    ~DeafServer() { join(); }
};

/** A session that counts the defines it passes on: what the core was asked. */
class DefineSpy : public us::Session {
public:
    explicit DefineSpy( std::shared_ptr<us::Session> inner ) : m_inner( std::move( inner ) ) {}
    int defines() const { return m_defines; }

    us::Capabilities describe() const override { return m_inner->describe(); }
    void close() override { m_inner->close(); }
    void subscribe( us::EventSink& s, us::Seq r ) override { m_inner->subscribe( s, r ); }
    us::RequestId define( std::string t, us::Origin o, us::OverwritePolicy p ) override
    {
        ++m_defines;
        return m_inner->define( std::move( t ), o, p );
    }
    us::RequestId undefine( us::PredicateKey k, us::ModuleId m ) override { return m_inner->undefine( k, m ); }
    us::RequestId listing( us::ListingFilter f ) override { return m_inner->listing( f ); }
    us::RequestId source( us::PredicateKey k ) override { return m_inner->source( k ); }
    us::QueryId solve( std::string g, us::QueryOptions o ) override { return m_inner->solve( std::move( g ), o ); }
    us::RequestId demand( us::QueryId q, us::Stream s, std::uint32_t n ) override { return m_inner->demand( q, s, n ); }
    us::RequestId cancel( us::QueryId q ) override { return m_inner->cancel( q ); }
    us::RequestId release( us::QueryId q ) override { return m_inner->release( q ); }
    us::RequestId inspect( us::QueryId q, std::uint64_t i, us::ValuePath p, us::ValueBudget b ) override
    {
        return m_inner->inspect( q, i, std::move( p ), b );
    }
    us::RequestId save( std::string p, us::SaveOptions o ) override { return m_inner->save( std::move( p ), o ); }
    us::RequestId load( std::string p ) override { return m_inner->load( std::move( p ) ); }
    us::RequestId insert( std::string p, us::OverwritePolicy o ) override { return m_inner->insert( std::move( p ), o ); }
    us::RequestId journal( std::string p, us::FoundJournal f ) override { return m_inner->journal( std::move( p ), f ); }
    us::RequestId startup( std::string g ) override { return m_inner->startup( std::move( g ) ); }
    us::RequestId history( us::HistoryFilter f ) override { return m_inner->history( f ); }
    us::RequestId debug( us::DebugCommand c ) override { return m_inner->debug( std::move( c ) ); }

private:
    std::shared_ptr<us::Session> m_inner;
    std::atomic<int>             m_defines{ 0 };
};

} // namespace

int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    registry.add( "describe() says where the core is: remote, at the host connected to", []() {
        Rig rig;
        const us::Capabilities caps = rig.proxy->describe();
        UT_CHECK_EQ( caps.location, std::string( "remote:127.0.0.1" ) );
        UT_CHECK_EQ( caps.coreName, std::string( "vault-unify-core" ) );
        UT_CHECK_EQ( caps.resumeBufferEvents, std::uint32_t( 4096 ) );
        UT_CHECK( caps.realDemand );
    } );

    registry.add( "a resume inside the kept events replays exactly what was missed", []() {
        Rig rig;
        Rec first;
        rig.proxy->subscribe( first, 0 );
        rig.defineNat( 10 );
        us::QueryOptions opt;
        opt.initialDemand = 2;
        const us::QueryId q = rig.proxy->solve( "nat( $n );", opt );
        rig.settle();
        UT_CHECK_EQ( solutionsFor( first, q ), std::size_t( 2 ) );
        const us::Seq lastSeen = first.lastSeq();

        rig.proxy->dropConnection();
        rig.proxy->demand( q, us::Stream::Solutions, 3 );
        rig.settle();

        Rec second;
        rig.proxy->subscribe( second, lastSeen );
        rig.settle();
        UT_CHECK( !second.expired() );
        const auto events = second.events();
        UT_CHECK( !events.empty() );
        UT_CHECK_EQ( events.front().header.seq, lastSeen + 1 );
        for ( std::size_t i = 1; i < events.size(); ++i ) {
            UT_CHECK_EQ( events[ i ].header.seq, events[ i - 1 ].header.seq + 1 );
        }
        // The three asked for while nobody listened, and nothing before them.
        UT_CHECK_EQ( solutionsFor( second, q ), std::size_t( 3 ) );
        UT_CHECK_EQ( second.all<us::Solution>().front().second.index, std::uint64_t( 2 ) );
    } );

    registry.add( "a resume from before the kept events says it expired, and the session goes on", []() {
        Rig rig( /* resumeBuffer */ 3 );
        Rec first;
        rig.proxy->subscribe( first, 0 );
        rig.defineNat( 10 );
        us::QueryOptions opt;
        opt.initialDemand = 1;
        const us::QueryId q = rig.proxy->solve( "nat( $n );", opt );
        rig.settle();
        const us::Seq lastSeen = first.lastSeq();

        rig.proxy->dropConnection();
        rig.proxy->demand( q, us::Stream::Solutions, 5 );   // more than three events
        rig.settle();

        Rec second;
        rig.proxy->subscribe( second, lastSeen );
        rig.settle();
        UT_CHECK( second.expired() );
        UT_CHECK_EQ( solutionsFor( second, q ), std::size_t( 0 ) );

        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        UT_CHECK_EQ( second.all<us::Listing>().size(), std::size_t( 1 ) );
    } );

    registry.add( "a resume point past the end of the stream is expired too", []() {
        Rig rig;
        Rec first;
        rig.proxy->subscribe( first, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        Rec second;
        rig.proxy->subscribe( second, first.lastSeq() + 1000 );
        rig.settle();
        UT_CHECK( second.expired() );
    } );

    registry.add( "a resume against another session expires, though its seq is in range", []() {
        Rig rig;
        Rec first;
        rig.proxy->subscribe( first, 0 );
        rig.defineNat( 3 );
        rig.settle();
        const us::Seq lastSeen = first.lastSeq();
        UT_CHECK( lastSeen > 0 );

        // The daemon "restarts": a new core behind a new server, on the same
        // port, which has made more events than the proxy has seen.
        rig.server.reset();
        rig.local = std::make_shared<us::LocalSession>();
        UT_CHECK_EQ( rig.local->start(), 0 );
        rig.serve();
        for ( us::Seq i = 0; i <= lastSeen; ++i ) {
            rig.local->listing( us::ListingFilter() );
        }
        rig.local->waitUntilQuiet();

        Rec second;
        rig.proxy->subscribe( second, lastSeen );
        rig.settle();
        UT_CHECK( second.expired() );

        // A new world: none of the first one's predicates.
        us::QueryOptions opt;
        opt.initialDemand = 5;
        const us::QueryId q = rig.proxy->solve( "nat( $n );", opt );
        rig.settle();
        UT_CHECK_EQ( solutionsFor( second, q ), std::size_t( 0 ) );
    } );

    registry.add( "resubscribing on a live connection repeats nothing and skips nothing", []() {
        // Ten times, while a flood is on its way at different moments, so
        // that the old subscription's events are still arriving when the
        // new one begins.
        for ( int round = 0; round < 10; ++round ) {
            Rig rig;
            rig.defineFlood();
            Rec first;
            rig.proxy->subscribe( first, 0 );
            rig.defineNat( 10 );
            us::QueryOptions opt;
            opt.initialDemand = 6;
            rig.proxy->solve( "nat( $n );", opt );
            rig.settle();
            const auto seen = first.events();
            UT_CHECK( seen.size() > 6 );
            const us::Seq from = seen[ 3 ].header.seq;

            rig.proxy->solve( "flood( 300 );", opt );
            UT_CHECK( eventually( [ & ]() { return first.all<us::Output>().size() >= std::size_t( round * 10 ); } ) );
            Rec second;
            rig.proxy->subscribe( second, from );
            rig.proxy->listing( us::ListingFilter() );
            rig.settle();
            const auto events = second.events();
            UT_CHECK( !events.empty() );
            UT_CHECK_MSG( events.front().header.seq == from + 1,
                          "round " << round << ": began at " << events.front().header.seq
                                   << ", not " << from + 1 );
            for ( std::size_t i = 1; i < events.size(); ++i ) {
                UT_CHECK_MSG( events[ i ].header.seq == events[ i - 1 ].header.seq + 1,
                              "round " << round << ": seq " << events[ i ].header.seq
                                       << " after " << events[ i - 1 ].header.seq );
            }
            UT_CHECK_EQ( second.all<us::Listing>().size(), std::size_t( 1 ) );
            UT_CHECK_EQ( second.all<us::Output>().size(), std::size_t( 300 ) );
        }
    } );

    registry.add( "a connection lost mid-stream is made again, and the stream goes on whole", []() {
        // Thirty times: the connection goes while a flood is on its way --
        // sometimes before the first of it was delivered, sometimes after.
        // Either way the proxy resubscribes by itself, from the right place.
        for ( int round = 0; round < 30; ++round ) {
            Rig rig;
            rig.defineFlood();
            rig.settle();
            Rec rec;
            rig.proxy->subscribe( rec, 0 );
            // Three ways in: the subscription not yet confirmed; confirmed,
            // with nothing delivered yet -- the resume point is where the
            // server said it began; and with an event delivered already.
            if ( round % 3 == 1 ) {
                rig.settle();
            } else if ( round % 3 == 2 ) {
                rig.proxy->listing( us::ListingFilter() );
                rig.settle();
            }
            us::QueryOptions opt;
            opt.initialDemand = 1;
            rig.proxy->solve( "flood( 200 );", opt );
            if ( round >= 3 ) {
                std::this_thread::sleep_for( std::chrono::milliseconds( round % 5 ) );
            }
            rig.proxy->dropConnection();
            rig.settle();
            const auto events = rec.events();
            for ( std::size_t i = 1; i < events.size(); ++i ) {
                UT_CHECK_MSG( events[ i ].header.seq == events[ i - 1 ].header.seq + 1,
                              "round " << round << ": seq " << events[ i ].header.seq
                                       << " after " << events[ i - 1 ].header.seq );
            }
            UT_CHECK_MSG( rec.all<us::Output>().size() == 200,
                          "round " << round << ": " << rec.all<us::Output>().size()
                                   << " outputs of 200" );
            UT_CHECK( !rec.expired() );
        }
    } );

    registry.add( "answers carry the proxy's ids; what it did not ask for, the server's", []() {
        Rig rig;
        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        rig.settle();
        const us::RequestId mine = rig.proxy->listing( us::ListingFilter() );
        UT_CHECK( mine >= 5000 );
        UT_CHECK( !( mine & ur::kServerIdBit ) );
        rig.settle();
        // Made on the core directly: the proxy never had an id for it.
        const us::RequestId theirs = rig.local->listing( us::ListingFilter() );
        rig.local->waitUntilQuiet();
        rig.settle();

        const auto listings = rec.all<us::Listing>();
        UT_CHECK_EQ( listings.size(), std::size_t( 2 ) );
        UT_CHECK_EQ( listings[ 0 ].second.req, mine );
        UT_CHECK_EQ( listings[ 1 ].second.req, theirs | ur::kServerIdBit );

        // A diagnostic names its request too.
        const us::RequestId bad = rig.proxy->define( "this is not a program", transcript(),
                                                     us::OverwritePolicy::Append );
        rig.settle();
        const auto diagnostics = rec.all<us::Diagnostic>();
        UT_CHECK( !diagnostics.empty() );
        for ( const auto& diag : diagnostics ) {
            UT_CHECK( diag.second.req.has_value() );
            UT_CHECK_EQ( *diag.second.req, bad );
        }
    } );

    registry.add( "a load's startup query comes with an id the proxy can use", []() {
        const bfs::path dir = bfs::temp_directory_path() / bfs::unique_path( "unify-remote-%%%%-%%%%" );
        bfs::create_directories( dir );
        const std::string image = ( dir / "w.ufyimg" ).string();
        {
            Rig rig;
            Rec rec;
            rig.proxy->subscribe( rec, 0 );
            rig.proxy->define( "colour( red );\ncolour( green );\ncolour( blue );\n",
                               transcript(), us::OverwritePolicy::Append );
            us::SaveOptions save;
            save.startupGoal = "colour( $c );";
            rig.proxy->save( image, save );
            rig.settle();
            UT_CHECK_EQ( rec.all<us::Saved>().size(), std::size_t( 1 ) );

            const us::RequestId load = rig.proxy->load( image );
            rig.settle();
            const auto loaded = rec.all<us::Loaded>();
            UT_CHECK_EQ( loaded.size(), std::size_t( 1 ) );
            UT_CHECK_EQ( loaded[ 0 ].second.req, load );
            const us::QueryId startup = loaded[ 0 ].second.startup;
            UT_CHECK( startup & ur::kServerIdBit );
            UT_CHECK_EQ( solutionsFor( rec, startup ), std::size_t( 3 ) );

            // The made-up id reaches the core's query: inspect answers it.
            const us::RequestId look = rig.proxy->inspect( startup, 1, { 0 }, us::ValueBudget() );
            rig.settle();
            const auto expanded = rec.all<us::Expanded>();
            UT_CHECK_EQ( expanded.size(), std::size_t( 1 ) );
            UT_CHECK_EQ( expanded[ 0 ].second.req, look );
            UT_CHECK_EQ( expanded[ 0 ].second.value.name, std::string( "green" ) );

            // An id the proxy never had reaches no query -- not even the one
            // the core happens to call by that number.
            const us::RequestId stray = rig.proxy->inspect( startup & ~ur::kServerIdBit, 1, { 0 },
                                                            us::ValueBudget() );
            rig.settle();
            bool failed = false;
            for ( const auto& f : rec.all<us::Failed>() ) {
                failed = failed || f.second.req == stray;
            }
            UT_CHECK( failed );
            UT_CHECK_EQ( rec.all<us::Expanded>().size(), std::size_t( 1 ) );
        }
        bfs::remove_all( dir );
    } );

    registry.add( "the handshake refuses a wrong token, a stranger, and another protocol", []() {
        Rig rig( 4096, "s3cret" );
        UT_CHECK_EQ( rig.proxy->describe().coreName, std::string( "vault-unify-core" ) );

        ur::ProxySession wrong;
        ur::ProxySession::Options o;
        o.port = rig.port;
        o.token = "guess";
        UT_CHECK_EQ( wrong.connect( o ), -1 );
        UT_CHECK_MSG( wrong.lastError().find( "the token is wrong" ) != std::string::npos,
                      wrong.lastError() );

        // None at all is told so: the front end was not told one was needed.
        ur::ProxySession none;
        o.token.clear();
        UT_CHECK_EQ( none.connect( o ), -1 );
        UT_CHECK_MSG( none.lastError().find( "this server requires a token" ) != std::string::npos,
                      none.lastError() );

        ur::ServerMessage answer;
        std::string error;
        UT_CHECK( rawExchange( rig.port, ur::encode( ur::ClientMessage( ur::Sync{ 1, false } ) ),
                               answer, error ) );
        UT_CHECK( std::holds_alternative<ur::Refused>( answer ) );
        UT_CHECK( std::get<ur::Refused>( answer ).reason.find( "did not say hello" ) != std::string::npos );

        ur::Hello future;
        future.version = ur::kProtocolVersion + 1;
        future.token = "s3cret";
        UT_CHECK( rawExchange( rig.port, ur::encode( ur::ClientMessage( future ) ), answer, error ) );
        UT_CHECK( std::holds_alternative<ur::Refused>( answer ) );
        UT_CHECK( std::get<ur::Refused>( answer ).reason.find( "protocol version" ) != std::string::npos );

        ur::Hello stranger;
        stranger.magic = "HTTP/1.1";
        stranger.token = "s3cret";
        UT_CHECK( rawExchange( rig.port, ur::encode( ur::ClientMessage( stranger ) ), answer, error ) );
        UT_CHECK( std::holds_alternative<ur::Refused>( answer ) );
        UT_CHECK( std::get<ur::Refused>( answer ).reason.find( "did not say hello" ) != std::string::npos );

        // All that while the proxy was connected; it still is.
        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        UT_CHECK_EQ( rec.all<us::Listing>().size(), std::size_t( 1 ) );
    } );

    registry.add( "no more than eight connections may be shaking hands at once", []() {
        Rig rig;
        boost::asio::io_context io;
        std::vector<std::unique_ptr<tcp::socket>> idle;
        const tcp::endpoint server( boost::asio::ip::make_address( "127.0.0.1" ), rig.port );
        for ( int i = 0; i < 8; ++i ) {
            idle.emplace_back( new tcp::socket( io ) );
            idle.back()->connect( server );
        }
        std::this_thread::sleep_for( std::chrono::milliseconds( 300 ) );
        tcp::socket ninth( io );
        ninth.connect( server );
        unsigned char b;
        boost::system::error_code ec;
        boost::asio::read( ninth, boost::asio::buffer( &b, 1 ), ec );
        UT_CHECK( ec );   // closed at once, unanswered
        idle.clear();

        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        UT_CHECK_EQ( rec.all<us::Listing>().size(), std::size_t( 1 ) );
    } );

    registry.add( "a connection that never says hello is let go, and its place is free again", []() {
        auto local = std::make_shared<us::LocalSession>();
        UT_CHECK_EQ( local->start(), 0 );
        ur::SessionServer::Options o;
        o.handshakeTimeout = std::chrono::milliseconds( 300 );
        auto core = local;
        o.quiet = [ core ]() { core->waitUntilQuiet(); };
        ur::SessionServer server( local, o );
        UT_CHECK_EQ( server.start(), 0 );

        // Every place to shake hands taken by a connection that says nothing.
        boost::asio::io_context io;
        std::vector<std::unique_ptr<tcp::socket>> idle;
        const tcp::endpoint at( boost::asio::ip::make_address( "127.0.0.1" ), server.port() );
        const auto began = std::chrono::steady_clock::now();
        for ( int i = 0; i < 8; ++i ) {
            idle.emplace_back( new tcp::socket( io ) );
            idle.back()->connect( at );
        }
        // Each is let go, unanswered, once its time is up.
        for ( auto& s : idle ) {
            unsigned char b;
            boost::system::error_code ec;
            boost::asio::read( *s, boost::asio::buffer( &b, 1 ), ec );
            UT_CHECK( ec );
        }
        UT_CHECK( std::chrono::steady_clock::now() - began >= std::chrono::milliseconds( 250 ) );

        // And a front end that does say hello is served, though they never left.
        ur::ProxySession proxy;
        ur::ProxySession::Options c;
        c.port = server.port();
        UT_CHECK( eventually( [ & ]() { return proxy.connect( c ) == 0; } ) );
        Rec rec;
        proxy.subscribe( rec, 0 );
        proxy.listing( us::ListingFilter() );
        UT_CHECK( proxy.waitUntilQuiet( std::chrono::seconds( 30 ) ) );
        UT_CHECK_EQ( rec.all<us::Listing>().size(), std::size_t( 1 ) );
    } );

    registry.add( "another front end is refused while one is connected, and served after", []() {
        Rig rig;
        Rec a;
        rig.proxy->subscribe( a, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();

        ur::ProxySession::Options o;
        o.port = rig.port;
        o.firstId = 90000;
        {
            ur::ProxySession other;
            UT_CHECK_EQ( other.connect( o ), -1 );
            UT_CHECK_MSG( other.lastError().find( "another front end" ) != std::string::npos,
                          other.lastError() );
        }
        // The first is still served.
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        UT_CHECK_EQ( a.all<us::Listing>().size(), std::size_t( 2 ) );

        // Once it has gone, the other is welcome.
        rig.proxy.reset();
        ur::ProxySession other;
        UT_CHECK( eventually( [ & ]() { return other.connect( o ) == 0; } ) );
        Rec b;
        other.subscribe( b, 0 );
        const us::RequestId theirs = other.listing( us::ListingFilter() );
        UT_CHECK( other.waitUntilQuiet( std::chrono::seconds( 30 ) ) );
        const auto listings = b.all<us::Listing>();
        UT_CHECK_EQ( listings.size(), std::size_t( 1 ) );
        UT_CHECK_EQ( listings[ 0 ].second.req, theirs );
    } );

    registry.add( "a front end that follows another has ids of its own, not the last one's", []() {
        Rig rig;
        rig.defineNat( 10 );
        // Queries are counted apart from requests, as LocalSession counts
        // them: the first query is the first id, after any requests.
        const us::RequestId listing = rig.proxy->listing( us::ListingFilter() );
        us::QueryOptions some;
        some.initialDemand = 2;
        some.retain = true;
        const us::QueryId first = rig.proxy->solve( "nat( $n );", some );
        UT_CHECK_EQ( listing, us::RequestId( 5001 ) );   // after defineNat's define
        UT_CHECK_EQ( first, us::QueryId( 5000 ) );
        rig.settle();

        // The first goes without closing, leaving its query on the core --
        // as `unify-lens --connect` does when it quits -- and another
        // comes, counting from the same start.
        rig.proxy.reset();
        UT_CHECK( eventually( [ & ]() { return rig.connect() == 0; } ) );
        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        us::QueryOptions all;
        all.initialDemand = 100;
        const us::QueryId second = rig.proxy->solve( "nat( $n );", all );
        UT_CHECK_EQ( second, first );
        rig.settle();
        UT_CHECK_EQ( solutionsFor( rec, second ), std::size_t( 10 ) );

        // The first front end's query, asked for more on the core: its
        // answers are not put down to the second's query of the same number.
        rig.local->demand( 1, us::Stream::Solutions, 5 );
        rig.local->waitUntilQuiet();
        rig.settle();
        UT_CHECK_EQ( solutionsFor( rec, second ), std::size_t( 10 ) );
        UT_CHECK_EQ( solutionsFor( rec, 1 | ur::kServerIdBit ), std::size_t( 5 ) );
    } );

    registry.add( "a connection lost and made again is told: Lost, then Resumed, then what was missed", []() {
        Rig rig;
        Log log;
        rig.proxy->setLinkObserver( log.observer() );
        rig.proxy->subscribe( log, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        const std::size_t before = log.lines().size();
        UT_CHECK_EQ( log.changes(), std::string( "" ) );   // connect() is not a change

        rig.server->holdConnections( true );
        UT_CHECK( eventually( [ & ]() { return log.changes() == "Lost"; } ) );
        UT_CHECK( !rig.proxy->connected() );
        // Said while the proxy is away; kept for its resume.
        rig.local->listing( us::ListingFilter() );
        rig.local->waitUntilQuiet();
        rig.server->holdConnections( false );
        rig.settle();
        UT_CHECK( rig.proxy->connected() );

        UT_CHECK_EQ( log.changes(), std::string( "Lost Resumed" ) );
        const std::vector<std::string> lines = log.lines();
        const int resumed = log.find( "Resumed" );
        UT_CHECK_EQ( resumed, static_cast<int>( before ) + 1 );
        UT_CHECK( lines.size() > static_cast<std::size_t>( resumed ) + 1 );
        UT_CHECK_EQ( lines[ resumed + 1 ], std::string( "event" ) );   // the listing missed

        // Neither close() nor going away is a change of the link.
        rig.proxy->close();
        rig.proxy.reset();
        UT_CHECK_EQ( log.changes(), std::string( "Lost Resumed" ) );
    } );

    registry.add( "a resume past the kept events is told as Expired, before the server says so", []() {
        Rig rig( /* resumeBuffer */ 3 );
        Log log;
        rig.proxy->setLinkObserver( log.observer() );
        rig.proxy->subscribe( log, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();

        rig.server->holdConnections( true );
        UT_CHECK( eventually( [ & ]() { return log.changes() == "Lost"; } ) );
        for ( int i = 0; i < 5; ++i ) {   // more than the three kept
            rig.local->listing( us::ListingFilter() );
        }
        rig.local->waitUntilQuiet();
        rig.server->holdConnections( false );
        rig.settle();

        UT_CHECK_EQ( log.changes(), std::string( "Lost Resumed Expired" ) );
        UT_CHECK( log.find( "Expired" ) < log.find( "failed: resume point expired" ) );
        UT_CHECK( log.find( "failed: resume point expired" ) >= 0 );

        // A resubscribe the caller asked for is answered in the stream
        // alone: the link did not change.
        Log other;
        rig.proxy->subscribe( other, 1 );
        rig.settle();
        UT_CHECK_EQ( log.changes(), std::string( "Lost Resumed Expired" ) );
    } );

    registry.add( "a query asked while the server was out of reach is told as starting", []() {
        Rig rig;
        Log log;
        rig.proxy->setLinkObserver( log.observer() );
        rig.proxy->subscribe( log, 0 );
        rig.defineNat( 3 );
        const us::QueryId before = rig.proxy->solve( "nat( $n );", us::QueryOptions() );
        rig.settle();

        rig.server->holdConnections( true );
        UT_CHECK( eventually( [ & ]() { return log.changes() == "Lost"; } ) );
        const us::QueryId away = rig.proxy->solve( "nat( $n );", us::QueryOptions() );
        rig.server->holdConnections( false );
        rig.settle();
        UT_CHECK_EQ( log.changes(), std::string( "Lost Resumed" ) );
        // Only the one the session had not had.
        UT_CHECK( log.starting() == std::vector<us::QueryId>{ away } );
        UT_CHECK( before != away );

        // And a daemon replaced: what was asked meanwhile goes to the new one.
        rig.server.reset();
        UT_CHECK( eventually( [ & ]() { return log.changes() == "Lost Resumed Lost"; } ) );
        const us::QueryId later = rig.proxy->solve( "nat( $n );", us::QueryOptions() );
        rig.local = std::make_shared<us::LocalSession>();
        UT_CHECK_EQ( rig.local->start(), 0 );
        rig.serve();
        rig.settle();
        UT_CHECK_EQ( log.changes(), std::string( "Lost Resumed Lost Replaced" ) );
        UT_CHECK( log.starting() == ( std::vector<us::QueryId>{ away, later } ) );
    } );

    registry.add( "a server that goes silent without closing is found by the heartbeat", []() {
        // Shakes hands, then reads everything and answers nothing: a
        // machine switched off, as far as TCP can tell.
        DeafServer deaf( []( const ur::ClientMessage& ) { return false; } );
        ur::ProxySession proxy;
        ur::ProxySession::Options o;
        o.port = deaf.port;
        o.heartbeat = std::chrono::milliseconds( 50 );
        o.deadAfter = std::chrono::milliseconds( 300 );
        UT_CHECK_EQ( proxy.connect( o ), 0 );
        std::string why;
        std::mutex  whyLock;
        proxy.setLinkObserver( [ & ]( const ur::ProxySession::LinkChange& c ) {
            if ( c.kind == ur::ProxySession::LinkChange::Kind::Lost ) {
                std::lock_guard<std::mutex> g( whyLock );
                why = c.problem;
            }
        } );
        const auto began = std::chrono::steady_clock::now();
        UT_CHECK( eventually( [ & ]() {
            std::lock_guard<std::mutex> g( whyLock );
            return !why.empty();
        } ) );
        UT_CHECK( std::chrono::steady_clock::now() - began >= std::chrono::milliseconds( 250 ) );
        std::lock_guard<std::mutex> g( whyLock );
        UT_CHECK_MSG( why.find( "nothing heard from 127.0.0.1:" ) != std::string::npos, why );
    } );

    registry.add( "a front end that goes silent is let go, and another is served", []() {
        auto local = std::make_shared<us::LocalSession>();
        UT_CHECK_EQ( local->start(), 0 );
        ur::SessionServer::Options so;
        so.clientTimeout = std::chrono::milliseconds( 300 );
        auto core = local;
        so.quiet = [ core ]() { core->waitUntilQuiet(); };
        ur::SessionServer server( local, so );
        UT_CHECK_EQ( server.start(), 0 );

        // Connected, then nothing more -- not even a close.
        RawClient silent( server.port() );
        ur::Hello hello;
        hello.client = 42;
        silent.send( ur::ClientMessage( hello ) );
        silent.receiveA<ur::Welcome>();
        const auto began = std::chrono::steady_clock::now();
        UT_CHECK( silent.closedByPeer() );
        UT_CHECK( std::chrono::steady_clock::now() - began >= std::chrono::milliseconds( 250 ) );

        // Another front end, which a vanished one would have kept out.
        ur::ProxySession proxy;
        ur::ProxySession::Options o;
        o.port = server.port();
        o.heartbeat = std::chrono::milliseconds( 50 );
        UT_CHECK_EQ( proxy.connect( o ), 0 );
        Rec rec;
        proxy.subscribe( rec, 0 );

        // And one that is idle but alive stays: its heartbeat is something
        // said, well inside the server's patience.
        std::atomic<bool> lost{ false };
        proxy.setLinkObserver( [ &lost ]( const ur::ProxySession::LinkChange& c ) {
            if ( c.kind == ur::ProxySession::LinkChange::Kind::Lost ) {
                lost = true;
            }
        } );
        std::this_thread::sleep_for( std::chrono::milliseconds( 1000 ) );
        UT_CHECK( proxy.connected() );
        proxy.listing( us::ListingFilter() );
        UT_CHECK( proxy.waitUntilQuiet( std::chrono::seconds( 30 ) ) );
        UT_CHECK_EQ( rec.all<us::Listing>().size(), std::size_t( 1 ) );
        UT_CHECK( !lost );
    } );

    registry.add( "a server replaced by another is told as Replaced, and the stream goes on", []() {
        Rig rig;
        Log log;
        rig.proxy->setLinkObserver( log.observer() );
        rig.proxy->subscribe( log, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();

        // The daemon restarted: a new core behind a new server, same port.
        rig.server.reset();
        UT_CHECK( eventually( [ & ]() { return log.changes() == "Lost"; } ) );
        rig.local = std::make_shared<us::LocalSession>();
        UT_CHECK_EQ( rig.local->start(), 0 );
        rig.serve();
        rig.settle();
        UT_CHECK_EQ( log.changes(), std::string( "Lost Replaced" ) );
        // The new server cannot resume another's stream, and says so --
        // after the change was told.
        UT_CHECK( log.find( "Replaced" ) < log.find( "failed: resume point expired" ) );

        // And serves: from the new core.
        const std::size_t before = log.lines().size();
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        UT_CHECK( log.lines().size() > before );
        UT_CHECK_EQ( log.changes(), std::string( "Lost Replaced" ) );
    } );

    registry.add( "a request sent again on a new connection is acknowledged, not done twice", []() {
        Rig rig;
        rig.proxy.reset();   // one client at a time: this test is the client
        ur::Request define;
        define.cseq = 1;
        define.id = 7;
        define.body = ur::Define{ "twice( once );\n", transcript(), us::OverwritePolicy::Append };
        ur::Hello hello;
        hello.client = 0xc0ffee;
        {
            ur::Welcome welcome;
            const std::unique_ptr<RawClient> c = connectWhenFree( rig.port, hello, welcome );
            UT_CHECK_EQ( welcome.received, std::uint64_t( 0 ) );
            c->send( define );
            UT_CHECK_EQ( c->receiveA<ur::Ack>().cseq, std::uint64_t( 1 ) );
        }
        {
            // As a proxy would after losing the connection before the Ack.
            // The same client: it takes over, if the old connection lingers.
            RawClient c( rig.port );
            c.send( hello );
            UT_CHECK_EQ( c.receiveA<ur::Welcome>().received, std::uint64_t( 1 ) );
            c.send( define );
            UT_CHECK_EQ( c.receiveA<ur::Ack>().cseq, std::uint64_t( 1 ) );
        }
        rig.local->waitUntilQuiet();
        UT_CHECK( eventually( [ & ]() { return rig.connect() == 0; } ) );
        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        us::QueryOptions opt;
        opt.initialDemand = 5;
        const us::QueryId q = rig.proxy->solve( "twice( $t );", opt );
        rig.settle();
        UT_CHECK_EQ( solutionsFor( rec, q ), std::size_t( 1 ) );
    } );

    registry.add( "a subscriber is served again after a drop without asking", []() {
        // Twice: on a session that has said nothing yet, where every resume
        // point is 0; and after events the proxy never saw, made on the
        // core before the subscription -- which it must not bring back.
        for ( int round = 0; round < 2; ++round ) {
            Rig rig;
            if ( round == 1 ) {
                rig.local->listing( us::ListingFilter() );
                rig.local->listing( us::ListingFilter() );
                rig.local->waitUntilQuiet();
            }
            Rec rec;
            rig.proxy->subscribe( rec, 0 );
            rig.settle();
            rig.proxy->dropConnection();
            // Nothing more is asked of the proxy: it comes back for the
            // subscription's sake, and the event made on the core reaches it.
            const us::RequestId theirs = rig.local->listing( us::ListingFilter() );
            UT_CHECK( eventually( [ & ]() { return !rec.all<us::Listing>().empty(); } ) );
            rig.settle();
            const auto listings = rec.all<us::Listing>();
            UT_CHECK_MSG( listings.size() == 1, "round " << round << ": " << listings.size() << " listings" );
            UT_CHECK_EQ( listings.back().second.req, theirs | ur::kServerIdBit );
        }
    } );

    registry.add( "a client coming back takes over its old connection, still open", []() {
        Rig rig;
        rig.proxy.reset();
        ur::Hello hello;
        hello.client = 0xfeed;
        ur::Welcome welcome;
        const std::unique_ptr<RawClient> old = connectWhenFree( rig.port, hello, welcome );
        // The same client again, while the old connection is open and
        // silent -- as a network that failed unnoticed would leave it.
        RawClient back( rig.port );
        back.send( hello );
        back.receiveA<ur::Welcome>();
        UT_CHECK( old->closedByPeer() );
    } );

    registry.add( "a subscribe made while the server is away is made once", []() {
        Rig rig;
        Rec first;
        rig.proxy->subscribe( first, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        const us::Seq lastSeen = first.lastSeq();
        rig.server->stop();
        Rec second;
        rig.proxy->subscribe( second, lastSeen );
        std::this_thread::sleep_for( std::chrono::milliseconds( 250 ) );
        rig.serve();   // another session: the resume point is gone
        rig.settle();
        std::size_t expiries = 0;
        for ( const auto& f : second.all<us::Failed>() ) {
            expiries += f.second.reason == "resume point expired";
        }
        UT_CHECK_EQ( expiries, std::size_t( 1 ) );
    } );

    registry.add( "a request that went out on a connection that died unheard is sent again", []() {
        // A server that takes a request, does not acknowledge it, and goes
        // -- as one would whose network fell over. Then the real server, on
        // the same port. Nothing else is asked of the proxy meanwhile: it
        // comes back for the request's sake.
        DeafServer deaf( []( const ur::ClientMessage& m ) {
            return std::holds_alternative<ur::Request>( m );
        } );
        ur::ProxySession proxy;
        ur::ProxySession::Options o;
        o.port = deaf.port;
        UT_CHECK_EQ( proxy.connect( o ), 0 );
        proxy.define( "heard( yes );\n", transcript(), us::OverwritePolicy::Append );
        deaf.join();

        auto local = std::make_shared<us::LocalSession>();
        UT_CHECK_EQ( local->start(), 0 );
        auto spy = std::make_shared<DefineSpy>( local );
        ur::SessionServer::Options so;
        so.port = deaf.port;
        so.quiet = [ local ]() { local->waitUntilQuiet(); };
        ur::SessionServer server( spy, so );
        UT_CHECK_EQ( server.start(), 0 );
        UT_CHECK( eventually( [ & ]() { return spy->defines() == 1; } ) );
    } );

    registry.add( "a sync point that went out on a connection that died unheard is asked again", []() {
        DeafServer deaf( []( const ur::ClientMessage& m ) {
            return std::holds_alternative<ur::Sync>( m );
        } );
        ur::ProxySession proxy;
        ur::ProxySession::Options o;
        o.port = deaf.port;
        UT_CHECK_EQ( proxy.connect( o ), 0 );
        bool settled = false;
        std::thread waiter( [ & ]() { settled = proxy.waitUntilQuiet( std::chrono::seconds( 30 ) ); } );
        deaf.join();

        auto local = std::make_shared<us::LocalSession>();
        UT_CHECK_EQ( local->start(), 0 );
        ur::SessionServer::Options so;
        so.port = deaf.port;
        so.quiet = [ local ]() { local->waitUntilQuiet(); };
        ur::SessionServer server( local, so );
        UT_CHECK_EQ( server.start(), 0 );
        waiter.join();
        UT_CHECK( settled );
    } );

    registry.add( "a frame too large to be one is not read, and the server goes on", []() {
        Rig rig;
        {
            boost::asio::io_context io;
            tcp::socket s( io );
            s.connect( tcp::endpoint( boost::asio::ip::make_address( "127.0.0.1" ), rig.port ) );
            const unsigned char huge[ 4 ] = { 0xff, 0xff, 0xff, 0xff };
            boost::asio::write( s, boost::asio::buffer( huge, 4 ) );
            unsigned char b;
            boost::system::error_code ec;
            boost::asio::read( s, boost::asio::buffer( &b, 1 ), ec );
            UT_CHECK( ec );   // closed, without an answer and without a 4 GB buffer
        }
        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        rig.proxy->listing( us::ListingFilter() );
        rig.settle();
        UT_CHECK_EQ( rec.all<us::Listing>().size(), std::size_t( 1 ) );
    } );

    registry.add( "requests made while the server is away are sent when it is back", []() {
        Rig rig;
        rig.server->stop();
        rig.proxy->define( "away( yes );\n", transcript(), us::OverwritePolicy::Append );
        std::this_thread::sleep_for( std::chrono::milliseconds( 250 ) );
        rig.serve();

        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        us::QueryOptions opt;
        opt.initialDemand = 5;
        const us::QueryId q = rig.proxy->solve( "away( $a );", opt );
        rig.settle();
        UT_CHECK_EQ( solutionsFor( rec, q ), std::size_t( 1 ) );
    } );

    registry.add( "close reaches the core, and the proxy delivers nothing after it", []() {
        Rig rig;
        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        rig.defineNat( 3 );
        us::QueryOptions opt;
        opt.initialDemand = 3;
        opt.retain = true;
        rig.proxy->solve( "nat( $n );", opt );
        rig.settle();
        UT_CHECK_EQ( rig.local->describe().retainedQueries, std::uint64_t( 1 ) );

        rig.proxy->close();
        UT_CHECK_EQ( rig.proxy->describe().retainedQueries, std::uint64_t( 0 ) );
        UT_CHECK( eventually( [ & ]() { return rig.local->describe().retainedQueries == 0; } ) );

        const std::size_t before = rec.events().size();
        rig.proxy->listing( us::ListingFilter() );
        UT_CHECK( !rig.proxy->waitUntilQuiet( std::chrono::milliseconds( 200 ) ) );
        UT_CHECK_EQ( rec.events().size(), before );
    } );

    registry.add( "a stopped server hears no more from its session, which goes on", []() {
        Rig rig;
        Rec rec;
        rig.proxy->subscribe( rec, 0 );
        rig.defineFlood();
        rig.settle();
        // Output, and plenty of it, while the server goes away.
        us::QueryOptions opt;
        opt.initialDemand = 1;
        rig.proxy->solve( "flood( 300 );", opt );
        UT_CHECK( eventually( [ & ]() { return !rec.all<us::Output>().empty(); } ) );
        std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
        rig.proxy.reset();
        rig.server.reset();
        // Under ASan this is the test: the session delivers to nobody, not
        // to a server that is gone.
        rig.local->waitUntilQuiet();
        rig.local->listing( us::ListingFilter() );
        rig.local->waitUntilQuiet();
    } );

    return registry.run( "remote session (G7)" ) == 0 ? 0 : 1;
}
