#if !defined( _VAULT_UNIFY_WIRE_HPP )
#define _VAULT_UNIFY_WIRE_HPP

/**
 * @file vault-unify-wire.hpp
 *
 * The wire format of a remote session -- lens gate G7, deliverable D6.
 *
 * What crosses a socket between `ProxySession` (the front end's side) and
 * `SessionServer` (the side that owns a real Session, as `unify-lensd`
 * does). It is the session boundary (vault-unify-session.hpp) put into
 * bytes, plus the four things a connection needs that an in-process
 * session does not: a handshake, a subscription, a sync point, and a way
 * to say goodbye.
 *
 * Shape. A connection carries FRAMES: a four-byte little-endian length,
 * then that many bytes of payload. A payload is one message: a one-byte
 * tag, then the message's fields in declaration order. The primitives are
 *
 *   unsigned integer   LEB128 varint, at most ten bytes
 *   signed integer     zigzag, then varint
 *   double             eight bytes, the IEEE-754 bits little-endian
 *   bool               one byte, 0 or 1 (anything else is an error)
 *   string             varint length, then the bytes
 *   optional<T>        bool present, then T if it is
 *   vector<T>          varint count, then each T
 *   enum               varint of the enumerator's position
 *   variant            varint of the alternative's index, then it
 *
 * Nothing is aligned and nothing is implicit, so both ends agree by
 * construction rather than by the compiler's layout.
 *
 * Decoding is strict, because the bytes come from another process: a
 * truncated field, a tag or enumerator out of range, a bool that is not 0
 * or 1, a count that cannot fit in what is left, trailing bytes, or a
 * value nested deeper than kMaxValueDepth -- each is an error, reported,
 * never a crash and never a guess. The codec's own test feeds it every
 * one of those.
 *
 * Values deeper than kMaxValueDepth are not refused on the way out: the
 * encoder cuts them there and marks the node `truncated`, exactly as a
 * ValueBudget would. `inspect` reaches below the cut, so nothing becomes
 * unreachable; it only stops a deep term from being a deep recursion on
 * the other side.
 */

#include "vault-unify-session.hpp"

#include <cstdint>
#include <string>
#include <variant>

