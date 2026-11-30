/**
 * @file insert-test.cpp
 *
 * Lens gate G4, step 5: `insert`, on engine item E12's staged parse
 * (plans/todo/lens/IMAGE-FORMAT.md section 5). An insert is all or
 * nothing. The file, and every file it imports, is parsed into a staging
 * area; nothing reaches the world unless all of it parsed cleanly, held no
 * query, and (under Fail) defines nothing that exists, and then all of it
 * does at one generation.
 *
 * "Nothing" is checked as strictly as a session lets a user look: the
 * image the world saves to -- its change log and its generation -- byte for
 * byte, the catalogue with every entry's generation, and the import
 * once-registry, through an import that must read the file again.
 * "All at once" is a property against real concurrent queries.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>

#include "session-core.hpp"

#include <cstdio>
#include <set>
#include <thread>

#include "vault-unify-clause-standard.hpp"

namespace {

/** The catalogue as `listing` gives it, generations and modules included. */
std::string catalogue( Core& core )
{
    us::ListingFilter filter;
    filter.limit = 100000;
    filter.includeSynthesized = true;
    const us::RequestId req = core.session.listing( filter );
    core.session.waitUntilQuiet();
    std::string out;
    for( const us::Listing& l : core.rec.forRequest<us::Listing>( req ) ) {
        for( const us::CatalogueEntry& e : l.entries ) {
            out += e.key.name + "/" + std::to_string( e.key.arity )
                 + " module " + std::to_string( e.key.module )
                 + " clauses " + std::to_string( e.clauseCount )
                 + " gen " + std::to_string( e.generation ) + "\n";
        }
    }
    return out;
}

/** An image without the clock's line; the generation stays in. */
std::string withoutClock( std::string image )
{
    const std::string::size_type at = image.find( "@meta created " );
    if( at != std::string::npos ) {
        image.erase( at, image.find( '\n', at ) + 1 - at );
    }
    return image;
}

std::string keys( const std::vector<us::PredicateKey>& ks )
{
    std::string out;
    for( const us::PredicateKey& k : ks ) {
        out += ( out.empty() ? "" : " " ) + k.name + "/" + std::to_string( k.arity );
    }
    return out;
}

} // namespace


