/**
 * @file image-load-test.cpp
 *
 * Lens gate G4, step 4: `load` (plans/todo/lens/IMAGE-FORMAT.md sections 4,
 * 6 and 7). An image is read whole or refused, then replayed into a fresh
 * World on the same engine: its modules parsed, its changes applied in
 * order, each change that happened inside a text applied at that point of
 * it, no query run but the startup goal, no file read.
 *
 * The claims are round trips, so most cases save a world from one real
 * LocalSession and load it into another, then compare what a user could
 * see of the two: the catalogue, every predicate's source, the answers to
 * the same queries in the same order. Where order is decided by a race, a
 * property over many runs; where it is decided by something a session
 * cannot arrange on purpose (a change made between an import and the next
 * clause), the World driven by hand. The strongest claim is the plainest:
 * a loaded world saves to the image it was loaded from.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>
#include <vault-unify-session-value.hpp>

#include "vault-unify-clause-standard.hpp"
#include "vault-unify-image.hpp"
#include "vault-unify-local-session.hpp"

#include <boost/filesystem.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#if defined( __GLIBC__ )
#include <malloc.h>
#endif

#include "../session/test-harness.hpp"

namespace {

using namespace unify_test;
namespace us = vault::unify::session;
namespace bfs = boost::filesystem;

// ---------------------------------------------------------------------------
// A real core, driven synchronously
// ---------------------------------------------------------------------------

class Recorder : public us::EventSink {
public:
    void onEvent( const us::Event& e ) override
    {
        std::lock_guard<std::mutex> g( m_mutex );
        m_events.push_back( e );
    }

    std::vector<us::Event> events()
    {
        std::lock_guard<std::mutex> g( m_mutex );
        return m_events;
    }

    template<class T>
    std::vector<T> all()
    {
        std::vector<T> out;
        for( const us::Event& e : events() ) {
            if( const T* p = std::get_if<T>( &e.body ) ) {
                out.push_back( *p );
            }
        }
        return out;
    }

    template<class T>
    std::vector<T> forRequest( us::RequestId req )
    {
        std::vector<T> out;
        for( const T& t : all<T>() ) {
            if( t.req == req ) { out.push_back( t ); }
        }
        return out;
    }

    /** The events a query's header names it in, in order. */
    std::vector<us::Event> forQuery( us::QueryId q )
    {
        std::vector<us::Event> out;
        for( const us::Event& e : events() ) {
            if( e.header.query && *e.header.query == q ) { out.push_back( e ); }
        }
        return out;
    }

    size_t size()
    {
        std::lock_guard<std::mutex> g( m_mutex );
        return m_events.size();
    }

private:
    std::mutex m_mutex;
    std::vector<us::Event> m_events;
};

/** A scratch directory, removed with the test. */
struct Scratch {
    bfs::path dir;
    Scratch()
    {
        dir = bfs::temp_directory_path() / bfs::unique_path( "ufy-load-%%%%-%%%%-%%%%" );
        bfs::create_directories( dir );
    }
    ~Scratch()
    {
        boost::system::error_code ec;
        bfs::remove_all( dir, ec );
    }
    std::string path( const std::string& name ) const { return ( dir / name ).string(); }
};

std::string readFile( const std::string& path )
{
    std::ifstream in( path.c_str(), std::ios::binary );
    std::ostringstream buf;
    buf << in.rdbuf();
    return buf.str();
}

void writeFile( const std::string& path, const std::string& text )
{
    std::ofstream out( path.c_str(), std::ios::binary );
    out << text;
}

/** A header string as the image quotes it: a Windows path has backslashes. */
std::string q( const std::string& s )
{
    std::string out = "\"";
    for( char c : s ) {
        if( c == '"' || c == '\\' ) { out += '\\'; }
        out += c;
    }
    return out + "\"";
}

struct LoadResult {
    bool        ok = false;
    std::string failure;
    us::Loaded  loaded;
    std::vector<us::Diagnostic> diagnostics;
};

struct Core {
    us::LocalSession session;
    Recorder rec;

    Core()
    {
        if( session.start() != 0 ) {
            throw std::runtime_error( "LocalSession::start() failed" );
        }
        session.subscribe( rec );
    }

    us::RequestId module( const std::string& text, const std::string& file,
                          us::OverwritePolicy policy = us::OverwritePolicy::Append,
                          std::uint32_t line = 0 )
    {
        us::Origin o;
        o.kind = us::Origin::Kind::Module;
        o.file = file;
        o.line = line;
        const us::RequestId req = session.define( text, o, policy );
        session.waitUntilQuiet();
        return req;
    }

    us::RequestId transcript( const std::string& text,
                              us::OverwritePolicy policy = us::OverwritePolicy::Append )
    {
        us::Origin o;
        o.kind = us::Origin::Kind::Transcript;
        const us::RequestId req = session.define( text, o, policy );
        session.waitUntilQuiet();
        return req;
    }

    /** Every answer, in order, each as `$a=1 $b=x`. */
    std::vector<std::string> solve( const std::string& goal )
    {
        us::QueryOptions options;
        options.initialDemand = 100000;
        const us::QueryId qid = session.solve( goal, options );
        session.waitUntilQuiet();
        std::vector<std::string> rows;
        for( const us::Event& e : rec.forQuery( qid ) ) {
            if( const us::Solution* s = std::get_if<us::Solution>( &e.body ) ) {
                std::string row;
                for( const auto& b : s->bindings ) {
                    row += ( row.empty() ? "" : " " ) + b.first + "=" + us::toDisplayString( b.second );
                }
                rows.push_back( row );
            }
        }
        return rows;
    }

    std::string answers( const std::string& goal )
    {
        std::string out;
        for( const std::string& row : solve( goal ) ) {
            out += row + "\n";
        }
        return out;
    }

    /**
     * What a user can see of the program: every predicate a text defined
     * or a query asserted -- its kind, where its first clause is, how many
     * clauses it has -- and its source, clause by clause, in trial order.
     * Not the desugarings, whose names are the engine's to choose.
     */
    std::string fingerprint()
    {
        us::ListingFilter filter;
        filter.limit = 100000;
        const us::RequestId req = session.listing( filter );
        session.waitUntilQuiet();
        std::vector<us::CatalogueEntry> entries;
        for( const us::Listing& l : rec.forRequest<us::Listing>( req ) ) {
            entries.insert( entries.end(), l.entries.begin(), l.entries.end() );
        }
        std::sort( entries.begin(), entries.end(),
                   []( const us::CatalogueEntry& a, const us::CatalogueEntry& b ) {
                       return std::make_pair( a.key.name, a.key.arity )
                            < std::make_pair( b.key.name, b.key.arity );
                   } );
        std::string out;
        for( const us::CatalogueEntry& e : entries ) {
            if( e.clauseCount == 0 ) { continue; }
            out += e.key.name + "/" + std::to_string( e.key.arity )
                 + " kind " + std::to_string( (int) e.origin.kind )
                 + " at " + e.origin.file + ":" + std::to_string( e.origin.line )
                 + " clauses " + std::to_string( e.clauseCount ) + "\n";
            const us::RequestId src = session.source( e.key );
            session.waitUntilQuiet();
            for( const us::SourceText& t : rec.forRequest<us::SourceText>( src ) ) {
                out += t.text;
            }
        }
        return out;
    }

