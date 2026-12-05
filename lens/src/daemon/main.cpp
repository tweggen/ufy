/**
 * @file main.cpp
 *
 * unify-lensd -- a Unify engine served on a socket, for `unify-lens
 * --connect` (gate G7, ARCHITECTURE.md section 2.2).
 *
 * The whole of it is a LocalSession with a SessionServer in front: the
 * engine, the wire and the server are the engine module's, and this file
 * only says where to listen and when to stop. It knows nothing of lens --
 * no model, no terminal -- so a front end other than lens is served the
 * same way.
 *
 * The world it holds outlives the front ends that use it: `unify-lens
 * --connect` lets go of the connection when it quits and leaves the world
 * here for the next one. Paths a front end names -- an image, a journal --
 * are this process's, relative to the directory it was started in
 * (SESSION-API.md section 7).
 */

#include "vault-unify-local-session.hpp"
#include "vault-unify-remote.hpp"
#include "vault-unify.hpp"

#include <boost/asio/ip/address.hpp>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

namespace {

/** Where unify-lensd listens unless told otherwise; `unify-lens --connect` says it too. */
const char*         kDefaultAddress = "127.0.0.1";
const std::uint16_t kDefaultPort = 7411;

std::atomic<bool> g_stop{ false };

extern "C" void onSignal( int )
{
    g_stop = true;
}

void printUsage( std::FILE* out )
{
    std::fprintf( out,
        "usage: unify-lensd [options]\n"
        "  --listen ADDRESS:PORT  where to listen (default %s:%u); port 0\n"
        "                         takes any free one. The address must be a\n"
        "                         loopback one.\n"
        "  -h, --help             show this text\n"
        "\n"
        "Serves one Unify engine to one front end at a time:\n"
        "  unify-lens --connect %s:%u\n"
        "Once listening it prints `unify-lensd: listening on ADDRESS:PORT`\n"
        "and serves until interrupted. The world outlives the front ends:\n"
        "a lens that quits leaves it here for the next one.\n"
        "\n"
        "Paths a front end names -- an image to load or save, a journal --\n"
        "are this machine's, relative to the directory unify-lensd was\n"
        "started in.\n"
        "\n"
        "The connection is neither encrypted nor authenticated, so\n"
        "unify-lensd listens on loopback only. To use an engine on another\n"
        "machine, tunnel to it with SSH:\n"
        "  ssh -N -L %u:127.0.0.1:%u HOST     (then, here:)\n"
        "  unify-lens --connect 127.0.0.1:%u\n"
        "TLS is not implemented.\n",
        kDefaultAddress, (unsigned) kDefaultPort,
        kDefaultAddress, (unsigned) kDefaultPort,
        (unsigned) kDefaultPort, (unsigned) kDefaultPort, (unsigned) kDefaultPort );
}

/** As unify-lens parses --connect: `host:port` or `[v6]:port`; 0 allowed here. */
bool parseListen( const std::string& text, std::string& out_address, std::uint16_t& out_port )
{
    std::string host;
    std::string port;
    if ( !text.empty() && text[ 0 ] == '[' ) {
        const std::string::size_type close = text.find( "]:" );
        if ( close == std::string::npos ) {
            return false;
        }
        host = text.substr( 1, close - 1 );
        port = text.substr( close + 2 );
    } else {
        const std::string::size_type colon = text.rfind( ':' );
        if ( colon == std::string::npos ) {
            return false;
        }
        host = text.substr( 0, colon );
        port = text.substr( colon + 1 );
    }
    if ( host.empty() || port.empty() || port.size() > 5
         || port.find_first_not_of( "0123456789" ) != std::string::npos ) {
        return false;
    }
    const long n = std::atol( port.c_str() );
    if ( n > 65535 ) {
        return false;
    }
    out_address = host == "localhost" ? std::string( kDefaultAddress ) : host;
    out_port = static_cast<std::uint16_t>( n );
    return true;
}

} // namespace

int main( int argc, char** argv )
{
    std::string   address = kDefaultAddress;
    std::uint16_t port = kDefaultPort;

    for ( int i = 1; i < argc; ++i ) {
        const std::string arg = argv[ i ];
        if ( arg == "-h" || arg == "--help" ) {
            printUsage( stdout );
            return 0;
        }
        std::string value;
        bool        haveValue = false;
        std::string name = arg;
        const std::string::size_type eq = arg.find( '=' );
        if ( arg.compare( 0, 2, "--" ) == 0 && eq != std::string::npos ) {
            name = arg.substr( 0, eq );
            value = arg.substr( eq + 1 );
            haveValue = true;
        }
        if ( name == "--listen" ) {
            if ( !haveValue ) {
                if ( i + 1 >= argc ) {
                    std::fprintf( stderr, "unify-lensd: --listen needs ADDRESS:PORT\n" );
                    return 2;
                }
                value = argv[ ++i ];
            }
            if ( !parseListen( value, address, port ) ) {
                std::fprintf( stderr, "unify-lensd: --listen needs ADDRESS:PORT, not '%s'\n",
                              value.c_str() );
                return 2;
            }
        } else {
            std::fprintf( stderr, "unify-lensd: unknown option '%s'\n", arg.c_str() );
            printUsage( stderr );
            return 2;
        }
    }

    /*
     * Loopback only, until a front end can be asked for a credential (G7.7):
     * whoever can connect can define clauses, and a clause can read any file
     * this process can.
     */
    {
        boost::system::error_code ec;
        const boost::asio::ip::address parsed = boost::asio::ip::make_address( address, ec );
        if ( ec ) {
            std::fprintf( stderr, "unify-lensd: '%s' is not an address to listen on\n",
                          address.c_str() );
            return 2;
        }
        if ( !parsed.is_loopback() ) {
            std::fprintf( stderr,
                "unify-lensd: will not listen on %s: it is not a loopback address,\n"
                "  and the connection is neither encrypted nor authenticated.\n"
                "  To reach this engine from another machine, tunnel with SSH\n"
                "  (see --help).\n",
                address.c_str() );
            return 2;
        }
    }

    /* As lens does for its own engine: the step trace is for debugging the
     * engine, and would fill this process's stderr for every query. */
    vault::unify::setDebugTraceEnabled( false );

    auto local = std::make_shared<vault::unify::session::LocalSession>();
    if ( local->start() != 0 ) {
        std::fprintf( stderr, "unify-lensd: cannot start the Unify engine\n" );
        return 1;
    }

    vault::unify::remote::SessionServer::Options options;
    options.address = address;
    options.port = port;
    options.quiet = [ local ]() { local->waitUntilQuiet(); };
    auto server = std::make_unique<vault::unify::remote::SessionServer>( local, options );
    if ( server->start() != 0 ) {
        std::fprintf( stderr, "unify-lensd: cannot listen on %s:%u: %s\n",
                      address.c_str(), (unsigned) port, server->lastError().c_str() );
        return 1;
    }

    std::signal( SIGINT, onSignal );
    std::signal( SIGTERM, onSignal );

    const bool v6 = address.find( ':' ) != std::string::npos;
    std::printf( "unify-lensd: listening on %s%s%s:%u\n", v6 ? "[" : "", address.c_str(),
                 v6 ? "]" : "", (unsigned) server->port() );
    std::fflush( stdout );

    while ( !g_stop ) {
        std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
    }

    server.reset();
    local->close();
    return 0;
}
