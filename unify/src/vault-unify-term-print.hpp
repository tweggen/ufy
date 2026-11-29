#if !defined( _VAULT_UNIFY_TERM_PRINT_HPP )
#define _VAULT_UNIFY_TERM_PRINT_HPP

/**
 * @file vault-unify-term-print.hpp
 *
 * Engine item E6 -- canonical printing of ground terms, so an image can
 * write back the one part of a world that never had source text: the facts
 * a running program asserted (plans/todo/lens/IMAGE-FORMAT.md section 3.1).
 *
 * The promise is the round trip: the parser reads the text back to a term
 * of the same shape, name for name. Nothing weaker is any use to an image
 * -- a fact that reloads as something else is a world that changed while
 * nobody was looking -- so a term this cannot write faithfully is REFUSED,
 * with the reason, never approximated. `Clause::toString()` is not this:
 * it prints the engine's debug form, which the parser does not read.
 *
 * The engine has no types at term level (vault-unify-term-value.hpp): `1`,
 * `red` and `"red"` parse to the same 0-arity ConsTerm. So a name is
 * written bare when the parser would read it back bare -- an identifier, a
 * run of digits, a `-` and digits -- and quoted otherwise, which reads back
 * to the same name.
 *
 * Refused, because no spelling reads back to them:
 *   - an unbound variable: the term is not ground;
 *   - a name beginning with `$`, which the parser turns into a variable
 *     however it is written, quotes included;
 *   - `cut` with no arguments, and `assert` or `retract` with one: the
 *     parser renames those to its builtins (`__builtin_cut`, ...) wherever
 *     they appear;
 *   - a string a literal cannot hold: a control character written `\xHH`
 *     and followed by a hex digit would read back as one wider escape.
 *
 * Everything else is written in prefix form, `__builtin_arith( "-", 0, 3 )`
 * included: the parser builds exactly that term from that text, as it does
 * from `0 - 3`.
 */

#include <vault-unify.hpp>

#include <string>

namespace vault {
namespace unify {

/**
 * The canonical text of a ground term. Returns false, with `out_why` set
 * and `out_text` unspecified, when the term cannot be written so that it
 * reads back as itself.
 */
bool printGroundTerm( const AbstractTerm* pTerm,
                      std::string& out_text, std::string& out_why );

/** A fact: the head's canonical text and `;` -- `volume( hall, 9 );`. */
bool printGroundFact( const ConsTerm* pHead,
                      std::string& out_text, std::string& out_why );

} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_TERM_PRINT_HPP