namespace vault {
namespace unify {
namespace remote {

namespace us = vault::unify::session;

/** Bumped on any change a peer of the previous version could misread. */
constexpr std::uint32_t kProtocolVersion = 2;   // 2: history, startup

/** The first bytes of every Hello: a stray connection says what it is not. */
constexpr const char* kMagic = "unify-session";

/** A frame larger than this is refused before it is read. */
constexpr std::uint32_t kMaxFrameBytes = 64u * 1024u * 1024u;

/** Values nest no deeper than this on the wire; see the file comment. */
constexpr std::uint32_t kMaxValueDepth = 1000;

/**
 * Ids the SERVER makes up -- for a request or a query this connection did
 * not start, such as a load's startup query -- have this bit set. A proxy
 * hands out ids below it, so the two never meet.
 */
constexpr std::uint64_t kServerIdBit = std::uint64_t( 1 ) << 63;

// ---------------------------------------------------------------------------
// Client to server
// ---------------------------------------------------------------------------

/**
 * The first message on a connection. `token` is the shared secret
 * (SESSION-API.md section 7); `session` is the id a previous Welcome gave,
 * to come back to that session, or 0. `client` names the proxy, the same
 * on every connection it makes, so the server can say which of its
 * requests it has already had (Welcome::received).
 */
struct Hello {
    std::string   magic = kMagic;
    std::uint32_t version = kProtocolVersion;
    std::string   token;
    std::uint64_t session = 0;
    std::uint64_t client = 0;
};

// One request each, carrying the Session call's arguments as they are.

struct Define    { std::string text; us::Origin origin; us::OverwritePolicy policy = us::OverwritePolicy::Append; };
struct Undefine  { us::PredicateKey key; us::ModuleId scope = us::kNoModule; };
struct ListingQ  { us::ListingFilter filter; };
struct Source    { us::PredicateKey key; };
struct Solve     { std::string goalText; us::QueryOptions options; };
struct Demand    { us::QueryId query = us::kNoQuery; us::Stream stream = us::Stream::Solutions; std::uint32_t n = 0; };
struct Cancel    { us::QueryId query = us::kNoQuery; };
struct Release   { us::QueryId query = us::kNoQuery; };
struct Inspect   { us::QueryId query = us::kNoQuery; std::uint64_t solutionIndex = 0; us::ValuePath path; us::ValueBudget budget; };
struct Save      { std::string path; us::SaveOptions options; };
struct Load      { std::string path; };
struct Insert    { std::string path; us::OverwritePolicy policy = us::OverwritePolicy::Append; };
struct Journal   { std::string path; us::FoundJournal found = us::FoundJournal::Ask; };
struct Debug     { us::DebugCommand command; };
struct HistoryQ  { us::HistoryFilter filter; };
struct Startup   { std::string goal; };

using RequestBody = std::variant<
    Define, Undefine, ListingQ, Source, Solve, Demand, Cancel, Release,
    Inspect, Save, Load, Insert, Journal, Debug, HistoryQ,
    Startup >;

/**
 * A request, under the id the PROXY gave it: the RequestId it returned to
 * its caller -- or, for Solve, the QueryId. The server answers with events
 * that carry this id, whatever id the session behind it chose.
 *
 * `cseq` numbers the proxy's requests, from 1, across all its connections.
 * The server acknowledges each (Ack) and passes on none twice: a proxy
 * sends again on a new connection what was not acknowledged on the old,
 * since a request written just as a connection failed may never have
 * arrived -- TCP took it, and the peer was gone.
 */
struct Request {
    std::uint64_t cseq = 0;
    std::uint64_t id = 0;
    RequestBody   body;
};

/**
 * Start forwarding events: from now on, or, with `resume`, after
 * `resumeFrom` -- which may be 0, everything kept: Session::subscribe's 0
 * means "from now on", and a proxy coming back to a session that had sent
 * nothing yet needs the other. Answered by Subscribed with the same
 * `token`, before any event of the new subscription; see Subscribed.
 */
struct Subscribe { std::uint64_t token = 0; us::Seq resumeFrom = 0; bool resume = false; };

/**
 * A sync point. Answered by Settled with the same `token`, after every
 * event the server had sent before it. With `quiet`, the server first lets
 * its session finish all the work it can (LocalSession::waitUntilQuiet()),
 * which is what a harness's settle() needs; without, it is a ping.
 */
struct Sync { std::uint64_t token = 0; bool quiet = false; };

/** Close the session (Session::close()), then the connection. Numbered as a Request is. */
struct Close { std::uint64_t cseq = 0; };

using ClientMessage = std::variant< Hello, Request, Subscribe, Sync, Close >;

// ---------------------------------------------------------------------------
// Server to client
// ---------------------------------------------------------------------------

/**
 * The handshake's answer. `session` identifies the session served, for a
 * later Hello to come back to; `resumed` says this connection did. `caps`
 * is what describe() answers until the next Settled. `received` is the
 * last request `cseq` this server has had from the Hello's client: the
 * proxy sends again only those after it. `seq` is the last event the
 * session has published: a subscription made from now on begins no
 * earlier, which is where a proxy resumes if it loses the connection
 * before the server has said (Subscribed::from).
 */
struct Welcome {
    std::uint32_t    version = kProtocolVersion;
    std::uint64_t    session = 0;
    bool             resumed = false;
    std::uint64_t    received = 0;
    us::Seq          seq = 0;
    us::Capabilities caps;
};

/** The handshake failed; the server closes the connection after this. */
struct Refused { std::string reason; };

/**
 * Every event after this belongs to the subscription `token` asked for:
 * with a resume point, the replay from just after it, or the Failed saying
 * it expired. A proxy resuming drops what arrives before this, which is
 * what the connection was still carrying of the old subscription -- the
 * replay brings those events again, in their place.
 */
struct Subscribed {
    std::uint64_t token = 0;
    /**
     * The seq after which the subscription's events begin. A proxy that
     * must make a new connection before any of them arrived resumes from
     * here, so that nothing published meanwhile is missed.
     */
    us::Seq       from = 0;
};

/** Requests up to `cseq` have been had, and none is needed again. */
struct Ack { std::uint64_t cseq = 0; };

/** The answer to Sync, with describe()'s answer and the last seq, as of now. */
struct Settled {
    std::uint64_t    token = 0;
    us::Seq          seq = 0;
    us::Capabilities caps;
};

using ServerMessage = std::variant< Welcome, Refused, us::Event, Settled, Subscribed, Ack >;

// ---------------------------------------------------------------------------
// The codec
// ---------------------------------------------------------------------------

std::string encode( const ClientMessage& message );
std::string encode( const ServerMessage& message );

/** False, with `error` saying what was wrong, for any payload not exactly one message. */
bool decode( const std::string& payload, ClientMessage& out, std::string& error );
bool decode( const std::string& payload, ServerMessage& out, std::string& error );

} // namespace remote
} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_WIRE_HPP
