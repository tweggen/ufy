/**
 * @file world-reset-test.cpp
 *
 * Engine item E9 -- world reset (plans/todo/lens/IMAGE-FORMAT.md section 7,
 * gate G4.12's second half). `load` replaces the world, and a RuntimeContext
 * used to bind one World for its whole life: the only way to get a fresh
 * one was a fresh RuntimeContext, which leaked its Engine and the Engine's
 * worker thread (until 2026-12-29, ROADMAP 5.1). In a session where
 * load is an ordinary gesture that is a thread per load.
 *
 * So the claims, each a case:
 *
 *   - a reset world is a fresh one: the program is gone, the builtins are
 *     back, an import is read again;
 *   - the engine survives it: the same Engine, the same one worker thread,
 *     over 100 resets with a real program loaded each time -- and nothing
 *     accumulates: every old World is destroyed, and the heap in use after
 *     the hundredth cycle is what it was after the tenth;
 *   - a query already queued or running when the world is reset finishes on
 *     the world it started on, which it keeps alive until then, and what
 *     it does there is not seen in the new one.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>
#include <vault-unify-solvejob.hpp>

#include <boost/filesystem.hpp>
#include <boost/weak_ptr.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined( __GLIBC__ )
#include <malloc.h>
#endif

#include "../session/test-harness.hpp"
#include "solution-rows.hpp"

namespace {

using namespace unify_test;
namespace bfs = boost::filesystem;

/** Counts finished jobs and keeps the answers of each, by variable. */
struct Jobs {
    std::mutex m;
    std::condition_variable cv;
    int finished = 0;
    std::vector<std::string> answers;   //!< every binding, "name=value"

    void operator() ( boost::shared_ptr<vault::unify::Job> spJob )
    {
        std::vector<std::string> mine;
        if( vault::unify::SolveJob* p = dynamic_cast<vault::unify::SolveJob*>( spJob.get() ) ) {
            for( const SolutionRow& row : solutionRows( p->getGroundedSolutions() ) ) {
                for( const auto& kv : row ) {
                    mine.push_back( kv.first + "=" + kv.second );
                }
            }
        }
        std::lock_guard<std::mutex> g( m );
        answers.insert( answers.end(), mine.begin(), mine.end() );
        ++finished;
        cv.notify_all();
    }

    bool waitFor( int n )
    {
        std::unique_lock<std::mutex> g( m );
        return cv.wait_for( g, std::chrono::seconds( 60 ),
                            [&]() { return finished >= n; } );
    }
};

struct Fixture {
    vault::unify::RuntimeContext rt;
    Jobs jobs;
    int queries = 0;

    Fixture() { rt.setupDone(); }

    /** Parse into the CURRENT world, under a FileDebugInfo it owns. */
    int parse( const std::string& text, const std::string& uri = "<reset-test>" )
    {
        vault::unify::FileDebugInfo* pInfo = new vault::unify::FileDebugInfo( uri );
        rt.getWorld()->adoptFileDebugInfo( pInfo );
        const uint64_t before = rt.queriesLaunched();
        const int errors = rt.parseExecuteSegment(
            text.begin(), text.end(),
            [this]( boost::shared_ptr<vault::unify::Job> spJob ) { jobs( spJob ); },
            pInfo );
        queries += (int) ( rt.queriesLaunched() - before );
        return errors;
    }

    /** Parse, and wait until every query it launched has finished. */
    int run( const std::string& text, const std::string& uri = "<reset-test>" )
    {
        const int errors = parse( text, uri );
        if( !jobs.waitFor( queries ) ) {
            throw std::runtime_error( "a query did not finish" );
        }
        return errors;
    }

    std::vector<std::string> answersOf( const std::string& goal )
    {
        {
            std::lock_guard<std::mutex> g( jobs.m );
            jobs.answers.clear();
        }
        run( "query { " + goal + "; }\n" );
        std::lock_guard<std::mutex> g( jobs.m );
        return jobs.answers;
    }

