#if !defined( _VAULT_UNIFY_CHANGE_LOG_HPP )
#define _VAULT_UNIFY_CHANGE_LOG_HPP

/**
 * @file vault-unify-change-log.hpp
 *
 * The world's ordered change log -- plans/todo/lens/IMAGE-FORMAT.md
 * section 3, gate G4.
 *
 * An image is replay: the texts the world was built from, parsed again, and
 * every mutation since, applied again in the order it happened. This is the
 * record that makes that possible. It is kept by the World itself, at the
 * choke points every mutation already passes through, under the lock those
 * choke points already hold -- so its order IS the world's order, whichever
 * thread mutated:
 *
 *   TEXT      a segment parsed into the world: a `define`, or a file an
 *             `import` read. Its text exactly as parsed, where it came from,
 *             and the overwrite policy it was applied under. The clauses it
 *             appended are its clauses, numbered from 1 in append order --
 *             desugared ones included, since parsing the text again makes
 *             them again in the same order.
 *   ASSERT    a fact a running query asserted.
 *   RETRACT   a clause a running query retracted, named by where it came
 *             from (which text and which of its clauses, or which ASSERT),
 *             because that names it again after a replay and nothing about
 *             the clause's shape would.
 *   UNDEFINE  a predicate retired as a whole.
 *
 * What a TEXT's policy does (retiring the predicates a ReplacePredicates
 * text redefines, or taking back a replacement that did not parse) is part
 * of that TEXT and not logged again: replaying the text under its policy
 * does it again.
 *
 * Queries are not in the log, only what they did to the world. A query is
 * an event, not state; on load the startup goal is the one that runs.
 *
 * WHERE a mutation happened matters as much as what. A query that a module
 * text launches runs on the worker WHILE the parser goes on appending that
 * text's later clauses, so its assert can land between two of them -- and
 * since definition order is trial order, replaying it after the whole text
 * would reorder the predicate. So every entry made while a text is open
 * records that text and how many clauses it had appended by then; a loader
 * applies it at exactly that point. An imported text is anchored the same
 * way inside the text that imported it.
 *
 * Nothing here is engine-specific in what it records; it is the engine's
 * own vocabulary (Clause pointers) only in how it holds it.
 */

#include <boost/shared_ptr.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace vault {
namespace unify {

class Clause;

struct ChangeEntry {
    enum Kind {
        TEXT,
        ASSERT,
        RETRACT,
        UNDEFINE
    };

    /** How a TEXT was applied. */
    enum Policy {
        APPEND,
        REPLACE_PREDICATES
    };

    ChangeEntry()
        : kind( TEXT )
        , generation( 0 )
        , duringEntry( 0 )
        , duringAfter( 0 )
        , moduleText( true )
        , policy( APPEND )
        , clauses( 0 )
        , errors( 0 )
        , open( false )
        , wholeFile( false )
        , pClause( NULL )
        , targetEntry( 0 )
        , targetOrdinal( 0 )
        , arity( 0 )
        , retired( 0 )
    {
    }

    Kind     kind;

    /**
     * The world generation when the entry was made: for a TEXT, when it was
     * opened; for the others, the generation the mutation itself created.
     */
    uint64_t generation;

    /**
     * The innermost TEXT open when this entry was made (1-based), and how
     * many clauses that text had appended by then. 0 for an entry made with
     * no text open. For a TEXT, its parent: the text whose `import` read it.
     */
    uint32_t duringEntry;
    uint32_t duringAfter;

    // -- TEXT ----------------------------------------------------------------

    /** The segment exactly as it was parsed. Shared, so a snapshot is cheap. */
    boost::shared_ptr<const std::string> text;

    /** The URI of the segment's FileDebugInfo: where its clauses say they are from. */
    std::string uri;

    /** A module's text (true) or one typed at a prompt (false). */
    bool     moduleText;
    Policy   policy;

    /** How many clauses this text itself appended (not its imports'). */
    uint32_t clauses;
    uint32_t errors;
    bool     open;

    /**
     * `text` is all of the file `uri` names, as it was read: an import, an
     * insert, an image's `@module`. False for a text that only says it is
     * from there -- an undo putting one predicate back.
     */
    bool     wholeFile;

    /**
     * Other spellings an `import` reached this text by: a second `import`
     * of the same file under a path that canonicalised to it, which the
     * engine's once-registry answered without reading anything. A loader
     * that cannot canonicalise (the files need not exist) needs them.
     */
    std::vector<std::string> aliases;

    // -- ASSERT, RETRACT -----------------------------------------------------

    /** The asserted clause; the retracted one. Owned by the World. */
    const Clause* pClause;

    /** RETRACT: the retracted clause's provenance -- entry and ordinal. */
    uint32_t targetEntry;
    uint32_t targetOrdinal;

    // -- UNDEFINE ------------------------------------------------------------

    std::string name;
    int         arity;
    uint32_t    retired;
};


/**
 * A clause as World::snapshotChangeLog() found it: every clause a text or
 * an assert appended, retired or not, in the order of the clause store --
 * which is trial order -- and whether it was live at the snapshot's
 * generation. What `save --compact` folds the log into
 * (IMAGE-FORMAT.md section 3).
 */
struct SnapshotClause {
    SnapshotClause() : pClause( NULL ), live( false ) {}
    SnapshotClause( const Clause* p, bool l ) : pClause( p ), live( l ) {}
    const Clause* pClause;   //!< owned by the World, which never frees one before it goes
    bool          live;
};


/**
 * The log itself. Every member must be called with World::clauseDbMutex()
 * held; World's own methods are the only callers and take it.
 */
class ChangeLog {
public:
    ChangeLog() {}

    /** Open a TEXT nested in whatever text is open now. Returns its id. */
    uint32_t openText( bool moduleText, const std::string& uri,
                       const boost::shared_ptr<const std::string>& text,
                       ChangeEntry::Policy policy, uint64_t generation,
                       const std::string& canonicalKey, bool wholeFile );

    /** Close the innermost open TEXT, which must be `id`. */
    void closeText( uint32_t id, uint32_t errors );

    /**
     * Account for a clause being appended, and say where it came from: an
     * asserted clause is a new ASSERT entry, which names it alone (ordinal
     * 0); any other is the next clause of the innermost open text. With no
     * text open -- the builtins World::init() makes, a program unify-run
     * parses -- it belongs to nothing, and both outputs are 0.
     */
    void noteAppend( const Clause* pClause, bool asserted, uint64_t generation,
                     uint32_t& out_entry, uint32_t& out_ordinal );

    void noteRetract( const Clause* pClause, uint32_t targetEntry,
                      uint32_t targetOrdinal, uint64_t generation );

    void noteUndefine( const std::string& name, int arity, uint32_t retired,
                       uint64_t generation );

    /** An `import` of `canonicalKey`, answered by the once-registry. */
    void noteImportAlias( const std::string& canonicalKey,
                          const std::string& resolvedPath );

    /** The innermost open TEXT and its clause count; 0, 0 if none is open. */
    void position( uint32_t& out_entry, uint32_t& out_clauses ) const;

    const std::vector<ChangeEntry>& entries() const { return m_entries; }

private:
    ChangeEntry& entry( uint32_t id ) { return m_entries[ id - 1 ]; }
    void anchor( ChangeEntry& e );

    std::vector<ChangeEntry> m_entries;
    std::vector<uint32_t>    m_open;        //!< open TEXT ids, innermost last
    std::map<std::string, uint32_t> m_canonical;
};

} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_CHANGE_LOG_HPP
