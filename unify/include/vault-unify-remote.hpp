#if !defined( _VAULT_UNIFY_REMOTE_HPP )
#define _VAULT_UNIFY_REMOTE_HPP

/**
 * @file vault-unify-remote.hpp
 *
 * A Session over a socket -- lens gate G7, deliverable D6.
 *
 *   ProxySession    a Session whose core is at the other end of a TCP
 *                   connection. What `unify-lens --connect` uses.
 *   SessionServer   serves one Session to one ProxySession at a time.
 *                   `unify-lensd` is a LocalSession with one of these in
 *                   front (ARCHITECTURE.md section 2.2).
 *
 * Both speak only the session boundary (vault-unify-session.hpp) and the
 * wire format (src/remote/vault-unify-wire.hpp); neither knows an engine
 * type, so the library they are in does not link the engine. That is why
 * they live here, beside the boundary, rather than in lens: the contract
 * suite that holds them to it is the engine's, and a BEAM core would serve
 * itself with the same server.
 *
 * What a remote session adds, and where it is handled:
 *
 *  - Ids. A request returns its id at once, so the proxy makes it up; the
 *    server maps the id its session chose back to the proxy's in every
 *    event. Ids the server makes up -- for what this connection did not
 *    ask for, such as a load's startup query -- have kServerIdBit set.
 *  - Order. The server numbers the events it sends, its own `seq`, so an
 *    answer it makes itself (a refused request, an expired resume point)
 *    takes its place in the one gapless stream.
 *  - Reconnection. The server keeps the last events it sent; a proxy that
 *    lost its connection makes a new one at its next request, and
 *    `subscribe( sink, lastSeen )` replays what was missed, or answers
 *    Failed{"resume point expired"}.
 *  - describe(). Answered from the handshake, and refreshed by every
 *    sync point -- the counters in it are as of the last one.
 */

#include "vault-unify-session.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vault {
namespace unify {
namespace remote {

namespace us = vault::unify::session;

// ---------------------------------------------------------------------------
// ProxySession
// ---------------------------------------------------------------------------

class ProxySession : public us::Session {
public:
    struct Options {
        std::string   host = "127.0.0.1";
        std::uint16_t port = 0;
        std::string   token;   //!< the server's shared secret; empty if it has none

        /**
         * The first request or query id handed out. A test sets it far from
         * the ids the session behind the server chooses, so that an id the
         * server passed on without mapping it cannot match by luck.
         */
        std::uint64_t firstId = 1;

        /**
         * A server that vanishes without closing -- a machine switched off,
         * a cable pulled -- sends nothing more, and TCP says nothing for
         * hours. So when the proxy has heard nothing for `heartbeat` it
         * asks for a sync point (not a quiet one: an answer, not a wait),
         * and when it has heard nothing for `deadAfter` it lets the
         * connection go, as lost. Not while a quiet sync point is
         * outstanding, which a busy core may take its time over. 0 turns
         * it off.
         */
        std::chrono::milliseconds heartbeat{ 5000 };
        std::chrono::milliseconds deadAfter{ 15000 };
    };

    ProxySession();
    ~ProxySession() override;

    /**
     * Connect and shake hands. Blocks, as LocalSession::start() does: a
     * session is not usable before describe() can be answered. 0, or -1
     * with lastError() saying why.
     */
    int connect( const Options& options );
    std::string lastError() const;

    /**
     * A sync point: everything the server's session can do now is done, and
     * every event it produced has been delivered. The proxy's counterpart of
     * LocalSession::waitUntilQuiet(), and like it a harness hook -- a front
     * end never needs to wait. False if the connection went before the
     * answer came, or `timeout` passed.
     */
    bool waitUntilQuiet( std::chrono::milliseconds timeout = std::chrono::seconds( 60 ) );

    /** Lose the connection, as a network would. The next request makes a new one. */
    void dropConnection();

    /**
     * What happened to the connection -- for a front end to say so (lens
     * gate G7.3) and to know when what it shows may no longer be the
     * core's (G7.4). Not events of the session: they come from no core,
     * and have no place in its `seq` order.
     */
    struct LinkChange {
        enum class Kind {
            /** The connection went. Requests made now wait for it, as do
             *  the subscription's events; the proxy keeps trying. */
            Lost,
            /** Back, to the same session: what was missed is replayed --
             *  unless an Expired follows. */
            Resumed,
            /** Back, to the same session, but what was missed is gone: it
             *  answered "resume point expired". The core is the same; what
             *  a front end learnt from the events missed is not known. */
            Expired,
            /** Back, to a different session -- the daemon was restarted.
             *  Nothing the old one had is there: no world, no queries. */
            Replaced,
        };
        Kind        kind = Kind::Lost;
        std::string problem;   //!< for Lost: why

