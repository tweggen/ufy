/**
 * @file history-test.cpp
 *
 * The session's `history`: the files the world was built from, each with
 * whether the disk still agrees, and the newest changes -- what lens's Image
 * panel shows (plans/todo/lens/UI.md sections 3 and 8).
 */

#include <vault-unify.hpp>

#include "session-core.hpp"

namespace {

typedef us::ModuleFile::State State;
typedef us::Change::Kind Kind;

us::History history( Core& core, std::uint32_t limit = 200, std::uint32_t offset = 0 )
{
    us::HistoryFilter filter;
    filter.limit = limit;
    filter.offset = offset;
    const us::RequestId req = core.session.history( filter );
    core.session.waitUntilQuiet();
    const std::vector<us::History> answers = core.rec.forRequest<us::History>( req );
    UT_CHECK_EQ( answers.size(), std::size_t( 1 ) );
    return answers.at( 0 );
}

/** `name=same name=differs ...`, by file name, in the order given. */
std::string files( const us::History& h )
{
    std::string out;
    for( const us::ModuleFile& f : h.files ) {
        out += ( out.empty() ? "" : " " ) + bfs::path( f.file ).filename().string() + "="
             + ( f.state == State::Same ? "same" : f.state == State::Differs ? "differs" : "missing" );
    }
    return out;
}

/** One change as a line, without the numbers that are the engine's. */
std::string line( const us::Change& c )
{
    std::ostringstream o;
    switch( c.kind ) {
    case Kind::Text:
        o << ( c.origin.kind == us::Origin::Kind::Module
                   ? bfs::path( c.origin.file ).filename().string() + ":" + std::to_string( c.origin.line )
                   : std::string( "typed" ) )
          << ( c.policy == us::OverwritePolicy::ReplacePredicates ? " replace " : " append " )
          << c.clauses << " " << c.text;
        break;
    case Kind::Assert:   o << "assert " << us::toDisplayString( c.fact ); break;
    case Kind::Retract:  o << "retract " << us::toDisplayString( c.fact ); break;
    case Kind::Undefine: o << "undefine " << c.clauses; break;
    }
    if( c.kind != Kind::Text ) { o << " " << c.key.name << "/" << c.key.arity; }
    return o.str();
}

} // namespace

