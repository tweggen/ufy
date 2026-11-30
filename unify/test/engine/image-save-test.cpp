/**
 * @file image-save-test.cpp
 *
 * Lens gate G4, step 2: the world's ordered change log, and `save` writing
 * it as an image (plans/todo/lens/IMAGE-FORMAT.md).
 *
 * `load` does not exist yet, so no case here can round-trip, and none
 * pretends to. What they pin instead is what a loader will be given: that
 * the texts are there byte for byte, that every mutation is there in the
 * order it happened and at the point it happened, that a retract names its
 * clause in a way a replay can name again, and that what cannot be written
 * faithfully is refused rather than written approximately. The image text
 * is asserted exactly wherever it is deterministic.
 *
 * Most cases run through a real LocalSession, because the log's whole claim
 * is that it sees what the engine does -- the worker's asserts and
 * retracts as much as the session's defines. Two cannot: where a mutation
 * lands inside a text depends on a race between the parser and the worker,
 * so it is pinned once at the World, driving the log by hand, and once
 * against the real race, as a consistency property over many runs.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>

#include "vault-unify-clause-standard.hpp"
#include "vault-unify-image.hpp"
#include "vault-unify-local-session.hpp"

#include <boost/filesystem.hpp>

#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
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

    template<class T>
    std::vector<T> all()
    {
        std::lock_guard<std::mutex> g( m_mutex );
        std::vector<T> out;
        for( const us::Event& e : m_events ) {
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

private:
    std::mutex m_mutex;
    std::vector<us::Event> m_events;
};

/** A scratch directory, removed with the test. */
struct Scratch {
    bfs::path dir;
    Scratch()
    {
        dir = bfs::temp_directory_path() / bfs::unique_path( "ufy-image-%%%%-%%%%-%%%%" );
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

struct Core {
    us::LocalSession session;
    Recorder rec;
    Scratch scratch;

    Core()
    {
        if( session.start() != 0 ) {
            throw std::runtime_error( "LocalSession::start() failed" );
        }
        session.subscribe( rec );
    }

    void module( const std::string& text, const std::string& file,
                 us::OverwritePolicy policy = us::OverwritePolicy::Append,
                 std::uint32_t line = 0 )
    {
        us::Origin o;
        o.kind = us::Origin::Kind::Module;
        o.file = file;
        o.line = line;
        session.define( text, o, policy );
        session.waitUntilQuiet();
    }

    void transcript( const std::string& text,
                     us::OverwritePolicy policy = us::OverwritePolicy::Append )
    {
        us::Origin o;
        o.kind = us::Origin::Kind::Transcript;
        session.define( text, o, policy );
        session.waitUntilQuiet();
    }

    void solve( const std::string& goal )
    {
        us::QueryOptions options;
        options.initialDemand = 1000;
        session.solve( goal, options );
        session.waitUntilQuiet();
    }

    /** How many live clauses the world holds, desugared ones included. */
    std::uint32_t clauseTotal()
    {
        us::ListingFilter filter;
        filter.includeSynthesized = true;
        filter.limit = 100000;
        const us::RequestId req = session.listing( filter );
        session.waitUntilQuiet();
        std::uint32_t total = 0;
        for( const us::Listing& l : rec.forRequest<us::Listing>( req ) ) {
            for( const us::CatalogueEntry& e : l.entries ) { total += e.clauseCount; }
        }
        return total;
    }

    /** Save; the image text, or "" with `failure` set. */
    std::string save( const std::string& name, us::SaveOptions options,
                      std::string* failure = NULL, us::Saved* saved = NULL )
    {
        const std::string path = scratch.path( name );
        const us::RequestId req = session.save( path, options );
        session.waitUntilQuiet();
        const std::vector<us::Failed> failed = rec.forRequest<us::Failed>( req );
        if( !failed.empty() ) {
            if( failure ) { *failure = failed[0].reason; }
            return std::string();
        }
        const std::vector<us::Saved> done = rec.forRequest<us::Saved>( req );
        if( done.size() != 1 ) {
            if( failure ) { *failure = "no Saved event"; }
            return std::string();
        }
        if( saved ) { *saved = done[0]; }
        return readFile( path );
    }

    std::string save( const std::string& name = "world.ufyimg" )
    {
        std::string failure;
        const std::string image = save( name, us::SaveOptions(), &failure );
        if( image.empty() ) {
            throw std::runtime_error( "save failed: " + failure );
        }
        return image;
    }
};

/** The image from `@changes` on: what a world did after it was loaded. */
std::string changesOf( const std::string& image )
{
    const std::string::size_type at = image.find( "\n@changes\n" );
    return at == std::string::npos ? std::string( "<no @changes>" ) : image.substr( at + 1 );
}

/** The `@module` blocks: from the first to `@changes`. */
std::string modulesOf( const std::string& image )
{
    const std::string::size_type from = image.find( "\n@module " );
    const std::string::size_type to = image.find( "\n\n@changes\n" );
    if( from == std::string::npos || to == std::string::npos || to < from ) {
        return std::string( "<no @module>" );
    }
    return image.substr( from + 1, to - from );
}

/** Every `@change` header with its ` gen N` removed: generations are the engine's to number. */
std::string withoutGenerations( std::string text )
{
    std::string::size_type at;
    while( ( at = text.find( " gen " ) ) != std::string::npos ) {
        std::string::size_type end = at + 5;
        while( end < text.size() && text[end] >= '0' && text[end] <= '9' ) { ++end; }
        text.erase( at, end - at );
    }
    return text;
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

std::string digestOf( const std::string& body )
{
    return "\"sha256:" + vault::unify::sha256Hex( body ) + "\"";
}

std::string bytesLines( const std::string& body, int lines )
{
    return "bytes " + std::to_string( body.size() ) + " lines " + std::to_string( lines );
}

} // namespace


int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    // -- SHA-256 -------------------------------------------------------------

    registry.add( "SHA-256 matches FIPS 180-4 on and around every padding boundary", []() {
        UT_CHECK_EQ( vault::unify::sha256Hex( "" ),
            std::string( "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" ) );
        UT_CHECK_EQ( vault::unify::sha256Hex( "abc" ),
            std::string( "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" ) );
        const struct { size_t n; const char* hex; } as[] = {
            { 55,  "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318" },
            { 56,  "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a" },
            { 63,  "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34" },
            { 64,  "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb" },
            { 65,  "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0" },
            { 119, "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb" },
            { 120, "2f3d335432c70b580af0e8e1b3674a7c020d683aa5f73aaaedfdc55af904c21c" },
            { 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0" },
        };
        for( const auto& v : as ) {
            UT_CHECK_MSG( vault::unify::sha256Hex( std::string( v.n, 'a' ) ) == v.hex,
                          v.n << " x 'a'" );
        }
    } );

    // -- modules --------------------------------------------------------------

    registry.add( "G4.3 a loaded file is written verbatim, desugarings and all, as a module", []() {
        Core core;
        const std::string text =
            "// the players\n"
            "player( ann );\n"
            "player( bob );\n"
            "\n"
            "greet( $who ) {\n"
            "    foreach ( $p : [ ann, bob ] ) {\n"
            "        if( $p = $who ) { print( \"hi \", $p ); }\n"
            "    }\n"
            "}\n"
            "query { greet( ann ); }\n";
        core.module( text, "players.ufy" );
        us::Saved saved;
        std::string failure;
        const std::string image = core.save( "w.ufyimg", us::SaveOptions(), &failure, &saved );
        UT_CHECK_MSG( !image.empty(), failure );

        UT_CHECK_EQ( modulesOf( image ),
            "@module 1 origin \"players.ufy\" line 1 " + bytesLines( text, 10 )
            + " digest " + digestOf( text ) + "\n" + text + "@end-module\n" );
        UT_CHECK_EQ( changesOf( image ), std::string( "@changes\n@end-changes\n" ) );
        UT_CHECK_MSG( image.find( "__" ) == std::string::npos, "a desugaring leaked:\n" << image );
        UT_CHECK_EQ( saved.modules, 1u );
        UT_CHECK_EQ( saved.changes, 0u );
        UT_CHECK_EQ( saved.bytes, (std::uint64_t) image.size() );
    } );

    registry.add( "the image opens with its magic and says which generation it is", []() {
        Core core;
        core.module( "room( hall );\n", "rooms.ufy" );
        us::Saved saved;
        std::string failure;
        const std::string image = core.save( "w.ufyimg", us::SaveOptions(), &failure, &saved );
        UT_CHECK_MSG( !image.empty(), failure );
        UT_CHECK_EQ( image.substr( 0, 15 ), std::string( "#!ufy-image 1\n@" ) );
        UT_CHECK_MSG( image.find( "\n@meta engine \"vault-unify-core 0\"\n" ) != std::string::npos, image );
        UT_CHECK_MSG( image.find( "\n@meta created \"20" ) != std::string::npos, image );

        const std::vector<us::WorldChanged> changed = core.rec.all<us::WorldChanged>();
        UT_CHECK( !changed.empty() );
        UT_CHECK_EQ( saved.generation, changed.back().generation );
        UT_CHECK_MSG( image.find( "\n@meta generation " + std::to_string( saved.generation ) + "\n" )
                          != std::string::npos, image );
        UT_CHECK_EQ( saved.path, core.scratch.path( "w.ufyimg" ) );
    } );

    registry.add( "a text is framed by its length, so @end-module inside a string is only text", []() {
        Core core;
        const std::string text = "s( \"a\n@end-module\nb\" );";   // no final newline either
        core.module( text, "tricky.ufy" );
        const std::string image = core.save();
        UT_CHECK_EQ( modulesOf( image ),
            "@module 1 origin \"tricky.ufy\" line 1 " + bytesLines( text, 3 )
            + " digest " + digestOf( text ) + "\n" + text + "\n@end-module\n" );
    } );

    registry.add( "a text given a line starts there, rather than with that many blank lines", []() {
        Core core;
        core.module( "a( 1 );\n", "m.ufy" );
        core.transcript( "b( 1 );\n" );
        core.module( "a( 2 );\n", "m.ufy", us::OverwritePolicy::ReplacePredicates, 40 );
        const std::string body = "a( 2 );\n";
        UT_CHECK_EQ( withoutGenerations( changesOf( core.save() ) ),
            "@changes\n"
            "@change 1 define origin \"<session>\" kind transcript policy append line 1 "
                + bytesLines( "b( 1 );\n", 1 ) + "\nb( 1 );\n@end-change\n"
            "@change 2 define origin \"m.ufy\" kind module policy replace-predicates line 40 "
                + bytesLines( body, 1 ) + "\n" + body + "@end-change\n"
            "@end-changes\n" );
    } );

    // -- changes --------------------------------------------------------------

    registry.add( "G4.2 a fact asserted at run time is a change, written canonically", []() {
        Core core;
        core.module( "volume( hall, 7 );\n", "rooms.ufy" );
        core.solve( "assert( volume( hall, 9 ) ); assert( said( \"it's \\\"loud\\\"\", [ -1, [] ] ) )" );
        us::Saved saved;
        std::string failure;
        const std::string image = core.save( "w.ufyimg", us::SaveOptions(), &failure, &saved );
        UT_CHECK_EQ( saved.modules, 1u );
        UT_CHECK_EQ( saved.changes, 2u );
        UT_CHECK_EQ( withoutGenerations( changesOf( image ) ),
            std::string( "@changes\n"
                         "@change 1 assert keys volume/2\nvolume( hall, 9 );\n@end-change\n"
                         "@change 2 assert keys said/2\n"
                         "said( \"it's \\\"loud\\\"\", [ -1, [] ] );\n@end-change\n"
                         "@end-changes\n" ) );
    } );

    registry.add( "G4.5 a retract names its clause by where it came from, which a replay can name again", []() {
        Core core;
        core.module( "volume( hall, 7 );\n// the kitchen is quiet\nvolume( kitchen, 3 );\n", "rooms.ufy" );
        core.solve( "assert( volume( porch, 1 ) )" );
        core.solve( "retract( volume( kitchen, $v ) )" );
        core.solve( "retract( volume( porch, $v ) )" );
        UT_CHECK_EQ( withoutGenerations( changesOf( core.save() ) ),
            std::string( "@changes\n"
                         "@change 1 assert keys volume/2\nvolume( porch, 1 );\n@end-change\n"
                         "@change 2 retract keys volume/2 from module 1 clause 2\n"
                         "// the kitchen is quiet\nvolume( kitchen, 3 );\n@end-change\n"
                         "@change 3 retract keys volume/2 from change 1\n"
                         "volume( porch, 1 );\n@end-change\n"
                         "@end-changes\n" ) );
    } );

    registry.add( "a clause a define made is named as that define's, desugared clauses counted", []() {
        Core core;
        core.module( "seed( 0 );\n", "s.ufy" );
        // The foreach rule is a rule and the clauses its loop desugars to,
        // all of them the define's, so k( b ) is its LAST clause -- counted
        // here from the catalogue, not from knowing the desugaring.
        const std::uint32_t before = core.clauseTotal();
        core.transcript( "walk( $w ) { foreach ( $s : [ 1, 2 ] ) { print( $s ); } }\nk( a );\nk( b );\n" );
        const std::uint32_t appended = core.clauseTotal() - before;
        UT_CHECK( appended > 3 );
        core.solve( "retract( k( b ) )" );
        const std::string changes = changesOf( core.save() );
        UT_CHECK_MSG( changes.find( "retract keys k/1 from change 1 clause "
                                    + std::to_string( appended ) + "\nk( b );\n" )
                          != std::string::npos, changes );
    } );

    registry.add( "G4.4 a redefinition is a change, with its policy, and ends the modules", []() {
        Core core;
        core.module( "play( $r ) { print( \"old\" ); }\n", "player.ufy" );
        core.module( "pause( $r );\n", "pause.ufy" );
        core.module( "play( $r ) { print( \"new\" ); }\n", "player.ufy",
                     us::OverwritePolicy::ReplacePredicates );
        core.module( "stop( $r );\n", "stop.ufy" );
        const std::string image = core.save();
        UT_CHECK_MSG( image.find( "@module 1 origin \"player.ufy\"" ) != std::string::npos, image );
        UT_CHECK_MSG( image.find( "@module 2 origin \"pause.ufy\"" ) != std::string::npos, image );
        UT_CHECK_MSG( image.find( "@module 3" ) == std::string::npos, image );
        // stop.ufy came after the redefinition, so it is a change too: the
        // order of the two is the order of their clauses.
        UT_CHECK_EQ( withoutGenerations( changesOf( image ) ),
            "@changes\n"
            "@change 1 define origin \"player.ufy\" kind module policy replace-predicates line 1 "
                + bytesLines( "play( $r ) { print( \"new\" ); }\n", 1 )
                + "\nplay( $r ) { print( \"new\" ); }\n@end-change\n"
            "@change 2 define origin \"stop.ufy\" kind module policy append line 1 "
                + bytesLines( "stop( $r );\n", 1 ) + "\nstop( $r );\n@end-change\n"
            "@end-changes\n" );
    } );

    registry.add( "an undefine is a change; one that removed nothing is not", []() {
        Core core;
        core.module( "play( $r );\n", "p.ufy" );
        us::PredicateKey key;
        key.name = "play";
        key.arity = 1;
        core.session.undefine( key, us::kNoModule );
        key.name = "nothing";
        core.session.undefine( key, us::kNoModule );
        key.name = "two words";
        core.transcript( "\"two words\"( 1 );\n" );
        key.arity = 1;
        core.session.undefine( key, us::kNoModule );
        core.session.waitUntilQuiet();
        const std::string changes = withoutGenerations( changesOf( core.save() ) );
        UT_CHECK_EQ( changes,
            "@changes\n"
            "@change 1 undefine keys play/1\n@end-change\n"
            "@change 2 define origin \"<session>\" kind transcript policy append line 1 "
                + bytesLines( "\"two words\"( 1 );\n", 1 ) + "\n\"two words\"( 1 );\n@end-change\n"
            "@change 3 undefine keys \"two words\"/1\n@end-change\n"
            "@end-changes\n" );
    } );

    registry.add( "a text that changed nothing is left out, and what happened inside it is not", []() {
        Core core;
        core.module( "f( a );\n", "f.ufy" );
        core.transcript( "// only a comment\n" );
        core.transcript( "query { assert( f( b ) ); }\n" );
        UT_CHECK_EQ( withoutGenerations( changesOf( core.save() ) ),
            std::string( "@changes\n"
                         "@change 1 assert keys f/1\nf( b );\n@end-change\n"
                         "@end-changes\n" ) );
    } );

    registry.add( "a replacement that failed to parse is kept: it took back what it appended", []() {
        Core core;
        core.module( "g( 1 );\n", "g.ufy" );
        core.transcript( "g( 2 );\ng( oops\n", us::OverwritePolicy::ReplacePredicates );
        const std::string changes = withoutGenerations( changesOf( core.save() ) );
        UT_CHECK_MSG( changes.find( "@change 1 define origin \"<session>\" kind transcript "
                                    "policy replace-predicates line 1 " )
                          != std::string::npos, changes );
        UT_CHECK_MSG( changes.find( " errors 1\n" ) != std::string::npos, changes );
    } );

    // -- imports --------------------------------------------------------------

    registry.add( "G4.9 an imported file is a module of its own, read where it is imported, every spelling noted", []() {
        Core core;
        const std::string lib = "tone( low );\n";
        writeFile( core.scratch.path( "lib.ufy" ), lib );
        const std::string main =
            "import \"lib.ufy\";\nimport \"./lib.ufy\";\nimport \"lib.ufy\";\nimport \"./lib.ufy\";\n"
            "main_tone( $t ) { tone( $t ); }\n";
        core.module( main, core.scratch.path( "main.ufy" ) );
        const std::string image = core.save();
        UT_CHECK_EQ( modulesOf( image ),
            "@module 1 origin " + q( core.scratch.path( "main.ufy" ) ) + " line 1 "
                + bytesLines( main, 5 ) + " digest " + digestOf( main ) + " imports 2\n"
                + main + "@end-module\n"
            "@module 2 origin " + q( core.scratch.path( "lib.ufy" ) ) + " line 1 "
                + bytesLines( lib, 1 ) + " digest " + digestOf( lib )
                + " imported-by module 1 alias " + q( ( core.scratch.dir / "./lib.ufy" ).string() )
                + "\n" + lib + "@end-module\n" );
    } );

    registry.add( "an import typed at the prompt is still a module, imported by that change", []() {
        Core core;
        writeFile( core.scratch.path( "lib.ufy" ), "tone( low );\n" );
        core.module( "x( 1 );\n", "x.ufy" );
        core.transcript( "import " + q( core.scratch.path( "lib.ufy" ) ) + ";\n" );
        const std::string image = core.save();
        UT_CHECK_MSG( image.find( "\n@module 2 origin " + q( core.scratch.path( "lib.ufy" ) ) )
                          != std::string::npos, image );
        UT_CHECK_MSG( image.find( " imported-by change 1\n" ) != std::string::npos, image );
        UT_CHECK_MSG( image.find( "@change 1 " ) != std::string::npos
                          && image.find( " imports 2\nimport " ) != std::string::npos, image );
    } );

    registry.add( "header strings are quoted, escapes and all, so no name can break a header", []() {
        Core core;
        core.module( "q( 1 );\n", "we\"ird\\na\tme\x7f.ufy" );
        const std::string image = core.save();
        UT_CHECK_MSG( image.find( "\n@module 1 origin \"we\\\"ird\\\\na\\x09me\\x7f.ufy\" line 1 " )
                          != std::string::npos, image );
    } );

    // -- refusals and options ---------------------------------------------------

    registry.add( "a fact E6 cannot write fails the save, says which, and writes nothing", []() {
        Core core;
        core.solve( "$s = concat( \"\\x01\", \"a\" ); assert( p( $s ) )" );
        std::string failure;
        const std::string image = core.save( "w.ufyimg", us::SaveOptions(), &failure );
        UT_CHECK( image.empty() );
        UT_CHECK_MSG( failure.find( "cannot save: the fact asserted at generation " ) == 0, failure );
        UT_CHECK_MSG( failure.find( "control character followed by a hex digit" )
                          != std::string::npos, failure );
        UT_CHECK( !bfs::exists( core.scratch.path( "w.ufyimg" ) ) );
        UT_CHECK( !bfs::exists( core.scratch.path( "w.ufyimg.saving" ) ) );
    } );

    registry.add( "the startup goal is written; one of two lines is refused", []() {
        Core core;
        core.module( "boot( $how ) { print( \"up\" ); }\n", "b.ufy" );
        us::SaveOptions options;
        options.startupGoal = "boot( fast )";
        std::string failure;
        const std::string image = core.save( "w.ufyimg", options, &failure );
        UT_CHECK_MSG( image.find( "\n@startup boot( fast )\n\n@module 1 " ) != std::string::npos,
                      image << failure );

        options.startupGoal = "boot( fast );\nboot( slow )";
        UT_CHECK( core.save( "v.ufyimg", options, &failure ).empty() );
        UT_CHECK_EQ( failure, std::string( "cannot save: the startup goal must be one line" ) );
        UT_CHECK( !bfs::exists( core.scratch.path( "v.ufyimg" ) ) );
        options.startupGoal = "boot( fast );\rboot( slow )";
        UT_CHECK( core.save( "v.ufyimg", options, &failure ).empty() );
        UT_CHECK_EQ( failure, std::string( "cannot save: the startup goal must be one line" ) );
    } );

    registry.add( "G4.15 an interrupted save leaves the previous image intact", []() {
        Scratch scratch;
        const std::string path = scratch.path( "w.ufyimg" );
        std::string why;
        UT_CHECK( vault::unify::writeFileReplacing( path, "old image\n", why ) );
        UT_CHECK_EQ( readFile( path ), std::string( "old image\n" ) );

        bool reached = false;
        UT_CHECK( !vault::unify::writeFileReplacing( path, "new image\n", why,
            [&reached]() { reached = true; return false; } ) );
        UT_CHECK( reached );
        UT_CHECK_EQ( readFile( path ), std::string( "old image\n" ) );
        UT_CHECK_EQ( readFile( path + ".saving" ), std::string( "new image\n" ) );

        // The next save is not put off by what the dead one left.
        UT_CHECK_MSG( vault::unify::writeFileReplacing( path, "newer image\n", why ), why );
        UT_CHECK_EQ( readFile( path ), std::string( "newer image\n" ) );
        UT_CHECK( !bfs::exists( path + ".saving" ) );
    } );

    registry.add( "a save to where nothing can be written fails, and says where", []() {
        Core core;
        core.module( "a( 1 );\n", "a.ufy" );
        const std::string path = core.scratch.path( "no/such/dir/w.ufyimg" );
        const us::RequestId req = core.session.save( path, us::SaveOptions() );
        core.session.waitUntilQuiet();
        const std::vector<us::Failed> failed = core.rec.forRequest<us::Failed>( req );
        UT_CHECK_EQ( failed.size(), (size_t) 1 );
        UT_CHECK_MSG( failed[0].reason.find( "cannot save: cannot create " + path + ".saving" ) == 0,
                      failed[0].reason );
        UT_CHECK( core.rec.forRequest<us::Saved>( req ).empty() );
    } );

    // -- where a mutation lands ---------------------------------------------------

    registry.add( "a mutation made while a text is open is anchored at that clause of it", []() {
        /*
         * The log driven by hand, at the World, so each interleaving the
         * worker could produce happens exactly once and in a known place.
         */
        vault::unify::RuntimeContext rt;
        rt.setupDone();
        vault::unify::WorldPtr world = rt.getWorld();
        vault::unify::FileDebugInfo* pInfo = new vault::unify::FileDebugInfo( "m.ufy" );
        world->adoptFileDebugInfo( pInfo );
        auto noop = []( boost::shared_ptr<vault::unify::Job> ) {};
        auto parse = [&]( const std::string& text ) {
            UT_CHECK_EQ( rt.parseExecuteSegment( text.begin(), text.end(), noop, pInfo ), 0 );
        };
        auto assertFact = [&]( const std::string& name ) {
            vault::unify::ClauseOrigin o;
            o.kind = vault::unify::ClauseOrigin::ASSERTED;
            world->getRootState()->appendClause( world,
                new vault::unify::StandardClause(
                    new vault::unify::ConsTerm( "f", new vault::unify::ConsTerm( name.c_str() ) ), NULL ),
                o );
        };
        auto retractLast = [&]( size_t fromEnd ) {
            // What `retract`'s special form does, in its order.
            vault::unify::ExecutionState* pRoot = world->getRootState();
            vault::unify::Clause* pClause = pRoot->m_clauseStore.at(
                pRoot->m_clauseStore.size() - fromEnd );
            boost::lock_guard<boost::mutex> g( world->clauseDbMutex() );
            pClause->retire( world->bumpGeneration() );
            world->catalogueRetire( pClause );
            world->changeLogRetract( pClause );
        };
        auto text = []( const std::string& s ) {
            return boost::shared_ptr<const std::string>( new std::string( s ) );
        };
        auto render = [&]( std::string& image, std::string& why ) {
            std::vector<vault::unify::ChangeEntry> log;
            uint64_t generation = 0;
            world->snapshotChangeLog( log, generation );
            return vault::unify::renderImage( log, generation, vault::unify::ImageMeta(),
                                              image, why );
        };

        // A module whose parse a query interrupted after its first clause.
        const std::string mText = "f( a );\nf( c );\n";
        const uint32_t m = world->beginText( true, "m.ufy", text( mText ),
                                             vault::unify::ChangeEntry::APPEND );
        parse( "f( a );\n" );
        assertFact( "b" );
        // An import that appended nothing is a module all the same: it made
        // the file imported. What happens inside it is anchored in it, and
        // b, which happened in m at the point the import was then read,
        // says it came before it.
        const uint32_t empty = world->beginText( true, "e.ufy", text( "// nothing\n" ),
                                                 vault::unify::ChangeEntry::APPEND );
        assertFact( "d" );
        world->endText( empty, 0 );
        retractLast( 3 );                      // f( a ): b and d came after it
        parse( "f( c );\n" );
        world->undefinePredicate( "f", 1 );
        world->endText( m, 0 );

        // Mutations inside a module do not end the modules: n is one too.
        const std::string nText = "g( 1 );\n";
        const uint32_t nId = world->beginText( true, "n.ufy", text( nText ),
                                               vault::unify::ChangeEntry::APPEND );
        parse( nText );
        world->endText( nId, 0 );
        assertFact( "e" );

        // A replacement that failed to parse, having appended nothing, while
        // a query asserted: left out, because it changed nothing -- the
        // assert is not the replacement's to take back -- and the assert
        // stands alone.
        const uint32_t r = world->beginText( false, "<t>", text( "g( oops\n" ),
                                             vault::unify::ChangeEntry::REPLACE_PREDICATES );
        assertFact( "x" );
        world->endText( r, 1 );

        std::string image, why;
        UT_CHECK_MSG( render( image, why ), why );
        UT_CHECK_EQ( withoutGenerations( modulesOf( image ) + changesOf( image ) ),
            "@module 1 origin \"m.ufy\" line 1 " + bytesLines( mText, 2 )
                + " digest " + digestOf( mText ) + " imports 2\n" + mText + "@end-module\n"
            "@module 2 origin \"e.ufy\" line 1 " + bytesLines( "// nothing\n", 1 )
                + " digest " + digestOf( "// nothing\n" ) + " imported-by module 1\n"
                "// nothing\n@end-module\n"
            "@module 3 origin \"n.ufy\" line 1 " + bytesLines( nText, 1 )
                + " digest " + digestOf( nText ) + "\n" + nText + "@end-module\n"
            "@changes\n"
            "@change 1 assert keys f/1 during module 1 after 1 before module 2\n"
                "f( b );\n@end-change\n"
            "@change 2 assert keys f/1 during module 2 after 0\nf( d );\n@end-change\n"
            "@change 3 retract keys f/1 from module 1 clause 1 during module 1 after 1\n"
                "f( a );\n@end-change\n"
            "@change 4 undefine keys f/1 during module 1 after 2\n@end-change\n"
            "@change 5 assert keys f/1\nf( e );\n@end-change\n"
            "@change 6 assert keys f/1\nf( x );\n@end-change\n"
            "@end-changes\n" );

        // A text still open is a parse in progress, and is not an image.
        const uint32_t open = world->beginText( true, "o.ufy", text( "o( 1 );\n" ),
                                                vault::unify::ChangeEntry::APPEND );
        UT_CHECK( !render( image, why ) );
        UT_CHECK_EQ( why, std::string( "a text is still being parsed" ) );
        world->endText( open, 0 );
    } );

    registry.add( "a retract of a clause no recorded text appended is refused, not guessed", []() {
        vault::unify::RuntimeContext rt;
        rt.setupDone();
        vault::unify::WorldPtr world = rt.getWorld();
        vault::unify::FileDebugInfo* pInfo = new vault::unify::FileDebugInfo( "<run>" );
        world->adoptFileDebugInfo( pInfo );
        const std::string text = "g( 1 );\n";
        rt.parseExecuteSegment( text.begin(), text.end(),
                                []( boost::shared_ptr<vault::unify::Job> ) {}, pInfo );
        vault::unify::ExecutionState* pRoot = world->getRootState();
        vault::unify::Clause* pClause = pRoot->m_clauseStore.at( pRoot->m_clauseStore.size() - 1 );
        {
            // What `retract`'s special form does, in its order.
            boost::lock_guard<boost::mutex> g( world->clauseDbMutex() );
            pClause->retire( world->bumpGeneration() );
            world->catalogueRetire( pClause );
            world->changeLogRetract( pClause );
        }
        std::vector<vault::unify::ChangeEntry> log;
        uint64_t generation = 0;
        world->snapshotChangeLog( log, generation );
        std::string image, why;
        UT_CHECK( !vault::unify::renderImage( log, generation, vault::unify::ImageMeta(),
                                              image, why ) );
        UT_CHECK_MSG( why.find( "was not appended by any recorded text or assert" )
                          != std::string::npos, why );
    } );

    registry.add( "against the real race, the anchor always predicts the live trial order", []() {
        /*
         * A module's query asserts f_i( b ) on the worker while the parser
         * goes on to f_i( c ): live, b lands before or after c depending on
         * who wins. Whatever happened, the image must say so -- b anchored
         * after the text's first clause exactly when b is tried before c.
         */
        Core core;
        const int runs = 200;
        for( int i = 0; i < runs; ++i ) {
            const std::string f = "f" + std::to_string( i );
            core.module( f + "( a );\nquery { assert( " + f + "( b ) ); }\n" + f + "( c );\n",
                         f + ".ufy" );
        }
        const std::string image = core.save();
        int before = 0;
        for( int i = 0; i < runs; ++i ) {
            const std::string f = "f" + std::to_string( i );
            // The live order, from the engine.
            us::QueryOptions options;
            options.initialDemand = 10;
            const us::QueryId q = core.session.solve( f + "( $x )", options );
            core.session.waitUntilQuiet();
            (void) q;
            std::vector<std::string> live;
            {
                const std::vector<us::Solution> all = core.rec.all<us::Solution>();
                for( size_t s = all.size() >= 3 ? all.size() - 3 : 0; s < all.size(); ++s ) {
                    live.push_back( all[s].bindings.at( 0 ).second.name );
                }
            }
            const bool bFirst = live == std::vector<std::string>( { "a", "b", "c" } );
            UT_CHECK_MSG( ( bFirst || live == std::vector<std::string>( { "a", "c", "b" } ) ),
                          f << " answered " << live.size() << " solutions" );

            // The image's prediction: b before c iff anchored after clause 1
            // of f_i's own text.
            const std::string::size_type at = image.find( " assert keys " + f + "/1" );
            UT_CHECK_MSG( at != std::string::npos, f << " assert missing" );
            const std::string::size_type eol = image.find( '\n', at );
            const std::string header = image.substr( at, eol - at );
            const std::string::size_type text = image.find( " origin \"" + f + ".ufy\"" );
            // `module 3` or `change 5`: the first two words of its header.
            const std::string::size_type open = image.rfind( '@', text );
            const std::string::size_type space = image.find( ' ', image.find( ' ', open ) + 1 );
            const std::string textName = image.substr( open + 1, space - open - 1 );
            const bool predicted = header.find( " during " + textName + " after 1" )
                                   != std::string::npos;
            UT_CHECK_MSG( predicted == bFirst,
                          f << ": live " << ( bFirst ? "a b c" : "a c b" ) << ", image says `"
                            << header << "` (text is " << textName << ")" );
            before += bFirst ? 1 : 0;
        }
        std::printf( "      (b won the race %d of %d times)\n", before, runs );
    } );

    return registry.run( "unify engine: lens G4 -- the change log and save" ) == 0 ? 0 : 1;
}
