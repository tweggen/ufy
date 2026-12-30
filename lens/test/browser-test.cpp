/**
 * @file browser-test.cpp
 *
 * Gate G3 -- the browser -- asserted on the model: the Catalogue panel, the
 * Source panel's definition view, and the refresh that keeps the first one
 * current.
 *
 * Like inspect-test.cpp this builds session events by hand. A catalogue of
 * five thousand keys (G3.5) or one with every provenance kind in it (G3.1)
 * is a list of structs here and a long, slow program anywhere else.
 * `lens-session` repeats the essential cases against the real engine.
 */

#include "../../unify/test/session/test-harness.hpp"

#include "../src/model/layouts.hpp"
#include "../src/model/model.hpp"
#include "../src/model/view.hpp"

#include <algorithm>
#include <chrono>
#include <sstream>

namespace {

using namespace unify_test;
using namespace lens;

Model makeModel( const char* layout = "browse", int w = 120, int h = 40 )
{
    Model model;
    model.setGeometry( w, h );
    installDefaults( model );
    applyStockLayout( model, layout );
    model.rebuildHelp();
    return model;
}

std::vector<CommandRequest> typeKeys( Model& model, const char* keys )
{
    std::vector<CommandRequest> all;
    KeySeq seq;
    if ( !parseKeySeq( keys, seq ) ) {
        UT_FAIL( "the test itself has a bad key sequence: '" << keys << "'" );
    }
    for ( const Key& key : seq ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = key;
        const std::vector<CommandRequest> some = fold( model, event );
        all.insert( all.end(), some.begin(), some.end() );
    }
    return all;
}

std::vector<CommandRequest> typeText( Model& model, const std::string& text )
{
    std::vector<CommandRequest> all;
    for ( char c : text ) {
        Event event;
        event.kind = Event::Kind::Key;
        event.key = Key::character( (char32_t) (unsigned char) c );
        const std::vector<CommandRequest> some = fold( model, event );
        all.insert( all.end(), some.begin(), some.end() );
    }
    return all;
}

std::size_t countKind( const std::vector<CommandRequest>& requests,
                       const std::string& kind )
{
    return (std::size_t) std::count_if(
        requests.begin(), requests.end(),
        [&]( const CommandRequest& r ) { return r.kind == kind; } );
}

void focusPanel( Model& model, PanelKind kind )
{
    for ( int i = 0; i < 24; ++i ) {
        const Buffer* focused = model.focusedBuffer();
        if ( focused && focused->kind == kind ) {
            return;
        }
        typeKeys( model, "C-x o" );
    }
    UT_FAIL( "could not focus the panel" );
}

us::CatalogueEntry entry( const char* name, std::uint32_t arity,
                          us::Origin::Kind kind, std::uint32_t clauses,
                          const char* file = "" )
{
    us::CatalogueEntry e;
    e.key.name = name;
    e.key.arity = arity;
    e.key.module = kind == us::Origin::Kind::Module ? 3 : 1;
    e.origin.kind = kind;
    e.origin.module = e.key.module;
    e.origin.file = file;
    e.clauseCount = clauses;
    return e;
}

void deliverListing( Model& model, std::vector<us::CatalogueEntry> entries,
                     bool more = false )
{
    us::Listing listing;
    listing.entries = std::move( entries );
    listing.more = more;
    us::Event event;
    event.body = listing;
    model.foldSession( event );
}

/** A world with every provenance kind in it, the way a session sees one. */
std::vector<us::CatalogueEntry> mixedWorld()
{
    return {
        entry( "print", 1, us::Origin::Kind::Builtin, 1 ),
        entry( "findall", 3, us::Origin::Kind::Builtin, 1 ),
        entry( "colour", 1, us::Origin::Kind::Transcript, 2 ),
        entry( "warm", 1, us::Origin::Kind::Transcript, 1 ),
        /* A user predicate with a reserved-looking name: provenance decides
         * where it goes, never the name (G3.1's "never by name prefix"). */
        entry( "__cache", 2, us::Origin::Kind::Transcript, 1 ),
        entry( "__fe__1", 2, us::Origin::Kind::Synthesized, 1 ),
        entry( "play", 2, us::Origin::Kind::Module, 4, "lib/mediaplayer.ufy" ),
    };
}

/** The visible rows' labels, for a failure message and for find(). */
std::vector<std::string> labels( const Model& model )
{
    std::vector<std::string> out;
    for ( const CatalogueRow& row : model.catalogueRows() ) {
        out.push_back( row.label );
    }
    return out;
}

int rowLabelled( const Model& model, const std::string& label )
{
    const std::vector<std::string> all = labels( model );
    for ( std::size_t i = 0; i < all.size(); ++i ) {
        if ( all[i] == label ) {
            return (int) i;
        }
    }
    return -1;
}

std::string dumpRows( const Model& model )
{
    std::ostringstream os;
    for ( const CatalogueRow& row : model.catalogueRows() ) {
        os << "\n          | " << ( row.kind == CatalogueRow::Kind::Group ? "G " : "  " )
           << row.label << " (" << row.count << ")";
    }
    return os.str();
}

void cursorTo( Model& model, const std::string& label )
{
    focusPanel( model, PanelKind::Catalogue );
    const int want = rowLabelled( model, label );
    UT_CHECK_MSG( want >= 0, "no catalogue row '" << label << "'" << dumpRows( model ) );
    for ( int i = 0; i < 200 && model.catalogue().selected < want; ++i ) {
        typeKeys( model, "Down" );
    }
    for ( int i = 0; i < 200 && model.catalogue().selected > want; ++i ) {
        typeKeys( model, "Up" );
    }
    UT_CHECK_EQ( model.catalogue().selected, want );
}

/** Select `name/arity` and deliver its source, as a session would. */
void showDefinition( Model& model, const char* name, std::uint32_t arity,
                     const char* text )
{
    SourceDefinition& d = model.sourceDefinition();
    d.pending = true;
    d.pendingKey.name = name;
    d.pendingKey.arity = arity;
    d.pendingKey.module = 1;
    us::SourceText source;
    source.key = d.pendingKey;
    source.text = text;
    us::Event event;
    event.body = source;
    model.foldSession( event );
}

/** The core's answer for `name/1`, whether or not it was asked for. */
void deliverSource( Model& model, const char* name, const char* text )
{
    us::SourceText source;
    source.key.name = name;
    source.key.arity = 1;
    source.key.module = 1;
    source.text = text;
    us::Event event;
    event.body = source;
    model.foldSession( event );
}

/** colour/1 opened from the list and edited, not sent. */
Model editedColour()
{
    Model model = makeModel();
    deliverListing( model, mixedWorld() );
    cursorTo( model, "colour/1" );
    typeKeys( model, "Enter" );
    deliverSource( model, "colour", "colour( red );\n" );
    focusPanel( model, PanelKind::Source );
    typeText( model, "// mine " );
    return model;
}

} // namespace

