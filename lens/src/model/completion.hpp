#if !defined( _LENS_MODEL_COMPLETION_HPP )
#define _LENS_MODEL_COMPLETION_HPP

/**
 * @file completion.hpp
 *
 * Completion in the Source editor -- gate G3.6 part 3, UI.md section 3.1:
 * "predicate names from the catalogue, builtins from `describe()`, and
 * variables in scope in the buffer" -- and at the transcript's prompt.
 *
 * Pure: text, a point and the names lens knows in; candidates out. The
 * panel Tab was pressed in (Panel::complete) does the inserting and the
 * telling.
 *
 * What is completed is the NAME the point is at the end of -- Unify's
 * identifier rule, `[$a-zA-Z_][a-zA-Z_0-9]*`. A name beginning with `$` is
 * a variable and is completed from the variables of the CLAUSE the point is
 * in, since that is a Unify variable's whole scope: one clause's `$x` is
 * unrelated to the next one's. Anything else is completed from the
 * predicates. Inside a string or a comment nothing is completed: neither
 * is code, and what looks like a `$name` there is text.
 *
 * A clause ends, for this purpose, where the parser's `head ;` or
 * `head { body }` does: a `;` or a closing `}` with no parenthesis or
 * brace still open -- a map's braces in a head are inside its parentheses.
 * Strings and comments are skipped as the parser skips them, so a `;`
 * inside either ends nothing.
 */

#include "vault-unify-session.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace lens {

namespace us = vault::unify::session;

struct Completion {
    enum class Kind {
        Nothing,     //!< no name to complete here; `why` says what is
        Predicate,
        Variable,
        Any          //!< no name begun: every name there is (EmptyName::Offer)
    };

    Kind        kind = Kind::Nothing;
    std::string why;

    /** The name so far: from `begin` to the point. */
    std::size_t begin = 0;
    std::string prefix;

    /** Every name that begins with `prefix`: sorted, each once. */
    std::vector<std::string> candidates;

    /**
     * What the user is shown for them: `name/arity` for a predicate, one
     * per arity, so colour/1 and colour/2 are told apart; the name itself
     * for a variable.
     */
    std::vector<std::string> shown;

    /** The longest prefix every candidate shares; never shorter than `prefix`. */
    std::string common;
};

/** What a point with no name before it gets. */
enum class EmptyName {
    Refuse,   //!< Kind::Nothing
    Offer     //!< Kind::Any: every name but those beginning with `_`
};

/**
 * What Tab at `point` would complete in `text`, against `predicates` --
 * the catalogue's and the builtins, in any order, repeats allowed -- and
 * `words`, names without an arity (the language's reserved words). A word
 * that is a predicate too is shown as the predicate.
 */
Completion completeAt( const std::string& text, std::size_t point,
                       const std::vector<us::PredicateKey>& predicates,
                       const std::vector<std::string>& words = {},
                       EmptyName empty = EmptyName::Refuse );

/**
 * The distinct `$variables` of the clause the point is in, sorted -- every
 * occurrence counted except the name the point is at the end of, which is
 * what is being typed, not something to offer back.
 */
std::vector<std::string> variablesInScope( const std::string& text,
                                           std::size_t point );

/**
 * `text` with its comments turned to spaces and its strings' contents to
 * `x`, byte for byte, so what is left can be read with no state: a string
 * argument is still one argument, and a comma in one separates nothing.
 */
std::string codeOnly( const std::string& text );

/**
 * The `name/arity` each top-level clause of `text` defines, in order,
 * repeats included; `query { ... }` blocks define nothing. The same scan as
 * completion's, so a `;` in a string or a comment ends no clause. A head
 * the scan cannot read -- text half typed -- is left out: this is for
 * `source.new`'s "that name exists" check, which the engine's own answer
 * backs, not a parser.
 */
std::vector<us::PredicateKey> clauseHeads( const std::string& text );

} // namespace lens

#endif // _LENS_MODEL_COMPLETION_HPP