    std::string save( const std::string& path, const std::string& startup = std::string() )
    {
        us::SaveOptions options;
        options.startupGoal = startup;
        const us::RequestId req = session.save( path, options );
        session.waitUntilQuiet();
        const std::vector<us::Failed> failed = rec.forRequest<us::Failed>( req );
        if( !failed.empty() ) {
            throw std::runtime_error( "save failed: " + failed[0].reason );
        }
        return readFile( path );
    }

    LoadResult load( const std::string& path )
    {
        const us::RequestId req = session.load( path );
        session.waitUntilQuiet();
        LoadResult r;
        const std::vector<us::Failed> failed = rec.forRequest<us::Failed>( req );
        const std::vector<us::Loaded> loaded = rec.forRequest<us::Loaded>( req );
        for( const us::Diagnostic& d : rec.all<us::Diagnostic>() ) {
            if( d.req && *d.req == req ) { r.diagnostics.push_back( d ); }
        }
        if( !failed.empty() ) {
            r.failure = failed[0].reason;
        } else if( loaded.size() == 1 ) {
            r.ok = true;
            r.loaded = loaded[0];
        } else {
            r.failure = "neither Loaded nor Failed";
        }
        return r;
    }

    void mustLoad( const std::string& path )
    {
        const LoadResult r = load( path );
        if( !r.ok ) {
            throw std::runtime_error( "load failed: " + r.failure );
        }
    }
};

/**
 * An image without what is the engine's to number or the clock's to say:
 * `@meta generation`, `@meta created`, and each change's ` gen N`.
 */
std::string comparable( std::string image )
{
    std::string out;
    std::istringstream in( image );
    std::string line;
    while( std::getline( in, line ) ) {
        if( line.compare( 0, 16, "@meta generation" ) == 0
            || line.compare( 0, 13, "@meta created" ) == 0 ) {
            continue;
        }
        if( line.compare( 0, 8, "@change " ) == 0 ) {
            const std::string::size_type at = line.find( " gen " );
            if( at != std::string::npos ) {
                std::string::size_type end = at + 5;
                while( end < line.size() && line[end] >= '0' && line[end] <= '9' ) { ++end; }
                line.erase( at, end - at );
            }
        }
        out += line + "\n";
    }
    return out;
}

/** Counts what G4.12 needs and keeps nothing, so the heap measures the core. */
class Counter : public us::EventSink {
public:
    std::atomic<int> loaded{ 0 };
    std::atomic<int> failed{ 0 };
    void onEvent( const us::Event& e ) override
    {
        if( std::get_if<us::Loaded>( &e.body ) ) { ++loaded; }
        if( std::get_if<us::Failed>( &e.body ) ) { ++failed; }
    }
};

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

/** readImage(), for the cases that only read. */
std::string readError( const std::string& bytes )
{
    vault::unify::Image image;
    std::string why;
    if( vault::unify::readImage( bytes, image, why ) ) {
        return "<read>";
    }
    return why;
}

std::string digestOf( const std::string& body )
{
    return "\"sha256:" + vault::unify::sha256Hex( body ) + "\"";
}

/** A one-module image around `body`, with `changes` after it. */
std::string imageOf( const std::string& body, const std::string& changes )
{
    return "#!ufy-image 1\n@meta generation 9\n\n"
           "@module 1 origin \"m.ufy\" line 1 bytes " + std::to_string( body.size() )
         + " lines 1 digest " + digestOf( body ) + "\n" + body + "@end-module\n\n"
           "@changes\n" + changes + "@end-changes\n";
}

/** The live clauses of name/1 in the world, in trial order. */
std::string liveOrder( vault::unify::WorldPtr world, const std::string& name )
{
    std::string out;
    vault::unify::ExecutionState* pRoot = world->getRootState();
    for( size_t i = 0; i < pRoot->m_clauseStore.size(); ++i ) {
        const vault::unify::Clause* pClause = pRoot->m_clauseStore.at( i );
        if( !pClause || pClause->isRetired() || !pClause->leftHandTerm()
            || pClause->leftHandTerm()->getName().value() != name ) {
            continue;
        }
        out += ( out.empty() ? "" : " " ) + pClause->leftHandTerm()->getTermAt( 0 )->toString();
    }
    return out;
}

} // namespace


