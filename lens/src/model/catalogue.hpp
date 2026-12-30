#if !defined( _LENS_MODEL_CATALOGUE_HPP )
#define _LENS_MODEL_CATALOGUE_HPP

/**
 * @file catalogue.hpp
 *
 * The browser's left half -- gate G3, UI.md section 3:
 *
 *   Catalogue   module -> (name, arity) -> clause count, with builtins and
 *               synthesized clauses collapsed into counted stubs.
 *               Filter-as-you-type.
 *
 * and the definition half of the Source panel it drives.
 *
 * Grouping is by PROVENANCE (engine item E1), never by name. The engine
 * used to decide "not user code" from a `__` prefix, and a user predicate
 * called `__cache` vanished from `:list` for it; a catalogue that copied
 * that rule would copy the bug. The listing's Origin is the fact, so the
 * group is read off it.
 */

#include "editor.hpp"
#include "vault-unify-session.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

/** The catalogue as last listed, and the panel's own state over it. */
struct CatalogueState {
    std::vector<us::CatalogueEntry> entries;

    /**
     * Derived from `entries` once per listing by indexCatalogue(): the
     * display order, each entry's group, and its name in lower case for the
     * filter. Kept because catalogueRows() runs several times per keystroke
     * -- fold, cursor-following and the renderer each ask -- and re-sorting
     * five thousand keys every time is what put a keystroke over G3.5's
     * frame budget.
     */
    std::vector<int>         order;
    std::vector<std::string> groups;
    std::vector<std::string> lowerNames;

    /** The listing being assembled from pages; swapped in when complete. */
    std::vector<us::CatalogueEntry> incoming;

    /** A listing has been asked for and its last page has not arrived. */
    bool listingPending = false;

    /**
     * The world changed while a listing was in flight, so that listing may
     * predate the change. One more is asked for when it lands -- however
     * many changes there were, which is what keeps a burst of definitions
     * from becoming a burst of listings (G3.4).
     */
    bool dirty = false;

    /** At least one complete listing has arrived. */
    bool loaded = false;

    /** Filter-as-you-type (G3.5): a case-insensitive substring of the name. */
    std::string filter;

    /**
     * Groups whose open/closed state the user changed. Stored as the
     * DIFFERENCE from the default (stubs closed, modules open) so a group
     * that appears later starts the way groups of its kind start.
     */
    std::set<std::string> toggled;

    int selected = 0;
    int top = 0;

    /**
     * A predicate to select once a listing has it: one just defined, renamed
     * or brought back, whose row is not there yet. Empty name: none.
     */
    us::PredicateKey follow;
};

/** One line of the Catalogue panel. */
struct CatalogueRow {
    enum class Kind { Group, Predicate };

    Kind          kind = Kind::Predicate;
    std::string   group;       //!< the group this row is, or belongs to
    std::string   label;       //!< group name, or `name/arity`
    std::uint32_t count = 0;   //!< predicates in a group; clauses for a key
    int           entry = -1;  //!< index into CatalogueState::entries
    bool          open = false;
};

/** The group an entry belongs to, read off its provenance. */
std::string catalogueGroupOf( const us::CatalogueEntry& entry );

/** Recompute the derived index after `entries` changed. */
void indexCatalogue( CatalogueState& catalogue );

/**
 * Live clauses of a name/arity, over every module. The engine resolves a
 * goal by name and arity, so that is what "how many clauses" means to a
 * reader -- and after a redefinition the clauses may sit under a different
 * module's key than the ones they replaced.
 */
std::uint32_t clausesOf( const CatalogueState& c, const us::PredicateKey& key );

/** A builtin, or a helper the engine made: not the user's to change. */
bool isEnginesOwn( const us::Origin& origin );

/** Stubs -- builtins, synthesized -- start closed; everything else open. */
bool catalogueGroupOpensByDefault( const std::string& group );

