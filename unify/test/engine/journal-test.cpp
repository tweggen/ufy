/**
 * @file journal-test.cpp
 *
 * Lens gate G4, step 7: the journal (plans/todo/lens/IMAGE-FORMAT.md
 * section 8, gate G4.13). A session keeps the world, as an image, in a
 * file beside the image it came from, written as the world changes. A
 * session that ends without saving -- killed, or the power gone -- leaves
 * the journal behind, and recovering it is a `load` of what it holds.
 *
 * "Killed" is simulated the way it looks from the disk, which is the only
 * place it matters: the journal is copied as it stands at each point of a
 * session, and each copy is recovered in a fresh session and compared
 * with the world the first had at that point -- every predicate's source
 * in trial order, the answers, and the image each saves. A real SIGKILL of
 * the real binary is lens's `lens-pty-interaction`.
 */

#include <vault-unify.hpp>

#include "session-core.hpp"

#include "vault-unify-image.hpp"

#include <functional>

namespace {

struct JournalResult {
    std::vector<us::Journaling>   journaling;
    std::vector<us::JournalFound> found;
    std::vector<us::Loaded>       loaded;
    std::vector<us::Failed>       failed;
};

JournalResult journal( Core& core, const std::string& path, us::FoundJournal found )
{
    const us::RequestId req = core.session.journal( path, found );
    core.session.waitUntilQuiet();
    JournalResult r;
    r.journaling = core.rec.forRequest<us::Journaling>( req );
    r.found = core.rec.forRequest<us::JournalFound>( req );
    r.loaded = core.rec.forRequest<us::Loaded>( req );
    r.failed = core.rec.forRequest<us::Failed>( req );
    return r;
}

bool exists( const std::string& path )
{
    return bfs::exists( path );
}

bool contains( const std::string& haystack, const std::string& needle )
{
    return haystack.find( needle ) != std::string::npos;
}

/** What a user can see of a world, and the image it saves to. */
struct World {
    std::string fingerprint;
    std::string answers;
    std::string image;
};

World observe( Core& core, const std::string& savePath, bool save = true )
{
    World w;
    w.fingerprint = core.fingerprint();
    w.answers = core.answers( "colour( $c )" ) + core.answers( "size( $s )" )
              + core.answers( "shape( $s )" ) + core.answers( "lib( $l )" );
    if( save ) {
        w.image = comparable( core.save( savePath ) );
    }
    return w;
}

/** A fresh core, the journal at `path` recovered into it. */
World recovered( const std::string& path, const std::string& savePath,
                 us::Loaded* pLoaded = NULL )
{
    Core core;
    const JournalResult r = journal( core, path, us::FoundJournal::Recover );
    if( r.loaded.size() != 1 ) {
        throw std::runtime_error( "not recovered: "
                                  + ( r.failed.empty() ? std::string( "no answer" )
                                                       : r.failed[0].reason ) );
    }
    if( pLoaded ) { *pLoaded = r.loaded[0]; }
    return observe( core, savePath );
}

/** A sink that looks at the journal as each event arrives. */
class Witness : public us::EventSink {
public:
    explicit Witness( const std::string& path ) : m_path( path ) {}

    void onEvent( const us::Event& e ) override
    {
        std::lock_guard<std::mutex> g( m_mutex );
        const bool defined = std::get_if<us::Defined>( &e.body ) != NULL;
        const us::QueryStatus* status = std::get_if<us::QueryStatus>( &e.body );
        const bool ended = status && ( status->state == us::QueryStatus::State::Exhausted
                                       || status->state == us::QueryStatus::State::Failed );
        if( defined || ended ) {
            m_seen.push_back( readFile( m_path ) );
        }
    }

    std::vector<std::string> seen()
    {
        std::lock_guard<std::mutex> g( m_mutex );
        return m_seen;
    }

private:
    std::string m_path;
    std::mutex m_mutex;
    std::vector<std::string> m_seen;
};

} // namespace


