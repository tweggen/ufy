#if !defined( _VAULT_UNIFY_IMAGE_HPP )
#define _VAULT_UNIFY_IMAGE_HPP

/**
 * @file vault-unify-image.hpp
 *
 * Writing an image -- plans/todo/lens/IMAGE-FORMAT.md, gate G4. The change
 * log (vault-unify-change-log.hpp) rendered as text, and the text put on
 * disk so that an interrupted save never costs the previous image.
 *
 * The rendering, in the order a loader needs it:
 *
 *   #!ufy-image 1
 *   @meta engine "vault-unify-core 0"
 *   @meta created "2026-11-29T14:22:10Z"
 *   @meta generation 212
 *   @startup boot()
 *
 *   @module 1 origin "mediaplayer.ufy" line 1 bytes 5123 lines 214 digest "sha256:..." imports 2
 *   ...the text, byte for byte...
 *   @end-module
 *   @module 2 origin "audio-lib.ufy" line 1 bytes 812 lines 51 digest "sha256:..." imported-by module 1
 *   ...
 *   @end-module
 *
 *   @changes
 *   @change 1 gen 180 define origin "<session>" kind transcript policy replace-predicates line 1 bytes 61 lines 1
 *   play( $room, $track ) { device( $room, $dev ); send( $dev, "play", $track ); }
 *   @end-change
 *   @change 2 gen 190 retract keys volume/2 from module 1 clause 7
 *   volume( hall, 7 );
 *   @end-change
 *   @change 3 gen 191 assert keys volume/2 during module 1 after 12
 *   volume( hall, 9 );
 *   @end-change
 *   @change 4 gen 200 undefine keys play/2
 *   @end-change
 *   @end-changes
 *
 * The @module blocks are the texts that built the world before anything
 * else changed it -- the files it was loaded from -- and every file any
 * text imported, wherever it was imported. Everything after is a @change,
 * in the order it happened. A loader parses the modules not imported by
 * anything, in order, reading an imported one where its `import` is; then
 * applies the changes in order; and applies a change that says `during X
 * after K` at the moment text X has appended its K-th clause instead --
 * before X's import of module N there, if it also says `before module N`.
 * readImage() and replayImage(), below, are that loader.
 *
 * A block's text is framed by `bytes`, not by its terminator: Unify source
 * can hold `@end-module` at the start of a line inside a string literal.
 * After those bytes comes a newline if the text did not end with one, then
 * the terminator. Leading blank lines are not written; `line` says where
 * the text starts instead (a define given a module origin's line is padded
 * that way -- engine G3.8). `digest` is the SHA-256 of the bytes written.
 *
 * Header strings are quoted, with `\"`, `\\` and `\xHH` (exactly two hex
 * digits) for any byte below 0x20 and for 0x7f. A predicate name in `keys`
 * is written bare when it is an identifier and quoted otherwise.
 *
 * `from` names a retracted clause by where it came from, which is what a
 * replay can name again: `from module M clause K`, `from change C clause K`
 * (a define's K-th clause), `from change C` (an assert). The text below it
 * is the clause as written, for a reader; a loader checks `keys`.
 */

#include <vault-unify.hpp>

#include <boost/function.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace vault {
namespace unify {

struct ImageMeta {
    std::string engine;       //!< `@meta engine`; omitted when empty
    std::string created;      //!< `@meta created`; omitted when empty
    std::string startupGoal;  //!< `@startup`; omitted when empty. One line.
};

struct ImageStats {
    ImageStats() : modules( 0 ), changes( 0 ) {}
    uint32_t modules;
    uint32_t changes;
};

/**
 * The image text of a change-log snapshot taken at `generation`. Returns
 * false, with `out_why` set, when the world holds something an image cannot
 * write so that it reads back the same -- a fact E6 refuses to print, a
 * retract of a clause no recorded text appended -- rather than write an
 * image that loads to a different world.
 */
bool renderImage( const std::vector<ChangeEntry>& log, uint64_t generation,
                  const ImageMeta& meta, std::string& out_text,
                  std::string& out_why, ImageStats* out_stats = NULL );

/**
 * `save --compact` (IMAGE-FORMAT.md section 3, gate G4.14): the image of
 * the same world with its change log folded into the module text. Each
 * module keeps its text, its imports and its comments, less the clauses
 * the world no longer has, and plus the ones the log gave a predicate it
 * defines, at their place in trial order. A predicate no module defines,
 * or ever did, goes into a `define` after the modules, one for each origin,
 * `sessionOrigin` for one that only queries asserted. The log is gone.
 *
 * Which clause is where in a module's text is found by its source text
 * (ClauseOrigin::sourceText), looked for in order. Returns false, with
 * `out_why` set, when one is not there -- which no session makes, since
 * the log holds the text the parser was given -- or when renderImage()
 * would. `clauses` is what World::snapshotChangeLog() gave with `log`.
 */
bool renderCompactImage( const std::vector<ChangeEntry>& log, uint64_t generation,
                         const std::vector<SnapshotClause>& clauses,
                         const ImageMeta& meta, const std::string& sessionOrigin,
                         std::string& out_text, std::string& out_why,
                         ImageStats* out_stats = NULL );

/**
 * Put `content` at `path` by writing `<path>.saving`, flushing it to disk,
 * and renaming it over `path` -- so `path` holds the old file or the new
 * one, never part of either (IMAGE-FORMAT.md section 9, gate G4.15).
 *
 * `beforeRename`, for tests: called once the temporary is on disk; when it
 * returns false the write stops there, as if the process had died, and the
 * temporary is left behind as a dead process would leave it.
 */
bool writeFileReplacing( const std::string& path, const std::string& content,
                         std::string& out_why,
                         const boost::function<bool ()>& beforeRename
                             = boost::function<bool ()>() );

/** Lower-case hex SHA-256 of `bytes` (FIPS 180-4). */
std::string sha256Hex( const std::string& bytes );


// ---------------------------------------------------------------------------
// Reading and loading an image (vault-unify-image-load.cpp)
// ---------------------------------------------------------------------------

/** `module 3`, `change 7`, or nothing. */
struct ImageRef {
    enum Kind { NONE, MODULE, CHANGE };
    ImageRef() : kind( NONE ), number( 0 ) {}
    ImageRef( Kind k, uint32_t n ) : kind( k ), number( n ) {}
    bool operator == ( const ImageRef& o ) const { return kind == o.kind && number == o.number; }
    bool operator != ( const ImageRef& o ) const { return !( *this == o ); }
    Kind     kind;
    uint32_t number;
};

/** A `@module` block, or the text of a `define` change. */
struct ImageText {
    ImageText() : moduleText( true ), policy( ChangeEntry::APPEND ), line( 1 ), errors( 0 ) {}
    std::string         origin;
    bool                moduleText;
    ChangeEntry::Policy policy;
    uint32_t            line;       //!< where `body` starts
    std::string         body;       //!< the bytes the block holds
    uint32_t            errors;     //!< as recorded; a replay compares
    ImageRef            importedBy; //!< modules only
    std::vector<std::string> aliases;

