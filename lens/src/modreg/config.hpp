#if !defined( _LENS_MODREG_CONFIG_HPP )
#define _LENS_MODREG_CONFIG_HPP

/**
 * @file config.hpp
 *
 * `lens.toml` -- ARCHITECTURE.md section 7's config file, gate G9.2's
 * "config-file rebinding".
 *
 * Pure: it parses text and applies it to a keymap, and reads no file -- the
 * composition root does that (app/main.cpp), which is what lets this be
 * tested with strings. The format is the part of TOML a config of this size
 * needs, so a user who knows TOML is not surprised and lens needs no TOML
 * library:
 *
 *     # comments, to the end of the line
 *     profile = "borland"       # the key profile (profile.hpp), before any table
 *     [keys]
 *     "C-c t" = "tests.run"     # bind: this key now runs that command
 *     F6 = "window.focus-next"  # a bare key, where it is one word
 *     "F2" = ""                 # unbind: F2 now does nothing
 *
 * Keys are spelled as the keymap prints them -- the same spelling help and
 * the hint line show, so a binding a user reads is one they can type here.
 * A binding replaces whatever the key ran before; it adds a key for the
 * command rather than moving it, as in Emacs. The command can be anyone's:
 * the shell's, a panel's, or a module lens has never heard of -- which is
 * the point of G9.2.
 *
 * Every problem is reported with its line, and none stops lens: a config
 * with a typo in it costs the line with the typo, not the session.
 */

#include "command.hpp"
#include "keymap.hpp"

#include <string>
#include <vector>

namespace lens {

/** One `key = "value"` line, and the table it was under. */
struct ConfigEntry {
    std::string table;   //!< "keys" for `[keys]`; empty before any header
    std::string key;
    std::string value;
    int         line = 0;
};

struct Config {
    std::vector<ConfigEntry> entries;

    /** `name:line: what` for each line that could not be read. */
    std::vector<std::string> problems;
};

/** Parse `text`; `name` is what problems call it (usually its path). */
Config parseConfig( const std::string& text, const std::string& name );

/**
 * Apply `profile`, then the `[keys]` table, to `keymap` -- so a user's own
 * bindings win over the profile's. A `profile` that is not empty is used
 * instead of the file's: it is the command line's.
 *
 * @return one `name:line: what` per binding that could not be made -- a key
 *     that does not parse, a command nobody registered, a key that is a
 *     prefix of another binding -- and per table lens does not know.
 */
std::vector<std::string> applyConfig( const Config& config, const std::string& name,
                                      const CommandTable& commands, Keymap& keymap,
                                      const std::string& profile = std::string() );

} // namespace lens

#endif // _LENS_MODREG_CONFIG_HPP
