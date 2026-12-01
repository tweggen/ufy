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
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/app/layouts.hpp"
#include "../src/app/session-bridge.hpp"
#include "../src/model/model.hpp"

#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace lens_test {

using namespace unify_test;
using namespace lens;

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

        const std::string error = m_bridge.start();
        if ( !error.empty() ) {
            UT_FAIL( "cannot start the engine: " << error );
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
            if ( !m_issued.empty() ) {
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
            m_bridge.settle();
            const std::vector<us::Event> events = m_bridge.drain();
            for ( const us::Event& event : events ) {
                m_model.foldSession( event );
            }
            const std::vector<CommandRequest> asked = m_model.takeRequests();
            if ( asked.empty() && events.empty() ) {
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
    Model m_model;
    SessionBridge m_bridge;
    std::vector<CommandRequest> m_issued;
    us::QueryId m_lastQuery = us::kNoQuery;
    std::map<std::string, std::size_t> m_asked;
};

} // namespace lens_test

#endif // _LENS_TEST_SESSION_RIG_HPP
