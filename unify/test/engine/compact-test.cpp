/**
 * @file compact-test.cpp
 *
 * Lens gate G4.14: `save --compact` (plans/todo/lens/IMAGE-FORMAT.md
 * section 3). The change log folded into the module text: each module
 * keeps its text, its imports and its comments, less the clauses the world
 * no longer has and plus the ones it gained, each where trial order puts
 * it; what no module ever defined goes in a `define` after the modules.
 *
 * The gate's claim is behaviour: `save` and `save --compact` of the same
 * world load to worlds answering the golden query set identically. Here
 * the golden query set is every predicate the world has, asked with all
 * its arguments open, its answers in order -- which is trial order made
 * visible -- and, for mediaplayer.ufy, G4.1's own. The rest pins what the
 * compacted text looks like, since readability is the point of it: where
 * a folded clause lands, what a deletion takes with it, and that a
 * compacted image is a fixed point of loading and saving.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>
#include <vault-unify-session-value.hpp>

#include "vault-unify-clause-standard.hpp"
#include "vault-unify-image.hpp"
#include "vault-unify-local-session.hpp"

#include <boost/filesystem.hpp>

#include <random>
#include <set>
#include <string>
#include <vector>

#include "../session/test-harness.hpp"

#include "session-core.hpp"

namespace {

using namespace unify_test;
namespace us = vault::unify::session;
namespace bfs = boost::filesystem;

struct CompactResult {
    us::Saved   saved;
    std::string text;
};

CompactResult compact( Core& core, const std::string& path )
{
    us::SaveOptions options;
    options.compact = true;
    const us::RequestId req = core.session.save( path, options );
    core.session.waitUntilQuiet();
    const std::vector<us::Failed> failed = core.rec.forRequest<us::Failed>( req );
    if( !failed.empty() ) {
        throw std::runtime_error( "save --compact failed: " + failed[0].reason );
    }
    CompactResult r;
    r.saved = core.rec.forRequest<us::Saved>( req ).at( 0 );
    r.text = readFile( path );
    return r;
}

/**
 * The golden query set: every predicate the world has, asked with every
 * argument open, and its answers in order. Desugarings are not listed.
 */
std::string golden( Core& core )
{
    us::ListingFilter filter;
    filter.limit = 100000;
    const us::RequestId req = core.session.listing( filter );
    core.session.waitUntilQuiet();
    std::vector<us::CatalogueEntry> entries;
    for( const us::Listing& l : core.rec.forRequest<us::Listing>( req ) ) {
        entries.insert( entries.end(), l.entries.begin(), l.entries.end() );
    }
    // One entry for each place a predicate is defined; asked once.
    std::set<std::pair<std::string, int> > keys;
    for( const us::CatalogueEntry& e : entries ) {
        if( e.clauseCount > 0 && e.key.arity > 0 ) {
            keys.insert( std::make_pair( e.key.name, (int) e.key.arity ) );
        }
    }
    std::string out;
    for( const auto& key : keys ) {
        std::string goal = key.first + "(";
        for( int i = 0; i < key.second; ++i ) {
            goal += std::string( i ? ", " : " " ) + "$v" + std::to_string( i );
        }
        goal += " )";
        out += goal + "\n" + core.answers( goal );
    }
    return out;
}

/** The text of the image from `@module 1` (or `@changes`) on. */
std::string bodyOf( const std::string& image )
{
    std::string::size_type at = image.find( "\n@module " );
    if( at == std::string::npos ) {
        at = image.find( "\n@changes" );
    }
    return at == std::string::npos ? image : image.substr( at + 1 );
}

std::string digestOf( const std::string& body )
{
    return "\"sha256:" + vault::unify::sha256Hex( body ) + "\"";
}

bool has( const std::string& text, const std::string& what )
{
    return text.find( what ) != std::string::npos;
}

/**
 * A world changed in every way the log records: a module with an import,
 * then appends, asserts, retracts, a redefinition, an undefine, a new
 * predicate typed and one asserted, a module's Redefine, and a file a
 * define imported. The files are in `sources`.
 */