int main()
{
    Registry registry;

    // -- G3.1: the catalogue --------------------------------------------------

    registry.add( "G3.1 the catalogue groups by provenance, never by name", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );

        const std::vector<CatalogueRow> rows = model.catalogueRows();
        UT_CHECK_MSG( rowLabelled( model, "colour/1" ) >= 0, dumpRows( model ) );
        UT_CHECK_MSG( rowLabelled( model, "play/2" ) >= 0, dumpRows( model ) );

        /* The user's __cache is the user's, listed beside colour/1. */
        UT_CHECK_MSG( rowLabelled( model, "__cache/2" ) >= 0,
                      "a user predicate was hidden for its name" << dumpRows( model ) );
        for ( const CatalogueRow& row : rows ) {
            if ( row.label == "__cache/2" ) {
                UT_CHECK_EQ( row.group, std::string( "<transcript>" ) );
            }
        }

        /* Builtins and synthesized clauses are collapsed, counted stubs. */
        UT_CHECK_MSG( rowLabelled( model, "print/1" ) < 0,
                      "builtins are not collapsed" << dumpRows( model ) );
        UT_CHECK_MSG( rowLabelled( model, "__fe__1/2" ) < 0,
                      "synthesized clauses are not collapsed" << dumpRows( model ) );
        bool builtins = false, synthesized = false;
        for ( const CatalogueRow& row : rows ) {
            if ( row.kind != CatalogueRow::Kind::Group ) { continue; }
            if ( row.label == "builtins" ) {
                builtins = true;
                UT_CHECK( !row.open );
                UT_CHECK_EQ( row.count, std::uint32_t( 2 ) );
            }
            if ( row.label == "synthesized" ) {
                synthesized = true;
                UT_CHECK( !row.open );
                UT_CHECK_EQ( row.count, std::uint32_t( 1 ) );
            }
        }
        UT_CHECK_MSG( builtins && synthesized, "a stub is missing" << dumpRows( model ) );

        /* And the clause count is on the predicate's row. */
        for ( const CatalogueRow& row : rows ) {
            if ( row.label == "play/2" ) {
                UT_CHECK_EQ( row.count, std::uint32_t( 4 ) );
                UT_CHECK_EQ( row.group, std::string( "mediaplayer.ufy" ) );
            }
        }
    } );

    registry.add( "G3.1 a stub opens to show what it counted", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "builtins" );
        typeKeys( model, "Right" );
        UT_CHECK_MSG( rowLabelled( model, "print/1" ) >= 0, dumpRows( model ) );
        typeKeys( model, "Left" );
        UT_CHECK( rowLabelled( model, "print/1" ) < 0 );
    } );

    registry.add( "G3.1 the catalogue renders", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        const std::string text = view( model ).toText();
        UT_CHECK_MSG( text.find( "colour/1" ) != std::string::npos
                          && text.find( "builtins (2)" ) != std::string::npos,
                      "the Catalogue panel does not show its rows:\n" << text );
    } );

    registry.add( "G3.1 a listing in pages asks for the next page", []() {
        Model model = makeModel();
        deliverListing( model, { entry( "a", 1, us::Origin::Kind::Transcript, 1 ) }, true );
        const std::vector<CommandRequest> asked = model.takeRequests();
        UT_CHECK_EQ( countKind( asked, "listing" ), std::size_t( 1 ) );
        UT_CHECK_EQ( asked[0].index, std::uint64_t( 1 ) );   /* the offset */
        deliverListing( model, { entry( "b", 1, us::Origin::Kind::Transcript, 1 ) } );
        UT_CHECK( rowLabelled( model, "a/1" ) >= 0 );
        UT_CHECK( rowLabelled( model, "b/1" ) >= 0 );
        UT_CHECK_EQ( model.takeRequests().size(), std::size_t( 0 ) );
    } );

    // -- G3.2: selecting a key loads its source -------------------------------

    registry.add( "G3.2 Enter on a predicate asks source for exactly that key", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "play/2" );
        const std::vector<CommandRequest> requests = typeKeys( model, "Enter" );
        UT_CHECK_EQ( requests.size(), std::size_t( 1 ) );
        UT_CHECK_EQ( requests[0].kind, std::string( "source" ) );
        UT_CHECK_EQ( requests[0].text, std::string( "play" ) );
        UT_CHECK_EQ( requests[0].index, std::uint64_t( 2 ) );
        UT_CHECK_EQ( requests[0].handle, std::uint64_t( 3 ) );

        /* Enter is for editing it: the keyboard goes to where it will be. */
        UT_CHECK( model.focusedBuffer()->kind == PanelKind::Source );
    } );

    registry.add( "G3.2 the source arrives in the Source panel", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );

        us::SourceText text;
        text.key.name = "colour";
        text.key.arity = 1;
        text.key.module = 1;
        text.text = "colour( red );\ncolour( green );\n";
        text.origin.kind = us::Origin::Kind::Transcript;
        us::Event event;
        event.body = text;
        model.foldSession( event );

        const SourceDefinition& shown = model.sourceDefinition();
        UT_CHECK( shown.set );
        UT_CHECK( shown.lines() == ( std::vector<std::string>{ "colour( red );",
                                                             "colour( green );" } ) );
        const std::string screen = view( model ).toText();
        UT_CHECK_MSG( screen.find( "colour( green );" ) != std::string::npos,
                      "the Source panel does not show the definition:\n" << screen );
    } );

    registry.add( "G3.2 a source for a key nobody selected is not shown", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );
        cursorTo( model, "warm/1" );
        typeKeys( model, "Enter" );

        /* The first answer arrives after the second question: stale. */
        us::SourceText late;
        late.key.name = "colour";
        late.key.arity = 1;
        late.key.module = 1;
        late.text = "colour( red );\n";
        us::Event event;
        event.body = late;
        model.foldSession( event );
        UT_CHECK( !model.sourceDefinition().set );
    } );

    registry.add( "G3.2 with no Source tile, Enter opens one beside the catalogue", []() {
        Model model = makeModel( "run" );
        deliverListing( model, mixedWorld() );
        model.showPanel( PanelKind::Catalogue );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );
        bool source = false;
        for ( TileId tile : model.layout().tiles() ) {
            const Buffer* b = model.buffer( model.layout().bufferOf( tile ) );
            source = source || ( b && b->kind == PanelKind::Source );
        }
        UT_CHECK_MSG( source, "Enter loaded a source nobody can see" );
        UT_CHECK( model.focusedBuffer()->kind == PanelKind::Source );
    } );

    // -- from the list to the editor and back ---------------------------------

    registry.add( "moving in the list shows each definition, and the list keeps "
                  "the keyboard", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        const std::vector<CommandRequest> asked = typeKeys( model, "Down" );
        const std::vector<CatalogueRow> rows = model.catalogueRows();
        const CatalogueRow& row = rows[ (std::size_t) model.catalogue().selected ];
        UT_CHECK( row.entry >= 0 );
        UT_CHECK_EQ( countKind( asked, "source" ), std::size_t( 1 ) );
        UT_CHECK_EQ( asked[0].text,
                     model.catalogue().entries[ (std::size_t) row.entry ].key.name );
        UT_CHECK( model.focusedBuffer()->kind == PanelKind::Catalogue );

        /* A group has no definition. */
        while( model.catalogue().selected > 1 ) { typeKeys( model, "Up" ); }
        UT_CHECK_EQ( typeKeys( model, "Up" ).size(), std::size_t( 0 ) );
        /* Nor does a key that goes nowhere ask again. */
        UT_CHECK_EQ( typeKeys( model, "Up" ).size(), std::size_t( 0 ) );
    } );

    registry.add( "with no Source tile, moving in the list opens none", []() {
        Model model = makeModel( "run" );
        deliverListing( model, mixedWorld() );
        model.showPanel( PanelKind::Catalogue );
        const std::size_t tiles = model.layout().tiles().size();
        cursorTo( model, "colour/1" );
        UT_CHECK_EQ( typeKeys( model, "Down" ).size(), std::size_t( 0 ) );
        UT_CHECK_EQ( model.layout().tiles().size(), tiles );
    } );

    registry.add( "Enter on a definition, type, Esc: the edit is made and the "
                  "list has the keyboard", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );
        deliverSource( model, "colour", "colour( red );\n" );
        typeText( model, "// mine " );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(),
                     std::string( "// mine colour( red );" ) );
        UT_CHECK( model.catalogue().filter.empty() );

        typeKeys( model, "Esc" );
        UT_CHECK( model.focusedBuffer()->kind == PanelKind::Catalogue );
        UT_CHECK( model.sourceDefinition().dirty );
    } );

    registry.add( "what is typed before the text arrives edits nothing else", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );
        deliverSource( model, "colour", "colour( red );\n" );
        typeKeys( model, "Esc" );
        cursorTo( model, "warm/1" );
        typeKeys( model, "Enter" );
        typeText( model, "abc" );
        typeKeys( model, "C-k" );
        UT_CHECK_EQ( typeKeys( model, "C-z" ).size(), std::size_t( 0 ) );
        UT_CHECK_EQ( countKind( typeKeys( model, "F3" ), "redefine" ), std::size_t( 0 ) );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(), std::string( "colour( red );" ) );
        UT_CHECK_MSG( model.message().find( "warm/1" ) != std::string::npos
                          || model.message().find( "not available" ) != std::string::npos,
                      "message: " << model.message() );
        deliverSource( model, "warm", "warm( $c ) { colour( $c ); }\n" );
        typeText( model, "x" );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(),
                     std::string( "xwarm( $c ) { colour( $c ); }" ) );
    } );

    registry.add( "a definition that cannot be had does not lock the editor", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );
        deliverSource( model, "colour", "colour( red );\n" );
        typeKeys( model, "Esc" );
        cursorTo( model, "warm/1" );
        typeKeys( model, "Enter" );
        us::Failed failed;
        failed.reason = "no such predicate";
        us::Event event;
        event.body = failed;
        model.foldSession( event );
        typeText( model, "x" );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(), std::string( "xcolour( red );" ) );
    } );

    registry.add( "moving in the list keeps an unsent edit, and says so", []() {
        Model model = editedColour();
        cursorTo( model, "colour/1" );
        const std::vector<CommandRequest> asked = typeKeys( model, "Down" );
        UT_CHECK_EQ( asked.size(), std::size_t( 0 ) );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(), std::string( "// mine colour( red );" ) );
        UT_CHECK_MSG( model.message().find( "colour/1" ) != std::string::npos,
                      "message: " << model.message() );

        /* Enter on the one being edited goes back to the edit. */
        cursorTo( model, "colour/1" );
        UT_CHECK_EQ( typeKeys( model, "Enter" ).size(), std::size_t( 0 ) );
        UT_CHECK( model.focusedBuffer()->kind == PanelKind::Source );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(), std::string( "// mine colour( red );" ) );
    } );

    registry.add( "Enter on another definition asks before dropping an edit", []() {
        Model model = editedColour();
        const std::size_t tiles = model.layout().tiles().size();
        cursorTo( model, "warm/1" );
        UT_CHECK_EQ( typeKeys( model, "Enter" ).size(), std::size_t( 0 ) );
        UT_CHECK( model.confirmActive() );
        const std::string screen = view( model ).toText();
        UT_CHECK_MSG( screen.find( "Drop your edit of colour/1?" ) != std::string::npos, screen );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "source" ) );

        /* Enter opened it; a second Enter must not be the answer. */
        UT_CHECK_EQ( typeKeys( model, "Enter" ).size(), std::size_t( 0 ) );
        UT_CHECK( model.confirmActive() );

        /* n: back in the edit, the screen as it was. */
        UT_CHECK_EQ( typeKeys( model, "n" ).size(), std::size_t( 0 ) );
        UT_CHECK( !model.confirmActive() );
        UT_CHECK_EQ( model.layout().tiles().size(), tiles );
        UT_CHECK( model.focusedBuffer()->kind == PanelKind::Source );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(), std::string( "// mine colour( red );" ) );

        /* y: the other one, and the keyboard with it. */
        typeKeys( model, "Esc" );
        cursorTo( model, "warm/1" );
        typeKeys( model, "Enter" );
        const std::vector<CommandRequest> asked = typeKeys( model, "y" );
        UT_CHECK_EQ( countKind( asked, "source" ), std::size_t( 1 ) );
        UT_CHECK_EQ( asked[0].text, std::string( "warm" ) );
        UT_CHECK_EQ( model.layout().tiles().size(), tiles );
        deliverSource( model, "warm", "warm( $c ) { colour( $c ); }\n" );
        UT_CHECK( model.focusedBuffer()->kind == PanelKind::Source );
        UT_CHECK_EQ( model.sourceDefinition().key.name, std::string( "warm" ) );
        UT_CHECK( !model.sourceDefinition().dirty );
    } );

    registry.add( "an answer that comes after typing began does not take the edit", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );
        deliverSource( model, "colour", "colour( red );\n" );
        typeKeys( model, "Esc" );
        cursorTo( model, "warm/1" );         /* asked for by moving there */
        focusPanel( model, PanelKind::Source );
        typeText( model, "x" );
        deliverSource( model, "warm", "warm( $c ) { colour( $c ); }\n" );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(), std::string( "xcolour( red );" ) );
        UT_CHECK_EQ( model.sourceDefinition().key.name, std::string( "colour" ) );
    } );

    registry.add( "the welcome page gives its tile back to Source", []() {
        for( const char* keys : { "Down", "Enter" } ) {
            Model model = makeModel();
            model.openHelp( "welcome", true );
            const std::size_t tiles = model.layout().tiles().size();
            deliverListing( model, mixedWorld() );
            focusPanel( model, PanelKind::Catalogue );
            for( int i = 0; i < 20; ++i ) { typeKeys( model, "Up" ); }
            typeKeys( model, "Down" );       /* the first predicate */
            typeKeys( model, keys );
            bool source = false;
            bool help = false;
            for( TileId tile : model.layout().tiles() ) {
                const Buffer* b = model.buffer( model.layout().bufferOf( tile ) );
                source = source || b->kind == PanelKind::Source;
                help = help || b->kind == PanelKind::Help;
            }
            UT_CHECK_MSG( source && !help, keys << ": source " << source << ", help " << help );
            UT_CHECK_EQ( model.layout().tiles().size(), tiles );
            UT_CHECK( model.focusedBuffer()->kind == ( std::string( keys ) == "Enter"
                                                           ? PanelKind::Source
                                                           : PanelKind::Catalogue ) );
        }
    } );

    registry.add( "an edit behind a diagnostic's place is still there, and is "
                  "still asked about", []() {
        Model model = editedColour();
        model.setSourceShows( Model::SourceShows::Location );
        UT_CHECK( model.loadWouldLose() );
        UT_CHECK_EQ( model.quitLosses().edit.size(), std::size_t( 1 ) );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Enter" );
        UT_CHECK( model.sourceShows() == Model::SourceShows::Definition );
        UT_CHECK_EQ( model.sourceDefinition().editor.text(), std::string( "// mine colour( red );" ) );
    } );

    registry.add( "an empty Source panel says how to fill it", []() {
        Model model = makeModel( "browse", 80, 24 );
        const std::string screen = view( model ).toText();
        UT_CHECK_MSG( screen.find( "Up/Down shows one, Enter edits it" ) != std::string::npos, screen );
        UT_CHECK( screen.find( "(G3)" ) == std::string::npos );
    } );

    // -- G3.4: WorldChanged refreshes, nothing polls -------------------------

    registry.add( "G3.4 a WorldChanged asks for one listing, and keys ask none", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        UT_CHECK_EQ( model.takeRequests().size(), std::size_t( 0 ) );

        /* A hundred keystrokes and no world change: no polling. */
        focusPanel( model, PanelKind::Catalogue );
        std::vector<CommandRequest> asked;
        for ( int i = 0; i < 25; ++i ) {
            const std::vector<CommandRequest> some = typeKeys( model, "Down Up Down Up" );
            asked.insert( asked.end(), some.begin(), some.end() );
        }
        const std::vector<CommandRequest> outbox = model.takeRequests();
        asked.insert( asked.end(), outbox.begin(), outbox.end() );
        UT_CHECK_EQ( countKind( asked, "listing" ), std::size_t( 0 ) );

        us::WorldChanged changed;
        changed.generation = 2;
        us::Event event;
        event.body = changed;
        model.foldSession( event );
        UT_CHECK_EQ( countKind( model.takeRequests(), "listing" ), std::size_t( 1 ) );
    } );

    registry.add( "G3.4 changes during a refresh coalesce into one more", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        us::WorldChanged changed;
        us::Event event;
        event.body = changed;
        model.foldSession( event );
        UT_CHECK_EQ( countKind( model.takeRequests(), "listing" ), std::size_t( 1 ) );

        /* Three more changes while that listing is in flight. */
        model.foldSession( event );
        model.foldSession( event );
        model.foldSession( event );
        UT_CHECK_EQ( model.takeRequests().size(), std::size_t( 0 ) );

        /* It answers; the changes it may have missed get exactly one more. */
        deliverListing( model, mixedWorld() );
        UT_CHECK_EQ( countKind( model.takeRequests(), "listing" ), std::size_t( 1 ) );
        deliverListing( model, mixedWorld() );
        UT_CHECK_EQ( model.takeRequests().size(), std::size_t( 0 ) );
    } );

    registry.add( "G3.4 a session start asks for the first listing", []() {
        Model model = makeModel();
        us::Capabilities caps;
        caps.coreName = "test";
        model.setCapabilities( caps );
        UT_CHECK_EQ( countKind( model.takeRequests(), "listing" ), std::size_t( 1 ) );
    } );

    // -- G3.5: filter-as-you-type over 5,000 keys -----------------------------

    registry.add( "G3.5 typing filters the catalogue", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        focusPanel( model, PanelKind::Catalogue );
        typeText( model, "co" );
        UT_CHECK_EQ( model.catalogue().filter, std::string( "co" ) );
        UT_CHECK_MSG( rowLabelled( model, "colour/1" ) >= 0, dumpRows( model ) );
        UT_CHECK_MSG( rowLabelled( model, "warm/1" ) < 0, dumpRows( model ) );

        /* A filter reaches into the stubs: it is how you find a builtin. */
        typeKeys( model, "Backspace Backspace" );
        typeText( model, "find" );
        UT_CHECK_MSG( rowLabelled( model, "findall/3" ) >= 0, dumpRows( model ) );

        typeKeys( model, "Esc" );
        UT_CHECK_EQ( model.catalogue().filter, std::string() );
        UT_CHECK( rowLabelled( model, "findall/3" ) < 0 );
    } );

    registry.add( "G3.5 filtering 5,000 keys stays inside the frame budget", []() {
#if !defined( NDEBUG )
        /*
         * A frame budget measured on an unoptimised or sanitizer build
         * measures the build. CI's lens jobs are RelWithDebInfo, which is
         * where this is asserted; 20 ms against 50 on the machine that
         * wrote it (2026-11-28).
         */
        UT_SKIP( "a timing bound needs an optimised build (NDEBUG unset)" );
#endif
        Model model = makeModel();
        std::vector<us::CatalogueEntry> many;
        for ( int i = 0; i < 5000; ++i ) {
            std::ostringstream name;
            name << "pred_" << ( i % 97 ) << "_" << i;
            many.push_back( entry( name.str().c_str(), (std::uint32_t)( i % 4 ),
                                   i % 10 == 0 ? us::Origin::Kind::Builtin
                                               : us::Origin::Kind::Transcript,
                                   (std::uint32_t)( 1 + i % 7 ) ) );
        }
        deliverListing( model, many );
        focusPanel( model, PanelKind::Catalogue );

        /*
         * The budget is one frame of the interactive loop, which polls the
         * terminal every 50 ms (main.cpp): a keystroke that takes longer
         * than that to fold AND draw is one the user sees lag. Measured as
         * the worst keystroke, not the average -- lag is what the worst one
         * feels like.
         */
        /*
         * Each keystroke timed in three runs of the filter, and its fastest
         * kept: a machine shared with others (load 50 when this was
         * written) stalls any one of them now and then, which is the
         * machine, not lens. A keystroke that is really slow is slow every
         * time, so the worst of the fastest still finds it.
         */
        const auto budget = std::chrono::milliseconds( 50 );
        const std::string typed = "pred_42_";
        std::vector<std::chrono::steady_clock::duration> fastest(
            typed.size(), std::chrono::steady_clock::duration::max() );
        for ( int run = 0; run < 3; ++run ) {
            for ( std::size_t k = 0; k < typed.size(); ++k ) {
                const auto start = std::chrono::steady_clock::now();
                Event event;
                event.kind = Event::Kind::Key;
                event.key = Key::character( (char32_t) typed[ k ] );
                ( void ) fold( model, event );
                ( void ) view( model );
                fastest[ k ] = std::min( fastest[ k ], std::chrono::steady_clock::now() - start );
            }
            if ( run < 2 ) {
                for ( std::size_t k = 0; k < typed.size(); ++k ) {
                    Event erase;
                    erase.kind = Event::Kind::Key;
                    erase.key = Key::named( Key::Code::Backspace );
                    ( void ) fold( model, erase );
                }
            }
        }
        std::chrono::steady_clock::duration worst{};
        for ( const auto& d : fastest ) {
            worst = std::max( worst, d );
        }
        UT_CHECK_MSG( !model.catalogueRows().empty(), "the filter matched nothing" );
        UT_CHECK_EQ( model.catalogue().filter, typed );   // the runs erased what they typed
        UT_CHECK_MSG( worst < budget,
                      "the slowest keystroke took "
                          << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 worst ).count()
                          << " ms" );
    } );

    // -- G3.3: edit in place, F3 redefines ------------------------------------

    registry.add( "G3.3 the definition is edited in place", []() {
        Model model = makeModel();
        showDefinition( model, "colour", 1, "colour( red );\ncolour( green );\n" );
        focusPanel( model, PanelKind::Source );

        /* End of the first line, then type, then a new line. */
        typeKeys( model, "End" );
        typeText( model, " // primary" );
        typeKeys( model, "Down End Backspace" );
        typeKeys( model, "Enter" );
        typeText( model, "x" );

        const SourceDefinition& d = model.sourceDefinition();
        std::string shown;
        for ( const std::string& line : d.lines() ) { shown += "\n          | " + line; }
        UT_CHECK_MSG( d.lines() == ( std::vector<std::string>{
                          "colour( red ); // primary", "colour( green )", "x" } ),
                      "lines:" << shown );
        UT_CHECK( d.dirty );

        /* Backspace at the start of a line joins it to the one above. */
        typeKeys( model, "Home Backspace" );
        UT_CHECK( d.lines() == ( std::vector<std::string>{
                      "colour( red ); // primary", "colour( green )x" } ) );
    } );

    registry.add( "G3.3 F3 sends the edited text, replacing by default", []() {
        Model model = makeModel();
        showDefinition( model, "colour", 1, "colour( red );\ncolour( green );\n" );
        focusPanel( model, PanelKind::Source );
        typeKeys( model, "Down End" );
        typeKeys( model, "Backspace Backspace Backspace Backspace Backspace Backspace "
                         "Backspace Backspace Backspace Backspace Backspace Backspace "
                         "Backspace Backspace Backspace Backspace Backspace" );
        UT_CHECK( model.sourceDefinition().lines()
                  == ( std::vector<std::string>{ "colour( red );" } ) );

        std::vector<CommandRequest> requests = typeKeys( model, "F3" );
        UT_CHECK_EQ( requests.size(), std::size_t( 1 ) );
        UT_CHECK_EQ( requests[0].kind, std::string( "redefine" ) );
        UT_CHECK_EQ( requests[0].text, std::string( "colour( red );\n" ) );
        UT_CHECK_EQ( requests[0].index, std::uint64_t( kPolicyReplace ) );
        UT_CHECK( model.sourceDefinition().redefinePending );

        /* The selector chooses another policy; F3 then uses it. */
        typeKeys( model, "Up Up Left" );
        UT_CHECK( model.sourceDefinition().selectorFocused );
        UT_CHECK_EQ( model.sourceDefinition().policy, kPolicyAppend );
        requests = typeKeys( model, "F3" );
        UT_CHECK_EQ( requests.size(), std::size_t( 1 ) );
        UT_CHECK_EQ( requests[0].index, std::uint64_t( kPolicyAppend ) );
    } );

    registry.add( "G3.3 the transcript says name/arity replaced (n clauses)", []() {
        Model model = makeModel();
        us::Defined defined;
        us::PredicateKey key;
        key.name = "route";
        key.arity = 3;
        defined.replaced.push_back( key );
        defined.replacedClauses.push_back( 4 );
        us::Event event;
        event.body = defined;
        model.foldSession( event );
        const std::vector<TranscriptEntry>& entries = model.transcript()->transcript.entries;
        UT_CHECK( !entries.empty() );
        UT_CHECK_EQ( entries.back().text, std::string( "-- route/3 replaced (4 clauses)" ) );
    } );

    registry.add( "G3.3 a redefinition that does not parse keeps the edit", []() {
        Model model = makeModel();
        showDefinition( model, "colour", 1, "colour( red );\n" );
        focusPanel( model, PanelKind::Source );
        typeKeys( model, "End" );
        typeText( model, "(" );
        typeKeys( model, "F3" );

        us::Defined defined;
        defined.errorCount = 1;
        us::Event event;
        event.body = defined;
        model.foldSession( event );

        const SourceDefinition& d = model.sourceDefinition();
        UT_CHECK( !d.redefinePending );
        UT_CHECK_MSG( d.dirty, "a failed redefinition threw the edit away" );
        UT_CHECK_MSG( model.message().find( "old definition stands" ) != std::string::npos,
                      "message: " << model.message() );
    } );

    // -- renaming and deleting a rule; the Catalogue's own menu ----------------

    registry.add( "S-F10 opens the Catalogue's menu beside the rule, and runs from it", []() {
        for ( const char* keys : { "S-F10", "C-x m" } ) {
            Model model = makeModel();
            deliverListing( model, mixedWorld() );
            cursorTo( model, "colour/1" );
            typeKeys( model, keys );
            UT_CHECK( model.menuOpen() );
            const std::vector<std::pair<std::string, std::string>> want = {
                { "rule.edit", "Enter" }, { "source.new", "Insert" },
                { "rule.rename", "" }, { "rule.delete", "Delete" } };
            const std::vector<const Command*> items = model.menuItems( kLocalMenu );
            UT_CHECK_EQ( items.size(), want.size() );
            for ( std::size_t i = 0; i < items.size() && i < want.size(); ++i ) {
                UT_CHECK_EQ( items[i]->id(), want[i].first );
                UT_CHECK_EQ( model.menuItemKey( *items[i] ), want[i].second );
                UT_CHECK_MSG( items[i]->enabled( model ), items[i]->id() << " is off" );
            }
            /* The row it is about stays in sight, just above it. */
            const std::string screen = view( model ).toText();
            const std::size_t row = screen.find( "colour/1" );
            const std::size_t menu = screen.find( "Edit rule" );
            UT_CHECK_MSG( row != std::string::npos && menu != std::string::npos && row < menu,
                          screen );
            /* No neighbours, and Esc and the same key close it. */
            typeKeys( model, "Right" );
            UT_CHECK_EQ( model.menuBar().heading, kLocalMenu );
            typeKeys( model, "Esc" );
            UT_CHECK( !model.menuActive() );
            typeKeys( model, "S-F10" );
            typeKeys( model, "S-F10" );
            UT_CHECK( !model.menuActive() );

            typeKeys( model, keys );
            typeKeys( model, "Up" );
            typeKeys( model, "Enter" );
            UT_CHECK( !model.menuActive() );
            UT_CHECK( model.confirmActive()
                      && model.confirmKind() == Model::ConfirmKind::DeleteRule );
        }
    } );

    registry.add( "the Catalogue's menu stays on the screen, wherever the rule is", []() {
        std::vector<us::CatalogueEntry> many;
        for ( int i = 10; i < 90; ++i ) {
            many.push_back( entry( ( "p" + std::to_string( i ) ).c_str(), 1,
                                   us::Origin::Kind::Transcript, 1 ) );
        }
        for ( const auto& size : { std::pair<int, int>( 80, 24 ), std::pair<int, int>( 120, 40 ),
                                   std::pair<int, int>( 40, 12 ) } ) {
            Model model = makeModel( "browse", size.first, size.second );
            deliverListing( model, many );
            focusPanel( model, PanelKind::Catalogue );
            for ( int i = 0; i < 81; ++i ) {
                typeKeys( model, "S-F10" );
                const Rect box = model.menuDropdownRect();
                const Rect area = model.tileArea();
                UT_CHECK_MSG( box.w > 0 && box.x >= 0 && box.x + box.w <= size.first
                                  && box.y >= area.y && box.y + box.h <= area.y + area.h,
                              "row " << i << " at " << size.first << "x" << size.second
                                     << ": " << box.y << "+" << box.h );
                typeKeys( model, "Esc" );
                typeKeys( model, "Down" );
            }
        }
    } );

    registry.add( "a group or a builtin cannot be renamed or deleted, and says so", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "builtins" );
        UT_CHECK( !model.commands().find( "rule.delete" )->enabled( model ) );
        typeKeys( model, "Delete" );
        UT_CHECK( !model.confirmActive() );
        UT_CHECK_MSG( model.message().find( "select a rule" ) != std::string::npos,
                      model.message() );
        typeKeys( model, "Right" );
        cursorTo( model, "print/1" );
        UT_CHECK( !model.commands().find( "rule.rename" )->enabled( model ) );
        typeKeys( model, "Delete" );
        UT_CHECK( !model.confirmActive() );
        UT_CHECK_MSG( model.message().find( "engine's own" ) != std::string::npos,
                      model.message() );

        /* Elsewhere there is no such menu, and no hint of one. */
        UT_CHECK( view( model ).toText().find( "S-F10" ) != std::string::npos );
        focusPanel( model, PanelKind::Diagnostics );
        typeKeys( model, "S-F10" );
        UT_CHECK( !model.menuActive() );
        UT_CHECK_MSG( model.message().find( "not available here" ) != std::string::npos,
                      model.message() );
        UT_CHECK( view( model ).toText().find( "S-F10" ) == std::string::npos );
    } );

    registry.add( "the selection stays on its rule when others come and go", []() {
        Model model = makeModel();
        std::vector<us::CatalogueEntry> world = mixedWorld();
        deliverListing( model, world );
        cursorTo( model, "warm/1" );
        world.push_back( entry( "aaa", 1, us::Origin::Kind::Transcript, 1 ) );
        world.push_back( entry( "gone", 1, us::Origin::Kind::Transcript, 0 ) );
        deliverListing( model, world );
        UT_CHECK_EQ( model.catalogue().selected, rowLabelled( model, "warm/1" ) );
        UT_CHECK_MSG( rowLabelled( model, "gone/1" ) < 0,
                      "a name with no clauses is listed" << dumpRows( model ) );

        /* The same name in two places is two rows: the one chosen stays. */
        world.push_back( entry( "warm", 1, us::Origin::Kind::Module, 1, "lib/warm.ufy" ) );
        deliverListing( model, world );
        typeKeys( model, "End" );
        while ( model.catalogueRows()[ (std::size_t) model.catalogue().selected ].group
                != "warm.ufy" ) {
            typeKeys( model, "Up" );
        }
        const int at = model.catalogue().selected;
        deliverListing( model, world );
        UT_CHECK_EQ( model.catalogue().selected, at );
    } );

    registry.add( "while a rule is being changed, undo and F3 wait", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        showDefinition( model, "warm", 1, "warm( red );\n" );
        UndoEntry older;
        older.label = "older";
        older.inverse.resize( 1 );
        model.worldUndo().entries.push_back( older );
        cursorTo( model, "colour/1" );
        model.takeRequests();
        showDefinition( model, "warm", 1, "warm( red );\n" );
        typeKeys( model, "Delete" );
        UT_CHECK_EQ( countKind( typeKeys( model, "y" ), "rule-source" ), std::size_t( 1 ) );
        UT_CHECK_EQ( typeKeys( model, "C-x C-z" ).size(), std::size_t( 0 ) );
        UT_CHECK_MSG( model.message().find( "still deleting colour/1" ) != std::string::npos,
                      model.message() );
        focusPanel( model, PanelKind::Source );
        UT_CHECK_EQ( typeKeys( model, "F3" ).size(), std::size_t( 0 ) );
        UT_CHECK_MSG( model.message().find( "still deleting colour/1" ) != std::string::npos,
                      model.message() );
    } );

    registry.add( "a delete whose text shows an asserted clause asks again", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        cursorTo( model, "colour/1" );
        typeKeys( model, "Delete" );
        UT_CHECK( model.confirmObstacle().empty() );
        const std::vector<CommandRequest> asked = typeKeys( model, "y" );
        UT_CHECK_EQ( countKind( asked, "rule-source" ), std::size_t( 1 ) );
        /* A second one meanwhile waits its turn. */
        typeKeys( model, "Delete" );
        UT_CHECK( !model.confirmActive() );

        model.noteRuleRequest( 77, "rule-source" );
        us::SourceText text;
        text.req = 77;
        text.key = asked[0].text == "colour" ? model.ruleChange().key : us::PredicateKey();
        text.text = "colour( red );\ncolour( blue )\n";
        text.clauses.resize( 2 );
        text.clauses[0].line = 1;
        us::Event event;
        event.body = text;
        model.foldSession( event );
        UT_CHECK_EQ( countKind( model.takeRequests(), "rule-undefine" ), std::size_t( 0 ) );
        UT_CHECK( model.confirmActive() );
        UT_CHECK_MSG( view( model ).toText().find( "cannot be undone" ) != std::string::npos,
                      view( model ).toText() );
        UT_CHECK_EQ( countKind( typeKeys( model, "y" ), "rule-source" ), std::size_t( 1 ) );
        model.noteRuleRequest( 78, "rule-source" );
        text.req = 78;
        event.body = text;
        model.foldSession( event );
        UT_CHECK_EQ( countKind( model.takeRequests(), "rule-undefine" ), std::size_t( 1 ) );
    } );

    // -- source.new ------------------------------------------------------------

    registry.add( "source.new opens a blank definition with the keyboard", []() {
        Model model = makeModel();
        focusPanel( model, PanelKind::Catalogue );
        typeKeys( model, "M-x" );
        typeText( model, "source.new" );
        typeKeys( model, "Enter" );

        const Buffer* focused = model.focusedBuffer();
        UT_CHECK( focused && focused->kind == PanelKind::Source );
        const SourceDefinition& d = model.sourceDefinition();
        UT_CHECK( d.set && d.fresh );
        UT_CHECK( d.editor.text().empty() );
        UT_CHECK_EQ( d.policy, kPolicyReplace );

        const std::string screen = view( model ).toText();
        UT_CHECK_MSG( screen.find( "new rule \xc2\xb7 not yet defined" ) != std::string::npos,
                      screen );
        UT_CHECK_MSG( screen.find( "F3 defines \xc2\xb7 policy" ) != std::string::npos, screen );
        UT_CHECK_MSG( screen.find( "a fact:   colour( red );" ) != std::string::npos, screen );

        /* Typed into; the template gives way to the text. */
        typeText( model, "shade( dark );" );
        UT_CHECK( d.dirty );
        const std::string typed = view( model ).toText();
        UT_CHECK( typed.find( "new rule \xc2\xb7 modified" ) != std::string::npos );
        UT_CHECK( typed.find( "a fact:" ) == std::string::npos );

        std::vector<CommandRequest> requests = typeKeys( model, "F3" );
        UT_CHECK_EQ( countKind( requests, "redefine" ), std::size_t( 1 ) );
        if ( !requests.empty() ) {
            UT_CHECK_EQ( requests[0].text, std::string( "shade( dark );\n" ) );
            UT_CHECK_EQ( requests[0].index, std::uint64_t( kPolicyReplace ) );
        }
    } );

    registry.add( "source.new: a name that exists takes a second F3 to replace", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );   /* colour/1 has 2 clauses */
        typeKeys( model, "M-x" );
        typeText( model, "source.new" );
        typeKeys( model, "Enter" );
        typeText( model, "shade( dark ); colour( \"a;b\", 1 ); colour( blue );" );

        /* colour/2 is not colour/1, and a ; in a string ends no clause. */
        UT_CHECK_EQ( typeKeys( model, "F3" ).size(), std::size_t( 0 ) );
        UT_CHECK_MSG( model.message().find( "already defined: colour/1 (2 clauses)" )
                          != std::string::npos,
                      "message: " << model.message() );
        UT_CHECK( model.message().find( "colour/2" ) == std::string::npos );

        /* The same text again: sent. */
        UT_CHECK_EQ( countKind( typeKeys( model, "F3" ), "redefine" ), std::size_t( 1 ) );
    } );

    registry.add( "source.new: append is never held back", []() {
        Model model = makeModel();
        deliverListing( model, mixedWorld() );
        typeKeys( model, "M-x" );
        typeText( model, "source.new" );
        typeKeys( model, "Enter" );
        typeText( model, "colour( blue );" );
        typeKeys( model, "Up Left Down" );
        UT_CHECK_EQ( model.sourceDefinition().policy, kPolicyAppend );
        UT_CHECK_EQ( countKind( typeKeys( model, "F3" ), "redefine" ), std::size_t( 1 ) );
    } );

    registry.add( "source.new: F3 on nothing sends nothing", []() {
        Model model = makeModel();
        typeKeys( model, "M-x" );
        typeText( model, "source.new" );
        typeKeys( model, "Enter" );
        typeText( model, "  " );
        UT_CHECK_EQ( typeKeys( model, "F3" ).size(), std::size_t( 0 ) );
        UT_CHECK_MSG( model.message().find( "nothing to define" ) != std::string::npos,
                      "message: " << model.message() );
    } );

    registry.add( "source.new never drops an unsent edit", []() {
        Model model = makeModel();
        showDefinition( model, "colour", 1, "colour( red );\n" );
        focusPanel( model, PanelKind::Source );
        typeKeys( model, "End" );
        typeText( model, " // mine" );
        typeKeys( model, "M-x" );
        typeText( model, "source.new" );
        typeKeys( model, "Enter" );

        const SourceDefinition& d = model.sourceDefinition();
        UT_CHECK( !d.fresh );
        UT_CHECK_EQ( d.key.name, std::string( "colour" ) );
        UT_CHECK( d.lines() == ( std::vector<std::string>{ "colour( red ); // mine" } ) );
        UT_CHECK_MSG( model.message().find( "unsent edit" ) != std::string::npos,
                      "message: " << model.message() );
    } );

    registry.add( "source.new: a source still in flight does not land on it", []() {
        Model model = makeModel();
        SourceDefinition& d = model.sourceDefinition();
        d.pending = true;
        d.pendingKey.name = "colour";
        d.pendingKey.arity = 1;
        d.pendingKey.module = 1;
        typeKeys( model, "M-x" );
        typeText( model, "source.new" );
        typeKeys( model, "Enter" );

        us::SourceText late;
        late.key = d.pendingKey;
        late.text = "colour( red );\n";
        us::Event event;
        event.body = late;
        model.foldSession( event );
        UT_CHECK( d.fresh );
        UT_CHECK( d.editor.text().empty() );
    } );

    // -- H --------------------------------------------------------------------

    registry.add( "G3 H F1 on the policy selector explains the three policies", []() {
        Model model = makeModel();
        showDefinition( model, "colour", 1, "colour( red );\n" );
        focusPanel( model, PanelKind::Source );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "source" ) );
        typeKeys( model, "Up" );
        UT_CHECK( model.sourceDefinition().selectorFocused );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "overwrite-policies" ) );

        const HelpTopic* topic = model.helpBook()->topic( "overwrite-policies" );
        UT_CHECK( topic != NULL );
        std::string all;
        for ( const std::string& line : topic->lines ) { all += line + "\n"; }
        for ( const char* word : { "Append", "Replace", "Fail" } ) {
            UT_CHECK_MSG( all.find( word ) != std::string::npos,
                          "the policies page does not explain " << word );
        }
        typeKeys( model, "Down" );
        UT_CHECK( !model.sourceDefinition().selectorFocused );
    } );



    registry.add( "G3 H F1 in the catalogue and the source open their pages", []() {
        Model model = makeModel();
        focusPanel( model, PanelKind::Catalogue );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "catalogue" ) );
        const HelpTopic* topic = model.helpBook()->topic( "catalogue" );
        UT_CHECK( topic != NULL );
        focusPanel( model, PanelKind::Source );
        UT_CHECK_EQ( model.contextualTopicId(), std::string( "source" ) );
    } );

    return registry.run( "lens browser: catalogue and source (G3)" ) == 0 ? 0 : 1;
}
