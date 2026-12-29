/**
 * @file io-service-test.cpp
 *
 * vault::BoostAsioIoService (include/vault/vault.hpp): one thread runs its
 * handlers, and has ended when the service goes. The thread used to be a
 * local of the constructor. Built with BOOST_THREAD_VERSION=4, where a thread
 * object destroyed while it can still be joined ends the program; by default
 * it was let go, and went on using a service that was being destroyed, which
 * AddressSanitizer and ThreadSanitizer see.
 */

#include <vault/vault.hpp>

#include <atomic>
#include <future>

#include "../session/test-harness.hpp"

int main()
{
    unify_test::Registry registry;

    registry.add( "handlers run, on one thread that is not the caller's", []() {
        std::promise<boost::thread::id> first, second;
        boost::asio::post( vault::BoostAsioIoService::get(),
                           [&]() { first.set_value( boost::this_thread::get_id() ); } );
        boost::asio::post( vault::BoostAsioIoService::get(),
                           [&]() { second.set_value( boost::this_thread::get_id() ); } );
        const boost::thread::id id = first.get_future().get();
        UT_CHECK( id == second.get_future().get() );
        UT_CHECK( id != boost::this_thread::get_id() );
    } );

    registry.add( "the thread has ended when the service has gone", []() {
        for( int i = 0; i < 200; ++i ) {
            std::atomic<int> running( 0 );
            std::promise<void> started;
            {
                vault::BoostAsioIoService service;
                boost::asio::post( service.getLocal(), [&]() {
                    ++running;
                    started.set_value();
                    boost::this_thread::yield();
                    --running;
                } );
                if( i % 2 ) { started.get_future().wait(); }
            }
            UT_CHECK_EQ( running.load(), 0 );
        }
    } );

    return registry.run( "vault::BoostAsioIoService" );
}
