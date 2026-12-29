#if !defined( _LENS_MODREG_PROFILE_HPP )
#define _LENS_MODREG_PROFILE_HPP

/**
 * @file profile.hpp
 *
 * Key profiles: a named set of bindings laid over the stock ones, chosen
 * with `profile = "borland"` in lens.toml or `--profile borland`.
 *
 * A switch rather than a few extra keys, because the two traditions want the
 * same keys for different things: M-x is the command palette to one and
 * "leave" to the other. So a profile REPLACES -- it takes the stock key of a
 * command it gives a new one, and finds a new key for a command it displaces
 * -- and the help, the menus and the hint line, which are all generated or
 * respelled from the keymap in effect (Keymap::respell), follow it.
 *
 * Applied after the stock bindings and the modules', and before lens.toml's
 * `[keys]`, so a user's own bindings win over the profile's.
 */

#include "command.hpp"
#include "keymap.hpp"

#include <string>
#include <vector>

namespace lens {

struct ProfileBinding {
    const char* keys;
    const char* command;   //!< empty: the profile leaves this key unbound
};

/** "emacs", the stock bindings, first; then the others. */
std::vector<std::string> keyProfileNames();

bool isKeyProfile( const std::string& name );

/** What `name` changes. Empty for "emacs", and for a name nobody knows. */
std::vector<ProfileBinding> keyProfileBindings( const std::string& name );

/**
 * Lay profile `name` over `keymap`. A command nobody registered -- its module
 * is not linked in -- is passed over, and its key left as it was.
 *
 * @return an empty string, or why not: an unknown name, or a binding the
 *     keymap refused.
 */
std::string applyKeyProfile( const std::string& name, const CommandTable& commands,
                             Keymap& keymap );

} // namespace lens

#endif // _LENS_MODREG_PROFILE_HPP