int main()
{
    vault::unify::setDebugTraceEnabled( false );
    Registry registry;

    registry.add( "a file is the same until it is edited, and missing once it is gone", []() {
        Scratch scratch;
        const std::string a = scratch.path( "a.ufy" );
        writeFile( a, "colour( red );\n" );
        Core core;
        UT_CHECK_EQ( files( history( core ) ), std::string() );
        UT_CHECK( core.insert( a ).defined );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=same" ) );
        writeFile( a, "colour( tan );\n" );   // as long as before
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=differs" ) );
        writeFile( a, "colour( red );\ncolour( blue );\n" );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=differs" ) );
        core.insert( a );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=same" ) );
        bfs::remove( a );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=missing" ) );
        bfs::create_directories( a );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=missing" ) );
    } );

    registry.add( "an imported file is one of them, each on its own", []() {
        Scratch scratch;
        writeFile( scratch.path( "lib.ufy" ), "lib( 1 );\n" );
        writeFile( scratch.path( "main.ufy" ), "import \"lib.ufy\";\nuses( $x ) { lib( $x ); }\n" );
        Core core;
        UT_CHECK( core.insert( scratch.path( "main.ufy" ) ).defined );
        UT_CHECK_EQ( files( history( core ) ), std::string( "main.ufy=same lib.ufy=same" ) );
        writeFile( scratch.path( "lib.ufy" ), "lib( 2 );\n" );
        UT_CHECK_EQ( files( history( core ) ), std::string( "main.ufy=same lib.ufy=differs" ) );
    } );

    registry.add( "one predicate put back under its file's name is not the file", []() {
        Scratch scratch;
        const std::string a = scratch.path( "a.ufy" );
        writeFile( a, "colour( red );\nsize( 1 );\n" );
        Core core;
        core.insert( a );
        core.transcript( "colour( blue );\n", us::OverwritePolicy::ReplacePredicates );
        core.module( "colour( red );\n", a, us::OverwritePolicy::ReplacePredicates, 1 );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=same" ) );
        writeFile( a, "colour( red );\nsize( 2 );\n" );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=differs" ) );
    } );

    registry.add( "a loaded image's files are compared with the text it carries", []() {
        Scratch scratch;
        const std::string a = scratch.path( "a.ufy" );
        writeFile( a, "colour( red );\n" );
        {
            Core core;
            core.insert( a );
            core.save( scratch.path( "w.ufyimg" ) );
        }
        Core core;
        core.mustLoad( scratch.path( "w.ufyimg" ) );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=same" ) );
        writeFile( a, "colour( green );\n" );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=differs" ) );
        core.insert( a );
        core.save( scratch.path( "w.ufyimg" ) );
        core.mustLoad( scratch.path( "w.ufyimg" ) );
        UT_CHECK_EQ( files( history( core ) ), std::string( "a.ufy=same" ) );
    } );

    registry.add( "the changes, newest first, each saying what it did", []() {
        Scratch scratch;
        const std::string a = scratch.path( "a.ufy" );
        writeFile( a, "// Colours.\n\ncolour( red );\ncolour( blue );\n" );
        Core core;
        core.insert( a );
        core.transcript( "size( 1 );\n" );
        core.solve( "assert( seen( 7 ) )" );
        core.solve( "retract( seen( 7 ) )" );
        us::PredicateKey key;
        key.name = "colour";
        key.arity = 1;
        core.session.undefine( key, us::kNoModule );
        core.session.waitUntilQuiet();

        const us::History h = history( core );
        std::string all;
        for( const us::Change& c : h.changes ) { all += line( c ) + "\n"; }
        UT_CHECK_EQ( all, std::string( "undefine 2 colour/1\n"
                                       "retract seen( 7 ) seen/1\n"
                                       "assert seen( 7 ) seen/1\n"
                                       "typed append 1 size( 1 );\n"
                                       "a.ufy:1 replace 2 colour( red );\n" ) );
        UT_CHECK_EQ( h.total, std::uint32_t( 5 ) );
        for( std::size_t i = 0; i < h.changes.size(); ++i ) {
            UT_CHECK_EQ( h.changes[i].id, std::uint32_t( 5 - i ) );
        }
    } );

    registry.add( "a part of them, and none past the end", []() {
        Core core;
        for( int i = 0; i < 5; ++i ) {
            core.transcript( "n( " + std::to_string( i ) + " );\n" );
        }
        const us::History h = history( core, 2, 1 );
        UT_CHECK_EQ( h.changes.size(), std::size_t( 2 ) );
        UT_CHECK_EQ( h.changes[0].text, std::string( "n( 3 );" ) );
        UT_CHECK_EQ( h.changes[1].text, std::string( "n( 2 );" ) );
        UT_CHECK_EQ( h.total, std::uint32_t( 5 ) );
        UT_CHECK_EQ( history( core, 2, 9 ).changes.size(), std::size_t( 0 ) );
        UT_CHECK_EQ( history( core, 0, 0 ).total, std::uint32_t( 5 ) );
    } );

    registry.add( "a long line and a big fact are cut, and between characters", []() {
        Core core;
        std::string wide;
        for( int i = 0; i < 150; ++i ) { wide += "\xc3\xa4"; }
        core.transcript( "w( \"" + wide + "\" );\n" );
        core.solve( "assert( big( \"" + std::string( 5000, 'x' ) + "\" ) )" );
        const us::History h = history( core );
        UT_CHECK( us::hasTruncation( h.changes[0].fact ) );
        const std::string& text = h.changes[1].text;
        UT_CHECK( text.size() <= 200 && text.size() > 190 );
        UT_CHECK_MSG( ( text.size() - 4 ) % 2 == 0, "cut inside a character: " << text );
    } );

    return registry.run( "the session's history" ) == 0 ? 0 : 1;
}
