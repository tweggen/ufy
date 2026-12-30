#if !defined( _LENS_MODEL_RULE_CHANGE_HPP )
#define _LENS_MODEL_RULE_CHANGE_HPP

/**
 * @file rule-change.hpp
 *
 * Renaming and deleting a rule, step by step.
 *
 * The session has no rename, and needs none: it is `source` (the text as the
 * core holds it), `define` of that text under its new name, and `undefine`
 * of the old one -- each sent when the one before it was answered, so a text
 * the core refuses leaves the old rule standing. Undo is the same requests
 * backwards (undo.hpp), one entry for all of it.
 *
 * Then the other rules' texts are read for calls of the name that is gone,
 * and those are listed. They are not changed: that is the user's to decide.
 */

#include "vault-unify-session.hpp"

#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

struct RuleChange {
    enum class Kind { Rename, Delete };

    /** What it is waiting for. */
    enum class Stage {
        Idle,        //!< nothing: no change is under way
        Fetching,    //!< the rule's text
        Defining,    //!< the renamed text's define
        Removing,    //!< the old name's undefine
        Looking      //!< the other rules' texts; the change itself is done
    };

    Kind  kind = Kind::Rename;
    Stage stage = Stage::Idle;

    us::PredicateKey key;        //!< the rule, as it was
    std::string      newName;    //!< Rename from the menu; else empty

    /** Rename by F3: `newText` is what the user typed, not derived. */
    bool             edited = false;
    std::string      newText;
    us::Origin       newOrigin;

    std::string      oldText;    //!< for undo
    us::Origin       oldOrigin;

    /** Why undo could not bring it back exactly; empty if it can. */
    std::string      obstacle;

    std::vector<us::PredicateKey> created;   //!< what the define added

    us::RequestId    req = us::kNoRequest;   //!< the one it waits for

    /** Looking: what is still to be asked, and asked and not answered. */
    std::vector<us::PredicateKey> toLook;
    std::set<us::RequestId>       looking;
    std::vector<std::string>      callers;

    /** What happened, and what the status line said of it when it was done. */
    std::string      label;
    std::string      outcome;

    /** Texts asked for at a time: a world can hold thousands of rules. */
    static constexpr std::size_t kLookAtOnce = 32;

    bool busy() const { return stage != Stage::Idle; }

    /** The world is between the old name and the new: nothing else may
     *  change it, undo and F3 included. */
    bool changing() const { return busy() && stage != Stage::Looking; }
};

} // namespace lens

#endif // _LENS_MODEL_RULE_CHANGE_HPP
