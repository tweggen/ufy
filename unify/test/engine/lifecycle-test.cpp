/**
 * @file lifecycle-test.cpp
 *
 * The engine ends (ROADMAP Phase 5.1), its event listeners come and go while
 * it runs, and a goal nothing defines is said to be one.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../session/test-harness.hpp"
#include "../../tools/unify-tool-support.hpp"

namespace {

using namespace unify_test;
using namespace vault::unify;

struct Silent : OutputSink {
    void onOutput( const std::string&, const std::string& ) override {}
};

struct Warnings : DiagnosticSink {
    std::vector<std::string> warnings;
    int errors = 0;
    void onDiagnostic( const Diagnostic& d ) override
    {
        if( d.severity == Diagnostic::WARNING ) { warnings.push_back( d.message ); } else { ++errors; }
    }
};

struct Fixture {
    Silent silent;
    Warnings warnings;
    std::atomic<int> finished{ 0 };
    RuntimeContext rt;              /* last: its end stops what uses the rest */
    FileDebugInfo* pInfo;

    Fixture()
    {
        rt.setupDone();
        rt.getEngine()->setOutputSink( &silent );
        rt.getEngine()->setDiagnosticSink( &warnings );
        pInfo = new FileDebugInfo( "<lifecycle-test>" );
        rt.getWorld()->adoptFileDebugInfo( pInfo );
    }
    void start( const std::string& text )
    {
        rt.parseExecuteSegment( text.begin(), text.end(),
                                [ this ]( boost::shared_ptr<Job> ) { ++finished; }, pInfo );
    }
    void run( const std::string& text )
    {
        start( text );
        unifytool::waitForEngineIdle( rt );
    }
};

struct Counter : UserEventListener {
    std::atomic<int> calls{ 0 };
    std::function<void()> then;
    void userEvent( Engine*, const std::string& ) override
    {
        ++calls;
        if( then ) { then(); }
    }
};

const char* const kForever = "loop( $n ) { $m = $n + 1; loop( $m ); }\nquery { loop( 0 ); }\n";

} // namespace