    /** Whether any module of the current world has clauses for name/arity. */
    bool defines( const std::string& name, int arity )
    {
        std::vector<vault::unify::CatalogueEntry> entries;
        rt.getWorld()->copyCatalogue( entries );
        for( const vault::unify::CatalogueEntry& e : entries ) {
            if( e.key.name == name && e.key.arity == arity && e.clauseCount > 0 ) {
                return true;
            }
        }
        return false;
    }

    size_t catalogueSize()
    {
        std::vector<vault::unify::CatalogueEntry> entries;
        rt.getWorld()->copyCatalogue( entries );
        return entries.size();
    }
};

std::string joined( const std::vector<std::string>& v )
{
    std::string out;
    for( size_t i = 0; i < v.size(); ++i ) {
        out += ( i ? " " : "" ) + v[i];
    }
    return out;
}

/** The threads this process has, or -1 where that cannot be counted. */
int threadCount()
{
#if defined( __linux__ )
    int n = 0;
    for( bfs::directory_iterator it( "/proc/self/task" ), end; it != end; ++it ) {
        ++n;
    }
    return n;
#else
    return -1;
#endif
}

/** Bytes the allocator has handed out and not had back, or -1 if unknown. */
long long heapInUse()
{
#if defined( __GLIBC__ ) && !defined( __SANITIZE_ADDRESS__ ) \
    && ( __GLIBC__ > 2 || ( __GLIBC__ == 2 && __GLIBC_MINOR__ >= 33 ) )
    return (long long) mallinfo2().uordblks;
#else
    return -1;
#endif
}

/** Wait, bounded, for the last reference to a World to go. */
bool expires( const boost::weak_ptr<vault::unify::World>& wp )
{
    for( int i = 0; i < 2000 && !wp.expired(); ++i ) {
        std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
    }
    return wp.expired();
}

const char* const kProgram =
    "colour( red );\n"
    "colour( green );\n"
    "shout( $who ) { foreach ( $x : [ 1, 2, 3 ] ) { $y = $x; } }\n"
    "query { assert( seen( red ) ); }\n";

} // namespace


