#if !defined( _LENS_TEST_SESSION_RIG_HPP )
#define _LENS_TEST_SESSION_RIG_HPP

/**
 * @file session-rig.hpp
 *
 * A Model and a SessionBridge over a real LocalSession, driven the way
 * `--script` drives them: fold a key, issue what it asked for, let the
 * engine settle, fold what came back. Shared by the suites that hold the
 * pair (session-test.cpp, image-test.cpp); each asserts on the model,
 * never on a rendered grid -- rule 6 of the method.
 *
 * Each suite runs twice. Given `--remote` (chooseSubject()), the engine is
 * across a socket: a SessionServer in front of it, in this process, and the
 * bridge connected to it as `unify-lens --connect` connects to unify-lensd.
 * The same assertions holding both ways is gate G7.8 -- "the screens are
 * identical" asserted on the model, not only on a grid.
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/app/layouts.hpp"
#include "../src/app/session-bridge.hpp"
#include "../src/model/model.hpp"

#include "vault-unify-local-session.hpp"
#include "vault-unify-remote.hpp"
#include "vault-unify.hpp"

#include <cstring>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace lens_test {

using namespace unify_test;
using namespace lens;

/** Whether this run's engine is across a socket. Set once, by main(). */
inline bool& remoteSubject()
{
    static bool remote = false;
    return remote;
}

/** Events a remote subject's server keeps for a resume (G7.4's tests shrink it). */
inline std::uint32_t& remoteResumeBuffer()
{
    static std::uint32_t events = 4096;
    return events;
}

/**
 * `--remote` in argv makes every Rig of this run connect to its engine over
 * loopback. Prints which, so a log says which subject failed.
 */
inline void chooseSubject( int argc, char** argv )
{
    for ( int i = 1; i < argc; ++i ) {
        if ( std::strcmp( argv[ i ], "--remote" ) == 0 ) {
            remoteSubject() = true;
        }
    }
    std::cout << "subject: " << ( remoteSubject() ? "remote (over loopback)" : "local" )
              << "\n";
}

/** A model wired to a live engine, the way the composition root wires it. */
class Rig {
public:
    explicit Rig( const char* layout = "run", int w = 120, int h = 40 )
    {
        m_model.setGeometry( w, h );
        registerShellCommands( m_model );
        m_model.keymap() = defaultKeymap();
        applyStockLayout( m_model, layout );
        m_model.rebuildHelp();

        std::string error;
        if ( remoteSubject() ) {
            /* What unify-lensd is, in this process. */
            vault::unify::setDebugTraceEnabled( false );
            serveEngine();
            error = m_bridge.connect( "127.0.0.1", m_port );
        } else {
            error = m_bridge.start();
        }
        if ( !error.empty() ) {
            UT_FAIL( "cannot start the engine: " << error );
        }
        /* The subject is what it says: a run that meant to cross a socket
         * and did not would pass for the remote half of G7.8. */
        if ( m_bridge.capabilities().location
             != ( remoteSubject() ? "remote:127.0.0.1" : "local" ) ) {
            UT_FAIL( "the engine is " << m_bridge.capabilities().location
                     << ", not what this run is for" );
        }
        m_model.setCapabilities( m_bridge.capabilities() );
        settle();

        Buffer* transcript = m_model.transcript();
        if ( !transcript ) {
            UT_FAIL( "layout '" << layout << "' has no transcript" );
        }
        while ( m_model.focusedBuffer() != transcript ) {
            press( "C-x o" );
        }
    }

    Model& model() { return m_model; }
    TranscriptState& transcript() { return m_model.transcript()->transcript; }

    /** One key sequence, exactly as runScript() does it. */
    void press( const char* keys )
    {
        KeySeq seq;
        if ( !parseKeySeq( keys, seq ) ) {
            UT_FAIL( "the test itself has a bad key sequence: '" << keys << "'" );
        }
        for ( const Key& key : seq ) {
            Event event;
            event.kind = Event::Kind::Key;
            event.key = key;
            m_issued = fold( m_model, event );
            for ( const CommandRequest& request : m_issued ) {
                ++m_asked[ request.kind ];
                m_bridge.issue( m_model, request );
                /* Read back BEFORE the engine settles: a query that finishes
                 * clears liveQuery, and a test that wants to ask "how many
                 * rows did that query get?" still needs to know its id. */
                if ( request.kind == "solve" ) {
                    m_lastQuery = transcript().liveQuery;
                }
            }
            if ( !m_issued.empty() && m_autoSettle ) {
                settle();
            }
        }
    }

    /** Type text into whatever has focus, without pressing Enter. */
    void type( const std::string& text )
    {
        for ( char c : text ) {
            Event event;
            event.kind = Event::Kind::Key;
            event.key = Key::character( (char32_t) (unsigned char) c );
            ( void ) fold( m_model, event );
        }
    }

    /** Type a line and press Enter. */
    void submit( const std::string& line )
    {
        type( line );
        press( "Enter" );
    }