int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    registry.add( "G4.6 ReplacePredicates replaces exactly the predicates the file defines", []() {
        Scratch scratch;
        Core core;
        core.module( "route( a, 1 );\nroute( b, 2 );\nroute( c, 3 );\nroute( a );\nhop( x );\n",
                     "net.ufy" );
        core.transcript( "hop( y );\n" );
        const std::string file = scratch.path( "new-routes.ufy" );
        writeFile( file, "route( z, 9 );\nroute( y, 8 );\nfresh( 1 );\n" );

        const InsertResult r = core.insert( file );
        UT_CHECK( r.defined );
        UT_CHECK_EQ( r.result.errorCount, 0u );
        UT_CHECK( r.diagnostics.empty() );
        UT_CHECK_EQ( keys( r.result.replaced ), std::string( "route/2" ) );
        UT_CHECK_EQ( r.result.replacedClauses.size(), (size_t) 1 );
        UT_CHECK_EQ( r.result.replacedClauses[0], 2u );
        UT_CHECK_EQ( keys( r.result.added ), std::string( "fresh/1" ) );
        UT_CHECK( r.worldChanged );

        UT_CHECK_EQ( core.answers( "route( $a, $b )" ), std::string( "$a=z $b=9\n$a=y $b=8\n" ) );
        UT_CHECK_EQ( core.answers( "route( $a )" ), std::string( "$a=a\n" ) );
        UT_CHECK_EQ( core.answers( "hop( $h )" ), std::string( "$h=x\n$h=y\n" ) );
        UT_CHECK_EQ( core.answers( "fresh( $f )" ), std::string( "$f=1\n" ) );

        // And what is defined after it goes into the world, not into a
        // staging the insert left begun.
        core.transcript( "after( 1 );\n" );
        UT_CHECK_EQ( core.answers( "after( $a )" ), std::string( "$a=1\n" ) );

        // Append adds, and replaces nothing.
        const std::string more = scratch.path( "more.ufy" );
        writeFile( more, "hop( z );\n" );
        const InsertResult a = core.insert( more, us::OverwritePolicy::Append );
        UT_CHECK_EQ( keys( a.result.added ), std::string( "hop/1" ) );
        UT_CHECK( a.result.replaced.empty() );
        UT_CHECK_EQ( core.answers( "hop( $h )" ), std::string( "$h=x\n$h=y\n$h=z\n" ) );
    } );

    registry.add( "an insert happens at one generation: every clause it adds and every one it replaces", []() {
        Scratch scratch;
        Core core;
        core.module( "a( 1 );\nb( 1 );\nc( 1 );\n", "abc.ufy" );
        const std::string file = scratch.path( "ab.ufy" );
        writeFile( file, "a( 2 );\nb( 2 );\nd( 2 );\n" );
        const InsertResult r = core.insert( file );
        UT_CHECK_EQ( keys( r.result.replaced ), std::string( "a/1 b/1" ) );
        std::set<us::Gen> generations;
        const std::string listing = catalogue( core );
        for( const char* key : { "a/1", "b/1", "d/1" } ) {
            const std::string::size_type at = listing.find( std::string( key ) + " module " );
            UT_CHECK_MSG( at != std::string::npos, listing );
            const std::string::size_type gen = listing.find( " gen ", at ) + 5;
            generations.insert( std::stoull( listing.substr( gen, listing.find( '\n', gen ) - gen ) ) );
        }
        UT_CHECK_MSG( generations.size() == 1 && *generations.begin() == r.generation, listing );

        // And the world goes on from there, never back.
        core.transcript( "e( 1 );\n" );
        UT_CHECK( core.rec.all<us::WorldChanged>().back().generation > r.generation );
    } );

    registry.add( "a staging is its thread's and its world's: nothing else is staged, and nothing staged is seen", []() {
        /*
         * At the World, by hand, for what no session can arrange: another
         * thread appending, and reading debug info, while a staging is
         * begun; and a second world parsed into on the staging thread.
         */
        vault::unify::RuntimeContext rt;
        rt.setupDone();
        vault::unify::WorldPtr world = rt.getWorld();
        vault::unify::RuntimeContext other;
        other.setupDone();
        const size_t storeBefore = world->clauseStoreSize();
        const size_t otherBefore = other.getWorld()->clauseStoreSize();

        vault::unify::Staging staging( world.get() );
        world->beginStaging( staging );
        const std::string text = "staged( 1 );\n";
        rt.parseExecuteSegment( text.begin(), text.end(), []( boost::shared_ptr<vault::unify::Job> ) {} );
        other.parseExecuteSegment( text.begin(), text.end(), []( boost::shared_ptr<vault::unify::Job> ) {} );

        // Debug info: the staging thread reads its own; another reads none.
        const vault::unify::AbstractTerm* pKey = staging.events.at( 0 ).pClause->leftHandTerm();
        vault::unify::TermDebugInfo* pInfo = new vault::unify::TermDebugInfo( pKey, NULL, 7 );
        world->setTermDebugInfo( pKey, pInfo );
        UT_CHECK( world->getTermDebugInfo( pKey ) == pInfo );
        vault::unify::TermDebugInfo* pSeenElsewhere = pInfo;
        std::thread reader( [&]() {
            pSeenElsewhere = world->getTermDebugInfo( pKey );
            // An append on another thread is not staged.
            vault::unify::ClauseOrigin o;
            o.kind = vault::unify::ClauseOrigin::ASSERTED;
            world->getRootState()->appendClause( world,
                new vault::unify::StandardClause(
                    new vault::unify::ConsTerm( "live", new vault::unify::ConsTerm( "x" ) ), NULL ),
                o );
        } );
        reader.join();
        world->endStaging();
        UT_CHECK( pSeenElsewhere == NULL );
        UT_CHECK_EQ( world->clauseStoreSize(), storeBefore + 1 );
        UT_CHECK_EQ( other.getWorld()->clauseStoreSize(), otherBefore + 1 );
        UT_CHECK_EQ( staging.events.size(), (size_t) 1 );

        std::set<std::pair<std::string, int> > replaced, conflicts;
        UT_CHECK( world->commitStaging( staging, false, false, replaced, conflicts ) );
        UT_CHECK_EQ( world->clauseStoreSize(), storeBefore + 2 );
        UT_CHECK( world->getTermDebugInfo( pKey ) == pInfo );
    } );

    registry.add( "G4.7 a file that does not parse inserts nothing: the world is as it was, bit for bit", []() {
        Scratch scratch;
        Core core;
        core.module( "keep( 1 );\n", "k.ufy" );
        core.transcript( "t( 1 );\n" );
        core.solve( "assert( a( 1 ) )" );
        const std::string lib = scratch.path( "lib.ufy" );
        writeFile( lib, "lib( 1 );\n" );
        writeFile( scratch.path( "broken-lib.ufy" ), "blib( 1 );\nblib( oops\n" );

        const std::string imageBefore = withoutClock( core.save( scratch.path( "before.ufyimg" ) ) );
        const std::string catalogueBefore = catalogue( core );

        struct { const char* name; const char* text; int line; } cases[] = {
            // an error after good clauses, an import and a replacement of keep/1
            { "bad.ufy", "keep( 2 );\nimport \"lib.ufy\";\nnew( 1 );\nbroken( oops\nlate( 1 );\n", 4 },
            // the error is in a file it imports
            { "imports-bad.ufy", "keep( 3 );\nimport \"broken-lib.ufy\";\nmore( 1 );\n", 2 },
            // a desugaring before the error
            { "loop.ufy", "w( $x ) { foreach ( $i : [ 1, 2 ] ) { $x = $i; } }\nw( oops\n", 2 },
        };
        for( const auto& c : cases ) {
            const std::string file = scratch.path( c.name );
            writeFile( file, c.text );
            const InsertResult r = core.insert( file );
            UT_CHECK_MSG( r.defined && r.result.errorCount > 0, c.name );
            UT_CHECK( r.result.added.empty() && r.result.replaced.empty() );
            UT_CHECK_MSG( !r.worldChanged, c.name );
            UT_CHECK_MSG( !r.diagnostics.empty(), c.name );
            UT_CHECK_MSG( r.diagnostics[0].line > 0, c.name );

            UT_CHECK_EQ( catalogue( core ), catalogueBefore );
            UT_CHECK_EQ( withoutClock( core.save( scratch.path( "after.ufyimg" ) ) ), imageBefore );
        }
        UT_CHECK_EQ( core.answers( "keep( $k )" ), std::string( "$k=1\n" ) );

        // The once-registry is untouched too: the failed inserts imported
        // lib.ufy, and an import of it now reads it.
        core.transcript( "import " + q( lib ) + ";\n" );
        UT_CHECK_EQ( core.answers( "lib( $l )" ), std::string( "$l=1\n" ) );
    } );

    registry.add( "G4.8 a file holding a query is refused: nothing inserted, nothing run", []() {
        Scratch scratch;
        Core core;
        core.module( "p( 0 );\n", "p.ufy" );
        const std::string imageBefore = withoutClock( core.save( scratch.path( "before.ufyimg" ) ) );

        const std::string file = scratch.path( "q.ufy" );
        writeFile( file, "p( 1 );\nquery { assert( ran( yes ) ); }\np( 2 );\n" );
        const InsertResult r = core.insert( file );
        UT_CHECK_EQ( r.result.errorCount, 1u );
        UT_CHECK( r.result.added.empty() && r.result.replaced.empty() );
        UT_CHECK_EQ( r.diagnostics.size(), (size_t) 1 );
        UT_CHECK_EQ( r.diagnostics[0].file, file );
        UT_CHECK_EQ( r.diagnostics[0].line, 2u );
        UT_CHECK_EQ( r.diagnostics[0].sourceLine, std::string( "query { assert( ran( yes ) ); }" ) );
        UT_CHECK_MSG( r.diagnostics[0].message.find( "`define` runs" ) != std::string::npos,
                      r.diagnostics[0].message );
        UT_CHECK( core.solve( "ran( $x )" ).empty() );
        UT_CHECK_EQ( core.answers( "p( $x )" ), std::string( "$x=0\n" ) );

        // The query may be in a file it imports.
        const std::string outer = scratch.path( "outer.ufy" );
        writeFile( outer, "o( 1 );\nimport \"q.ufy\";\n" );
        const InsertResult ri = core.insert( outer );
        UT_CHECK_EQ( ri.result.errorCount, 1u );
        UT_CHECK_EQ( ri.diagnostics.size(), (size_t) 1 );
        UT_CHECK_EQ( ri.diagnostics[0].file, file );
        UT_CHECK( core.solve( "o( $x )" ).empty() );
        UT_CHECK( core.solve( "ran( $x )" ).empty() );
        UT_CHECK_EQ( withoutClock( core.save( scratch.path( "after.ufyimg" ) ) ), imageBefore );
    } );

    registry.add( "Fail inserts nothing if a predicate the file defines exists, and all of it if none does", []() {
        Scratch scratch;
        Core core;
        core.module( "exists( 1 );\n", "e.ufy" );
        const std::string clash = scratch.path( "clash.ufy" );
        writeFile( clash, "exists( 2 );\nnew( 1 );\n" );
        const InsertResult r = core.insert( clash, us::OverwritePolicy::Fail );
        UT_CHECK_EQ( r.result.errorCount, 1u );
        UT_CHECK_EQ( r.diagnostics.size(), (size_t) 1 );
        UT_CHECK_EQ( r.diagnostics[0].message,
                     std::string( "exists/1 is already defined, and the Fail policy inserts nothing then" ) );
        UT_CHECK_EQ( r.diagnostics[0].file, clash );
        UT_CHECK( !r.worldChanged );
        UT_CHECK( core.solve( "new( $x )" ).empty() );
        UT_CHECK_EQ( core.answers( "exists( $x )" ), std::string( "$x=1\n" ) );

        // A predicate every clause of which is gone does not exist.
        core.module( "gone( 1 );\n", "g.ufy" );
        core.session.undefine( us::PredicateKey{ "gone", 1, 0 }, 0 );
        core.session.waitUntilQuiet();
        const std::string clean = scratch.path( "clean.ufy" );
        writeFile( clean, "other( 1 );\nnew( 1 );\ngone( 2 );\n" );
        const InsertResult ok = core.insert( clean, us::OverwritePolicy::Fail );
        UT_CHECK_EQ( ok.result.errorCount, 0u );
        UT_CHECK_EQ( keys( ok.result.added ), std::string( "gone/1 new/1 other/1" ) );
        UT_CHECK_EQ( core.answers( "new( $x )" ), std::string( "$x=1\n" ) );
    } );

    registry.add( "an insert is atomic: a query running meanwhile sees the old predicate or the new, never both or neither", []() {
        /*
         * The session thread inserts while the worker answers queries; each
         * findall is one snapshot of r/1. Replacing r( 1..5 ) by r( a..c )
         * and back again, each snapshot must be one of the two whole
         * definitions. The appended clauses and the retirements share one
         * generation, published last; a commit that stamped them one by one
         * would show a query the new clauses beside the old, or neither.
         */
        Scratch scratch;
        Core core;
        core.module( "r( 1 );\nr( 2 );\nr( 3 );\nr( 4 );\nr( 5 );\n", "r.ufy" );
        const std::string letters = scratch.path( "letters.ufy" );
        const std::string digits = scratch.path( "digits.ufy" );
        writeFile( letters, "r( a );\nr( b );\nr( c );\n" );
        writeFile( digits, "r( 1 );\nr( 2 );\nr( 3 );\nr( 4 );\nr( 5 );\n" );
        std::string goal;
        for( int i = 0; i < 40; ++i ) {
            goal += ( i ? "; " : "" ) + std::string( "$s" ) + std::to_string( i )
                  + " = findall( $x" + std::to_string( i ) + ", r( $x" + std::to_string( i ) + " ) )";
        }
        // `$s=[ ... ] $x=$x`: the $s binding is the snapshot.
        auto snapshotOf = []( const std::string& row ) { return row.substr( 0, row.find( " $x=" ) ); };
        const std::string digitsSeen = snapshotOf( core.solve( "$s = findall( $x, r( $x ) )" ).at( 0 ) );
        us::QueryOptions options;
        options.initialDemand = 10;
        std::vector<us::QueryId> queries;
        for( int round = 0; round < 150; ++round ) {
            queries.push_back( core.session.solve( goal, options ) );
            core.session.insert( round % 2 ? digits : letters, us::OverwritePolicy::ReplacePredicates );
            queries.push_back( core.session.solve( goal, options ) );
        }
        core.session.waitUntilQuiet();
        core.session.insert( letters, us::OverwritePolicy::ReplacePredicates );
        core.session.waitUntilQuiet();
        const std::string lettersSeen = snapshotOf( core.solve( "$s = findall( $x, r( $x ) )" ).at( 0 ) );
        UT_CHECK_MSG( digitsSeen != lettersSeen, digitsSeen );

        std::set<std::string> seen;
        size_t snapshots = 0;
        for( us::QueryId qid : queries ) {
            for( const us::Event& e : core.rec.forQuery( qid ) ) {
                const us::Solution* s = std::get_if<us::Solution>( &e.body );
                if( !s ) { continue; }
                for( const auto& b : s->bindings ) {
                    if( b.first.compare( 0, 2, "$s" ) != 0 ) { continue; }
                    ++snapshots;
                    const std::string value = "$s=" + us::toDisplayString( b.second );
                    seen.insert( value );
                    UT_CHECK_MSG( value == digitsSeen || value == lettersSeen,
                                  "a query saw " << value );
                }
            }
        }
        UT_CHECK_EQ( snapshots, queries.size() * 40 );
        UT_CHECK_EQ( seen.size(), (size_t) 2 );
        std::printf( "      (%zu snapshots over %zu queries)\n", snapshots, queries.size() );
    } );

    registry.add( "an insert's imports are its own, read once, and an image replays the insert", []() {
        Scratch scratch;
        const std::string lib = scratch.path( "lib.ufy" );
        writeFile( lib, "tone( low );\n" );
        const std::string main = scratch.path( "main.ufy" );
        writeFile( main, "import \"lib.ufy\";\nimport \"./lib.ufy\";\nm( 1 );\n" );
        Core a;
        a.module( "m( 0 );\n", "m0.ufy" );
        const InsertResult r = a.insert( main );
        UT_CHECK_EQ( r.result.errorCount, 0u );
        UT_CHECK_EQ( keys( r.result.replaced ), std::string( "m/1" ) );
        UT_CHECK_EQ( a.answers( "m( $x )" ), std::string( "$x=1\n" ) );
        UT_CHECK_EQ( a.answers( "tone( $t )" ), std::string( "$t=low\n" ) );

        // Its claim on the once-registry was committed with it.
        a.transcript( "import " + q( lib ) + ";\n" );
        UT_CHECK_EQ( a.answers( "tone( $t )" ), std::string( "$t=low\n" ) );

        // And the world's claims stand during a staged parse: a second file
        // importing lib.ufy does not read it again.
        const std::string second = scratch.path( "second.ufy" );
        writeFile( second, "import \"lib.ufy\";\ns( 1 );\n" );
        UT_CHECK_EQ( a.insert( second, us::OverwritePolicy::Append ).result.errorCount, 0u );
        UT_CHECK_EQ( a.answers( "tone( $t )" ), std::string( "$t=low\n" ) );

        const std::string image = a.save( scratch.path( "a.ufyimg" ) );
        UT_CHECK_MSG( image.find( "define origin " + q( main ) + " kind module policy replace-predicates" )
                          != std::string::npos, image );
        UT_CHECK_MSG( image.find( "imported-by change 1 alias " + q( ( scratch.dir / "./lib.ufy" ).string() ) )
                          != std::string::npos, image );

        Core b;
        b.mustLoad( scratch.path( "a.ufyimg" ) );
        UT_CHECK_EQ( b.fingerprint(), a.fingerprint() );
        UT_CHECK_EQ( comparable( b.save( scratch.path( "b.ufyimg" ) ) ), comparable( image ) );
    } );

    registry.add( "an insert of a file that cannot be opened fails, and changes nothing", []() {
        Scratch scratch;
        Core core;
        core.module( "keep( 1 );\n", "k.ufy" );
        const std::string before = catalogue( core );
        const InsertResult r = core.insert( scratch.path( "absent.ufy" ) );
        UT_CHECK( !r.defined );
        UT_CHECK_MSG( r.failure.find( "cannot be opened" ) != std::string::npos, r.failure );
        UT_CHECK_EQ( catalogue( core ), before );
    } );

    return registry.run( "unify engine: lens G4 -- insert (E12)" ) == 0 ? 0 : 1;
}
