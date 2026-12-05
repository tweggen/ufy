#if !defined( _VAULT_UNIFY_FRAME_HPP )
#define _VAULT_UNIFY_FRAME_HPP

/**
 * @file vault-unify-frame.hpp
 *
 * Frames on a TCP socket: a four-byte little-endian length, then the
 * payload (vault-unify-wire.hpp). Blocking reads and writes; each end
 * reads on one thread and writes on another, and stops the reader by
 * shutting the socket down, never by closing it under it.
 */

#include "vault-unify-wire.hpp"

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/write.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <string>

#if !defined( _WIN32 )
#include <poll.h>
#endif

namespace vault {
namespace unify {
namespace remote {

namespace asio = boost::asio;
using tcp = boost::asio::ip::tcp;

inline bool writeFrame( tcp::socket& socket, const std::string& payload, std::string& error )
{
    if ( payload.size() > kMaxFrameBytes ) {
        error = "a message is larger than a frame may be";
        return false;
    }
    const std::uint32_t n = static_cast<std::uint32_t>( payload.size() );
    const unsigned char header[ 4 ] = {
        static_cast<unsigned char>( n ),
        static_cast<unsigned char>( n >> 8 ),
        static_cast<unsigned char>( n >> 16 ),
        static_cast<unsigned char>( n >> 24 ) };
    const std::array<asio::const_buffer, 2> buffers = {
        asio::buffer( header, sizeof( header ) ), asio::buffer( payload ) };
    boost::system::error_code ec;
    asio::write( socket, buffers, ec );
    if ( ec ) {
        error = ec.message();
        return false;
    }
    return true;
}

inline bool readFrame( tcp::socket& socket, std::string& payload, std::string& error )
{
    unsigned char header[ 4 ];
    boost::system::error_code ec;
    asio::read( socket, asio::buffer( header, sizeof( header ) ), ec );
    if ( ec ) {
        error = ec == asio::error::eof ? "the connection was closed" : ec.message();
        return false;
    }
    const std::uint32_t n = static_cast<std::uint32_t>( header[ 0 ] )
                          | static_cast<std::uint32_t>( header[ 1 ] ) << 8
                          | static_cast<std::uint32_t>( header[ 2 ] ) << 16
                          | static_cast<std::uint32_t>( header[ 3 ] ) << 24;
    if ( n > kMaxFrameBytes ) {
        error = "the peer sent a frame larger than a frame may be";
        return false;
    }
    payload.resize( n );
    if ( n > 0 ) {
        asio::read( socket, asio::buffer( &payload[ 0 ], n ), ec );
        if ( ec ) {
            error = ec == asio::error::eof ? "the connection was closed" : ec.message();
            return false;
        }
    }
    return true;
}

/** Wake a reader blocked on `socket`, from another thread -- on POSIX. */
inline void shutdownSocket( tcp::socket& socket )
{
    boost::system::error_code ignored;
    socket.shutdown( tcp::socket::shutdown_both, ignored );
}

/**
 * A connected socket that another thread can stop being read.
 *
 * Shutting a socket down wakes a recv() blocked on it on Linux, but not on
 * Windows, where only closing it does -- and closing a socket another
 * thread is reading is a race on every platform. So a Link is read in
 * short waits for readability, each of which looks at `cancel()`'s flag:
 * a reader notices within kPollMs wherever it runs, and at once where the
 * shutdown that cancel() also does wakes it.
 */
class Link {
public:
    static constexpr int kPollMs = 50;

    explicit Link( tcp::socket s ) : m_socket( std::move( s ) ) {}

    tcp::socket& socket() { return m_socket; }

    /** From any thread: the reader stops, and writes fail. */
    void cancel()
    {
        m_cancelled = true;
        shutdownSocket( m_socket );
    }

    bool cancelled() const { return m_cancelled; }

    /**
     * Reads after `when` fail, as if cancelled -- for a peer that must say
     * something by then. Set before reading, from the reading thread.
     */
    void setDeadline( std::chrono::steady_clock::time_point when )
    {
        m_deadline = when;
        m_hasDeadline = true;
    }
    void clearDeadline() { m_hasDeadline = false; }

    /** Wait until there is something to read, or the link is cancelled. */
    bool waitReadable()
    {
        const auto fd = m_socket.native_handle();
        while ( !m_cancelled ) {
            if ( m_hasDeadline && std::chrono::steady_clock::now() >= m_deadline ) {
                return false;
            }
#if defined( _WIN32 )
            WSAPOLLFD p;
            p.fd = fd;
            p.events = POLLRDNORM;
            p.revents = 0;
            const int r = ::WSAPoll( &p, 1, kPollMs );
#else
            pollfd p;
            p.fd = fd;
            p.events = POLLIN;
            p.revents = 0;
            const int r = ::poll( &p, 1, kPollMs );
#endif
            if ( r != 0 ) {
                // Readable, closed, or an error: the read will say which.
                return true;
            }
        }
        return false;
    }

    /** Read exactly `n` bytes, unless cancelled or the peer goes. */
    bool readExact( char* data, std::size_t n, std::string& error )
    {
        std::size_t got = 0;
        while ( got < n ) {
            if ( !waitReadable() ) {
                error = "the connection was let go";
                return false;
            }
            boost::system::error_code ec;
            got += m_socket.read_some( asio::buffer( data + got, n - got ), ec );
            if ( ec ) {
                error = ec == asio::error::eof ? "the connection was closed" : ec.message();
                return false;
            }
        }
        return true;
    }

private:
    tcp::socket       m_socket;
    std::atomic<bool> m_cancelled{ false };
    bool              m_hasDeadline = false;
    std::chrono::steady_clock::time_point m_deadline;
};

inline bool writeFrame( Link& link, const std::string& payload, std::string& error )
{
    return writeFrame( link.socket(), payload, error );
}

inline bool readFrame( Link& link, std::string& payload, std::string& error )
{
    unsigned char header[ 4 ];
    if ( !link.readExact( reinterpret_cast<char*>( header ), sizeof( header ), error ) ) {
        return false;
    }
    const std::uint32_t n = static_cast<std::uint32_t>( header[ 0 ] )
                          | static_cast<std::uint32_t>( header[ 1 ] ) << 8
                          | static_cast<std::uint32_t>( header[ 2 ] ) << 16
                          | static_cast<std::uint32_t>( header[ 3 ] ) << 24;
    if ( n > kMaxFrameBytes ) {
        error = "the peer sent a frame larger than a frame may be";
        return false;
    }
    payload.resize( n );
    return n == 0 || link.readExact( &payload[ 0 ], n, error );
}

} // namespace remote
} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_FRAME_HPP