        /**
         * For Resumed and Replaced: queries whose `solve` the session had
         * not received -- asked while the proxy was away, or written to a
         * connection that died unheard -- and which go to it now. They
         * begin in the session it came back to, and are answered there:
         * a front end that ends what it can no longer trust keeps these.
         */
        std::vector<us::QueryId> starting;
    };

    /**
     * Be told of each LinkChange, on one of the proxy's threads and without
     * its locks held. Ordered with the events: a Resumed or Replaced comes
     * before any event of the new connection, an Expired before any event
     * after the resume point the server refused. Set it before subscribe(),
     * and not again; the first connect() is not a change.
     */
    void setLinkObserver( std::function<void( const LinkChange& )> observer );

    /** Whether a connection is up now. */
    bool connected() const;

    // -- Session -------------------------------------------------------------

    us::Capabilities describe() const override;
    void close() override;
    void subscribe( us::EventSink& sink, us::Seq resumeFrom = 0 ) override;

    us::RequestId define( std::string text, us::Origin origin,
                          us::OverwritePolicy policy ) override;
    us::RequestId undefine( us::PredicateKey key, us::ModuleId scope ) override;
    us::RequestId listing( us::ListingFilter filter ) override;
    us::RequestId source( us::PredicateKey key ) override;

    us::QueryId   solve( std::string goalText, us::QueryOptions options ) override;
    us::RequestId demand( us::QueryId query, us::Stream stream, std::uint32_t n ) override;
    us::RequestId cancel( us::QueryId query ) override;
    us::RequestId release( us::QueryId query ) override;
    us::RequestId inspect( us::QueryId query, std::uint64_t solutionIndex,
                           us::ValuePath path, us::ValueBudget budget ) override;

    us::RequestId save( std::string path, us::SaveOptions options ) override;
    us::RequestId load( std::string path ) override;
    us::RequestId insert( std::string path, us::OverwritePolicy policy ) override;
    us::RequestId journal( std::string path, us::FoundJournal found ) override;
    us::RequestId startup( std::string goal ) override;
    us::RequestId history( us::HistoryFilter filter ) override;

    us::RequestId debug( us::DebugCommand command ) override;

    struct Impl;

private:
    std::unique_ptr<Impl> m_impl;
};

// ---------------------------------------------------------------------------
// SessionServer
// ---------------------------------------------------------------------------

class SessionServer {
public:
    struct Options {
        /** Where to listen. Loopback unless told otherwise (SESSION-API.md 7). */
        std::string   address = "127.0.0.1";
        std::uint16_t port = 0;           //!< 0: any free port; see port()
        std::string   token;              //!< required of every Hello; empty: none
        std::uint32_t resumeBuffer = 4096;   //!< events kept for a reconnect

        /**
         * How long a new connection has to say hello. One that has not is
         * let go: eight silent connections would otherwise hold every place
         * there is to shake hands, for as long as the server runs.
         */
        std::chrono::milliseconds handshakeTimeout{ 10000 };

        /**
         * How long a connected front end may say nothing before it is let
         * go -- a proxy pings every few seconds while idle, so this is
         * one that vanished without closing. Without it, it would stay the
         * one front end connected, and every other be refused. 0: never.
         */
        std::chrono::milliseconds clientTimeout{ 30000 };

        /**
         * Let the session finish what it can, for a Sync with `quiet`
         * (LocalSession::waitUntilQuiet). Without it, such a Sync is a ping.
         */
        std::function<void()> quiet;
    };

    /**
     * Serve `session`, which must not deliver to this server once it is
     * destroyed: the destructor resubscribes the session elsewhere, and
     * relies on subscribe() handing over -- once it returns, the previous
     * sink is not called again, as LocalSession guarantees.
     */
    SessionServer( us::SessionPtr session, Options options );
    ~SessionServer();

    /** Listen, and serve from a thread of its own. 0, or -1 with lastError(). */
    int start();
    void stop();

    /** The port listened on, once start() succeeded. */
    std::uint16_t port() const;
    std::string lastError() const;

    /**
     * Test hook: answer the next request Failed, not forwarding it -- the
     * contract suite's injected infrastructure failure.
     */
    void failNextRequest();

    /**
     * Test hook: while held, let the connected front end go and refuse
     * every new one -- a server out of reach without being replaced, as
     * behind a network that is down. Its session goes on meanwhile, and
     * what it says is kept for a resume as usual.
     */
    void holdConnections( bool held );

    struct Impl;

private:
    std::shared_ptr<Impl> m_impl;
};

} // namespace remote
} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_REMOTE_HPP
