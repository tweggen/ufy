#if !defined( _LENS_MODEL_KEY_SCRIPT_HPP )
#define _LENS_MODEL_KEY_SCRIPT_HPP

/**
 * @file key-script.hpp
 *
 * Key scripts -- what `--script FILE` replays and every golden screen is
 * made of (gate G1.7). Parsed here, from text, rather than in the app from
 * a file, so that whatever replays one -- the app, or a module running the
 * golden corpus in-process (G9) -- reads it the same way.
 *
 * One step per line: a key sequence as the keymap spells it (`C-x 2`,
 * `Tab`, `F1`), `type TEXT` for literal text one key per character, or
 * `resize COLSxROWS`. Blank lines and `#` comments are skipped -- except in
 * a `type` line, where a `#` is text.
 */

#include "../modreg/keymap.hpp"

#include <string>
#include <vector>

namespace lens {

/**
 * One step of a key script.
 *
 * `resize COLSxROWS` is a step too, not just keys: G1.3's claim is about
 * what a resize does to a layout, and a script that could only type keys
 * could not express it. It also makes the 80x24 degradation reproducible
 * from a file rather than from remembering to pass a different --geometry.
 */
struct ScriptStep {
    enum class Kind { Keys, Resize };
    Kind   kind = Kind::Keys;
    KeySeq keys;
    int    width = 0;
    int    height = 0;
};

/** `COLSxROWS`; false unless both are positive. */
bool parseGeometry( const std::string& text, int& out_w, int& out_h );

/**
 * The steps of the script `text`. `path` names it in error messages, which
 * say `path:line:` and what could not be read.
 */
bool parseKeyScript( const std::string& text, const std::string& path,
                     std::vector<ScriptStep>& out_steps, std::string& out_error );

} // namespace lens

#endif // _LENS_MODEL_KEY_SCRIPT_HPP
