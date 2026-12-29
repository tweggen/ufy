#if !defined( _LENS_MODEL_IMAGE_HPP )
#define _LENS_MODEL_IMAGE_HPP

/**
 * @file image.hpp
 *
 * The Image panel's state -- UI.md section 3, gate G4 -- and the one fact
 * lens needs to keep a `load` honest: whether the world holds anything no
 * image has.
 *
 * `load` replaces the world. UI.md section 10 rule 3 says a destructive
 * thing is named and confirmed, and section 8 says `load` is "the one
 * bright line" undo cannot cross. So before a load lens has to know
 * whether there is something to lose, and say what. It knows from the
 * world generation every event carries (EventHeader::worldGeneration):
 * the world moved since it was last saved or loaded, or it did not.
 * Whether a query moved it -- an assert, which no `Defined` reports -- is
 * seen the same way, which is why this does not count `WorldChanged`.
 *
 * Like the rest of model/, this sees `vault-unify-session.hpp` and nothing
 * else of the engine.
 */

#include "vault-unify-session.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

/** A save, load or insert lens sent and the core has not answered yet. */
struct ImageRequest {
    std::string kind;   //!< "save", "load" or "insert"
    std::string path;
    std::string startupGoal;   //!< a save's: what it writes into the image
};

struct ImageState {
    /**
     * The image this world was last saved to or loaded from; empty for
     * neither. What `save` and `load` offer first, since saving where the
     * world came from is the usual thing to do.
     */
    std::string path;
    bool        pathLoaded = false;   //!< `path` was loaded rather than saved
    /** `path` was named at start and is not there yet: neither saved nor loaded. */
    bool        pathNew = false;

    /** Written as the image's `@startup` by the next save. One line. */
    std::string startupGoal;
    /** The one the image has, so that a goal set since counts as unsaved. */
    std::string savedStartup;

    /** Which OverwritePolicy `insert` uses; kPolicyReplace by default. */
    int policy = 1;

    /** The last file inserted, offered again by the next insert. */
    std::string insertPath;

    /** What the last save, load or insert did, as one line. */
    std::string lastOutcome;
    bool        lastFailed = false;

    // -- what an unconfirmed load would lose -----------------------------

    /** False until the first event: before it lens knows no generation. */
    bool    generationKnown = false;
    /** The newest world generation any event has carried. */
    us::Gen generation = 0;
    /** The generation the world had when last saved or loaded. */
    us::Gen cleanGeneration = 0;
    /** Defines, inserts and undefines that changed the world since. */
    std::uint32_t changes = 0;
    /** A query's own event showed the world moving: an assert or retract. */
    bool    queryChanges = false;

    /** Sent and unanswered, by request id. */
    std::map<us::RequestId, ImageRequest> pending;

    /** The load the confirmation dialog is asking about; empty when none. */
    std::string confirmPath;

    // -- the journal (IMAGE-FORMAT.md section 8, gate G4.13) --------------

    /** The journal the session keeps; empty when it keeps none. */
    std::string journal;
    /** Where lens asks for the journal by default: the start image's, or
     *  world.ufyjournal. What `image.recover` asks about. */
    std::string journalHome;
    /** The world came from a journal and has not been saved since. */
    bool        recovered = false;
    /** The journal it came from, for the panel and the dialog. */
    std::string recoveredFrom;
    /** The image named on the command line: loaded once the journal is
     *  settled, and the one a recovered world is saved to by default. */
    std::string startImage;
    /** The start image's load, sent: if it fails -- a new file, not there
     *  yet -- the world is still to be saved there. */
    std::string startLoading;
    /** The journal the recovery dialog asks about; `path` empty when none. */
    us::JournalFound found;

    // -- how the world came to be (UI.md sections 3 and 8) ----------------

    /** The files against the disk, and the newest changes; `historyKnown`
     *  false until the first answer. */
    us::History   history;
    bool          historyKnown = false;
    /**
     * The world changed since `history` was asked for. It is asked for again
     * only while a panel is there to show it (Model::takeRequests()): the
     * core reads the disk for it, and a query may change the world often.
     */
    bool          historyStale = true;
    bool          historyPending = false;
    us::RequestId historyRequest = us::kNoRequest;
    /** The change under the cursor, counted from the newest; the first shown. */
    int           changeSelected = 0;
    int           changeTop = 0;
};

/** How many changes the panel asks for: more than anybody scrolls through. */
const std::uint32_t kHistoryShown = 200;

/** Take a new answer, the cursor staying on the change it was on -- or on
 *  the newest, if it was on that. */
void takeHistory( ImageState& image, const us::History& history );

/** One change as a line: `typed size( 1 );`, `asserted seen( 7 )`. A file's
 *  path is cut from the front to fit `width`: its end is what names it. */
std::string changeLine( const us::Change& change, int width );

/**
 * Whether a load now would lose something: the world moved since it was
 * last saved or loaded (or, never having been either, since lens first
 * saw it).
 */
bool hasUnsavedChanges( const ImageState& image );

/**
 * Keep the generation bookkeeping up to date with one event. Called for
 * every event, before anything else looks at it. `Saved` and `Loaded`
 * reset what counts as clean; see image.cpp for the rules.
 */
void trackImageGeneration( ImageState& image, const us::Event& event );

/**
 * What the confirmation dialog says will be lost, one line each: how many
 * definitions, whether queries changed facts, and the generations.
 */
std::vector<std::string> unsavedChangesLines( const ImageState& image );

/** `3 modules, 2 changes, 1234 bytes` -- the counts a Saved reports. */
std::string savedSummary( const us::Saved& saved );

/** `3 modules, 2 changes` (and parse errors, if any) for a Loaded. */
std::string loadedSummary( const us::Loaded& loaded );

} // namespace lens

#endif // _LENS_MODEL_IMAGE_HPP