    /** As main.cpp's script loop: until no event asks for anything more. */
    void settle()
    {
        for ( int round = 0; round < 64; ++round ) {
            if ( !m_bridge.settle() ) {
                UT_FAIL( "the engine's sync point never came back" );
            }
            const std::size_t delivered = m_bridge.deliver( m_model );
            const std::vector<CommandRequest> asked = m_model.takeRequests();
            if ( asked.empty() && delivered == 0 ) {
                break;
            }
            for ( const CommandRequest& request : asked ) {
                ++m_asked[ request.kind ];
                m_bridge.issue( m_model, request );
            }
        }
    }

    /** Issue a request directly, as a command handler's result would be. */
    void issue( const CommandRequest& request )
    {
        m_bridge.issue( m_model, request );
        settle();
    }

    /** How many requests of `kind` keys have asked for, in all. */
    std::size_t asked( const std::string& kind ) const
    {
        const auto it = m_asked.find( kind );
        return it == m_asked.end() ? 0 : it->second;
    }

    SessionBridge& bridge() { return m_bridge; }

    // -- a remote subject's daemon (G7.3, G7.4) --------------------------------

    vault::unify::remote::SessionServer& server() { return *m_server; }

    /**
     * The daemon restarted: its engine and server gone, a new engine served
     * on the same port. Nothing of the old one's is left but its files.
     */
    void replaceEngine()
    {
        stopEngine();
        startEngine();
    }

    /** replaceEngine() in two halves, for what happens between them. */
    void stopEngine()
    {
        m_server.reset();
        m_local.reset();
    }
    void startEngine() { serveEngine(); }

    /**
     * Fold what has arrived and issue what it asks for, without waiting
     * for the engine -- which, while it is out of reach, would not answer.
     */
    void pump()
    {
        m_bridge.deliver( m_model );
        for ( const CommandRequest& request : m_model.takeRequests() ) {
            ++m_asked[ request.kind ];
            m_bridge.issue( m_model, request );
        }
    }

    /** Whether a key that issued requests waits for the engine after it. */
    void setAutoSettle( bool on ) { m_autoSettle = on; }

    /**
     * The engine itself, whichever side of a socket it is on -- for a test
     * hook only a LocalSession has (stoppedJobs).
     */
    vault::unify::session::LocalSession& core()
    {
        if ( m_local ) {
            return *m_local;
        }
        return dynamic_cast<vault::unify::session::LocalSession&>( m_bridge.session() );
    }

    /** C-x o until a `kind` panel has focus (Tab completes in Source). */
    void focus( PanelKind kind )
    {
        for ( int i = 0; i < 24; ++i ) {
            const Buffer* focused = m_model.focusedBuffer();
            if ( focused && focused->kind == kind ) {
                return;
            }
            press( "C-x o" );
        }
        UT_FAIL( "could not focus the panel" );
    }

    /** The query the most recent solve started. */
    us::QueryId lastQuery() const { return m_lastQuery; }

    /** What the last key asked for. */
    const std::vector<CommandRequest>& issued() const { return m_issued; }

    std::size_t count( TranscriptEntry::Kind kind, us::QueryId query = us::kNoQuery )
    {
        std::size_t n = 0;
        for ( const TranscriptEntry& entry : transcript().entries ) {
            if ( entry.kind == kind
                 && ( query == us::kNoQuery || entry.query == query ) ) {
                ++n;
            }
        }
        return n;
    }

    /** The transcript, one entry per line, for a failure message. */
    std::string dump( std::size_t tail = 12 )
    {
        std::ostringstream os;
        const std::vector<TranscriptEntry>& entries = transcript().entries;
        const std::size_t from = entries.size() > tail ? entries.size() - tail : 0;
        for ( std::size_t i = from; i < entries.size(); ++i ) {
            os << "\n          | " << entries[i].text;
        }
        return os.str();
    }

private:
    /* Declared first, so they go last: the bridge lets go of the server
     * before the server lets go of the engine. */
    std::shared_ptr<vault::unify::session::LocalSession> m_local;
    std::unique_ptr<vault::unify::remote::SessionServer> m_server;
    std::uint16_t m_port = 0;   //!< the same across replaceEngine()
    bool m_autoSettle = true;

    /** What unify-lensd is, in this process: on m_port once one was chosen. */
    void serveEngine()
    {
        m_local = std::make_shared<vault::unify::session::LocalSession>();
        if ( m_local->start() != 0 ) {
            UT_FAIL( "cannot start the engine behind the server" );
        }
        vault::unify::remote::SessionServer::Options serve;
        serve.port = m_port;
        serve.resumeBuffer = remoteResumeBuffer();
        const auto local = m_local;
        serve.quiet = [ local ]() { local->waitUntilQuiet(); };
        m_server = std::make_unique<vault::unify::remote::SessionServer>( m_local, serve );
        if ( m_server->start() != 0 ) {
            UT_FAIL( "cannot serve the engine: " << m_server->lastError() );
        }
        m_port = m_server->port();
    }

    Model m_model;
    SessionBridge m_bridge;
    std::vector<CommandRequest> m_issued;
    us::QueryId m_lastQuery = us::kNoQuery;
    std::map<std::string, std::size_t> m_asked;
};

} // namespace lens_test

#endif // _LENS_TEST_SESSION_RIG_HPP