int main()
{
    Registry registry;

    registry.add( "an engine ends with its context: idle, busy, or with more to do", []() {
        { RuntimeContext never; }          /* setupDone() never called */
        { Fixture idle; }
        { Fixture done; done.run( "a( 1 ); query { a( $x ); }" ); UT_CHECK_EQ( done.finished.load(), 1 ); }
        {
            Fixture busy;
            busy.start( kForever );
            busy.start( "query { loop( 1 ); }" );
            std::this_thread::sleep_for( std::chrono::milliseconds( 30 ) );
        }
        UT_CHECK( true );                  /* it came back */
    } );

    registry.add( "shutdown stops what runs, drops what waits, and may be asked twice", []() {
        Fixture f;
        f.start( kForever );
        f.start( "query { loop( 1 ); }" );
        std::this_thread::sleep_for( std::chrono::milliseconds( 30 ) );
        UT_CHECK( f.rt.getEngine()->shutdown() );
        UT_CHECK_EQ( f.finished.load(), 1 );       /* the running one's callback came */
        UT_CHECK( f.rt.getEngine()->shutdown() );
        /* Asked of an engine that has ended: nothing runs it, nothing breaks. */
        f.start( "query { loop( 2 ); }" );
        UT_CHECK_EQ( f.finished.load(), 1 );
    } );

    registry.add( "shutdown from the worker itself says it cannot wait", []() {
        Fixture f;
        std::atomic<int> answer{ -1 };
        const std::string text = "a( 1 ); query { a( $x ); }";
        f.rt.parseExecuteSegment( text.begin(), text.end(),
            [ & ]( boost::shared_ptr<Job> ) { answer = f.rt.getEngine()->shutdown() ? 1 : 0; },
            f.pInfo );
        for( int i = 0; i < 500 && answer < 0; ++i ) {
            std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
        }
        UT_CHECK_EQ( answer.load(), 0 );
    } );

    registry.add( "a listener removed is not called again, whoever removes it", []() {
        Fixture f;
        Counter a, b, c;
        Engine* pEngine = f.rt.getEngine();
        for( Counter* p : { &a, &b, &c } ) { pEngine->addUserEventListener( p ); }
        /* In the middle of a round: itself, and one whose turn is still to come. */
        a.then = [ & ]() { pEngine->removeUserEventListener( &a ); pEngine->removeUserEventListener( &b ); };
        f.run( "query { emit( 1 ); emit( 2 ); }" );
        UT_CHECK_EQ( a.calls.load(), 1 );
        UT_CHECK_EQ( b.calls.load(), 0 );
        UT_CHECK_EQ( c.calls.load(), 2 );
        pEngine->removeUserEventListener( &b );    /* not there: nothing */
        pEngine->removeUserEventListener( &c );
        f.run( "query { emit( 3 ); }" );
        UT_CHECK_EQ( c.calls.load(), 2 );
    } );

    registry.add( "a listener may be deleted as soon as its removal returns", []() {
        Fixture f;
        f.start( "tick( $n ) { emit( $n ); $m = $n + 1; tick( $m ); }\nquery { tick( 0 ); }" );
        for( int i = 0; i < 200; ++i ) {
            /* Freed at once: a call still in it is a use after free, which a
             * sanitizer build reports and `alive` catches without one. */
            std::unique_ptr<Counter> p( new Counter );
            std::atomic<bool> alive{ true };
            std::atomic<int> late{ 0 };
            p->then = [ & ]() {
                std::this_thread::yield();
                if( !alive ) { ++late; }
            };
            f.rt.getEngine()->addUserEventListener( p.get() );
            if( i % 4 == 0 ) { std::this_thread::sleep_for( std::chrono::microseconds( 200 ) ); }
            f.rt.getEngine()->removeUserEventListener( p.get() );
            alive = false;
            p.reset();
            UT_CHECK_EQ( late.load(), 0 );
        }
    } );

    registry.add( "a goal nothing defines is warned about once, with what it may mean", []() {
        Fixture f;
        f.run( "colour( red ); colour( green ); shape( round, big );\n"
               "each( $c ) { colour( $c ); colur( $c ); }\n"
               "query { each( $x ); }" );
        UT_CHECK_EQ( f.warnings.warnings.size(), std::size_t( 1 ) );   /* tried for red and green */
        UT_CHECK_EQ( f.warnings.warnings[0],
                     std::string( "nothing defines colur/1, so it fails; there is colour/1" ) );
        UT_CHECK_EQ( f.warnings.errors, 0 );

        const auto warned = [ &f ]( const std::string& goal ) {
            f.warnings.warnings.clear();
            f.run( "query { " + goal + "; }" );
            return f.warnings.warnings.empty() ? std::string() : f.warnings.warnings[0];
        };
        UT_CHECK_EQ( warned( "shape( round )" ),
                     std::string( "nothing defines shape/1, so it fails; there is shape/2" ) );
        UT_CHECK_EQ( warned( "elephant( $x )" ), std::string( "nothing defines elephant/1, so it fails" ) );
        /* Negated it fails too (SPEC.md section 7), which surprises more. */
        UT_CHECK_EQ( warned( "!elephant( 1 )" ), std::string( "nothing defines elephant/1, so it fails" ) );
        /* Inside a findall, once for the whole query. */
        UT_CHECK_EQ( warned( "$l = findall( $x, colur( $x ) ); $m = findall( $x, colur( $x ) )" ),
                     std::string( "nothing defines colur/1, so it fails; there is colour/1" ) );
        UT_CHECK_EQ( f.warnings.warnings.size(), std::size_t( 1 ) );
    } );

    registry.add( "an ordinary no is not a warning", []() {
        Fixture f;
        f.run( "colour( red ); seen( 1 );\n"
               "query { colour( blue ); }\n"
               "query { !colour( red ); }\n"
               "query { 2 < 1; }\n"
               "query { contains( abc, x ); }\n"
               "query { retract( colour( pink ) ); }\n"
               "query { retract( seen( 1 ) ); seen( $x ); }\n"      /* defined once is known */
               "query { colour( $c ); cut; $c = blue; }\n"
               "query { assert( fresh( 1 ) ); fresh( 2 ); }\n" );
        UT_CHECK_MSG( f.warnings.warnings.empty(), f.warnings.warnings[0] );
    } );

    return registry.run( "engine lifecycle, listeners and unknown predicates" );
}
