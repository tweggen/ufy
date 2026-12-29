/**
 * @file image.cpp
 */

#include "image.hpp"
#include "panel-kit.hpp"
#include "transcript.hpp"

#include <algorithm>
#include <sstream>

namespace lens {

bool hasUnsavedChanges( const ImageState& image )
{
    return image.recovered
        || image.startupGoal != image.savedStartup
        || ( image.generationKnown && image.generation > image.cleanGeneration );
}


void trackImageGeneration( ImageState& image, const us::Event& event )
{
    /*
     * A load starts a new world, whose generations start afresh -- lower,
     * usually, than the one it replaced. So a Loaded sets the clock rather
     * than being compared against it.
     */
    if( const us::Loaded* loaded = std::get_if<us::Loaded>( &event.body ) ) {
        image.generationKnown = true;
        image.generation = loaded->generation;
        image.cleanGeneration = loaded->generation;
        image.changes = 0;
        image.queryChanges = false;
        /* A recovered world is saved nowhere, whatever its generation. */
        image.recovered = loaded->recovered;
        return;
    }

    const us::Gen generation = event.header.worldGeneration;
    if( !image.generationKnown ) {
        /*
         * The first event lens sees is the Started of its first request --
         * the catalogue's listing, asked for as soon as a session exists --
         * so this is the world before anybody changed it.
         */
        image.generationKnown = true;
        image.generation = generation;
        image.cleanGeneration = generation;
    }

    if( const us::Defined* defined = std::get_if<us::Defined>( &event.body ) ) {
        if( !defined->added.empty() || !defined->replaced.empty()
            || !defined->removed.empty() ) {
            ++image.changes;
        }
    }

    if( generation > image.generation ) {
        /*
         * A query's own event showing a newer world means the query moved
         * it: nothing else runs on its behalf. This can miss one -- the
         * Started of a request made while the query ran may carry the new
         * generation first -- and then the dialog names only the
         * generations, which is still true. It never names a query that
         * did not assert.
         */
        if( event.header.query ) {
            image.queryChanges = true;
        }
        image.generation = generation;
    }

    if( const us::Saved* saved = std::get_if<us::Saved>( &event.body ) ) {
        /*
         * The image holds the world as of ITS generation. Anything a query
         * did while the save was being written is newer, so the world can
         * be unsaved again the moment it is saved -- and says so.
         */
        image.cleanGeneration = saved->generation;
        image.changes = 0;
        image.queryChanges = false;
        image.recovered = false;
    }
}


std::vector<std::string> unsavedChangesLines( const ImageState& image )
{
    std::vector<std::string> lines;
    if( image.recovered ) {
        lines.push_back( "the session recovered from " + image.recoveredFrom
                         + ", never saved since" );
    }
    if( image.changes > 0 ) {
        std::ostringstream os;
        os << image.changes
           << ( image.changes == 1 ? " definition, insert or undefine"
                                   : " definitions, inserts and undefines" );
        lines.push_back( os.str() );
    }
    if( image.queryChanges ) {
        lines.push_back( "facts that queries asserted or retracted" );
    }

    if( image.startupGoal != image.savedStartup ) {
        lines.push_back( image.startupGoal.empty()
                             ? "that there is to be no startup goal"
                             : "the startup goal, " + image.startupGoal );
        if( lines.size() == 1 && image.generation <= image.cleanGeneration ) {
            return lines;   /* the world itself is as it was */
        }
    }

    std::ostringstream os;
    os << "generation " << image.generation << " now, " << image.cleanGeneration;
    if( image.recovered ) {
        os << " when recovered";
    } else if( image.path.empty() || image.pathNew ) {
        os << " when lens started";
    } else {
        os << ( image.pathLoaded ? " when loaded from " : " when saved to " )
           << image.path;
    }
    lines.push_back( os.str() );
    return lines;
}


std::string savedSummary( const us::Saved& saved )
{
    std::ostringstream os;
    os << saved.modules << ( saved.modules == 1 ? " module, " : " modules, " )
       << saved.changes << ( saved.changes == 1 ? " change, " : " changes, " )
       << saved.bytes << ( saved.bytes == 1 ? " byte" : " bytes" );
    if( saved.compacted ) {
        os << ", compacted";
    }
    return os.str();
}


std::string loadedSummary( const us::Loaded& loaded )
{
    std::ostringstream os;
    os << loaded.modules << ( loaded.modules == 1 ? " module, " : " modules, " )
       << loaded.changes << ( loaded.changes == 1 ? " change" : " changes" );
    if( loaded.errors > 0 ) {
        /* Recorded in the image too: the texts had them when they were
         * first parsed, and they are parsed again exactly as they were. */
        os << ", " << loaded.errors
           << ( loaded.errors == 1 ? " parse error, as recorded"
                                   : " parse errors, as recorded" );
    }
    return os.str();
}

void takeHistory( ImageState& image, const us::History& history )
{
    const std::vector<us::Change>& old = image.history.changes;
    int selected = 0;
    if( image.changeSelected > 0 && image.changeSelected < (int) old.size() ) {
        const std::uint32_t id = old[ (std::size_t) image.changeSelected ].id;
        for( std::size_t i = 0; i < history.changes.size(); ++i ) {
            if( history.changes[i].id == id ) { selected = (int) i; break; }
        }
    }
    image.changeTop = std::max( 0, image.changeTop + selected - image.changeSelected );
    image.changeSelected = selected;
    image.history = history;
    image.historyKnown = true;
    image.historyPending = false;
}


std::string changeLine( const us::Change& c, int width )
{
    const auto counted = []( std::uint32_t n, const char* what ) {
        return std::to_string( n ) + " " + what + ( n == 1 ? "" : "s" );
    };
    const std::string key = c.key.name + "/" + std::to_string( c.key.arity );
    switch( c.kind ) {
    case us::Change::Kind::Assert:   return "asserted " + renderValue( c.fact );
    case us::Change::Kind::Retract:  return "retracted " + renderValue( c.fact );
    case us::Change::Kind::Undefine: return "undefined " + key + ": " + counted( c.clauses, "clause" );
    case us::Change::Kind::Text:     break;
    }
    const bool replaced = c.policy == us::OverwritePolicy::ReplacePredicates;
    const std::string errors = c.errors > 0 ? ", " + counted( c.errors, "error" ) : "";
    if( c.origin.kind != us::Origin::Kind::Module ) {
        return ( replaced ? "redefined " : "typed " ) + c.text + errors;
    }
    const std::string verb = replaced ? "replaced from " : "read ";
    const std::string rest = ( c.origin.line > 1 ? ":" + std::to_string( c.origin.line ) : "" )
                           + ": " + counted( c.clauses, "clause" ) + errors;
    return verb + elideFront( c.origin.file, std::max( 8, width - (int) ( verb.size() + rest.size() ) ) )
         + rest;
}

} // namespace lens