void everyWay( Core& a, const Scratch& sources )
{
    writeFile( sources.path( "lib.ufy" ), "tone( low );\ntone( high );\n" );
    writeFile( sources.path( "extra.ufy" ), "extra( 1 );\ncolour( black );\n" );
    a.module( "// The colours.\n"
              "colour( red );\n"
              "colour( green ); colour( blue );\n"
              "import \"lib.ufy\";\n"
              "size( big );\n"
              "/* sizes end */\n"
              "warm( $c ) { colour( $c ); }\n"
              "gone( 1 );\n", sources.path( "m.ufy" ) );
    a.transcript( "colour( pink );\n" );
    a.solve( "assert( colour( grey ) )" );
    a.solve( "retract( colour( green ) )" );
    a.transcript( "size( small ); size( tiny );\n", us::OverwritePolicy::ReplacePredicates );
    a.solve( "retract( tone( low ) )" );
    a.solve( "assert( tone( mid ) )" );
    a.session.undefine( us::PredicateKey{ "gone", 1, 0 }, 0 );
    a.session.waitUntilQuiet();
    a.transcript( "fresh( 1 );\n" );
    a.solve( "assert( counter( 3 ) )" );
    a.module( "shade( dark );\n", sources.path( "m.ufy" ), us::OverwritePolicy::ReplacePredicates );
    a.transcript( "import " + q( sources.path( "extra.ufy" ) ) + ";\n" );
}

} // namespace


