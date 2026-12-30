#if !defined( _LENS_MODEL_MODULE_HPP )
#define _LENS_MODEL_MODULE_HPP

/**
 * @file module.hpp
 *
 * IDE modules -- UI.md section 7, requirement (f), gate G9.
 *
 * Everything a tile can show is a module: the nine panels lens ships
 * (src/panels/) and anything added later (src/modules/). None is privileged
 * in the code -- UI.md section 3 -- because the shell reaches every one of
 * them the same way, through this interface and the registry below. It
 * knows that tiles exist, not what is in them.
 *
 * WHAT A MODULE GETS, without lens changing: commands -- and through the
 * command table, menu entries, `M-x` entries and hint-line keys --, default
 * key bindings (which lens.toml can rebind like any other), help topics,
 * tiles (`Panel`), every session event, and I/O done for it by the app
 * (onLocalAnswer).
 *
 * WHAT IT OWES: help text for every command (the command table refuses one
 * without), and purity -- `view` performs no I/O and `fold` does not block.
 * Both are given a model and return; neither may reach anything else.
 *
 * Registration is static, at link time: a module's translation unit says
 * LENS_MODULE( TheModule ), and its directory's CMakeLists.txt makes it an
 * object library with lens_module(), so the linker cannot drop it. Adding a
 * module is a directory and one add_subdirectory line in lens/CMakeLists.txt
 * -- no existing source file -- which is the claim G9.1 tests by diffing the
 * tree.
 *
 * Where the STATE lives. Modules are singletons and hold none: everything
 * they show lives in the Model, so `view` stays a function of the model and
 * nothing else. The panels lens ships keep theirs in the Model's own members
 * -- results, the catalogue, the debugger -- because several panels share
 * them, and the session's events are folded into those by the Model. A
 * module of its own asks for a slot: makeState() once, then
 * Model::moduleState(id).
 */

#include "model.hpp"   /* Model, Buffer, PanelKind, ModuleState */

#include <memory>
#include <string>
#include <vector>

namespace lens {

/**
 * One kind of tile.
 *
 * The pure pair of ARCHITECTURE section 4 -- `fold` and `view` -- plus what
 * the shell has to ask of any panel: its title, the help topic F1 opens on
 * it, and how its viewport follows its cursor.
 */
class Panel {
public:
    virtual ~Panel() = default;

    virtual PanelKind kind() const = 0;

    /** What its tile's border says when the shell opens one (showPanel). */
    virtual std::string title() const = 0;

    /** The topic F1 opens while it has focus. */
    virtual std::string helpTopic( const Model& model, const Buffer& buffer ) const = 0;

    /**
     * A key no binding claimed, while it has focus.
     *
     * Must not block and must not perform I/O: what it wants done it
     * returns, as requests, for the composition root to issue.
     */
    virtual std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                              const Key& key ) const = 0;

    /**
     * Tab (`edit.complete`), while it has focus: complete the name before
     * the cursor. False if there is no text being typed here to complete,
     * and Tab moves to the next tile instead -- what every panel without a
     * text of its own does.
     */
    virtual bool complete( Model& model, Buffer& buffer ) const;

    /**
     * Bring the viewport back onto the cursor after a key moved it -- see
     * scroll.hpp. `inner` is the tile's content rectangle. A panel that does
     * not scroll leaves it alone.
     */
    virtual void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const;

    /**
     * Where the viewport sits, for the interaction suite: false for a panel
     * that does not scroll.
     */
    virtual bool observeScroll( const Model& model, const Buffer& buffer,
                                const Rect& inner, ScrollView& out ) const;

    /** Whether Shift+F10 opens a menu here. Asked for every frame's hint
     *  line, so it is not for looking through a list to decide. */
    virtual bool hasLocalMenu() const;

    /**
     * That menu, while it has focus: commands for what is selected, and
     * where that is on the screen.
     */
    virtual LocalMenu localMenu( const Model& model, const Rect& inner ) const;

    /** Draw into `inner`, the tile's content. No I/O. */
    virtual void view( CellGrid& grid, const Model& model, const Buffer& buffer,
                       const Rect& inner, bool focused ) const = 0;
};


struct ModuleInfo {
    std::string id;      //!< also its state's key
    std::string title;

    /**
     * Where it stands among the modules: commands register in this order,
     * which is the order of the menus, `M-x` and the generated key page.
     * The panels lens ships use 100 to 900; a module of its own takes the
     * default and comes after them.
     */
    int order = 1000;
};


class Module {
public:
    virtual ~Module() = default;

    virtual ModuleInfo info() const = 0;

    /** Its commands. A rejected one is a startup error, as for the shell's. */
    virtual void registerCommands( CommandTable& commands ) const;

    /** Its default key bindings, before any config file has its say. */
    virtual void bindKeys( Keymap& keymap ) const;

    /** Its help topics, reachable through F1 and every `[[link]]`. */
    virtual std::vector<HelpTopic> helpTopics() const;

    /** The kinds of tile it provides. Owned by the module; never null. */
    virtual std::vector<const Panel*> panels() const;

    /**
     * Every session event, after the Model has folded it. Pure, like fold:
     * what it wants issued goes in through Model::queueRequest().
     */
    virtual void onSessionEvent( Model& model, const us::Event& event ) const;

    /**
     * The answer to I/O it asked the app for -- a `file.read` or
     * `file.list` request with CommandRequest::module set to its id (see
     * LocalAnswer). This is the only way a module touches anything outside
     * the model: `view` and `fold` may not (G9.3). Pure, like fold; what it
     * wants next it queues with Model::queueRequest().
     */
    virtual void onLocalAnswer( Model& model, const LocalAnswer& answer ) const;

    /** Its state's first value; null for a module that keeps none. */
    virtual std::unique_ptr<ModuleState> makeState() const;
};


/** Every registered module, in ModuleInfo::order, then by id. */
const std::vector<const Module*>& modules();

/** The panel that draws `kind`, or null for the shell's own (help is not). */
const Panel* panelFor( const PanelKind& kind );

/** What LENS_MODULE expands to: registers one module at static init. */
class ModuleRegistrar {
public:
    explicit ModuleRegistrar( std::unique_ptr<Module> module );
};

#define LENS_MODULE_JOIN2( a, b ) a##b
#define LENS_MODULE_JOIN( a, b ) LENS_MODULE_JOIN2( a, b )

/** Register `Type`, a Module with a default constructor. Once per module. */
#define LENS_MODULE( Type )                                                   \
    static const ::lens::ModuleRegistrar LENS_MODULE_JOIN( lensModule_, __LINE__ )( \
        std::unique_ptr<::lens::Module>( new Type() ) )

} // namespace lens

#endif // _LENS_MODEL_MODULE_HPP
