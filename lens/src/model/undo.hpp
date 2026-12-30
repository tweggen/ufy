#if !defined( _LENS_MODEL_UNDO_HPP )
#define _LENS_MODEL_UNDO_HPP

/**
 * @file undo.hpp
 *
 * World undo -- gate G3.8, UI.md section 8.
 *
 * lens keeps the stack, not the core, and every inverse is an ordinary
 * Session request: `define( old text, old origin, ReplacePredicates )` puts
 * a redefined predicate back, `undefine( key )` takes away one the edit
 * added. So undo works against any core behind the boundary, and needs
 * nothing the boundary does not already say.
 *
 * "Bounded and honest" is the rule. An entry whose inverse would not put
 * the world back exactly is MARKED, with the reason, and undo stops at it
 * rather than skipping past or half-applying it:
 *
 *   - its own text ran a query (`Defined::queriesRun`): what that printed,
 *     asserted or sent cannot be taken back by retracting clauses;
 *   - the edit touched clauses lens had not fetched: a predicate with
 *     clauses in another module, one asserted at run time (no text), or a
 *     second predicate the edited text happened to redefine;
 *   - the world moved under it afterwards in a way lens did not make: a
 *     query asserted or retracted (seen as a world generation lens's own
 *     requests do not account for), or a define at the prompt touched one
 *     of its predicates.
 */

#include "vault-unify-session.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <set>
#include <string>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

/** One request that takes part of an entry back. */
struct UndoInverse {
    enum class Kind { Define, Undefine };
    Kind             kind = Kind::Define;
    std::string      text;     //!< Define: the old definition, as the core kept it
    us::Origin       origin;   //!< Define: where the old clauses came from
    us::PredicateKey key;      //!< Undefine: the predicate to remove
};

/** One world change that can (perhaps) be taken back. */
struct UndoEntry {
    std::string label;                 //!< "colour/1 redefined"
    us::PredicateKey key;              //!< the predicate the Source panel showed
    std::vector<UndoInverse> inverse;
    /** Every predicate the change touched, by name and arity. */
    std::vector<us::PredicateKey> touched;
    /** A rename or a delete: undone, the Catalogue goes back to `key`. */
    bool ruleChange = false;
    us::PredicateKey renamedTo;        //!< a rename: what `key` is called now
    bool undoable = true;
    std::string reason;                //!< why not, when !undoable
};

/** The F3 that has been sent and not yet answered. */
struct UndoCapture {
    bool             active = false;
    us::RequestId    req = us::kNoRequest;
    us::PredicateKey key;
    std::string      oldText;
    us::Origin       oldOrigin;
    std::string      newText;
    /** Set before sending when the capture is already known not to be enough. */
    std::string      reason;
    /** The text was `source.new`'s: no predicate's old text to put back. */
    bool             fresh = false;
};

struct WorldUndoState {
    /** UI.md section 8: bounded. G3.7's memory bound B3 assumes this depth. */
    static constexpr std::size_t kDepth = 100;

    std::deque<UndoEntry> entries;     //!< back() is the newest

    UndoCapture capture;

    /** The inverse requests of the undo in progress, not yet answered. */
    std::set<us::RequestId> undoing;
    std::uint32_t undoErrors = 0;
    bool undoPending = false;

    /**
     * World requests lens sent that the core has not answered. While one
     * is outstanding a generation advance is lens's own doing.
     */
    std::set<us::RequestId> outstanding;

    /** The newest world generation lens can account for. */
    us::Gen knownGeneration = 0;
};

/** Mark every entry not undoable, keeping the first reason each was given. */
void markAllNotUndoable( WorldUndoState& undo, const std::string& reason );

/** Name and arity agree; the module is where, not what. */
bool samePredicate( const us::PredicateKey& a, const us::PredicateKey& b );

} // namespace lens

#endif // _LENS_MODEL_UNDO_HPP
