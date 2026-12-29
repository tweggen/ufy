#if !defined( _LENS_MODEL_PANEL_KIT_HPP )
#define _LENS_MODEL_PANEL_KIT_HPP

/**
 * @file panel-kit.hpp
 *
 * What the shell and the panels share: small helpers that used to be local
 * to model.cpp and view.cpp, from before the panels were modules
 * (module.hpp). Internal to lens -- a module of its own is welcome to use
 * them, but the contract it is held to is module.hpp's.
 */

#include "model.hpp"

#include <string>
#include <vector>

namespace lens {

// -- keys and lists ----------------------------------------------------------

/** UI.md section 4: Esc cancels the innermost thing, C-g aborts. */
bool isCancel( const Key& key );

/**
 * Where a list cursor goes for one movement key, or -1 if the key is not a
 * movement -- Up, Down, the page keys, Home and End, the same in every list.
 */
int moveListCursor( const Key& key, int cursor, int total, int page );

/**
 * Bring the focused panel's viewport back onto its cursor: the shell's own
 * palette, or the panel's followCursor() -- called after every key that
 * moves a selection.
 */
void followCursor( Model& model, Buffer& buffer );

/** Run a registered command by id, as its key would. */
std::vector<CommandRequest> runCommand( Model& model, const char* id );

// -- tiles ---------------------------------------------------------------------

void focusBuffer( Model& model, BufferId buffer );
bool panelOnScreen( const Model& model, PanelKind kind );
bool kindOnScreen( const Model& model, PanelKind kind );

/** Show a `kind` panel without taking focus from where the user is. */
void revealPanel( Model& model, PanelKind kind );

// -- queries -------------------------------------------------------------------

bool hasLiveQuery( const Model& model );
std::vector<CommandRequest> cancelLiveQuery( Model& model );

/** F5: run the transcript line under the cursor again -- traced, for F9. */
std::vector<CommandRequest> rerunTranscriptLine( Model& model, bool traced = false );

// -- completion ----------------------------------------------------------------

/** Every predicate that can be called: the catalogue's and the builtins. */
std::vector<us::PredicateKey> callablePredicates( const Model& model );

// -- drawing -------------------------------------------------------------------

/** Two lines saying what an empty panel is for and how to fill it. */
void drawEmpty( CellGrid& grid, const Rect& inner, const char* what,
                const char* how );

/** `text` cut to `width` columns from the FRONT, marked with an ellipsis. */
std::string elideFront( const std::string& text, int width );

// -- what a module declares ------------------------------------------------------

/** Bind `keys` (as the keymap spells them) to `commandId`. */
void bindDefault( Keymap& keymap, const char* keys, const char* commandId );

/** One help topic, as the shell's own are written. */
void addTopic( std::vector<HelpTopic>& topics, const char* id, const char* title,
               const std::vector<std::string>& lines );

} // namespace lens

#endif // _LENS_MODEL_PANEL_KIT_HPP