int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    registry.add( "E9 a reset world is a fresh one: the program gone, the builtins back", []() {
        Fixture f;
        const size_t fresh = f.catalogueSize();
        UT_CHECK_EQ( f.run( kProgram ), 0 );
        UT_CHECK( f.defines( "colour", 1 ) );
        UT_CHECK( f.defines( "seen", 1 ) );
        UT_CHECK_EQ( f.answersOf( "colour( $c )" ).size(), (size_t) 2 );

        const vault::unify::World* pOld = f.rt.getWorld().get();
        UT_CHECK_EQ( f.rt.resetWorld(), 0 );
        UT_CHECK( f.rt.getWorld().get() != pOld );
        UT_CHECK( !f.defines( "colour", 1 ) );
        UT_CHECK( !f.defines( "seen", 1 ) );
        UT_CHECK_EQ( f.catalogueSize(), fresh );
        UT_CHECK( f.answersOf( "colour( $c )" ).empty() );
        vault::unify::WorldPtr spFresh( new vault::unify::World() );
        spFresh->init();
        UT_CHECK_EQ( f.rt.getWorld()->currentGeneration(), spFresh->currentGeneration() );

        // And it is a working world: builtins answer, a program loads into it.
        UT_CHECK_EQ( joined( f.answersOf( "$n = 2 + 3" ) ), std::string( "$n=5" ) );
        UT_CHECK_EQ( f.run( "colour( blue );\n" ), 0 );
        UT_CHECK_EQ( joined( f.answersOf( "colour( $c )" ) ), std::string( "$c=blue" ) );
    } );

    registry.add( "E9 the change log starts again with the world", []() {
        Fixture f;
        f.run( kProgram );
        f.rt.resetWorld();
        std::vector<vault::unify::ChangeEntry> log;
        uint64_t generation = 0;
        f.rt.getWorld()->snapshotChangeLog( log, generation );
        UT_CHECK( log.empty() );
    } );

    registry.add( "E9 an import is read again in the new world: the once-registry is the world's", []() {
        const bfs::path dir = bfs::temp_directory_path() / bfs::unique_path( "ufy-reset-%%%%-%%%%" );
        bfs::create_directories( dir );
        {
            std::ofstream out( ( dir / "lib.ufy" ).string().c_str() );
            out << "tone( low );\n";
        }
        const std::string importer = ( dir / "main.ufy" ).string();
        Fixture f;
        UT_CHECK_EQ( f.run( "import \"lib.ufy\";\n", importer ), 0 );
        UT_CHECK( f.defines( "tone", 1 ) );
        f.rt.resetWorld();
        UT_CHECK( !f.defines( "tone", 1 ) );
        UT_CHECK_EQ( f.run( "import \"lib.ufy\";\n", importer ), 0 );
        UT_CHECK( f.defines( "tone", 1 ) );
        boost::system::error_code ec;
        bfs::remove_all( dir, ec );
    } );

    registry.add( "G4.12 100 resets: the same engine and worker, and nothing accumulates", []() {
        Fixture f;
        /* The case before joined its worker, but the system may list a thread
         * a moment longer than it takes to join it. */
        int threadsBefore = threadCount();
        for( int i = 0; i < 10; ++i ) {
            std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
            threadsBefore = std::min( threadsBefore, threadCount() );
        }
        vault::unify::Engine* const pEngine = f.rt.getEngine();
        long long heapAtTen = -1;
        for( int cycle = 1; cycle <= 100; ++cycle ) {
            boost::weak_ptr<vault::unify::World> wpOld( f.rt.getWorld() );
            UT_CHECK_EQ( f.rt.resetWorld(), 0 );
            if( !expires( wpOld ) ) {
                UT_FAIL( "cycle " << cycle << ": the old world was never destroyed" );
            }
            UT_CHECK_EQ( f.run( kProgram ), 0 );
            if( joined( f.answersOf( "seen( $s )" ) ) != "$s=red" ) {
                UT_FAIL( "cycle " << cycle << ": the new world did not answer" );
            }
            UT_CHECK( f.rt.getEngine() == pEngine );
            if( threadsBefore >= 0 && threadCount() != threadsBefore ) {
                UT_FAIL( "cycle " << cycle << ": " << threadCount() << " threads, "
                         << threadsBefore << " before the first reset" );
            }
            if( cycle == 10 ) {
                heapAtTen = heapInUse();
            }
        }
        const long long heapAtHundred = heapInUse();
        if( heapAtTen >= 0 && heapAtHundred >= 0 ) {
            std::printf( "      (heap in use: %lld bytes after 10 cycles, %lld after 100)\n",
                         heapAtTen, heapAtHundred );
            // A world is far bigger than this: one kept per cycle is ninety.
            UT_CHECK_MSG( heapAtHundred - heapAtTen < 64 * 1024,
                          "the heap grew by " << ( heapAtHundred - heapAtTen )
                          << " bytes over 90 resets" );
        } else {
            std::printf( "      (heap not measurable here; ASan's leak check covers this build)\n" );
        }
    } );

    registry.add( "E9 a query queued before a reset finishes on its own world, unseen by the new", []() {
        Fixture f;
        f.run( "count( 0 );\n" );
        boost::weak_ptr<vault::unify::World> wpOld( f.rt.getWorld() );
        vault::unify::WorldPtr spOld = f.rt.getWorld();

        // Queued, possibly running, and not waited for. 500 rounds, not
        // more: a foreach costs more than linearly in its rounds, and 2000
        // took 4-7 s here and over the 60 s wait under ASan.
        f.parse( "query { foreach ( $i : 1..500 ) { $j = $i * 2; } assert( late( done ) ); }\n" );
        UT_CHECK_EQ( f.rt.resetWorld(), 0 );
        UT_CHECK( f.jobs.waitFor( f.queries ) );

        vault::unify::PredicateKey key;
        key.name = "late";
        key.arity = 1;
        vault::unify::CatalogueEntry entry;
        UT_CHECK( spOld->findCatalogueEntry( key, entry ) );
        UT_CHECK( !f.defines( "late", 1 ) );

        spOld.reset();
        UT_CHECK( expires( wpOld ) );
    } );

    return registry.run( "unify engine: E9 -- world reset" ) == 0 ? 0 : 1;
}