    /** The text exactly as it was parsed: `line - 1` newlines, then body. */
    std::string text() const { return std::string( line - 1, '\n' ) + body; }
};

struct ImageChange {
    enum Kind { DEFINE, ASSERT, RETRACT, UNDEFINE };
    ImageChange() : kind( DEFINE ), generation( 0 ), arity( 0 ), fromClause( 0 )
                  , after( 0 ), beforeModule( 0 ) {}
    Kind        kind;
    uint64_t    generation;
    ImageText   define;        //!< DEFINE
    std::string name;          //!< `keys`: ASSERT, RETRACT, UNDEFINE
    int         arity;
    std::string fact;          //!< ASSERT: the fact, as one statement
    ImageRef    from;          //!< RETRACT: the text or assert that made it
    uint32_t    fromClause;    //!< RETRACT from a text: which of its clauses
    ImageRef    during;        //!< the anchor, or NONE
    uint32_t    after;
    uint32_t    beforeModule;  //!< 0, or the import this came before
};

struct Image {
    Image() : generation( 0 ) {}
    ImageMeta                meta;
    uint64_t                 generation;
    std::vector<ImageText>   modules;   //!< module N is modules[N - 1]
    std::vector<ImageChange> changes;   //!< change N is changes[N - 1]
};

/**
 * Read an image's text, all of it, before anything is done with it.
 * Returns false, with `out_why` saying where and what, for anything that
 * is not exactly the format IMAGE-FORMAT.md section 4 describes -- an
 * unknown version first of all, which is refused on its first line -- so
 * a load either has the whole image or changes nothing.
 */
bool readImage( const std::string& bytes, Image& out_image, std::string& out_why );

/**
 * The end of every image renderImage() writes. A journal is an image
 * without it (IMAGE-FORMAT.md section 8): what is appended goes before it,
 * so it is never written, and readJournal() puts it back.
 */
extern const char* const kImageEnd;

/**
 * Read a journal: an image without its last line, as a session writes it
 * while the world changes. The process that wrote it may have been killed
 * in the middle of an append, so when the whole of it does not read, the
 * longest prefix that ends at a block's end and does read is taken, and
 * `out_droppedBytes` says how much was left out. Returns false, with
 * `out_why` saying why the whole would not read, when no such prefix does.
 */
bool readJournal( const std::string& bytes, Image& out_image,
                  uint64_t& out_droppedBytes, std::string& out_why );

/**
 * Append `content` to `path` and flush it to disk before returning, so a
 * write that returned is a write a power cut does not take back.
 */
bool appendFileDurably( const std::string& path, const std::string& content,
                        std::string& out_why );

struct ReplayReport {
    ReplayReport() : modules( 0 ), changes( 0 ), errors( 0 ) {}
    uint32_t modules;
    uint32_t changes;
    uint32_t errors;   //!< parse errors the replayed texts had
    /** Where the replay differed from what the image recorded, but loaded. */
    std::vector<std::string> warnings;
};

/**
 * Replace `rt`'s world with the one `image` describes: a fresh World,
 * the modules parsed into it and the changes applied in order, each
 * anchored change at its point of its text. No query runs and no file is
 * read; the image's files become the world's imports (engine item E13).
 * Installed before the replay, so parse diagnostics name the new world.
 *
 * On failure the previous world is installed again, unchanged, and
 * `out_why` says what in the image could not be replayed. Call on the
 * thread that parses, with no job running on the current world that the
 * caller still cares about.
 */
bool replayImage( RuntimeContext& rt, const Image& image,
                  ReplayReport& out_report, std::string& out_why );

} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_IMAGE_HPP