int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    // -- refusals -------------------------------------------------------------

    registry.add( "G4.11 a version 2 image is refused on its first line, and the world is as it was", []() {
        Scratch scratch;
        Core core;
        core.module( "keep( 1 );\n", "k.ufy" );
        const std::string before = core.fingerprint();

        // Otherwise a perfectly good image: nothing past line 1 is read.
        const std::string body = "lost( 1 );\n";
        std::string v2 = imageOf( body, "" );
        v2.replace( 0, 13, "#!ufy-image 2" );
        writeFile( scratch.path( "v2.ufyimg" ), v2 );
        const LoadResult r = core.load( scratch.path( "v2.ufyimg" ) );
        UT_CHECK( !r.ok );
        UT_CHECK_MSG( r.failure.find( "format version 2" ) != std::string::npos
                          && r.failure.find( "reads version 1 only" ) != std::string::npos,
                      r.failure );
        UT_CHECK_EQ( core.fingerprint(), before );

        // And the session goes on working in the world it kept.
        core.transcript( "more( 2 );\n" );
        UT_CHECK_EQ( core.answers( "more( $x )" ), std::string( "$x=2\n" ) );
        UT_CHECK_EQ( core.answers( "keep( $x )" ), std::string( "$x=1\n" ) );
    } );

    registry.add( "what is not exactly an image is refused, saying what and where", []() {
        const std::string body = "m( 1 );\n";
        const std::string good = imageOf( body, "" );
        UT_CHECK_EQ( readError( good ), std::string( "<read>" ) );

        struct { std::string image; const char* says; } cases[] = {
            { "", "line 1 is not `#!ufy-image 1`" },
            { "#!ufy-img 1\n", "line 1 is not `#!ufy-image 1`" },
            { "#!ufy-image 1\n@changes\n", "incomplete" },
            { good.substr( 0, good.size() - 5 ), "@change` or `@end-changes" },
            { good + "@meta late 1\n", "nothing may follow" },
            { "#!ufy-image 1\n@frob\n@changes\n@end-changes\n", "is not a directive" },
            // the digest is of the bytes written
            { imageOf( body, "" ).replace( good.find( "m( 1 )" ), 6, "m( 2 )" ), "digest" },
            // the text runs past the end
            { "#!ufy-image 1\n@module 1 origin \"m\" line 1 bytes 99 digest \"x\"\nm( 1 );\n",
              "ends before that" },
            // framing: the bytes are not followed by the terminator
            { "#!ufy-image 1\n@module 1 origin \"m\" line 1 bytes 3 digest "
                  + digestOf( "m( " ) + "\nm( 1 );\n@end-module\n@changes\n@end-changes\n",
              "end of its line" },
            { "#!ufy-image 1\n@module 2 origin \"m\" line 1 bytes 0 digest " + digestOf( "" )
                  + "\n@end-module\n@changes\n@end-changes\n", "expected `@module 1`" },
            { "#!ufy-image 1\n@module 1 origin \"m\\q\" line 1 bytes 0 digest " + digestOf( "" )
                  + "\n@end-module\n@changes\n@end-changes\n", "unknown escape" },
            { "#!ufy-image 1\n@module 1 origin \"m line 1 bytes 0\n", "not closed" },
            { "#!ufy-image 1\n@module 1 line 1 bytes 0 digest " + digestOf( "" )
                  + "\n@end-module\n@changes\n@end-changes\n", "needs `origin`" },
            { "#!ufy-image 1\n@module 1 origin \"m\" line 1 bytes 0\n@end-module\n"
                  "@changes\n@end-changes\n", "needs its `digest`" },
            { "#!ufy-image 1\n@module 1 origin \"m\" line 0 bytes 0 digest " + digestOf( "" )
                  + "\n@end-module\n@changes\n@end-changes\n", "`line` is not a field" },
            { "#!ufy-image 1\n@module 1 origin \"m\" bytes 0 digest " + digestOf( "" )
                  + "\n@end-module\n@changes\n@end-changes\n", "needs `origin`, `line` and `bytes`" },
            { "#!ufy-image 1\n@module 1 origin \"m\" line 1 digest " + digestOf( "" )
                  + "\n@end-module\n@changes\n@end-changes\n", "needs `origin`, `line` and `bytes`" },
            { "#!ufy-image 1\n@module 1 origin \"m\" line 1 bytes 0 digest " + digestOf( "" )
                  + " imported-by module 5\n@end-module\n@changes\n@end-changes\n",
              "imported by a module there is none of" },
            { "#!ufy-image 1\n@module 1 origin \"m\" line 1 bytes 0 digest " + digestOf( "" )
                  + " imported-by change 1\n@end-module\n@changes\n"
                    "@change 1 gen 1 undefine keys m/1\n@end-change\n@end-changes\n",
              "imported by a change that is not a define" },
            { imageOf( body, "@change 1 gen 1 retract keys m/1 from module 2 clause 1\nm( 1 );\n"
                             "@end-change\n" ), "a module there is none of" },
            { imageOf( body, "@change 2 gen 1 assert keys m/1\nm( 2 );\n@end-change\n" ),
              "expected `@change 1`" },
            { imageOf( body, "@change 1 assert keys m/1\nm( 2 );\n@end-change\n" ), "`gen G`" },
            { imageOf( body, "@change 1 gen 1 frob keys m/1\n@end-change\n" ), "not a kind of change" },
            { imageOf( body, "@change 1 gen 1 assert keys m\nm( 2 );\n@end-change\n" ),
              "`keys name/arity`" },
            { imageOf( body, "@change 1 gen 1 assert keys 12\nm( 2 );\n@end-change\n" ),
              "`keys name/arity`" },
            { imageOf( body, "@change 1 gen 1 assert keys /1\nm( 2 );\n@end-change\n" ),
              "`keys name/arity`" },
            // the right length, and then not the terminator
            { "#!ufy-image 1\n@module 1 origin \"m\" line 1 bytes 8 digest " + digestOf( body )
                  + "\n" + body + "@end-modulx\n@changes\n@end-changes\n", "expected `@end-module`" },
            { imageOf( body, "@change 1 gen 1 assert keys m/1\n@end-change\n" ),
              "holds the fact" },
            { imageOf( body, "@change 1 gen 1 assert keys m/1\nm( 2 );\n" ), "expected `@end-change`" },
            { "#!ufy-image 1\n@changes\n@change 1 gen 1 assert keys m/1\nm( 2 );\n", "not closed by" },
            { imageOf( body, "@change 1 gen 1 undefine keys m/1\nm( 2 );\n@end-change\n" ),
              "holds no text" },
            { imageOf( body, "@change 1 gen 1 undefine keys m/1 extra\n@end-change\n" ),
              "does not belong here" },
            { imageOf( body, "@change 1 gen 1 assert keys m/1 during module 2 after 0\n"
                             "m( 2 );\n@end-change\n" ), "anchored in a module there is none of" },
            { imageOf( body, "@change 1 gen 1 assert keys m/1 during module 1\n"
                             "m( 2 );\n@end-change\n" ), "`during module|change N after K`" },
            { imageOf( body, "@change 1 gen 1 assert keys m/1 during change 1 after 0\n"
                             "m( 2 );\n@end-change\n" ), "not an earlier define" },
            { imageOf( body, "@change 1 gen 1 assert keys m/1 during module 1 after 0 before module 1\n"
                             "m( 2 );\n@end-change\n" ), "not imported where it happened" },
            { imageOf( body, "@change 1 gen 1 retract keys m/1 from module 1\nm( 1 );\n@end-change\n" ),
              "a module there is none of" },
            { imageOf( body, "@change 1 gen 1 retract keys m/1 from change 1\nm( 1 );\n@end-change\n" ),
              "no earlier change made" },
            { imageOf( body, "@change 1 gen 1 assert keys m/1\nm( 2 );\n@end-change\n"
                             "@change 2 gen 1 retract keys m/1 from change 1 clause 1\nm( 2 );\n"
                             "@end-change\n" ), "made no such clause" },
            { imageOf( body, "@change 1 gen 1 define origin \"t\" policy append line 1 bytes 0\n"
                             "@end-change\n" ), "needs its `kind` and `policy`" },
            { imageOf( body, "@change 1 gen 1 define origin \"t\" kind module policy splice "
                             "line 1 bytes 0\n@end-change\n" ), "`policy` is" },
        };
        for( const auto& c : cases ) {
            const std::string why = readError( c.image );
            UT_CHECK_MSG( why.find( c.says ) != std::string::npos,
                          "expected `" << c.says << "`, got `" << why << "` for:\n" << c.image );
        }
    } );

    registry.add( "an image that cannot be replayed changes nothing, and says what in it failed", []() {
        Scratch scratch;
        const std::string body = "m( 1 );\nm( 2 );\n";
        struct { std::string changes; const char* says; } cases[] = {
            { "@change 1 gen 1 assert keys m/1 during module 1 after 9\nm( 3 );\n@end-change\n",
              "happened after clause 9 of module 1, which has 2 clauses" },
            { "@change 1 gen 1 assert keys n/1\nm( 3 );\n@end-change\n", "asserts m/1 under keys n/1" },
            { "@change 1 gen 1 assert keys m/1\nm( $x ) { m( 1 ); }\n@end-change\n",
              "does not hold one fact" },
            { "@change 1 gen 1 assert keys m/1\nm( 3 );\nm( 4 );\n@end-change\n",
              "does not hold one fact" },
            { "@change 1 gen 1 assert keys m/1\nm( 3 );\nm( oops\n@end-change\n",
              "does not hold one fact" },
            { "@change 1 gen 1 assert keys m/1\nm( 3 );\nquery { foreach ( $x : [ 1 ] ) { $y = $x; } }\n"
              "@end-change\n", "does not hold one fact" },
            { "@change 1 gen 1 assert keys m/1 during module 1 after 1\nm( 3 );\n"
              "import \"m.ufy\";\n@end-change\n", "does not hold one fact" },
            { "@change 1 gen 1 retract keys m/1 from module 1 clause 3\nm( 3 );\n@end-change\n",
              "has no such clause" },
            { "@change 1 gen 1 retract keys n/1 from module 1 clause 2\nm( 2 );\n@end-change\n",
              "under keys n/1, and that clause is m/1" },
            { "@change 1 gen 1 retract keys m/1 from module 1 clause 2\nm( 2 );\n@end-change\n"
              "@change 2 gen 2 retract keys m/1 from module 1 clause 2\nm( 2 );\n@end-change\n",
              "already gone" },
        };
        Core core;
        core.module( "keep( 1 );\n", "k.ufy" );
        const std::string before = core.fingerprint();
        for( const auto& c : cases ) {
            const std::string path = scratch.path( "bad.ufyimg" );
            writeFile( path, imageOf( body, c.changes ) );
            const LoadResult r = core.load( path );
            UT_CHECK_MSG( !r.ok && r.failure.find( c.says ) != std::string::npos,
                          "expected `" << c.says << "`, got `" << r.failure << "`" );
            UT_CHECK_EQ( core.fingerprint(), before );
        }
        // A module an image says is imported, by a text that never imports it.
        const std::string lib = "l( 1 );\n";
        writeFile( scratch.path( "orphan.ufyimg" ),
                   "#!ufy-image 1\n\n"
                   "@module 1 origin \"m.ufy\" line 1 bytes " + std::to_string( body.size() )
                   + " digest " + digestOf( body ) + "\n" + body + "@end-module\n"
                   "@module 2 origin \"l.ufy\" line 1 bytes " + std::to_string( lib.size() )
                   + " digest " + digestOf( lib ) + " imported-by module 1\n" + lib
                   + "@end-module\n\n@changes\n@end-changes\n" );
        const LoadResult orphan = core.load( scratch.path( "orphan.ufyimg" ) );
        UT_CHECK_MSG( !orphan.ok && orphan.failure.find( "which never imports it" ) != std::string::npos,
                      orphan.failure );
        UT_CHECK_EQ( core.fingerprint(), before );

        // A retract, during module 1, of a clause module 2 has not made yet.
        writeFile( scratch.path( "early.ufyimg" ),
                   "#!ufy-image 1\n\n"
                   "@module 1 origin \"m.ufy\" line 1 bytes " + std::to_string( body.size() )
                   + " digest " + digestOf( body ) + "\n" + body + "@end-module\n"
                   "@module 2 origin \"l.ufy\" line 1 bytes " + std::to_string( lib.size() )
                   + " digest " + digestOf( lib ) + "\n" + lib + "@end-module\n\n@changes\n"
                   "@change 1 gen 1 retract keys l/1 from module 2 clause 1 during module 1 after 1\n"
                   "l( 1 );\n@end-change\n@end-changes\n" );
        const LoadResult early = core.load( scratch.path( "early.ufyimg" ) );
        UT_CHECK_MSG( !early.ok && early.failure.find( "has not been replayed by then" )
                                       != std::string::npos, early.failure );
        UT_CHECK_EQ( core.fingerprint(), before );

        // Two modules an import would name the same way.
        const std::string importer = "import \"l.ufy\";\n";
        writeFile( scratch.path( "twice.ufyimg" ),
                   "#!ufy-image 1\n\n"
                   "@module 1 origin \"m.ufy\" line 1 bytes " + std::to_string( importer.size() )
                   + " digest " + digestOf( importer ) + "\n" + importer + "@end-module\n"
                   "@module 2 origin \"l.ufy\" line 1 bytes " + std::to_string( lib.size() )
                   + " digest " + digestOf( lib ) + " imported-by module 1\n" + lib + "@end-module\n"
                   "@module 3 origin \"k.ufy\" line 1 bytes " + std::to_string( lib.size() )
                   + " digest " + digestOf( lib ) + " imported-by module 1 alias \"l.ufy\"\n"
                   + lib + "@end-module\n\n@changes\n@end-changes\n" );
        const LoadResult twice = core.load( scratch.path( "twice.ufyimg" ) );
        UT_CHECK_MSG( !twice.ok && twice.failure.find( "are both imported as \"l.ufy\"" )
                                       != std::string::npos, twice.failure );
        UT_CHECK_EQ( core.fingerprint(), before );

        // A change anchored in a define that was over before it: an
        // unanchored change came between, so the define's end did not see it.
        const std::string defineText = "d( 1 );\n";
        writeFile( scratch.path( "late.ufyimg" ),
                   imageOf( body,
                       "@change 1 gen 1 define origin \"<session>\" kind transcript policy append "
                       "line 1 bytes " + std::to_string( defineText.size() ) + "\n" + defineText
                       + "@end-change\n"
                       "@change 2 gen 2 assert keys e/1\ne( 1 );\n@end-change\n"
                       "@change 3 gen 3 assert keys e/1 during change 1 after 1\ne( 2 );\n"
                       "@end-change\n" ) );
        const LoadResult late = core.load( scratch.path( "late.ufyimg" ) );
        UT_CHECK_MSG( !late.ok && late.failure.find( "change 3 happened after clause 1 of change 1, "
                                                     "which the replay never reached" )
                                      != std::string::npos, late.failure );
        UT_CHECK_EQ( core.fingerprint(), before );

        const LoadResult missing = core.load( scratch.path( "no-such.ufyimg" ) );
        UT_CHECK_MSG( !missing.ok && missing.failure.find( "cannot be opened" ) != std::string::npos,
                      missing.failure );

        core.transcript( "more( 2 );\n" );
        UT_CHECK_EQ( core.answers( "more( $x )" ), std::string( "$x=2\n" ) );
    } );

    registry.add( "where a replay differs from what the image recorded, the load says so and stands", []() {
        Scratch scratch;
        const std::string body = "m( 1 );\nm( oops\n";
        const std::string lib = "l( 1 );\n";
        const std::string importer = "import \"l.ufy\";\n";
        writeFile( scratch.path( "w.ufyimg" ),
                   "#!ufy-image 1\n\n"
                   "@module 1 origin \"m.ufy\" line 1 bytes " + std::to_string( body.size() )
                   + " digest " + digestOf( body ) + "\n" + body + "@end-module\n"
                   "@module 2 origin \"l.ufy\" line 1 bytes " + std::to_string( lib.size() )
                   + " digest " + digestOf( lib ) + " imported-by module 1\n" + lib + "@end-module\n\n"
                   "@changes\n"
                   "@change 1 gen 1 undefine keys zz/1\n@end-change\n"
                   "@change 2 gen 2 define origin \"<session>\" kind transcript policy append line 1 bytes "
                   + std::to_string( importer.size() ) + "\n" + importer + "@end-change\n"
                   "@end-changes\n" );
        Core core;
        const LoadResult r = core.load( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK_EQ( r.loaded.errors, 1u );
        std::string warnings;
        for( const us::Diagnostic& d : r.diagnostics ) {
            if( d.sev == us::Severity::Warning ) {
                UT_CHECK_EQ( d.file, scratch.path( "w.ufyimg" ) );
                warnings += d.message + "\n";
            }
        }
        UT_CHECK_EQ( warnings,
            std::string( "module 1 (m.ufy) had 0 parse error(s) when it was saved, and 1 now; "
                         "the world loaded may differ from the one saved\n"
                         "change 1 undefines zz/1, which has no clauses when replayed\n"
                         "module 2 (l.ufy) was imported by module 1 when it was saved, "
                         "and by change 2 now\n" ) );
        UT_CHECK_EQ( core.answers( "l( $x )" ), std::string( "$x=1\n" ) );
    } );

    registry.add( "an assert a query makes while a define is parsed is not the define's", []() {
        /*
         * The query is launched at the top of the text and asserts at once;
         * the parser has thousands of clauses still to go, so the assert
         * lands while the text is open. It must not count as a predicate
         * the text defined -- or other( 0 ) would be replaced -- nor be
         * taken back with a text that failed: whether it was would depend
         * on when the worker ran, which no image could replay.
         */
        Scratch scratch;
        std::string pad;
        for( int i = 0; i < 3000; ++i ) { pad += "pad( " + std::to_string( i ) + " );\n"; }
        Core a;
        a.module( "other( 0 );\n", "o.ufy" );
        a.transcript( "query { assert( other( 1 ) ); }\n" + pad + "route( 1 );\n",
                      us::OverwritePolicy::ReplacePredicates );
        UT_CHECK_EQ( a.answers( "other( $x )" ), std::string( "$x=0\n$x=1\n" ) );
        a.transcript( "query { assert( kept( 1 ) ); }\n" + pad + "hop( oops\n",
                      us::OverwritePolicy::ReplacePredicates );
        UT_CHECK_EQ( a.answers( "kept( $x )" ), std::string( "$x=1\n" ) );
        // The failed text's own clauses were taken back: one pad( 0 ), the first text's.
        UT_CHECK_EQ( a.answers( "pad( 0 )" ), std::string( "\n" ) );
        a.save( scratch.path( "w.ufyimg" ) );

        Core b;
        b.mustLoad( scratch.path( "w.ufyimg" ) );
        UT_CHECK_EQ( b.answers( "other( $x )" ), a.answers( "other( $x )" ) );
        UT_CHECK_EQ( b.answers( "kept( $x )" ), a.answers( "kept( $x )" ) );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
    } );

    // -- round trips ----------------------------------------------------------

    registry.add( "G4.2 asserted facts survive: identical catalogue and answers, and the old world is gone", []() {
        Scratch scratch;
        Core a;
        a.module( "colour( red );\ncolour( green );\n", "colours.ufy" );
        a.solve( "assert( seen( a ) ); assert( seen( b ) ); assert( seen( \"c d\" ) )" );
        a.solve( "assert( colour( blue ) )" );
        a.save( scratch.path( "w.ufyimg" ) );

        Core b;
        b.module( "stale( 1 );\n", "stale.ufy" );
        const LoadResult r = b.load( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK_EQ( r.loaded.modules, 1u );
        UT_CHECK_EQ( r.loaded.changes, 4u );
        UT_CHECK_EQ( r.loaded.errors, 0u );
        UT_CHECK_EQ( r.loaded.path, scratch.path( "w.ufyimg" ) );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
        UT_CHECK_EQ( b.answers( "seen( $x )" ), a.answers( "seen( $x )" ) );
        UT_CHECK_EQ( b.answers( "colour( $x )" ),
                     std::string( "$x=red\n$x=green\n$x=blue\n" ) );
        UT_CHECK( b.solve( "stale( $x )" ).empty() );

        // The session parses into the new world, under files it names anew:
        // a module file it had used before the load, and the transcript.
        b.module( "fresh( 1 );\n", "stale.ufy" );
        b.transcript( "typed( 1 );\n" );
        const std::string print = b.fingerprint();
        UT_CHECK_MSG( print.find( "fresh/1 kind 0 at stale.ufy:1 clauses 1\n" ) != std::string::npos
                          && print.find( "typed/1 kind 4 at <session>:1 clauses 1\n" ) != std::string::npos,
                      print );

        // Loaded is followed by the WorldChanged every view invalidates on.
        const std::vector<us::Event> events = b.rec.events();
        size_t at = 0;
        while( at < events.size() && !std::get_if<us::Loaded>( &events[at].body ) ) { ++at; }
        UT_CHECK( at + 1 < events.size() );
        const us::WorldChanged* changed = std::get_if<us::WorldChanged>( &events[at + 1].body );
        UT_CHECK( changed != NULL );
        UT_CHECK_EQ( changed->generation, r.loaded.generation );
        UT_CHECK( changed->clauseCount > 0 );
    } );

    registry.add( "G4.3 a program using for, foreach and if round-trips, from its own text", []() {
        Scratch scratch;
        const std::string text =
            "// the players\n"
            "player( ann );\n"
            "player( bob );\n"
            "\n"
            "pair( $a, $b ) {\n"
            "    foreach ( $p : [ ann, bob ] ) {\n"
            "        if( $p = $a ) { $b = $p; }\n"
            "    }\n"
            "}\n"
            "count( $n ) { for ( $i = 1; $i < 3; $i = $i + 1 ) { $n = $i; } }\n"
            "query { assert( ran( yes ) ); }\n";
        Core a;
        a.module( text, "players.ufy" );
        const std::string image = a.save( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( image.find( "\n" + text + "@end-module\n" ) != std::string::npos, image );
        UT_CHECK_MSG( image.find( "__" ) == std::string::npos, image );

        Core b;
        b.mustLoad( scratch.path( "w.ufyimg" ) );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
        for( const char* goal : { "player( $x )", "pair( ann, $b )", "count( $n )", "ran( $r )" } ) {
            UT_CHECK_EQ( b.answers( goal ), a.answers( goal ) );
        }
        // The module's query ran once, when it was defined; a load runs no
        // query but the startup goal, so it did not run again.
        UT_CHECK_EQ( b.answers( "ran( $r )" ), std::string( "$r=yes\n" ) );
    } );

    registry.add( "G4.4 edit then save composes: the loaded world matches the live one, trial order and all", []() {
        Scratch scratch;
        Core a;
        a.module( "route( a, 1 );\nroute( b, 2 );\nhop( x );\n", "routes.ufy" );
        a.solve( "assert( route( z, 0 ) )" );
        a.module( "route( a, 9 );\nroute( c, 3 );\n", "routes.ufy",
                  us::OverwritePolicy::ReplacePredicates, 1 );
        a.solve( "assert( route( y, 5 ) )" );
        a.transcript( "hop( y );\n" );
        a.transcript( "hop( w );\nhop( oops\n", us::OverwritePolicy::ReplacePredicates );
        a.save( scratch.path( "w.ufyimg" ) );

        Core b;
        b.mustLoad( scratch.path( "w.ufyimg" ) );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
        UT_CHECK_EQ( b.answers( "route( $r, $n )" ), a.answers( "route( $r, $n )" ) );
        UT_CHECK_EQ( a.answers( "route( $r, $n )" ),
                     std::string( "$n=9 $r=a\n$n=3 $r=c\n$n=5 $r=y\n" ) );
        UT_CHECK_EQ( b.answers( "hop( $h )" ), a.answers( "hop( $h )" ) );
    } );

    registry.add( "G4.5 a retracted module fact stays gone, and so does a retracted assert", []() {
        Scratch scratch;
        Core a;
        a.module( "f( 1 );\nf( 2 );\nf( 3 );\n", "f.ufy" );
        a.transcript( "g( 1 );\ng( 2 );\n" );
        a.solve( "assert( f( 4 ) ); assert( f( 5 ) )" );
        a.solve( "retract( f( 2 ) )" );
        a.solve( "retract( f( 4 ) )" );
        a.solve( "retract( g( 2 ) )" );
        a.save( scratch.path( "w.ufyimg" ) );

        Core b;
        b.mustLoad( scratch.path( "w.ufyimg" ) );
        UT_CHECK_EQ( b.answers( "f( $x )" ), std::string( "$x=1\n$x=3\n$x=5\n" ) );
        UT_CHECK_EQ( b.answers( "g( $x )" ), std::string( "$x=1\n" ) );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
    } );

    registry.add( "G4.9 imports are read from the image, not the disk, and not read twice after", []() {
        Scratch scratch;
        Scratch sources;
        const std::string lib = sources.path( "lib.ufy" );
        writeFile( lib, "tone( low );\n" );
        writeFile( sources.path( "deep.ufy" ), "deep( 1 );\n" );
        bfs::create_directories( sources.dir / "sub" );
        writeFile( sources.path( "sub/inner.ufy" ), "import \"../deep.ufy\";\ninner( 1 );\n" );
        const std::string main =
            "import \"lib.ufy\";\nimport \"./lib.ufy\";\nimport \"sub/inner.ufy\";\n"
            "main_tone( $t ) { tone( $t ); }\n";
        Core a;
        a.module( main, sources.path( "main.ufy" ) );
        UT_CHECK_EQ( a.answers( "deep( $d )" ), std::string( "$d=1\n" ) );
        a.save( scratch.path( "w.ufyimg" ) );

        // Where the image is loaded, none of the files exist.
        const bfs::path gone = sources.dir;
        bfs::remove_all( gone );
        UT_CHECK( !bfs::exists( lib ) );

        Core b;
        const LoadResult r = b.load( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK_EQ( r.loaded.modules, 4u );
        UT_CHECK_MSG( r.diagnostics.empty(),
                      r.diagnostics.size() << " diagnostics, the first: "
                      << ( r.diagnostics.empty() ? "" : r.diagnostics[0].message ) );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
        UT_CHECK_EQ( b.answers( "main_tone( $t )" ), std::string( "$t=low\n" ) );

        // An import of a file the image holds is answered by it: no
        // "cannot open" though the file is gone, and nothing twice. By
        // every spelling the image recorded.
        const size_t diagnosticsBefore = b.rec.all<us::Diagnostic>().size();
        b.transcript( "import " + q( lib ) + ";\n" );
        b.transcript( "import " + q( ( gone / "./lib.ufy" ).string() ) + ";\n" );
        b.transcript( "import " + q( ( gone / "sub/../deep.ufy" ).string() ) + ";\n" );
        UT_CHECK_EQ( b.rec.all<us::Diagnostic>().size(), diagnosticsBefore );
        UT_CHECK_EQ( b.answers( "tone( $t )" ), std::string( "$t=low\n" ) );
        UT_CHECK_EQ( b.answers( "deep( $d )" ), std::string( "$d=1\n" ) );

        // Where the file is back, a spelling the image never saw that comes
        // to the same file is the same file, and is not read again either.
        bfs::create_directories( gone / "other" );
        writeFile( lib, "tone( high );\n" );
        b.transcript( "import " + q( ( gone / "other/../lib.ufy" ).string() ) + ";\n" );
        UT_CHECK_EQ( b.rec.all<us::Diagnostic>().size(), diagnosticsBefore );
        UT_CHECK_EQ( b.answers( "tone( $t )" ), std::string( "$t=low\n" ) );
        // Also where the image's own spelling is not the canonical one:
        // deep.ufy was read as `sub/../deep.ufy`.
        writeFile( ( gone / "deep.ufy" ).string(), "deep( 2 );\n" );
        b.transcript( "import " + q( ( gone / "other/../deep.ufy" ).string() ) + ";\n" );
        UT_CHECK_EQ( b.rec.all<us::Diagnostic>().size(), diagnosticsBefore );
        UT_CHECK_EQ( b.answers( "deep( $d )" ), std::string( "$d=1\n" ) );

        // And a file it does not hold is read as ever.
        writeFile( ( gone / "new.ufy" ).string(), "fresh( 1 );\n" );
        b.transcript( "import " + q( ( gone / "new.ufy" ).string() ) + ";\n" );
        UT_CHECK_EQ( b.answers( "fresh( $f )" ), std::string( "$f=1\n" ) );

        // Saved again, the image says the same, plus what was imported after.
        const std::string again = b.save( scratch.path( "again.ufyimg" ) );
        UT_CHECK_MSG( again.find( " alias " + q( ( gone / "./lib.ufy" ).string() )
                                  + " alias " + q( ( gone / "other/../lib.ufy" ).string() ) + "\n" )
                          != std::string::npos, again );
        UT_CHECK_MSG( again.find( "imported-by change 1\nfresh( 1 );\n" ) != std::string::npos, again );
        boost::system::error_code ec;
        bfs::remove_all( gone, ec );
    } );

    registry.add( "an import the image does not hold is not looked for on the disk while loading", []() {
        Scratch scratch;
        Scratch sources;
        // The original import failed: the file did not exist then.
        const std::string main = "import \"absent.ufy\";\nm( 1 );\n";
        Core a;
        a.module( main, sources.path( "main.ufy" ) );
        a.save( scratch.path( "w.ufyimg" ) );

        // It does now, where the image is loaded. The load must not read it.
        writeFile( sources.path( "absent.ufy" ), "intruder( 1 );\n" );
        Core b;
        const LoadResult r = b.load( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK( b.solve( "intruder( $x )" ).empty() );
        UT_CHECK_EQ( b.answers( "m( $x )" ), std::string( "$x=1\n" ) );
        UT_CHECK_EQ( r.loaded.errors, 1u );
        UT_CHECK_EQ( r.diagnostics.size(), (size_t) 1 );
        UT_CHECK_MSG( r.diagnostics[0].message.find( "absent.ufy" ) != std::string::npos,
                      r.diagnostics[0].message );
    } );

    registry.add( "G4.10 the startup goal runs on load, as a query, its output in the transcript", []() {
        Scratch scratch;
        Core a;
        a.module( "greet( $w ) { print( $w ); }\n", "greet.ufy" );
        a.save( scratch.path( "w.ufyimg" ), "greet( world )" );

        Core b;
        const LoadResult r = b.load( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK_EQ( r.loaded.startupGoal, std::string( "greet( world )" ) );
        UT_CHECK( r.loaded.startup != us::kNoQuery );
        std::string output;
        bool finished = false;
        for( const us::Event& e : b.rec.forQuery( r.loaded.startup ) ) {
            if( const us::Output* o = std::get_if<us::Output>( &e.body ) ) { output += o->text; }
            if( const us::QueryStatus* s = std::get_if<us::QueryStatus>( &e.body ) ) {
                finished = s->state == us::QueryStatus::State::Exhausted
                        || s->state == us::QueryStatus::State::Complete;
            }
        }
        UT_CHECK_MSG( output.find( "world" ) != std::string::npos, output );
        UT_CHECK( finished );

        // No startup goal: no query.
        a.save( scratch.path( "plain.ufyimg" ) );
        Core c;
        const LoadResult plain = c.load( scratch.path( "plain.ufyimg" ) );
        UT_CHECK_MSG( plain.ok, plain.failure );
        UT_CHECK_EQ( plain.loaded.startup, us::kNoQuery );
    } );

    registry.add( "G4.10 a startup goal that fails reports so, and the load stands", []() {
        Scratch scratch;
        Core a;
        a.module( "greet( $w ) { print( $w ); }\n", "greet.ufy" );
        a.save( scratch.path( "w.ufyimg" ), "greet( " );

        Core b;
        const LoadResult r = b.load( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        bool failed = false;
        for( const us::Event& e : b.rec.forQuery( r.loaded.startup ) ) {
            if( const us::QueryStatus* s = std::get_if<us::QueryStatus>( &e.body ) ) {
                failed = s->state == us::QueryStatus::State::Failed;
            }
        }
        UT_CHECK( failed );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
    } );

    registry.add( "load waits for a query already running, and what is asked after waits for it", []() {
        Scratch scratch;
        Core source;
        source.module( "w( new );\n", "w.ufy" );
        source.save( scratch.path( "w.ufyimg" ) );

        Core core;
        core.module( "w( old );\n", "old.ufy" );
        us::Origin o;
        o.kind = us::Origin::Kind::Transcript;
        // Not waited for: running, or queued, when the load arrives.
        core.session.define( "query { foreach ( $i : 1..2000 ) { $j = $i * 2; } "
                             "print( \"finished\" ); assert( late( done ) ); }\n",
                             o, us::OverwritePolicy::Append );
        const us::RequestId load = core.session.load( scratch.path( "w.ufyimg" ) );
        core.session.define( "after( 1 );\n", o, us::OverwritePolicy::Append );
        core.session.waitUntilQuiet();

        // The query's last word came before the world was replaced.
        us::Seq finishedAt = 0, loadedAt = 0;
        for( const us::Event& e : core.rec.events() ) {
            if( const us::Output* out = std::get_if<us::Output>( &e.body ) ) {
                if( out->text.find( "finished" ) != std::string::npos ) { finishedAt = e.header.seq; }
            }
            if( const us::Loaded* l = std::get_if<us::Loaded>( &e.body ) ) {
                if( l->req == load ) { loadedAt = e.header.seq; }
            }
        }
        UT_CHECK( finishedAt != 0 );
        UT_CHECK( loadedAt != 0 );
        UT_CHECK_MSG( finishedAt < loadedAt,
                      "the query finished at event " << finishedAt << ", the load at " << loadedAt );

        // What it did went with the old world; what came after the load is
        // in the new one.
        UT_CHECK( core.solve( "late( $x )" ).empty() );
        UT_CHECK_EQ( core.answers( "w( $x )" ), std::string( "$x=new\n" ) );
        UT_CHECK_EQ( core.answers( "after( $x )" ), std::string( "$x=1\n" ) );
    } );

    registry.add( "G4.1 mediaplayer.ufy round-trips: the golden query set answers byte for byte", []() {
        /*
         * The maintainer's reading (2026-11-30): a load runs no query but
         * the startup goal, so mediaplayer's own embedded queries -- which
         * change playback state -- are not run again. The golden query set
         * is read-only queries asked of both worlds: every predicate a user
         * would read, its solutions in order. And the load itself says
         * nothing: the original run's output is not repeated.
         */
        Scratch scratch;
        Core a;
        const std::string text = readFile( UNIFY_MEDIAPLAYER );
        UT_CHECK( !text.empty() );
        a.module( text, "mediaplayer.ufy" );
        a.save( scratch.path( "w.ufyimg" ) );

        Core b;
        const LoadResult r = b.load( scratch.path( "w.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK( r.diagnostics.empty() );
        UT_CHECK( b.rec.all<us::Output>().empty() );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
        const char* golden[] = {
            "zone( $z, $m )", "playback( $z, $s )", "default_zone( $d )",
            "event_step( $i, $z, $a )",
        };
        for( const char* goal : golden ) {
            const std::string live = a.answers( goal );
            UT_CHECK_MSG( !live.empty(), goal );
            UT_CHECK_EQ( b.answers( goal ), live );
        }
        // The state the events left: kitchen played and stopped, living plays.
        UT_CHECK_MSG( a.answers( "playback( living, $s )" ) == "$s=playing\n",
                      a.answers( "playback( $z, $s )" ) );
    } );

    registry.add( "G4.12 100 loads in one session keep no thread, no world and no memory", []() {
        /*
         * The engine half of G4.12, through `load` itself now rather than
         * through resetWorld() alone (unify-engine-world-reset). The other
         * half, the confirmation, is lens's. A sink that keeps nothing, so
         * the heap measures the core and not the test.
         */
        Scratch scratch;
        {
            Core a;
            a.module( readFile( UNIFY_MEDIAPLAYER ), "mediaplayer.ufy" );
            a.save( scratch.path( "w.ufyimg" ) );
        }
        Counter sink;
        us::LocalSession session;
        UT_CHECK_EQ( session.start(), 0 );
        session.subscribe( sink );
        // Counted after the first load, and only growth is a failure: a
        // thread an earlier case left (its engine, which is never shut
        // down) may still be ending while this one runs.
        int threadsAfterFirst = -1;
        long long heapAtTen = -1;
        for( int cycle = 1; cycle <= 100; ++cycle ) {
            session.load( scratch.path( "w.ufyimg" ) );
            session.waitUntilQuiet();
            if( sink.loaded.load() != cycle || sink.failed.load() != 0 ) {
                UT_FAIL( "cycle " << cycle << ": " << sink.loaded.load() << " loaded, "
                         << sink.failed.load() << " failed" );
            }
            if( cycle == 1 ) {
                threadsAfterFirst = threadCount();
            } else if( threadsAfterFirst >= 0 && threadCount() > threadsAfterFirst ) {
                UT_FAIL( "cycle " << cycle << ": " << threadCount() << " threads, "
                         << threadsAfterFirst << " after the first load" );
            }
            if( cycle == 10 ) {
                heapAtTen = heapInUse();
            }
        }
        const long long heapAtHundred = heapInUse();
        if( heapAtTen >= 0 && heapAtHundred >= 0 ) {
            std::printf( "      (heap in use: %lld bytes after 10 loads, %lld after 100)\n",
                         heapAtTen, heapAtHundred );
            UT_CHECK_MSG( heapAtHundred - heapAtTen < 64 * 1024,
                          "the heap grew by " << ( heapAtHundred - heapAtTen )
                          << " bytes over 90 loads" );
        } else {
            std::printf( "      (heap not measurable here; ASan's leak check covers this build)\n" );
        }
    } );

    registry.add( "save, load, save: a loaded world saves to the image it was loaded from", []() {
        Scratch scratch;
        Scratch sources;
        writeFile( sources.path( "lib.ufy" ), "tone( low );\n// only a comment after\n" );
        writeFile( sources.path( "empty.ufy" ), "// nothing here\n" );
        Core a;
        a.module( "import \"lib.ufy\";\nimport \"./lib.ufy\";\nimport \"empty.ufy\";\n"
                  "room( hall );\nroom( kitchen );\nvolume( hall, 7 );\nvolume( kitchen, 3 );\n"
                  "s( \"a\n@end-change\nb\" );\n"
                  "query { assert( booted( yes ) ); }\n"
                  "play( $r ) { foreach ( $x : [ 1, 2 ] ) { print( $r, $x ); } }\n",
                  sources.path( "main.ufy" ) );
        a.module( "stop( $r );\n", "stop.ufy" );
        a.solve( "assert( volume( porch, 1 ) ); assert( said( \"it's \\\"loud\\\"\", [ -1, [] ] ) )" );
        a.solve( "retract( volume( kitchen, $v ) )" );
        a.solve( "retract( s( $x ) )" );
        a.module( "play( $r ) { print( \"new\", $r ); }\n", sources.path( "main.ufy" ),
                  us::OverwritePolicy::ReplacePredicates, 9 );
        a.transcript( "k( a );\nk( b );\nimport \"" + sources.path( "lib.ufy" ) + "\";\n" );
        a.solve( "retract( k( b ) )" );
        a.solve( "retract( volume( porch, $v ) )" );
        a.transcript( "hop( 1 );\nhop( oops\n", us::OverwritePolicy::ReplacePredicates );
        a.transcript( "query { assert( typed( 1 ) ); }\n" );
        a.session.undefine( us::PredicateKey{ "stop", 1, 0 }, 0 );
        a.session.waitUntilQuiet();
        const std::string image = a.save( scratch.path( "a.ufyimg" ), "play( hall )" );

        Core b;
        const LoadResult r = b.load( scratch.path( "a.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
        const std::string again = b.save( scratch.path( "b.ufyimg" ), "play( hall )" );
        UT_CHECK_EQ( comparable( again ), comparable( image ) );
    } );

    // -- where a change happened inside a text ---------------------------------

    registry.add( "against the real race, a load replays every mutation at its point", []() {
        /*
         * As in the save suite: a module's query asserts f_i( b ) while the
         * parser goes on to f_i( c ), and either may win. The loaded world
         * must try them in the order the live one does, every time.
         */
        Scratch scratch;
        Core a;
        const int runs = 200;
        for( int i = 0; i < runs; ++i ) {
            const std::string f = "f" + std::to_string( i );
            a.module( f + "( a );\nquery { assert( " + f + "( b ) ); }\n" + f + "( c );\n",
                      f + ".ufy" );
        }
        const std::string image = a.save( scratch.path( "w.ufyimg" ) );
        Core b;
        b.mustLoad( scratch.path( "w.ufyimg" ) );
        int bFirst = 0;
        for( int i = 0; i < runs; ++i ) {
            const std::string goal = "f" + std::to_string( i ) + "( $x )";
            const std::string live = a.answers( goal );
            UT_CHECK_EQ( b.answers( goal ), live );
            bFirst += live == "$x=a\n$x=b\n$x=c\n" ? 1 : 0;
        }
        UT_CHECK_EQ( comparable( b.save( scratch.path( "again.ufyimg" ) ) ), comparable( image ) );
        std::printf( "      (b won the race %d of %d times)\n", bFirst, runs );
    } );

    registry.add( "a change made at the point of an import is replayed on the right side of it", []() {
        /*
         * At the World, by hand: a session cannot arrange for the worker to
         * assert between an `import` and the next clause. m's text imports
         * y.ufy after its first clause; f( b ) is asserted at that point,
         * before the import is read in one run and after it in the other.
         * y.ufy defines f too, so the two runs differ in trial order, and
         * the clause counts alone cannot say which happened.
         */
        for( int beforeImport = 1; beforeImport >= 0; --beforeImport ) {
            vault::unify::RuntimeContext rt;
            rt.setupDone();
            vault::unify::WorldPtr world = rt.getWorld();
            auto noop = []( boost::shared_ptr<vault::unify::Job> ) {};
            auto text = []( const std::string& s ) {
                return boost::shared_ptr<const std::string>( new std::string( s ) );
            };
            auto parse = [&]( const std::string& s, const char* uri ) {
                vault::unify::FileDebugInfo* pInfo = new vault::unify::FileDebugInfo( uri );
                world->adoptFileDebugInfo( pInfo );
                UT_CHECK_EQ( rt.parseExecuteSegment( s.begin(), s.end(), noop, pInfo ), 0 );
            };
            auto assertF = [&]( const char* name ) {
                vault::unify::ClauseOrigin o;
                o.kind = vault::unify::ClauseOrigin::ASSERTED;
                world->getRootState()->appendClause( world,
                    new vault::unify::StandardClause(
                        new vault::unify::ConsTerm( "f", new vault::unify::ConsTerm( name ) ), NULL ),
                    o );
            };
            // Two, so that applying the first -- which appends -- is seen
            // not to be a point at which the second is due.
            auto assertB = [&]() { assertF( "b" ); assertF( "e" ); };

            const uint32_t m = world->beginText( true, "m.ufy",
                text( "f( a );\nimport \"y.ufy\";\nf( d );\n" ), vault::unify::ChangeEntry::APPEND );
            parse( "f( a );\n", "m.ufy" );
            if( beforeImport ) { assertB(); }
            const uint32_t y = world->beginText( true, "y.ufy", text( "f( c );\n" ),
                                                 vault::unify::ChangeEntry::APPEND, "/abs/y.ufy" );
            parse( "f( c );\n", "y.ufy" );
            world->endText( y, 0 );
            if( !beforeImport ) { assertB(); }
            parse( "f( d );\n", "m.ufy" );
            world->endText( m, 0 );
            const std::string live = liveOrder( world, "f" );
            UT_CHECK_EQ( live, std::string( beforeImport ? "a b e c d" : "a c b e d" ) );

            std::vector<vault::unify::ChangeEntry> log;
            uint64_t generation = 0;
            world->snapshotChangeLog( log, generation );
            std::string image, why;
            UT_CHECK_MSG( vault::unify::renderImage( log, generation, vault::unify::ImageMeta(),
                                                     image, why ), why );
            const bool marked = image.find( "during module 1 after 1 before module 2\n" )
                                != std::string::npos;
            UT_CHECK_MSG( marked == ( beforeImport == 1 ), image );

            vault::unify::Image parsed;
            UT_CHECK_MSG( vault::unify::readImage( image, parsed, why ), why );
            vault::unify::RuntimeContext rt2;
            rt2.setupDone();
            vault::unify::ReplayReport report;
            UT_CHECK_MSG( vault::unify::replayImage( rt2, parsed, report, why ), why );
            UT_CHECK_EQ( liveOrder( rt2.getWorld(), "f" ), live );
            UT_CHECK( report.warnings.empty() );
        }
    } );

    registry.add( "a replay with no world to restore leaves the one it was given", []() {
        // The engine half of "a failed load changes nothing": the World
        // installed is the very one that was there, not a copy.
        vault::unify::RuntimeContext rt;
        rt.setupDone();
        const std::string keep = "keep( 1 );\n";
        rt.parseExecuteSegment( keep.begin(), keep.end(),
                                []( boost::shared_ptr<vault::unify::Job> ) {} );
        const vault::unify::World* pBefore = rt.getWorld().get();
        vault::unify::Image image;
        std::string why;
        UT_CHECK( vault::unify::readImage(
            imageOf( "m( 1 );\n", "@change 1 gen 1 assert keys m/1 during module 1 after 5\n"
                                  "m( 2 );\n@end-change\n" ), image, why ) );
        vault::unify::ReplayReport report;
        UT_CHECK( !vault::unify::replayImage( rt, image, report, why ) );
        UT_CHECK( rt.getWorld().get() == pBefore );
        UT_CHECK( rt.getWorld()->replayHooks() == NULL );
        UT_CHECK_EQ( liveOrder( rt.getWorld(), "keep" ), std::string( "1" ) );

        // And a successful one installs a new World with no hooks left on it.
        UT_CHECK( vault::unify::readImage( imageOf( "m( 1 );\n", "" ), image, why ) );
        UT_CHECK( vault::unify::replayImage( rt, image, report, why ) );
        UT_CHECK( rt.getWorld().get() != pBefore );
        UT_CHECK( rt.getWorld()->replayHooks() == NULL );
        UT_CHECK_EQ( liveOrder( rt.getWorld(), "m" ), std::string( "1" ) );
        UT_CHECK_EQ( liveOrder( rt.getWorld(), "keep" ), std::string() );
    } );

    return registry.run( "unify engine: lens G4 -- load" ) == 0 ? 0 : 1;
}
