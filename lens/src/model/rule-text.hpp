#if !defined( _LENS_MODEL_RULE_TEXT_HPP )
#define _LENS_MODEL_RULE_TEXT_HPP

/**
 * @file rule-text.hpp
 *
 * Where a definition's text names a predicate: the heads of its clauses and
 * the goals in their bodies -- what "Rename rule" changes, and how it finds
 * the rules that still call the old name.
 *
 * Only where the name IS a predicate. In
 *
 *     likes( $x ) { fruit( $x ); eats( bob, fruit( $x ) ); print( "fruit" ); }
 *
 * the first `fruit( $x )` is a call; the second is a term handed to eats/2,
 * the third a string. Renaming those too would change what the rule says.
 *
 * Goals, by the language's grammar: a statement of a body or of a query; the
 * condition of an `if`; the parts of a `for`; findall's second argument; and
 * the fact `assert` and `retract` are given, which is a clause of that
 * predicate. `!` before any of them changes nothing.
 *
 * Pure, and a scan rather than a parser, as completion.hpp's is: text the
 * engine took is read right, and half-typed text is read as far as it goes.
 */

#include "vault-unify-session.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

/** One place a text names a predicate. */
struct RuleName {
    std::size_t      begin = 0;    //!< the name's bytes: [begin, end)
    std::size_t      end = 0;
    us::PredicateKey key;          //!< name and arity; no module
    bool             head = false; //!< it is defined here, not called
};

/** Every one, in the text's order. */
std::vector<RuleName> ruleNames( const std::string& text );

/** `text` with `key` called `name` instead, wherever it is a head or a goal. */
std::string renamedRule( const std::string& text, const us::PredicateKey& key,
                         const std::string& name );

/** Whether a goal in `text` calls `key`. */
bool callsRule( const std::string& text, const us::PredicateKey& key );

/** What the language takes as a predicate's name: `[a-zA-Z_][a-zA-Z_0-9]*`. */
bool isRuleName( const std::string& name );

} // namespace lens

#endif // _LENS_MODEL_RULE_TEXT_HPP
