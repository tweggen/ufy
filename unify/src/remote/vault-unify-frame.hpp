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
#include <string>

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

/** Wake a reader blocked on `socket`, from another thread. */
inline void shutdownSocket( tcp::socket& socket )
{
    boost::system::error_code ignored;
    socket.shutdown( tcp::socket::shutdown_both, ignored );
}

} // namespace remote
} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_FRAME_HPP