/**
 * The rows the panel shows, in order. Grouped and collapsible with no
 * filter; with one, a flat list of every matching key, stubs included,
 * because a filter is how you find a builtin.
 *
 * One definition for fold, the scroll projection and the renderer.
 */
std::vector<CatalogueRow> catalogueRows( const CatalogueState& catalogue );

/** Rows of a Catalogue tile the list gets: one goes to the filter, if any. */
inline int catalogueListRows( int innerHeight, const CatalogueState& catalogue )
{
    const int reserved = catalogue.filter.empty() ? 0 : 1;
    return innerHeight > reserved ? innerHeight - reserved : 0;
}

/** What the Source panel shows of a definition the catalogue selected. */
struct SourceDefinition {
    bool             set = false;
    us::PredicateKey key;

    /** The definition being edited (G3.6). */
    EditBuffer       editor;
    std::vector<std::string> lines() const { return editor.lines(); }

    /**
     * The definition as the core holds it -- what the engine sent, or what
     * F3 last had accepted. Not the editor's text, which is the user's
     * edit: a world undo has to put back what WAS there (G3.8).
     */
    std::string      text;

    /** The editor's text when it last agreed with the core; `dirty` is
     * "differs from this", so typing a change and undoing it is clean. */
    std::string      baseline;
    us::Origin       origin;
    std::uint32_t    clauses = 0;

    /** The key whose `source` is in flight; an answer for any other is stale. */
    bool             pending = false;
    us::PredicateKey pendingKey;

    /**
     * Enter in the Catalogue sent the keyboard here ahead of the text it
     * asked for. Until that arrives the panel still holds the definition
     * before it, so keys are held off rather than let edit the wrong one.
     */
    bool             awaited = false;

    int top = 0;

    /** G3.3: the text differs from what the engine last sent. */
    bool dirty = false;

    /** G6.2: where each clause of `text` was written (SourceText::clauses). */
    std::vector<us::ClauseSpan> spans;

    /**
     * G6.2: the line of the text a halted query's goal is on, or -1. Shown
     * only while the text is the core's (`!dirty`): an edit moves lines,
     * and a mark on the wrong one would be worse than none.
     */
    int highlight = -1;

    /** F3 was pressed and the core has not answered the define yet. */
    bool redefinePending = false;

    /**
     * `source.new`: a blank definition, not yet any predicate's -- so `key`
     * is empty, and F3 defines rather than redefines. The first F3 the core
     * accepts names it: the Source panel then asks for that predicate's
     * text, as Enter in the Catalogue does, and is an ordinary definition.
     */
    bool fresh = false;

    /**
     * The text F3 last warned about: on a new predicate it names one that
     * exists, which replace would take away with no undo -- so F3 says so
     * and does nothing, and only a second F3 on the same text sends it.
     */
    std::string confirmedReplace;

    /**
     * Which OverwritePolicy F3 uses: kPolicyAppend, kPolicyReplace or
     * kPolicyFail. Replace by default, because editing a definition and
     * saving it means "this is the definition now" -- appending would leave
     * the old clauses answering beside the new ones.
     */
    int policy = 1;

    /**
     * The policy selector has the keyboard rather than the text: Up from
     * the first line reaches it, Down leaves it. Its own focus, so that F1
     * on it can explain the policies (G3 H) rather than the editor.
     */
    bool selectorFocused = false;
};

/** The policy indices F3 sends, in OverwritePolicy's order. */
constexpr int kPolicyAppend = 0;
constexpr int kPolicyReplace = 1;
constexpr int kPolicyFail = 2;

/** `append`, `replace`, `fail`: the selector's words for them. */
const char* policyName( int policy );

/** Rows of a Source tile the definition's lines get: a header and the
 * policy selector take the first two. */
inline int sourceTextRows( int innerHeight )
{
    return innerHeight > 2 ? innerHeight - 2 : 0;
}

} // namespace lens

#endif // _LENS_MODEL_CATALOGUE_HPP