int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;
    (void) q;

    registry.add( "the journal sits beside the image: world.ufyimg's is world.ufyjournal", []() {
        UT_CHECK_EQ( us::journalPathFor( "world.ufyimg" ), std::string( "world.ufyjournal" ) );
        UT_CHECK_EQ( us::journalPathFor( "/a/b.c/x.ufyimg" ), std::string( "/a/b.c/x.ufyjournal" ) );
        UT_CHECK_EQ( us::journalPathFor( "plain" ), std::string( "plain.ufyjournal" ) );
        UT_CHECK_EQ( us::journalPathFor( ".ufyimg" ), std::string( ".ufyimg.ufyjournal" ) );
        UT_CHECK_EQ( us::journalPathFor( "w.ufyimg.bak" ), std::string( "w.ufyimg.bak.ufyjournal" ) );
        UT_CHECK( Core().session.describe().journal );
    } );

    registry.add( "no journal while the world is as it started; one as soon as it changes", []() {
        Scratch scratch;
        const std::string j = scratch.path( "world.ufyjournal" );
        Core core;
        const JournalResult r = journal( core, j, us::FoundJournal::Ask );
        UT_CHECK( r.journaling.size() == 1 && r.journaling[0].path == j
                  && r.journaling[0].setAside.empty() );
        core.answers( "true" );
        UT_CHECK( !exists( j ) );

        core.transcript( "colour( red );\n" );
        UT_CHECK( exists( j ) );
        const std::string text = readFile( j );
        UT_CHECK_MSG( text.compare( 0, 14, "#!ufy-image 1\n" ) == 0, text );
        UT_CHECK_MSG( contains( text, "colour( red );" ), text );
        /* An image without its last line: that is what is appended to. */
        UT_CHECK( !contains( text, "@end-changes" ) );

        /* And it IS the world: the image a save writes, line for line. */
        const std::string image = core.save( scratch.path( "a.ufyimg" ) );
        UT_CHECK_EQ( comparable( text + vault::unify::kImageEnd ), comparable( image ) );
    } );

    registry.add( "G4.13 every point of a session, recovered, is the world at that point", []() {
        Scratch scratch;
        const std::string j = scratch.path( "world.ufyjournal" );
        writeFile( scratch.path( "lib.ufy" ), "lib( one );\nlib( two );\n" );
        writeFile( scratch.path( "more.ufy" ), "shape( round );\ncolour( teal );\n" );

        Core core;
        journal( core, j, us::FoundJournal::Ask );
        const std::vector<std::function<void()>> steps = {
            [&]() { core.module( "colour( red );\ncolour( green );\n"
                                 "import \"" + scratch.path( "lib.ufy" ) + "\";\n", "m.ufy" ); },
            /* Another module before the first change: it goes in among the
             * modules, so the journal is rewritten, not appended to. */
            [&]() { core.module( "lib( three );\n", "m2.ufy" ); },
            [&]() { core.transcript( "size( big );\n" ); },
            [&]() { core.solve( "assert( size( small ) )" ); },
            [&]() { core.transcript( "colour( blue );\n", us::OverwritePolicy::ReplacePredicates ); },
            [&]() { core.solve( "retract( size( big ) )" ); },
            [&]() { core.transcript( "size( huge );\nsize( tiny );\n" ); },
            [&]() {
                us::PredicateKey k;
                k.name = "size";
                k.arity = 1;
                core.session.undefine( k, 0 );
                core.session.waitUntilQuiet();
            },
            [&]() { core.insert( scratch.path( "more.ufy" ) ); },
            [&]() { core.solve( "assert( shape( square ) ), assert( shape( oval ) )" ); },
            [&]() { core.transcript( "broken( ;\n" ); },
            [&]() { core.solve( "retract( shape( round ) )" ); },
        };

        std::vector<World> worlds;
        std::vector<std::string> copies;
        std::string previous;
        int appended = 0;
        for( size_t i = 0; i < steps.size(); ++i ) {
            steps[i]();
            const std::string copy = scratch.path( "kill-" + std::to_string( i ) + ".ufyjournal" );
            const std::string text = readFile( j );
            if( text.empty() ) {
                std::string said;
                for( const us::Diagnostic& d : core.rec.all<us::Diagnostic>() ) {
                    said += d.message + "\n";
                }
                UT_FAIL( "no journal after step " << i << "; the session said:\n" << said );
            }
            writeFile( copy, text );
            copies.push_back( copy );
            worlds.push_back( observe( core, "", false ) );
            if( !previous.empty() && text.compare( 0, previous.size(), previous ) == 0 ) {
                ++appended;
            }
            previous = text;
        }
        /* Most of them were appends, not rewrites: that is the point of a journal. */
        UT_CHECK_MSG( appended >= 7, appended );

        for( size_t i = 0; i < copies.size(); ++i ) {
            us::Loaded loaded;
            const World w = recovered( copies[i], scratch.path( "r.ufyimg" ), &loaded );
            UT_CHECK_MSG( w.fingerprint == worlds[i].fingerprint,
                          "after step " << i << ":\n" << w.fingerprint
                          << "-- but the session had --\n" << worlds[i].fingerprint );
            UT_CHECK_MSG( w.answers == worlds[i].answers, "after step " << i );
            UT_CHECK( loaded.recovered && loaded.path.empty() && loaded.droppedBytes == 0 );
        }

        /* The last, as images: the one the killed session would have saved.
         * (Each copy recovered above was saved, which took its journal: a
         * saved world has none. So the last is copied again.) */
        writeFile( scratch.path( "last.ufyjournal" ), previous );
        const World last = observe( core, scratch.path( "live.ufyimg" ) );
        const World back = recovered( scratch.path( "last.ufyjournal" ), scratch.path( "back.ufyimg" ) );
        UT_CHECK( !exists( scratch.path( "last.ufyjournal" ) ) );
        UT_CHECK_EQ( back.image, last.image );
    } );

    registry.add( "G4.13 no event reaches the front end before the journal holds it", []() {
        Scratch scratch;
        const std::string j = scratch.path( "world.ufyjournal" );
        us::LocalSession session;
        UT_CHECK( session.start() == 0 );
        Witness witness( j );
        session.subscribe( witness );
        session.journal( j, us::FoundJournal::Ask );
        session.waitUntilQuiet();

        us::Origin o;
        o.kind = us::Origin::Kind::Transcript;
        session.define( "colour( red );\n", o, us::OverwritePolicy::Append );
        session.waitUntilQuiet();
        us::QueryOptions options;
        options.initialDemand = 100;
        session.solve( "assert( size( big ) )", options );
        session.waitUntilQuiet();
        session.solve( "retract( colour( red ) )", options );
        session.waitUntilQuiet();
        us::PredicateKey k;
        k.name = "size";
        k.arity = 1;
        session.undefine( k, 0 );
        session.waitUntilQuiet();

        const std::vector<std::string> seen = witness.seen();
        UT_CHECK_EQ( seen.size(), size_t( 4 ) );
        if( seen.size() == 4 ) {
            UT_CHECK_MSG( contains( seen[0], "colour( red );" ), seen[0] );
            UT_CHECK_MSG( contains( seen[1], "assert keys size/1" ), seen[1] );
            UT_CHECK_MSG( contains( seen[2], "retract keys colour/1" ), seen[2] );
            UT_CHECK_MSG( contains( seen[3], "undefine keys size/1" ), seen[3] );
        }
        session.close();
    } );

    registry.add( "G4.13 a journal cut short in its last write recovers to the change before", []() {
        Scratch scratch;
        const std::string j = scratch.path( "world.ufyjournal" );
        Core core;
        journal( core, j, us::FoundJournal::Ask );
        core.transcript( "colour( red );\n" );
        core.solve( "assert( size( big ) )" );
        const World before = observe( core, "", false );
        const std::string whole = readFile( j );
        core.transcript( "colour( green );\ncolour( blue );\n" );
        const std::string longer = readFile( j );
        UT_CHECK( longer.compare( 0, whole.size(), whole ) == 0 );

        /* Killed with part of the last append written: anywhere in it. */
        for( size_t keep = whole.size() + 1; keep < longer.size(); keep += 7 ) {
            const std::string cut = scratch.path( "cut.ufyjournal" );
            writeFile( cut, longer.substr( 0, keep ) );
            us::Loaded loaded;
            const World w = recovered( cut, scratch.path( "r.ufyimg" ), &loaded );
            UT_CHECK_MSG( w.fingerprint == before.fingerprint, "cut at " << keep << "\n" << w.fingerprint );
            UT_CHECK_EQ( loaded.droppedBytes, std::uint64_t( keep - whole.size() ) );
        }

        /* Damage before the end is not repaired: the recovery fails and says so. */
        std::string damaged = longer;
        damaged.replace( 0, 13, "#!ufy-image 9" );
        writeFile( scratch.path( "bad.ufyjournal" ), damaged );
        Core other;
        const JournalResult r = journal( other, scratch.path( "bad.ufyjournal" ),
                                         us::FoundJournal::Recover );
        UT_CHECK( r.loaded.empty() && r.failed.size() == 1 );
        UT_CHECK_MSG( contains( r.failed[0].reason, "cannot recover" ), r.failed[0].reason );
    } );

    registry.add( "a journal found is asked about, and untouched until the answer", []() {
        Scratch scratch;
        const std::string j = scratch.path( "world.ufyjournal" );
        {
            Core crashed;
            journal( crashed, j, us::FoundJournal::Ask );
            crashed.transcript( "colour( red );\ncolour( green );\n" );
            crashed.solve( "assert( size( big ) )" );
        }
        const std::string left = readFile( j );
        UT_CHECK( !left.empty() );

        Core core;
        const JournalResult r = journal( core, j, us::FoundJournal::Ask );
        UT_CHECK( r.journaling.empty() && r.found.size() == 1 );
        if( r.found.size() == 1 ) {
            const us::JournalFound& f = r.found[0];
            UT_CHECK_EQ( f.path, j );
            UT_CHECK_EQ( f.bytes, std::uint64_t( left.size() ) );
            UT_CHECK( f.readable && f.changes == 2 && f.droppedBytes == 0 );
            UT_CHECK_MSG( f.modified.size() == 20 && f.modified[10] == 'T', f.modified );
        }
        /* Changing the world meanwhile does not write over it. */
        core.transcript( "shape( round );\n" );
        UT_CHECK_EQ( readFile( j ), left );

        /* Declined: set aside, kept whole, and this world's journal starts there. */
        const JournalResult aside = journal( core, j, us::FoundJournal::SetAside );
        UT_CHECK( aside.journaling.size() == 1
                  && aside.journaling[0].setAside == j + ".declined" );
        UT_CHECK_EQ( readFile( j + ".declined" ), left );
        UT_CHECK_MSG( contains( readFile( j ), "shape( round );" )
                          && !contains( readFile( j ), "colour( red )" ),
                      readFile( j ) );

        /* A second one set aside replaces the first. */
        writeFile( scratch.path( "other.ufyjournal" ), "older" );
        writeFile( scratch.path( "other.ufyjournal.declined" ), "oldest" );
        journal( core, scratch.path( "other.ufyjournal" ), us::FoundJournal::SetAside );
        UT_CHECK_EQ( readFile( scratch.path( "other.ufyjournal.declined" ) ), std::string( "older" ) );
        /* ... and the journal moved with the world, the old file gone. */
        UT_CHECK( !exists( j ) );
        UT_CHECK( contains( readFile( scratch.path( "other.ufyjournal" ) ), "shape( round );" ) );
    } );

    registry.add( "a recovered world is unsaved until saved, and its journal stays until then", []() {
        Scratch scratch;
        const std::string j = scratch.path( "w.ufyjournal" );
        {
            Core crashed;
            crashed.transcript( "colour( red );\n" );
            crashed.save( scratch.path( "w.ufyimg" ), "colour( $c )" );
            journal( crashed, j, us::FoundJournal::Ask );
            crashed.transcript( "colour( green );\n" );
        }
        UT_CHECK( contains( readFile( j ), "@startup colour( $c )" ) );

        Core core;
        const JournalResult r = journal( core, j, us::FoundJournal::Recover );
        UT_CHECK( r.loaded.size() == 1 );
        if( r.loaded.size() != 1 ) { return; }
        /* The startup goal had run in the session the journal kept; it is
         * the image's still, for the next save, but it does not run again. */
        UT_CHECK_EQ( r.loaded[0].startupGoal, std::string( "colour( $c )" ) );
        UT_CHECK( r.loaded[0].startup == us::kNoQuery );
        UT_CHECK_EQ( r.loaded[0].journal, j );
        UT_CHECK_EQ( core.answers( "colour( $c )" ), std::string( "$c=red\n$c=green\n" ) );

        core.answers( "true" );
        UT_CHECK( exists( j ) );
        core.transcript( "colour( blue );\n" );
        UT_CHECK( contains( readFile( j ), "colour( blue );" ) );
        UT_CHECK( contains( readFile( j ), "colour( green );" ) );

        core.save( scratch.path( "w.ufyimg" ), "colour( $c )" );
        UT_CHECK( !exists( j ) );
        /* Its own journal, not a stranger's: nothing was set aside. */
        UT_CHECK( !exists( j + ".declined" ) );
    } );

    registry.add( "a recovered world keeps its journal when asked to journal there again", []() {
        Scratch scratch;
        const std::string j = scratch.path( "w.ufyjournal" );
        {
            Core crashed;
            journal( crashed, j, us::FoundJournal::Ask );
            crashed.transcript( "colour( green );\n" );
        }
        const std::string left = readFile( j );
        Core core;
        UT_CHECK( journal( core, j, us::FoundJournal::Recover ).loaded.size() == 1 );
        /* As lens's `image.recover` would: the session's own journal is
         * not one found, and the world in it is saved nowhere else. */
        const JournalResult again = journal( core, j, us::FoundJournal::Ask );
        UT_CHECK( again.journaling.size() == 1 && again.found.empty() );
        UT_CHECK_EQ( readFile( j ), left );
        UT_CHECK( !exists( j + ".declined" ) );
    } );

    registry.add( "a world loaded after a long session is journaled from its first change", []() {
        Scratch scratch;
        {
            Core small;
            small.transcript( "shape( round );\n" );
            small.save( scratch.path( "small.ufyimg" ) );
        }
        Core core;
        journal( core, scratch.path( "world.ufyjournal" ), us::FoundJournal::Ask );
        for( int i = 0; i < 40; ++i ) {
            core.transcript( "n( " + std::to_string( i ) + " );\n" );
        }
        core.save( scratch.path( "big.ufyimg" ) );
        UT_CHECK( core.load( scratch.path( "small.ufyimg" ) ).ok );
        /* Its generations start afresh, far below the old world's. */
        core.transcript( "shape( square );\n" );
        UT_CHECK_MSG( contains( readFile( scratch.path( "small.ufyjournal" ) ), "shape( square );" ),
                      "the change after the load was not journaled" );
    } );

    registry.add( "a whole image recovers as a journal, nothing left out", []() {
        Scratch scratch;
        Core core;
        core.transcript( "colour( red );\n" );
        const std::string image = core.save( scratch.path( "a.ufyimg" ) );
        writeFile( scratch.path( "a.ufyjournal" ), image );
        us::Loaded loaded;
        const World w = recovered( scratch.path( "a.ufyjournal" ), scratch.path( "r.ufyimg" ), &loaded );
        UT_CHECK_EQ( loaded.droppedBytes, std::uint64_t( 0 ) );
        UT_CHECK_EQ( w.answers, std::string( "$c=red\n" ) );
    } );

    registry.add( "save and load move the journal to the image's; a stranger's is set aside", []() {
        Scratch scratch;
        const std::string w = scratch.path( "world.ufyjournal" );
        Core core;
        journal( core, w, us::FoundJournal::Ask );
        core.transcript( "colour( red );\n" );
        UT_CHECK( exists( w ) );

        const us::RequestId req = core.session.save( scratch.path( "a.ufyimg" ), us::SaveOptions() );
        core.session.waitUntilQuiet();
        const std::vector<us::Saved> saved = core.rec.forRequest<us::Saved>( req );
        UT_CHECK( saved.size() == 1 && saved[0].journal == scratch.path( "a.ufyjournal" )
                  && saved[0].journalSetAside.empty() );
        UT_CHECK( !exists( w ) );
        UT_CHECK( !exists( scratch.path( "a.ufyjournal" ) ) );
        core.transcript( "colour( green );\n" );
        UT_CHECK( exists( scratch.path( "a.ufyjournal" ) ) );

        /* A load replaces the world: its journal goes, the image's is next. */
        {
            Core other;
            other.transcript( "shape( round );\n" );
            other.save( scratch.path( "b.ufyimg" ) );
        }
        const LoadResult loaded = core.load( scratch.path( "b.ufyimg" ) );
        UT_CHECK( loaded.ok && loaded.loaded.journal == scratch.path( "b.ufyjournal" ) );
        UT_CHECK( !exists( scratch.path( "a.ufyjournal" ) ) );
        UT_CHECK( !exists( scratch.path( "b.ufyjournal" ) ) );

        /* Saving onto an image whose journal some other session left. */
        writeFile( scratch.path( "c.ufyjournal" ), "a session that crashed" );
        core.transcript( "shape( square );\n" );
        const us::RequestId req2 = core.session.save( scratch.path( "c.ufyimg" ), us::SaveOptions() );
        core.session.waitUntilQuiet();
        const std::vector<us::Saved> saved2 = core.rec.forRequest<us::Saved>( req2 );
        UT_CHECK( saved2.size() == 1
                  && saved2[0].journalSetAside == scratch.path( "c.ufyjournal.declined" ) );
        UT_CHECK_EQ( readFile( scratch.path( "c.ufyjournal.declined" ) ),
                     std::string( "a session that crashed" ) );
        UT_CHECK( !exists( scratch.path( "b.ufyjournal" ) ) );

        /* And loading one whose journal some other session left. */
        writeFile( scratch.path( "b.ufyjournal" ), "another" );
        const LoadResult again = core.load( scratch.path( "b.ufyimg" ) );
        UT_CHECK( again.ok && again.loaded.journalSetAside == scratch.path( "b.ufyjournal.declined" ) );
        UT_CHECK( !exists( scratch.path( "b.ufyjournal" ) ) );
    } );

    registry.add( "a world changed while it was saved has a journal at once", []() {
        Scratch scratch;
        Core core;
        journal( core, scratch.path( "world.ufyjournal" ), us::FoundJournal::Ask );
        core.transcript( "colour( red );\n" );
        /* A save queued behind a query that asserts: the image is the world
         * before or after the assert, and if before, the journal has it. */
        us::QueryOptions options;
        options.initialDemand = 10;
        core.session.solve( "assert( colour( late ) )", options );
        core.session.save( scratch.path( "a.ufyimg" ), us::SaveOptions() );
        core.session.waitUntilQuiet();
        const std::string image = readFile( scratch.path( "a.ufyimg" ) );
        const std::string j = scratch.path( "a.ufyjournal" );
        if( contains( image, "colour( late )" ) ) {
            UT_CHECK( !exists( j ) );
        } else {
            UT_CHECK( contains( readFile( j ), "colour( late )" ) );
        }
        const World w = recovered( exists( j ) ? j : scratch.path( "a.ufyimg" ), scratch.path( "r.ufyimg" ) );
        UT_CHECK_EQ( w.answers, observe( core, "", false ).answers );
    } );

    registry.add( "an empty path stops the journal and leaves the file", []() {
        Scratch scratch;
        const std::string j = scratch.path( "world.ufyjournal" );
        Core core;
        journal( core, j, us::FoundJournal::Ask );
        core.transcript( "colour( red );\n" );
        const std::string text = readFile( j );
        const JournalResult r = journal( core, "", us::FoundJournal::Ask );
        UT_CHECK( r.journaling.size() == 1 && r.journaling[0].path.empty() );
        core.transcript( "colour( green );\n" );
        UT_CHECK_EQ( readFile( j ), text );
        UT_CHECK( !exists( scratch.path( "x.ufyjournal" ) ) );
        core.save( scratch.path( "x.ufyimg" ) );
        UT_CHECK( !exists( scratch.path( "x.ufyjournal" ) ) );
        UT_CHECK_EQ( readFile( j ), text );
    } );

    registry.add( "recovering where there is no journal fails and changes nothing", []() {
        Scratch scratch;
        Core core;
        core.transcript( "colour( red );\n" );
        const JournalResult r = journal( core, scratch.path( "none.ufyjournal" ),
                                         us::FoundJournal::Recover );
        UT_CHECK( r.loaded.empty() && r.failed.size() == 1 );
        UT_CHECK_EQ( core.answers( "colour( $c )" ), std::string( "$c=red\n" ) );
    } );

    registry.add( "a startup goal set and never saved is in the journal, and is a change", []() {
        Scratch scratch;
        const std::string image = scratch.path( "a.ufyimg" );
        const std::string j = scratch.path( "a.ufyjournal" );
        const auto startup = []( Core& core, const std::string& goal ) {
            const us::RequestId req = core.session.startup( goal );
            core.session.waitUntilQuiet();
            const std::vector<us::StartupSet> set = core.rec.forRequest<us::StartupSet>( req );
            UT_CHECK( set.size() == 1 && set[0].goal == goal );
        };
        {
            Core core;
            journal( core, j, us::FoundJournal::Ask );
            core.transcript( "colour( red );\n" );
            core.save( image, "first" );
            UT_CHECK( !exists( j ) );
            startup( core, "second" );
            UT_CHECK( contains( readFile( j ), "@startup second" ) );
            startup( core, "first" );       // the image's again: nothing to keep
            UT_CHECK( !exists( j ) );
            startup( core, "third" );
            core.transcript( "colour( green );\n" );
            UT_CHECK( contains( readFile( j ), "@startup third" ) );
            startup( core, "fourth" );      // after a change, written whole again
            bfs::copy_file( j, scratch.path( "kept.ufyjournal" ) );
        }
        us::Loaded loaded;
        recovered( scratch.path( "kept.ufyjournal" ), scratch.path( "r.ufyimg" ), &loaded );
        UT_CHECK_EQ( loaded.startupGoal, std::string( "fourth" ) );
    } );

    return registry.run( "unify engine: the journal and its recovery (lens G4.13)" ) == 0 ? 0 : 1;
}
