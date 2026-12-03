/**
 * @file session-core.hpp
 *
 * A real LocalSession driven synchronously, for the engine's lens-gate G4
 * suites (image load, insert): requests made and waited for, every event
 * kept, and what a user could see of the world -- catalogue, sources,
 * answers -- as strings to compare. Test-only; each including test is one
 * translation unit, hence the anonymous namespace.
 */
#if !defined( _UNIFY_TEST_SESSION_CORE_HPP )
#define _UNIFY_TEST_SESSION_CORE_HPP

#include <vault-unify.hpp>
#include <vault-unify-session-value.hpp>

#include "vault-unify-local-session.hpp"

#include <boost/filesystem.hpp>

#include <algorithm>
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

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

[[maybe_unused]] void writeFile( const std::string& path, const std::string& text )
{
    std::ofstream out( path.c_str(), std::ios::binary );
    out << text;
}

/** A header string as the image quotes it: a Windows path has backslashes. */
[[maybe_unused]] std::string q( const std::string& s )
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

struct InsertResult {
    bool        defined = false;     //!< a Defined answered it
    us::Defined result;
    std::string failure;             //!< the Failed reason, if one did
    std::vector<us::Diagnostic> diagnostics;
    bool        worldChanged = false;
    us::Gen     generation = 0;      //!< the world's, on the Defined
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

    InsertResult insert( const std::string& path,
                         us::OverwritePolicy policy = us::OverwritePolicy::ReplacePredicates )
    {
        const size_t from = rec.size();
        const us::RequestId req = session.insert( path, policy );
        session.waitUntilQuiet();
        InsertResult r;
        const std::vector<us::Event> events = rec.events();
        for( size_t i = from; i < events.size(); ++i ) {
            const us::Event& e = events[i];
            if( const us::Defined* d = std::get_if<us::Defined>( &e.body ) ) {
                if( d->req == req ) {
                    r.defined = true;
                    r.result = *d;
                    r.generation = e.header.worldGeneration;
                }
            } else if( const us::Failed* f = std::get_if<us::Failed>( &e.body ) ) {
                if( f->req == req ) { r.failure = f->reason; }
            } else if( const us::Diagnostic* g = std::get_if<us::Diagnostic>( &e.body ) ) {
                if( g->req && *g->req == req ) { r.diagnostics.push_back( *g ); }
            } else if( std::get_if<us::WorldChanged>( &e.body ) ) {
                r.worldChanged = true;
            }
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
[[maybe_unused]] std::string comparable( std::string image )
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

} // namespace

#endif // _UNIFY_TEST_SESSION_CORE_HPP