int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    registry.add( "G4.14 a world changed every way: save and save --compact load to worlds answering alike", []() {
        Scratch scratch;
        Scratch sources;
        Core a;
        everyWay( a, sources );
        const std::string live = golden( a );
        UT_CHECK_MSG( has( live, "colour( $v0 )\n$v0=red\n$v0=blue\n$v0=pink\n"
                                 "$v0=grey\n$v0=black\n" ), live );

        a.save( scratch.path( "plain.ufyimg" ) );
        const CompactResult c = compact( a, scratch.path( "compact.ufyimg" ) );
        UT_CHECK( c.saved.compacted );
        UT_CHECK_EQ( c.saved.modules, 3u );    // m.ufy, lib.ufy, extra.ufy
        UT_CHECK_EQ( c.saved.changes, 2u );    // what <session> and m.ufy's Redefine defined
        UT_CHECK_EQ( c.saved.bytes, (std::uint64_t) c.text.size() );
        UT_CHECK_MSG( !has( c.text, " assert keys " ) && !has( c.text, " retract keys " )
                          && !has( c.text, " undefine keys " ), c.text );

        // Neither image needs the files.
        bfs::remove_all( sources.dir );
        Core b;
        b.mustLoad( scratch.path( "plain.ufyimg" ) );
        Core d;
        const LoadResult r = d.load( scratch.path( "compact.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK_MSG( r.diagnostics.empty(),
                      r.diagnostics.size() << " diagnostics, the first: "
                      << ( r.diagnostics.empty() ? "" : r.diagnostics[0].message ) );
        UT_CHECK_EQ( golden( b ), live );
        UT_CHECK_EQ( golden( d ), live );
        // A rule still reads what the folded predicate holds.
        UT_CHECK_EQ( d.answers( "warm( $c )" ), a.answers( "warm( $c )" ) );
    } );

    registry.add( "the compacted text: comments, imports and layout stay; a folded clause lands where trial order puts it", []() {
        Scratch scratch;
        Scratch sources;
        Core a;
        everyWay( a, sources );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        const std::string m =
            "// The colours.\n"
            "colour( red );\n"
            "colour( blue );\n"                // green retracted, its space with it
            "colour( pink );\n"                // after the last of the module's own
            "colour( grey );\n"
            "colour( black );\n"               // moved here from extra.ufy
            "import \"lib.ufy\";\n"
            "size( small );\n"                 // the redefinition, where size( big ) was
            "size( tiny );\n"
            "/* sizes end */\n"
            "warm( $c ) { colour( $c ); }\n";  // gone( 1 ) undefined, and its line
        const std::string lib = "tone( high );\ntone( mid );\n";
        const std::string extra = "extra( 1 );\n";
        const std::string session = "fresh( 1 );\ncounter( 3 );\n";
        const std::string shade = "shade( dark );\n";
        const std::string expected =
            "@module 1 origin " + q( sources.path( "m.ufy" ) ) + " line 1 bytes "
            + std::to_string( m.size() ) + " lines 11 digest " + digestOf( m )
            + " imports 2\n" + m + "@end-module\n"
            "@module 2 origin " + q( sources.path( "lib.ufy" ) ) + " line 1 bytes "
            + std::to_string( lib.size() ) + " lines 2 digest " + digestOf( lib )
            + " imported-by module 1\n" + lib + "@end-module\n"
            // A define imported it; the define is folded away, so it stands alone.
            "@module 3 origin " + q( sources.path( "extra.ufy" ) ) + " line 1 bytes "
            + std::to_string( extra.size() ) + " lines 1 digest " + digestOf( extra )
            + "\n" + extra + "@end-module\n"
            "\n@changes\n"
            "@change 1 gen " + std::to_string( c.saved.generation )
            + " define origin \"<session>\" kind transcript policy replace-predicates line 1 bytes "
            + std::to_string( session.size() ) + " lines 2\n" + session + "@end-change\n"
            "@change 2 gen " + std::to_string( c.saved.generation ) + " define origin "
            + q( sources.path( "m.ufy" ) ) + " kind module policy replace-predicates line 1 bytes "
            + std::to_string( shade.size() ) + " lines 1\n" + shade + "@end-change\n"
            "@end-changes\n";
        UT_CHECK_EQ( bodyOf( c.text ), expected );
        UT_CHECK_MSG( has( c.text, "@meta generation " + std::to_string( c.saved.generation ) + "\n" ),
                      c.text );
    } );

    registry.add( "a compacted image is a fixed point: loaded, then saved or compacted, it comes back", []() {
        Scratch scratch;
        Scratch sources;
        Core a;
        everyWay( a, sources );
        a.save( scratch.path( "startup.ufyimg" ), "colour( $c )" );   // the startup goal kept
        us::SaveOptions options;
        options.compact = true;
        options.startupGoal = "colour( $c )";
        a.session.save( scratch.path( "c.ufyimg" ), options );
        a.session.waitUntilQuiet();
        const std::string compacted = readFile( scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( has( compacted, "@startup colour( $c )\n" ), compacted );

        Core b;
        b.mustLoad( scratch.path( "c.ufyimg" ) );
        UT_CHECK_EQ( comparable( b.save( scratch.path( "again.ufyimg" ), "colour( $c )" ) ),
                     comparable( compacted ) );
        us::SaveOptions again = options;
        b.session.save( scratch.path( "twice.ufyimg" ), again );
        b.session.waitUntilQuiet();
        UT_CHECK_EQ( comparable( readFile( scratch.path( "twice.ufyimg" ) ) ),
                     comparable( compacted ) );
    } );

    registry.add( "a world no change touched compacts to the image save writes", []() {
        Scratch scratch;
        Scratch sources;
        writeFile( sources.path( "lib.ufy" ), "// lib\ntone( low );\n" );
        Core a;
        a.module( "\n\nimport \"lib.ufy\";\nimport \"./lib.ufy\";\n"
                  "/* a */ colour( red ); colour( blue );\n"
                  "each( $l ) { foreach( $x in $l ) { colour( $x ); } }\n",
                  sources.path( "m.ufy" ) );
        a.module( "size( big );\n", sources.path( "n.ufy" ) );
        a.module( "bad( 1 );\nbroken( ;\nlost( 1 );\n", sources.path( "bad.ufy" ) );
        const std::string plain = a.save( scratch.path( "p.ufyimg" ) );
        UT_CHECK_MSG( has( plain, " errors 1" ) && has( plain, " alias " ), plain );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        UT_CHECK( c.saved.compacted );
        UT_CHECK_EQ( comparable( c.text ), comparable( plain ) );
        UT_CHECK_EQ( c.saved.modules, 4u );
        UT_CHECK_EQ( c.saved.changes, 0u );
    } );

    registry.add( "a clause written where its line goes on ends the line: a line comment swallows nothing", []() {
        Scratch scratch;
        Core a;
        a.module( "a( 1 ); b( 1 );\nc( 1 ); d( 1 );\n", "m.ufy" );
        a.transcript( "a( 2 ); // two\n" );                                       // folded after a( 1 )
        a.transcript( "c( 2 ); // two\n", us::OverwritePolicy::ReplacePredicates );  // in place of c( 1 )
        const std::string live = golden( a );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( has( c.text, "\na( 1 );\na( 2 ); // two\n b( 1 );\nc( 2 ); // two\n d( 1 );\n" ),
                      c.text );
        Core b;
        b.mustLoad( scratch.path( "c.ufyimg" ) );
        UT_CHECK_EQ( golden( b ), live );
        UT_CHECK_MSG( has( live, "b( $v0 )\n$v0=1\n" )
                          && has( live, "d( $v0 )\n$v0=1\n" ), live );
    } );

    registry.add( "what a deletion takes: its line when it had it, its separator when it did not", []() {
        Scratch scratch;
        Core a;
        a.module( "x( 1 ); x( 2 ); x( 3 );\n"
                  "    y( 1 ); y( 2 );\n"
                  "z( 1 );\n"
                  "\n"
                  "  /* about w */\n"
                  "  w( 1 );   \n"
                  "keep( 1 );\n", "m.ufy" );
        a.solve( "retract( x( 2 ) )" );   // between two on its line
        a.solve( "retract( x( 3 ) )" );   // last on its line
        a.solve( "retract( y( 1 ) )" );   // first on its line, indented
        a.solve( "retract( z( 1 ) )" );   // alone on its line
        a.solve( "retract( w( 1 ) )" );   // its comment with it
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( has( c.text, " lines 4 digest" ), c.text );
        UT_CHECK_MSG( has( c.text, "\nx( 1 );\n    y( 2 );\n\nkeep( 1 );\n@end-module\n" ), c.text );
    } );

    registry.add( "a comment in front of a deleted clause stays while its definition does", []() {
        Scratch scratch;
        Core a;
        a.module( "// Sizes.\nsize( big );\nsize( huge );\nsize( small );\n"
                  "// Shapes.\nshape( round );\n"
                  "/* Ends. */ end( 1 );\nkeep( 1 );\n", "m.ufy" );
        a.solve( "retract( size( big ) )" );     // size( small ) is still there
        a.solve( "retract( size( huge ) )" );
        a.solve( "retract( shape( round ) )" );  // the last of its definition
        a.solve( "retract( end( 1 ) )" );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( has( c.text, "\n// Sizes.\nsize( small );\nkeep( 1 );\n@end-module\n" ), c.text );

        Core b;
        b.module( "/* More. */ more( a ); more( b );\n// Most.\nmost( a );\nmost( b );\n", "m.ufy" );
        b.solve( "retract( more( a ) )" );
        b.solve( "retract( most( a ) )" );
        const CompactResult d = compact( b, scratch.path( "d.ufyimg" ) );
        UT_CHECK_MSG( has( d.text, "\n/* More. */ more( b );\n// Most.\nmost( b );\n@end-module\n" ),
                      d.text );
    } );

    registry.add( "a comment goes with the last of its definition; a redefinition goes where it began", []() {
        Scratch scratch;
        Core a;
        a.module( "// Sizes.\nsize( 1 );\nsize( 2 );\nkeep( 1 );\n"
                  "colour( red );\nshape( x );\ncolour( blue );\n", "m.ufy" );
        a.solve( "retract( size( 1 ) )" );
        a.solve( "retract( size( 2 ) )" );
        a.transcript( "colour( green );\n", us::OverwritePolicy::ReplacePredicates );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( has( c.text, "\nkeep( 1 );\ncolour( green );\nshape( x );\n@end-module\n" )
                          && !has( c.text, "Sizes" ), c.text );
    } );

    registry.add( "a module emptied stays while it imports; one a define imported goes when emptied", []() {
        Scratch scratch;
        Scratch sources;
        writeFile( sources.path( "lib.ufy" ), "deep( 1 );\n" );
        writeFile( sources.path( "other.ufy" ), "other( 1 );\n" );
        Core a;
        a.module( "import \"lib.ufy\";\nhub( 1 );\n", sources.path( "hub.ufy" ) );
        a.transcript( "import " + q( sources.path( "other.ufy" ) ) + ";\n" );
        a.solve( "retract( hub( 1 ) )" );
        a.solve( "retract( other( 1 ) )" );
        const std::string live = golden( a );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        const std::string hub = "import \"lib.ufy\";\n";
        const std::string lib = "deep( 1 );\n";
        UT_CHECK_EQ( bodyOf( c.text ),
                     "@module 1 origin " + q( sources.path( "hub.ufy" ) ) + " line 1 bytes "
                     + std::to_string( hub.size() ) + " lines 1 digest " + digestOf( hub )
                     + " imports 2\n" + hub + "@end-module\n"
                     "@module 2 origin " + q( sources.path( "lib.ufy" ) ) + " line 1 bytes "
                     + std::to_string( lib.size() ) + " lines 1 digest " + digestOf( lib )
                     + " imported-by module 1\n" + lib + "@end-module\n"
                     "\n@changes\n@end-changes\n" );
        bfs::remove_all( sources.dir );
        Core b;
        b.mustLoad( scratch.path( "c.ufyimg" ) );
        UT_CHECK_EQ( golden( b ), live );
    } );

    registry.add( "a text with CRLF line ends: a deleted clause takes its line, return and all", []() {
        Scratch scratch;
        Core a;
        a.module( "a( 1 );\r\nb( 1 );\r\nc( 1 );\r\n", "m.ufy" );
        a.solve( "retract( b( 1 ) )" );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( has( c.text, "\na( 1 );\r\nc( 1 );\r\n@end-module\n" ), c.text );
    } );

    registry.add( "a module left with nothing is left out; one imported stays; the numbers follow", []() {
        Scratch scratch;
        Scratch sources;
        writeFile( sources.path( "lib.ufy" ), "deep( 1 );\n" );
        Core a;
        a.module( "gone( 1 );\n", sources.path( "one.ufy" ) );
        a.module( "import \"lib.ufy\";\nmain( 1 );\n", sources.path( "m.ufy" ) );
        a.solve( "retract( gone( 1 ) )" );
        a.solve( "retract( deep( 1 ) )" );
        const std::string live = golden( a );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        const std::string m = "import \"lib.ufy\";\nmain( 1 );\n";
        UT_CHECK_EQ( bodyOf( c.text ),
                     "@module 1 origin " + q( sources.path( "m.ufy" ) ) + " line 1 bytes "
                     + std::to_string( m.size() ) + " lines 2 digest " + digestOf( m )
                     + " imports 2\n" + m + "@end-module\n"
                     "@module 2 origin " + q( sources.path( "lib.ufy" ) )
                     + " line 1 bytes 0 lines 0 digest " + digestOf( "" )
                     + " imported-by module 1\n@end-module\n"
                     "\n@changes\n@end-changes\n" );
        UT_CHECK_EQ( c.saved.modules, 2u );
        bfs::remove_all( sources.dir );
        Core b;
        const LoadResult r = b.load( scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK( r.diagnostics.empty() );
        UT_CHECK_EQ( golden( b ), live );
        UT_CHECK_EQ( b.answers( "main( $m )" ), std::string( "$m=1\n" ) );
    } );

    registry.add( "a clause before the first a module kept goes in front of it; a module a define imported stands alone", []() {
        Scratch scratch;
        Scratch sources;
        writeFile( sources.path( "lib.ufy" ), "p( 2 );\np( 3 );\n" );
        Core a;
        a.transcript( "p( 1 );\n" );
        a.transcript( "import " + q( sources.path( "lib.ufy" ) ) + ";\n" );
        a.solve( "assert( p( 4 ) )" );
        const std::string live = golden( a );
        UT_CHECK_MSG( has( live, "$v0=1\n$v0=2\n$v0=3\n$v0=4\n" ), live );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        const std::string lib = "p( 1 );\np( 2 );\np( 3 );\np( 4 );\n";
        UT_CHECK_EQ( bodyOf( c.text ),
                     "@module 1 origin " + q( sources.path( "lib.ufy" ) ) + " line 1 bytes "
                     + std::to_string( lib.size() ) + " lines 4 digest " + digestOf( lib )
                     + "\n" + lib + "@end-module\n\n@changes\n@end-changes\n" );
        Core b;
        b.mustLoad( scratch.path( "c.ufyimg" ) );
        UT_CHECK_EQ( golden( b ), live );
    } );

    registry.add( "G4.14 mediaplayer.ufy: what its own queries did is folded in, and G4.1's queries answer alike", []() {
        Scratch scratch;
        Core a;
        a.module( readFile( UNIFY_MEDIAPLAYER ), "mediaplayer.ufy" );
        const std::string plain = a.save( scratch.path( "p.ufyimg" ) );
        UT_CHECK_MSG( has( plain, " retract keys " ) && has( plain, " assert keys " ),
                      "mediaplayer's queries change its world" );
        const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
        UT_CHECK( c.saved.compacted );
        UT_CHECK_MSG( !has( c.text, "\n@change " ), c.text );
        UT_CHECK( c.text.size() < plain.size() );

        Core b;
        b.mustLoad( scratch.path( "p.ufyimg" ) );
        Core d;
        const LoadResult r = d.load( scratch.path( "c.ufyimg" ) );
        UT_CHECK_MSG( r.ok, r.failure );
        UT_CHECK( r.diagnostics.empty() );
        const char* goals[] = {
            "zone( $z, $m )", "playback( $z, $s )", "default_zone( $d )",
            "event_step( $i, $z, $a )",
        };
        for( const char* goal : goals ) {
            const std::string live = a.answers( goal );
            UT_CHECK_MSG( !live.empty(), goal );
            UT_CHECK_EQ( b.answers( goal ), live );
            UT_CHECK_EQ( d.answers( goal ), live );
        }
        UT_CHECK_EQ( golden( d ), golden( b ) );
    } );

    registry.add( "G4.14 as a property: 60 random sessions, save and save --compact answer alike", []() {
        /*
         * Each session two module texts, then a run of 14 steps drawn from everything a session
         * can do to a predicate: a module text, a typed one, either policy,
         * an assert, a retract, an undefine -- over few names and values,
         * so that steps collide. After each session the live world, the
         * plain image's and the compacted one's answer the golden set alike.
         */
        std::mt19937 rng( 20261201 );
        const char* names[] = { "p", "q", "r" };
        auto pick = [&]( int n ) { return (int) ( rng() % (unsigned) n ); };
        int compactedSessions = 0, editedSessions = 0;
        for( int session = 0; session < 60; ++session ) {
            Scratch scratch;
            Core a;
            std::string steps;
            // The modules the world starts from, so that what the steps do
            // lands in module text: a fact of each name, some twice, two to
            // a line now and then, a comment now and then.
            for( int file = 0; file < 2; ++file ) {
                std::string text;
                for( int i = 0; i < 6; ++i ) {
                    if( pick( 4 ) == 0 ) {
                        text += "// note " + std::to_string( i ) + "\n";
                    }
                    text += std::string( names[ pick( 3 ) ] ) + "( " + std::to_string( pick( 4 ) ) + " );";
                    text += pick( 3 ) == 0 ? " " : "\n";
                }
                a.module( text + "\n", "m" + std::to_string( file ) + ".ufy" );
            }
            for( int step = 0; step < 14; ++step ) {
                const std::string name = names[ pick( 3 ) ];
                const std::string fact = name + "( " + std::to_string( pick( 4 ) ) + " );";
                const int kind = pick( 7 );
                const us::OverwritePolicy policy = pick( 2 ) ? us::OverwritePolicy::Append
                                                             : us::OverwritePolicy::ReplacePredicates;
                if( kind == 0 ) {
                    a.module( "// " + name + "\n" + fact + " " + names[ pick( 3 ) ] + "( 9 );\n",
                              "m" + std::to_string( pick( 2 ) ) + ".ufy", policy );
                } else if( kind == 1 ) {
                    a.transcript( fact + "\n", policy );
                } else if( kind == 2 || kind == 3 ) {
                    a.solve( "assert( " + fact.substr( 0, fact.size() - 1 ) + " )" );
                } else if( kind == 4 || kind == 5 ) {
                    a.solve( "retract( " + fact.substr( 0, fact.size() - 1 ) + " )" );
                } else {
                    a.session.undefine( us::PredicateKey{ name, 1, 0 }, 0 );
                    a.session.waitUntilQuiet();
                }
                steps += std::to_string( kind ) + fact + " ";
            }
            const std::string live = golden( a );
            a.save( scratch.path( "p.ufyimg" ) );
            const CompactResult c = compact( a, scratch.path( "c.ufyimg" ) );
            compactedSessions += c.saved.compacted ? 1 : 0;
            editedSessions += comparable( c.text ) != comparable( a.save( scratch.path( "q.ufyimg" ) ) )
                              && has( c.text, "@module 1 " ) ? 1 : 0;
            UT_CHECK_MSG( !has( c.text, " assert keys " ) && !has( c.text, " retract keys " ),
                          "session " << session << ": " << steps << "\n" << c.text );
            Core b;
            b.mustLoad( scratch.path( "p.ufyimg" ) );
            Core d;
            d.mustLoad( scratch.path( "c.ufyimg" ) );
            UT_CHECK_EQ( comparable( d.save( scratch.path( "again.ufyimg" ) ) ), comparable( c.text ) );
            UT_CHECK_MSG( golden( b ) == live && golden( d ) == live,
                          "session " << session << ": " << steps << "\nlive:\n" << live
                          << "compacted:\n" << golden( d ) << c.text );
        }
        UT_CHECK_EQ( compactedSessions, 60 );
        UT_CHECK_MSG( editedSessions >= 50, editedSessions );
    } );

    registry.add( "a change made at an import, either side of it, is folded to the same trial order", []() {
        /*
         * At the World, by hand, as unify-engine-image-load does it: an
         * assert between an `import` and the next clause, before the import
         * is read in one run and after it in the other. The compacted image
         * has no anchor to say which; the text says it instead.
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
            const uint32_t m = world->beginText( true, "m.ufy",
                text( "f( a );\nimport \"y.ufy\";\nf( d );\n" ), vault::unify::ChangeEntry::APPEND );
            parse( "f( a );\n", "m.ufy" );
            if( beforeImport ) { assertF( "b" ); }
            const uint32_t y = world->beginText( true, "y.ufy", text( "f( c );\n" ),
                                                 vault::unify::ChangeEntry::APPEND, "/abs/y.ufy" );
            parse( "f( c );\n", "y.ufy" );
            world->endText( y, 0 );
            if( !beforeImport ) { assertF( "b" ); }
            parse( "f( d );\n", "m.ufy" );
            world->endText( m, 0 );

            std::vector<vault::unify::ChangeEntry> log;
            std::vector<vault::unify::SnapshotClause> clauses;
            uint64_t generation = 0;
            world->snapshotChangeLog( log, generation, clauses );
            std::string image, why;
            UT_CHECK_MSG( vault::unify::renderCompactImage( log, generation, clauses,
                              vault::unify::ImageMeta(), "<session>", image, why ), why );
            UT_CHECK_MSG( has( image, beforeImport ? "\nf( a );\nf( b );\nf( c );\nimport"
                                                   : "\nf( a );\nf( c );\nf( b );\nimport" ),
                          image );

            vault::unify::Image parsed;
            UT_CHECK_MSG( vault::unify::readImage( image, parsed, why ), why );
            vault::unify::RuntimeContext rt2;
            rt2.setupDone();
            vault::unify::ReplayReport report;
            UT_CHECK_MSG( vault::unify::replayImage( rt2, parsed, report, why ), why );
            UT_CHECK( report.warnings.empty() );
            std::vector<vault::unify::ChangeEntry> log2;
            std::vector<vault::unify::SnapshotClause> clauses2;
            rt2.getWorld()->snapshotChangeLog( log2, generation, clauses2 );
            std::string order, order2;
            for( const auto& c : clauses ) {
                if( c.live ) { order += c.pClause->toString() + " "; }
            }
            for( const auto& c : clauses2 ) {
                if( c.live ) { order2 += c.pClause->toString() + " "; }
            }
            UT_CHECK_EQ( order2, order );
        }
    } );

    registry.add( "a module whose clauses are not in its text is not compacted: the caller is told why", []() {
        /*
         * No session makes one: a text logged is the text parsed. Driven
         * at the World, the log says one text and the parser was given
         * another, which is what a clause's text that cannot be found
         * looks like to compaction.
         */
        vault::unify::RuntimeContext rt;
        rt.setupDone();
        vault::unify::WorldPtr world = rt.getWorld();
        const std::string said = "f( a );\nf( b );\n";
        const std::string parsed = "f( a );\nf( x );\n";
        const uint32_t m = world->beginText( true, "m.ufy",
            boost::shared_ptr<const std::string>( new std::string( said ) ),
            vault::unify::ChangeEntry::APPEND );
        vault::unify::FileDebugInfo* pInfo = new vault::unify::FileDebugInfo( "m.ufy" );
        world->adoptFileDebugInfo( pInfo );
        rt.parseExecuteSegment( parsed.begin(), parsed.end(),
                                []( boost::shared_ptr<vault::unify::Job> ) {}, pInfo );
        world->endText( m, 0 );

        std::vector<vault::unify::ChangeEntry> log;
        std::vector<vault::unify::SnapshotClause> clauses;
        uint64_t generation = 0;
        world->snapshotChangeLog( log, generation, clauses );
        std::string image, why;
        UT_CHECK( !vault::unify::renderCompactImage( log, generation, clauses,
                      vault::unify::ImageMeta(), "<session>", image, why ) );
        UT_CHECK_EQ( why, std::string( "the text of f( x ). is not where module 1, \"m.ufy\", has it" ) );

        // What renderImage() refuses, compaction refuses the same way.
        vault::unify::ImageMeta twoLines;
        twoLines.startupGoal = "a\nb";
        UT_CHECK( !vault::unify::renderCompactImage( log, generation, clauses, twoLines,
                                                     "<session>", image, why ) );
        UT_CHECK_EQ( why, std::string( "the startup goal must be one line" ) );
    } );

    registry.add( "save without --compact is as it was: Saved says it did not compact", []() {
        Scratch scratch;
        Core a;
        a.transcript( "colour( red );\n" );
        a.solve( "assert( colour( blue ) )" );
        const us::RequestId req = a.session.save( scratch.path( "p.ufyimg" ), us::SaveOptions() );
        a.session.waitUntilQuiet();
        const us::Saved saved = a.rec.forRequest<us::Saved>( req ).at( 0 );
        UT_CHECK( !saved.compacted );
        UT_CHECK_EQ( saved.changes, 2u );
        UT_CHECK( has( readFile( scratch.path( "p.ufyimg" ) ), " assert keys colour/1\n" ) );
    } );

    return registry.run( "unify-engine-compact" );
}
