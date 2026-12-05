#if !defined( _LENS_APP_SESSION_BRIDGE_HPP )
#define _LENS_APP_SESSION_BRIDGE_HPP

/**
 * @file session-bridge.hpp
 *
 * Between the model's `CommandRequest`s and a real `Session`.
 *
 * The model returns requests rather than issuing them (UI.md section 6), so
 * something has to turn "the transcript wants to solve this text" into a
 * call on the boundary and the resulting events back into something the
 * model can fold. That is all this does, and it lives in `app/` because it
 * is the only place that is allowed to know both sides exist.
 *
 * It also owns the queue between the session thread and the UI thread. The
 * rule from ARCHITECTURE.md section 3 is that the session thread never
 * touches the model: events land in a mutex-guarded deque here, and the UI
 * thread drains it when it is ready. Nothing in `model/` ever sees a thread.
 */

#include "../model/model.hpp"

#include "vault-unify-session.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace lens {

class SessionBridge {
public:
    SessionBridge();
    ~SessionBridge();

    /** Start the engine and subscribe. Returns an error string, or empty. */
    std::string start();

    /**
     * Or: use the engine `unify-lensd` serves at `host`:`port` (gate G7).
     * Everything past this is the same -- the bridge sees a `Session` either
     * way, and nothing above it knows which. Returns an error, or empty.
     */
    std::string connect( const std::string& host, std::uint16_t port,
                         const std::string& token = std::string() );

    /** Whether the engine is another process's (set by connect()). */
    bool remote() const { return m_remote; }

    /** What the core says it can do, for the model to tell the truth with. */
    const us::Capabilities& capabilities() const { return m_caps; }

    /**
     * Ask the core now, rather than the answer cached at start -- for the
     * counters (retainedQueries, liveRequests), which move.
     */
    us::Capabilities describeNow() const
    {
        return m_session ? m_session->describe() : us::Capabilities();
    }

    /**
     * The session itself, for a test that has to arrange what lens has no
     * gesture for yet -- a module's text, before G4 can load one.
     */
    us::Session& session() { return *m_session; }

    /** Issue one request. Unknown kinds are reported, never ignored. */
    void issue( Model& model, const CommandRequest& request );

    /**
     * Fold everything received so far into `model`, in the order it came:
     * the session's events, and -- for a remote engine -- what happened to
     * the connection (Model::sessionLost / sessionBack, gate G7.3/G7.4).
     * Returns how many there were.
     */
    std::size_t deliver( Model& model );

    /**
     * Block until the engine is quiet and every event has been delivered.
     *
     * For `--script` only, where a golden screen has to be a function of the
     * script rather than of how fast the machine is. The interactive loop
     * never calls it -- a UI that waited for the engine would be the design
     * ARCHITECTURE.md section 3.1 rejects.
     *
     * False if the answer never came: a daemon that went away (G7.3).
     */
    bool settle();

private:
    class Sink;

    void subscribe();

    std::shared_ptr<us::Session> m_session;
    std::function<bool()> m_quiet;   //!< the engine's sync point, local or remote
    bool m_remote = false;
    std::unique_ptr<Sink> m_sink;
    us::Capabilities m_caps;

    /** One thing the session's threads hand to the UI thread. */
    struct Item {
        bool        link = false;   //!< a change of the connection, not an event
        us::Event   event;
        bool        lost = false;   //!< link: lost, or back...
        Model::SessionReturn how = Model::SessionReturn::Resumed;   //!< ...how
        std::string why;            //!< link, lost: why
        std::vector<us::QueryId> starting;   //!< link, back: sent to it now
    };

    /** The last return's `starting`, for the Expired that may follow it. */
    std::vector<us::QueryId> m_starting;

    mutable std::mutex m_mutex;
    std::deque<Item> m_events;
};

} // namespace lens

#endif // _LENS_APP_SESSION_BRIDGE_HPP
