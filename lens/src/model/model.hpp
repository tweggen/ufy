#if !defined( _LENS_MODEL_MODEL_HPP )
#define _LENS_MODEL_MODEL_HPP

/**
 * @file model.hpp
 *
 * The environment's state, and the pure state machine over it --
 * ARCHITECTURE.md section 4:
 *
 *     fold : (Model, Event) -> (Model, [Request])
 *     view : (Model, Geometry) -> CellGrid
 *
 * `fold` is total, free of I/O, and returns the requests it wants issued
 * rather than issuing them. `view` is pure. Together they mean everything
 * the environment can do has a deterministic test that needs no terminal, no
 * pty and no timing -- which is not a testing convenience bolted on
 * afterwards but the reason the layering is worth enforcing at all.
 *
 * This is the G1 shape of the model: tiles, buffers, focus, and the four
 * frame regions. The nine v1 panels (UI.md section 3) each add their own
 * sub-state here as they arrive, and each exposes the same two functions
 * over it.
 */

#include "../layout/layout-tree.hpp"
#include "../layout/solver.hpp"
#include "../modreg/command.hpp"
#include "../modreg/help.hpp"
#include "../modreg/keymap.hpp"
#include "cell-grid.hpp"
#include "scroll.hpp"
#include "catalogue.hpp"
#include "debugger.hpp"
#include "help-content.hpp"
#include "image.hpp"
#include "results.hpp"
#include "rule-change.hpp"
#include "undo.hpp"
#include "transcript.hpp"

#include <functional>
#include <map>
#include <memory>

#include <string>
#include <vector>

namespace lens {

/**
 * Which panel a buffer is.
 *
 * The shell knows about tiles, not about what is in them -- UI.md section 3:
 * "none is privileged in the code". A kind is a name, not an enumerator, so a
 * module lens has never heard of can add one (module.hpp, gate G9); the
 * shell finds the panel that draws a kind in the registry, panelFor(). The
 * names below are the kinds lens ships -- its own three (Placeholder, and
 * the two dialogs) and the nine panels of src/panels/.
 */
class PanelKind {
public:
    constexpr explicit PanelKind( const char* id ) : m_id( id ) {}

    const char* id() const { return m_id; }

    bool operator == ( const PanelKind& o ) const;
    bool operator != ( const PanelKind& o ) const { return !( *this == o ); }

    static const PanelKind Placeholder;   //!< a named box, until the real panel arrives
    static const PanelKind Help;
    static const PanelKind Palette;
    static const PanelKind Transcript;
    static const PanelKind Solutions;     //!< G5.1
    static const PanelKind Inspector;     //!< G5.2
    static const PanelKind Diagnostics;   //!< G5.3
    static const PanelKind Source;        //!< G5.3's target, and G3.2's definition view
    static const PanelKind Catalogue;     //!< G3.1
    static const PanelKind Image;         //!< G4: the image, its startup goal, save/load/insert
    static const PanelKind Confirm;       //!< G4.12: "load over unsaved changes?" -- a dialog tile
    static const PanelKind Trace;         //!< G6: goal stack, breakpoints, the trace

private:
    const char* m_id;
};

/* Defined in module.cpp -- constant-initialised, so usable from any static
 * initialiser, a module's registrar included. */

/**
 * What the app says back to a module that asked it for I/O -- module.hpp's
 * I/O path. A module's `fold` performs none; it returns a request instead:
 *
 *   `file.read`  path      the file's bytes, as `text`
 *   `file.list`  path      a directory's entries, names only, sorted
 *
 * with CommandRequest::module set to its id. The app performs it and folds
 * this answer back to that module alone (Module::onLocalAnswer). Relative
 * paths are the app's working directory's.
 */
struct LocalAnswer {
    std::string kind;     //!< the request's: "file.read", "file.list"
    std::string module;   //!< who asked
    std::string path;
    std::string tag;      //!< the request's `text`, echoed: the asker's own label
    bool        ok = false;
    std::string why;      //!< when not ok
    std::string text;     //!< file.read
    std::vector<std::string> entries;   //!< file.list
};

/** A module's own state, kept in the Model -- module.hpp says why there. */
class ModuleState {
public:
    virtual ~ModuleState() = default;
};


/** The Help panel's own state (UI.md section 5.3). */
struct HelpState {
    std::string topicId;
    std::vector<std::string> history;   //!< for Backspace
    int cursor = 0;                     //!< line the cursor is on

    /**
     * The first line rendered.
     *
     * Model state, not a number the view recomputes. The view cannot own it
     * because "should the view move?" depends on where it was last frame,
     * and a pure function of the current cursor has no way to know. See
     * scroll.hpp.
     */
    int top = 0;
};

/** The command palette's own state (UI.md section 4). */
struct PaletteState {
    std::string input;
    int selected = 0;
    int top = 0;      //!< see HelpState::top

    /**
     * Non-empty while the minibuffer is asking a question rather than
     * choosing a command -- "Write transcript to: ". UI.md section 4 makes
     * the minibuffer the one place lens asks for text, so a command that
     * needs an argument borrows it rather than growing a second input
     * surface that would behave slightly differently.
     */
    std::string prompt;
};

/** What a minibuffer prompt does with the text it was given. */
using PromptAccept =
    std::function<std::vector<CommandRequest>( Model&, const std::string& )>;

/**
 * A panel's own menu -- UI.md section 1.1: what can be done with what is
 * selected in it, opened beside it with Shift+F10. The bar's drop-down,
 * drawn and driven by the same code, only standing elsewhere.
 */
struct LocalMenu {
    struct Item {
        std::string command;   //!< its id
        std::string key;       //!< the panel's own key for it, if any
    };
    std::vector<Item> items;
    int x = 0;                 //!< the cell it is about; it opens below
    int y = 0;
};

/** menuItems()'s and menuRows()'s "heading" for the open LocalMenu. */
constexpr int kLocalMenu = -1;

/**
 * The menu bar's state -- UI.md section 1.
 *
 * Not a buffer and not a tile. The bar is a frame region, and its drop-downs
 * are the one sanctioned overlay (UI.md section 1, "The one overlay"), so
 * they belong to the frame rather than to the tiling tree: opening the menu
 * moves no tile and changes no focus, which is what lets cancelling it leave
 * the layout exactly as it was without having to put anything back.
 */
struct MenuBarState {
    enum class Mode {
        Closed,   //!< the bar is just a picture
        Bar,      //!< the bar has the keyboard; a heading is highlighted
        Open      //!< and its drop-down is showing
    };

    Mode mode = Mode::Closed;
    int  heading = 0;    //!< index into menuHeadings()
    int  selected = 0;   //!< index into the open heading's items
    int  top = 0;        //!< first line drawn, of Model::menuRows()

    /** What is open when `heading` is kLocalMenu: a panel's own menu. */
    LocalMenu local;
};

/** What an empty drop-down says, rather than showing nothing. */
constexpr const char* kMenuEmptyText = "(nothing here yet)";

/** Columns between an item's title and its key, in a drop-down. */
constexpr int kMenuKeyGap = 3;

/** What a buffer is: a panel kind and the title it shows. */
struct Buffer {
    BufferId    id = kNoBuffer;
    PanelKind   kind = PanelKind::Placeholder;
    std::string title;

    /**
     * Placeholder body, for panels that have not arrived yet.
     *
     * Present so the shell can be built, gated and looked at before any
     * panel exists -- which is the whole point of G1 coming before G2.
     */
    std::vector<std::string> lines;

    HelpState       help;
    PaletteState    palette;
    TranscriptState transcript;

    /** A module panel's own per-tile state, if it keeps any (module.hpp). */
    std::shared_ptr<ModuleState> panelState;
};

/** Terminal events and session events, folded through one function. */
struct Event {
    enum class Kind {
        None,
        Key,
        Resize
    };

    Kind kind = Kind::None;
    Key  key;
    int  width = 0;
    int  height = 0;
};

class Model {
public:
    Model();

    // -- geometry ----------------------------------------------------------

    /** Below this, lens refuses to render at all (G1.4). */
    static constexpr int kMinWidth = 80;
    static constexpr int kMinHeight = 24;

    /** The pinned message G1.4 asserts, without a trailing newline. */
    static std::string tooSmallMessage( int width, int height );

    void setGeometry( int width, int height );
    int  width()  const { return m_width; }
    int  height() const { return m_height; }

    /** The tile area: everything but the menu bar, status line and hint line. */
    Rect tileArea() const;

    // -- content -----------------------------------------------------------

    LayoutTree&       layout()       { return m_layout; }
    const LayoutTree& layout() const { return m_layout; }

    BufferId addBuffer( const std::string& title,
                        const std::vector<std::string>& lines = {},
                        PanelKind kind = PanelKind::Placeholder );
    const Buffer* buffer( BufferId id ) const;
    Buffer*       buffer( BufferId id );

    /** The buffer shown in the focused tile, or null. */
    const Buffer* focusedBuffer() const;
    Buffer*       focusedBuffer();

    // -- help --------------------------------------------------------------

    /**
     * Rebuild the help book from the live command table and keymap.
     *
     * Called by the composition root once both are populated. Not built in
     * the constructor because the generated keymap page must reflect the
     * bindings that are actually in effect, and at construction there are
     * none.
     */
    void rebuildHelp();
    const HelpBook* helpBook() const { return m_helpBook.get(); }

    /**
     * Show `topicId` in a Help tile, creating or reusing one, and focus it.
     *
     * Reuses an existing Help tile rather than opening a second, because
     * `F1` pressed twice should answer twice, not fill the screen with help.
     */
    /**
     * Show `topicId` in a Help tile, creating or reusing one, and focus it.
     *
     * @param takeLargestTile
     *     When true, help BORROWS the largest tile -- it shows there
     *     instead of what was in it -- rather than splitting one. That is
     *     what makes the welcome page land at the size of the main working
     *     area, which is where a reader's eye already is. Closing help gives
     *     the tile back to whatever it was showing, so nothing is lost.
     *
     *     When false (F1 during work), help splits instead, so it sits
     *     BESIDE what you were doing rather than covering it.
     */
    void openHelp( const std::string& topicId, bool takeLargestTile = false );

    /**
     * If the focused tile is a borrowed one, give it back and report true.
     *
     * Called by `window.close`, so C-x 0 on a borrowed help tile restores
     * the panel that was there instead of destroying the tile. Without it,
     * dismissing the welcome page would cost the user their Source pane --
     * which is a surprising price for closing something they did not open.
     */
    bool returnBorrowedTile();

    /**
     * If help borrowed its tile from a `kind` panel, give the tile back,
     * wherever the focus is, and report true: the panel is wanted now.
     */
    bool returnTileTo( PanelKind kind );

    /** The topic `F1` should open for whatever currently has focus. */
    std::string contextualTopicId() const;

    // -- interaction, observed ----------------------------------------------

    /**
     * The content rectangle of a tile: where a panel actually draws.
     *
     * Needed by `fold`, not only by `view`: scrolling is a response to a
     * keystroke and has to know how many rows there are to scroll within.
     * Solving the layout to find out is cheap and keeps the geometry in one
     * place rather than passing it down every call.
     */
    Rect innerRectOf( TileId tile ) const;

    /**
     * Where the focused panel's viewport sits, as the four numbers an
     * interaction test asserts on.
     *
     * `valid` is false for a panel that does not scroll. This is the
     * projection the interaction suite watches frame by frame -- see
     * test/interaction-test.cpp for why neither the model tests nor the
     * golden screens could see the bug it was written for.
     */
    ScrollView observeFocusedScroll( bool& out_valid ) const;

    // -- the command palette ------------------------------------------------

    /**
     * Which way to split the focused tile so a new panel is readable.
     *
     * Columns when the focused tile is wide enough for both halves to clear
     * the solver's minimum, Rows otherwise. Without this, opening help while
     * a narrow catalogue has focus produces an 18-column help tile -- which
     * is legal, fits, and is useless, and "the help was unreadable" is a
     * worse failure than "the help took the space".
     */
    Split splitDirectionForNewPanel() const;

    /**
     * The biggest non-stub tile on screen.
     *
     * Where a new panel goes, so that opening help or the palette from a narrow
     * side tile does not produce a narrow panel.
     */
    TileId largestTile() const;

    void openPalette();
    void closePalette();
    bool paletteActive() const { return m_paletteTile != kNoTile; }

    /**
     * Ask for one line of text in the minibuffer.
     *
     * Enter hands the text to `accept` and runs what it returns; Esc or
     * C-g cancels and nothing runs. The palette's tile, so it obeys the
     * solver like every other dialog.
     */
    void openPrompt( const std::string& label, const std::string& initial,
                     PromptAccept accept );
    bool promptActive() const;

    // -- the menu bar --------------------------------------------------------

    /** Give the bar the keyboard, first heading highlighted, nothing open. */
    void openMenu();

    /** Give the bar the keyboard with `heading`'s drop-down already open. */
    void openMenuHeading( int heading );

    /** Drop down a panel's own menu -- Shift+F10 -- beside what it is about. */
    void openLocalMenu( const LocalMenu& menu );

    void closeMenu();

    /** The key an item of the open menu shows, or empty: the panel's own in
     *  a LocalMenu, otherwise the binding. */
    std::string menuItemKey( const Command& command ) const;

    /** True while the bar has the keyboard, drop-down open or not. */
    bool menuActive() const { return m_menu.mode != MenuBarState::Mode::Closed; }
    bool menuOpen() const   { return m_menu.mode == MenuBarState::Mode::Open; }

    const MenuBarState& menuBar() const { return m_menu; }
    MenuBarState&       menuBar()       { return m_menu; }

    /**
     * The commands under one heading, by Command::menuPosition, then in
     * table order.
     *
     * Every command whose category is that heading, except the ones kept
     * out of the menus (Command::notInMenu).
     */
    std::vector<const Command*> menuItems( int heading ) const;

    /** That drop-down's lines: an index into menuItems(), or -1 for the
     * divider between two groups. */
    std::vector<int> menuRows( int heading ) const;

    /** The line of the selected item, in menuRows() of the open heading. */
    int menuSelectedRow() const;

    /**
     * Where the open drop-down sits, border included; empty when closed.
     *
     * Model, not view, because fold needs it too: scrolling the drop-down is
     * a response to a keystroke and has to know how many rows it shows.
     * Anchored under its heading, pushed left if it would run off the right
     * edge, and never taller than the tile area -- the overlay obeys the
     * same "cannot clip at 80x24" rule the tiles get from the solver.
     */
    Rect menuDropdownRect() const;

    /** Commands matching the palette's current input, in table order. */
    std::vector<const Command*> paletteMatches() const;

    // -- the transcript -----------------------------------------------------

    /** The transcript buffer, or null if this layout has none. */
    const Buffer* transcript() const;
    Buffer*       transcript();

    /**
     * Fold one session event into the model.
     *
     * The other half of ARCHITECTURE section 4's state machine: terminal
     * events and session events go through the same model, so "a solution
     * arrived" and "a key was pressed" are the same kind of thing and the
     * panels fan out from one fold rather than each polling.
     */
    void foldSession( const us::Event& event );

    /**
     * The Solutions and Inspector panels now show `query` -- called by
     * whoever issued the solve, once the core has named the query.
     *
     * @return the query they were showing before, if it was a different
     *     one: lens retains exactly the query it is showing (so the
     *     Inspector can expand it, G5.2) and owes the core a `release` for
     *     the one it stops showing. Returned rather than issued because the
     *     model issues nothing; without it every query run would leak its
     *     solutions in the core for the life of the session (G0.10).
     */
    us::QueryId beginQuery( us::QueryId query, std::uint32_t traceCredit = 0 );

    // -- the debugger (gate G6) ----------------------------------------------

    const DebugState& debugger() const { return m_debug; }
    DebugState&       debugger()       { return m_debug; }

    /** The bridge says which request id a debug command got, so a Failed
     *  can be put down to it -- and a breakpoint the core refused taken
     *  back off the list. */
    void noteDebugRequest( us::RequestId req, const std::string& what,
                           const us::PredicateKey& key = us::PredicateKey() );

    /**
     * Send the Source panel to the goal of stack frame `frame` of the halt:
     * the definition it is written in -- its caller's -- with its line
     * marked (G6.2). Says why not, in the status line, when it cannot: the
     * query's own goal is in no definition, and an unsent edit in Source is
     * not thrown away for it.
     */
    void showFrameInSource( std::size_t frame );

    const ResultsState&     results() const     { return m_results; }
    const InspectorState&   inspector() const   { return m_inspector; }
    const DiagnosticsState& diagnostics() const { return m_diagnostics; }
    const SourceLocation&   sourceLocation() const { return m_source; }

    const CatalogueState&   catalogue() const        { return m_catalogue; }
    CatalogueState&         catalogue()              { return m_catalogue; }
    const SourceDefinition& sourceDefinition() const { return m_definition; }
    SourceDefinition&       sourceDefinition()       { return m_definition; }

    /** What `edit.find` and `edit.replace` last looked for. Here and not with
     *  the definition, so the next one opened can be searched for the same. */
    const std::string& searchText() const { return m_searchText; }
    void setSearchText( const std::string& text ) { m_searchText = text; }
    const WorldUndoState&   worldUndo() const        { return m_undo; }
    WorldUndoState&         worldUndo()              { return m_undo; }
    std::vector<CatalogueRow> catalogueRows() const
    {
        return lens::catalogueRows( m_catalogue );
    }

    /** Which of the two things the Source panel can show it last was sent. */
    enum class SourceShows { Nothing, Location, Definition };
    SourceShows sourceShows() const { return m_sourceShows; }
    void setSourceShows( SourceShows shows ) { m_sourceShows = shows; }

    /**
     * Requests the model decided on while folding SESSION events, taken
     * once by whoever issues requests.
     *
     * fold() returns its requests; foldSession() cannot, because its
     * callers drain an event queue and have nowhere to put an answer. A
     * WorldChanged has to be able to ask for a listing (G3.4) -- that is
     * the whole of "no panel polling" -- so the asks wait here.
     */
    std::vector<CommandRequest> takeRequests();

    /** Whether takeRequests() has any: for a loop that waits for answers. */
    bool hasRequests() const;

    /**
     * The answer to a request the app performed for a module: handed to
     * that module's onLocalAnswer(). What it asks for in turn it queues.
     */
    void foldLocal( const LocalAnswer& answer );

    /** Ask for `request` from a session fold -- a module's onSessionEvent. */
    void queueRequest( const CommandRequest& request ) { m_outbox.push_back( request ); }

    /**
     * A module's state, made by its makeState() the first time it is asked
     * for; null for a module that keeps none, or one not registered.
     */
    ModuleState*       moduleState( const std::string& moduleId );
    const ModuleState* moduleState( const std::string& moduleId ) const;

    /** Ask for a fresh listing, unless one is already on its way. */
    void refreshCatalogue();

    /**
     * G3.8. The bridge says which request id a world request got -- a
     * define, a redefinition, an undo's inverse -- so the answers can be
     * matched to it exactly, and a world generation lens did not cause can
     * be told from one it did.
     */
    void noteWorldRequest( us::RequestId req, const std::string& kind );

    /**
     * G3.8: what F3 is about to replace, captured BEFORE it is sent --
     * after, the old clauses are gone. Called by source.redefine.
     */
    void captureRedefinition( const std::string& newText );

    /** G3.8, `world.undo`: the requests that take the newest entry back. */
    std::vector<CommandRequest> beginUndo();

    // -- renaming and deleting a rule (rule-change.hpp) ------------------------

    /**
     * The rule a command means: the one being edited while Source has the
     * keyboard, otherwise the one selected in the Catalogue. False if there
     * is none -- a group, a new rule not yet defined.
     */
    bool ruleAtHand( us::PredicateKey& key, us::Origin& origin ) const;

    /** ruleAtHand(), and the user's to change: not the engine's own. */
    bool ruleCanChange() const;

    /** `rule.rename`: ask for the name, then renameRule(). */
    void askRenameRule();
    std::vector<CommandRequest> renameRule( const us::PredicateKey& key,
                                            const std::string& name );

    /** `rule.delete`: ask first, always. */
    void askDeleteRule();

    /**
     * F3 on a text that no longer defines the rule it was opened as: the
     * names it defines instead. Empty when nothing was renamed.
     */
    std::vector<us::PredicateKey> namesInstead() const;

    /** Ask what F3 is to do about namesInstead(). */
    void askNameChanged();

    /** `r` and `a` in that dialog; false if it is not the one open. */
    bool answerNameChanged( bool rename, std::vector<CommandRequest>& requests );

    /** The Source text defines a rule of its own now, not another version of
     *  the one it was opened as. */
    void beginAsNewRule();

    const RuleChange& ruleChange() const { return m_rule; }

    /** Why nothing may change a rule just now, said; false if it may. */
    bool ruleChangeWaits();
    void noteRuleRequest( us::RequestId req, const std::string& kind );

    /* Mutable, as menuBar() is: the panels' folds live outside the class. */
    ResultsState&     results()        { return m_results; }
    InspectorState&   inspector()      { return m_inspector; }
    DiagnosticsState& diagnostics()    { return m_diagnostics; }
    SourceLocation&   sourceLocation() { return m_source; }

    /**
     * Start the Inspector afresh if the selected solution changed.
     *
     * Its open nodes are paths into ONE solution, and the same path in the
     * next solution names a different node -- so carrying them over would
     * open things nobody opened.
     */
    void syncInspector();

    /** The Inspector's rows for the selected solution; empty if none. */
    std::vector<InspectorRow> inspectorRows() const;

    /**
     * Focus the tile showing a `kind` panel, opening one if none is on
     * screen -- beside the largest tile, the way help opens.
     */
    void showPanel( PanelKind kind );

    /** What the status line should say about the session right now. */
    std::string sessionStatus() const;

    // -- the image (gate G4) -------------------------------------------------

    const ImageState& image() const { return m_image; }
    ImageState&       image()       { return m_image; }

    /**
     * The bridge says which request id a save, load or insert got, so its
     * answer -- Saved, Loaded, Defined or Failed -- can be told apart from
     * every other request's and reported as what it was.
     */
    void noteImageRequest( us::RequestId req, const std::string& kind,
                           const std::string& path );

    /**
     * Whether a load now would lose something: the world moved since it
     * was last saved or loaded, or the Source panel holds an edit that was
     * never sent. Either is what G4.12's confirmation is for.
     */
    bool loadWouldLose() const;

    /** What the confirmation says would be lost, one item per line. */
    std::vector<std::string> loadLosses() const;

    /**
     * `load` from a command: the request at once when nothing would be
     * lost, otherwise the confirmation dialog and no request at all -- so
     * declining has nothing to take back (G4.12).
     */
    std::vector<CommandRequest> requestLoad( const std::string& path );

    /**
     * The confirmation dialog: a tile that takes focus (UI.md section 4),
     * split from the focused one so the work stays in view beside it.
     */
    void openLoadConfirm( const std::string& path );
    void closeConfirm();
    /** The dialog is on screen -- not closed by C-x 0 or C-x 1 meanwhile. */
    bool confirmActive() const;

    /** What the dialog asks: whether to load over unsaved changes, whether
     *  to recover a journal a session left (G4.13), or whether to leave
     *  with changes unsaved. */
    enum class ConfirmKind { Load, Recover, Quit, DropEdit, DeleteRule, NameChanged };
    ConfirmKind confirmKind() const { return m_confirmKind; }

    /** The same tile, asking about image().found. */
    void openRecoverConfirm();

    /**
     * Bring `key`'s definition into the Source panel, as the Catalogue does:
     * to look at (`edit` false: the keyboard stays, and no tile is opened
     * for it) or to edit (the keyboard goes to Source).
     *
     * Never over an unsent edit. Looking leaves the edit on show and says
     * so; editing another definition asks first, whether to drop it.
     */
    std::vector<CommandRequest> openDefinition( const us::PredicateKey& key, bool edit );

    /** What the DropEdit confirmation would open, or DeleteRule delete. */
    const us::PredicateKey& confirmKey() const { return m_confirmKey; }

    /** Why the DeleteRule confirmation's rule could not be brought back. */
    const std::string& confirmObstacle() const { return m_confirmObstacle; }

    /** The answers the open dialog takes, as one line. */
    std::string confirmAnswers() const;

    /** `y` in the dialog: close it and load, recover, or leave. */
    std::vector<CommandRequest> acceptConfirm();

    /**
     * `n`, Esc or C-g in the dialog: close it. For a load nothing is sent;
     * a journal is set aside -- kept, under another name, and not asked
     * about again.
     */
    std::vector<CommandRequest> declineConfirm();

    /**
     * What lens asks of the core as it starts (G4.13): to journal --
     * beside `image` when one was named, as world.ufyjournal otherwise --
     * which asks first about a journal a session left there; then, the
     * journal settled, to load `image`. Without a core that journals, just
     * the load. `journal` false: no journal, just the load.
     */
    std::vector<CommandRequest> beginImageSession( const std::string& image,
                                                   bool journal );

    /**
     * What `describe()` reported, so the UI can tell the truth about what
     * the core cannot do. Set once by the composition root.
     */
    void setCapabilities( const us::Capabilities& caps );
    const us::Capabilities& capabilities() const { return m_caps; }

    // -- the session's reach (gate G7.3, G7.4) ---------------------------------

    /**
     * How a session that was out of reach came back. The model does not
     * know why a session can be out of reach -- a socket, a crashed core --
     * only what the composition root tells it, here.
     */
    enum class SessionReturn {
        Resumed,    //!< the same session; nothing it said was missed
        Expired,    //!< the same session, but what it said meanwhile is lost
        Replaced,   //!< another session: nothing of the old one's is there
    };

    /**
     * The session cannot be reached. Lens goes on -- every request made
     * meanwhile waits for it -- and the status line says "degraded".
     */
    void sessionLost( const std::string& why );

    /**
     * It can again. Expired and Replaced each make what lens shows
     * consistent with the session as it now is: the live query is ended,
     * the catalogue listed again; Replaced also forgets the old world's
     * undo, results and debugger, and begins the image session again -- the
     * journal the lost core kept, then the image it had -- as at start.
     *
     * `starting`: queries the session had not received, sent to it now --
     * asked while it was out of reach. They begin in the session it came
     * back to and will be answered there, so they are not ended, and what
     * shows them is kept.
     */
    void sessionBack( SessionReturn how, const us::Capabilities& caps,
                      const std::vector<us::QueryId>& starting = {} );

    bool sessionDegraded() const { return m_degraded; }

    CommandTable&       commands()       { return m_commands; }
    const CommandTable& commands() const { return m_commands; }

    Keymap&       keymap()       { return m_keymap; }
    const Keymap& keymap() const { return m_keymap; }

    /** The status line's right-hand context: session state, layout name. */
    void setStatus( const std::string& status ) { m_status = status; }
    const std::string& status() const { return m_status; }

    /**
     * Keys typed so far in an unfinished chord, e.g. `C-x` while waiting for
     * the `2`. Shown in the hint line, because a prefix that silently
     * swallowed the next keystroke is indistinguishable from a hang.
     */
    const KeySeq& pendingKeys() const { return m_pending; }

    /** How many keys have been folded, this one included. */
    std::uint64_t keyCount() const { return m_keyCount; }

    /** True once a command has asked the app to exit. */
    bool quitting() const { return m_quitting; }
    void requestQuit() { m_quitting = true; }

    /**
     * `app.quit`: leave at once when nothing is unsaved, otherwise ask. Asked
     * again while the question is open, it is the answer: leave.
     */
    void askQuit();

    /** What leaving does to what is unsaved, for the dialog: nothing to ask
     *  about when both are empty. */
    struct QuitLosses {
        std::vector<std::string> world;   //!< kept by the journal, if there is one
        std::vector<std::string> edit;    //!< lost in any case: only lens has it
    };
    QuitLosses quitLosses() const;

    /** Leaving, delete image().journal: the user answered `d`. */
    bool discardingJournal() const { return m_discardJournal; }
    /** `d` in the quit dialog; false when there is no journal to discard. */
    bool quitDiscarding();

    /** The last thing that could not be done, shown in the status line. */
    const std::string& message() const { return m_message; }
    void setMessage( const std::string& message ) { m_message = message; }

private:
    friend std::vector<CommandRequest> fold( Model&, const Event& );
    friend std::vector<CommandRequest> acceptPrompt( Model& );

    /** foldSession() before the modules have their turn. */
    void foldSessionShell( const us::Event& event );

    /** The results half of foldSession(): tables, trees, diagnostics. */
    void foldResults( const us::Event& event );
    void foldNewDefinition( const us::Defined& defined );

    /** G3.8: the undo stack's half -- attribution and invalidation. */
    void foldUndo( const us::Event& event );

    /** G6: trace steps, halts, debug answers, and the query's end. */
    void foldDebug( const us::Event& event );

    /** G6.2: mark the place's line, if the definition shown is its. */
    void applyGoalPlace();

    /**
     * G4: answers to save, load and insert. Returns true when it wrote the
     * transcript's line for the event itself, so the generic rendering
     * does not write a second one.
     */
    /** The image named at start, once the journal is settled; see beginImageSession(). */
    void loadStartImage();
    bool foldImage( const us::Event& event );
    void recordRedefinition( const us::Defined& defined );
    void finishUndo();

    /**
     * The body of fold().
     *
     * A member so it keeps the access fold() has; fold() itself is then a
     * thin wrapper whose only job is to do the one thing that must happen
     * however the body returned -- see its definition.
     */
    static std::vector<CommandRequest> foldInner( Model& model,
                                                  const Event& event );

    int m_width = 0;
    int m_height = 0;

    /** Open the dialog tile for `kind`, beside what has the keyboard. */
    void openConfirmTile( ConfirmKind kind, const std::string& title );

    std::string undoObstacle( const us::PredicateKey& key, const us::Origin& origin ) const;
    void openDeleteConfirm( const us::PredicateKey& key, const std::string& obstacle );
    std::vector<CommandRequest> renameByEdit();
    CommandRequest startRuleChange( RuleChange::Kind kind, const us::PredicateKey& key );

    /** A rename's or delete's answer. True: nobody else's business. */
    bool foldRuleChange( const us::Event& event );
    void ruleTextArrived( const us::SourceText& text );
    void finishRuleChange();
    void lookForCallers();
    void sayInTranscript( const std::string& line );

    /** The edit in Source that was never sent, as a loss; empty if none. */
    std::string unsentEditLine() const;

    LayoutTree   m_layout;
    std::vector<Buffer> m_buffers;
    CommandTable m_commands;
    Keymap       m_keymap;

    std::string m_status;
    std::string m_message;
    KeySeq      m_pending;
    std::uint64_t m_keyCount = 0;
    bool        m_quitting = false;
    bool        m_discardJournal = false;
    std::string m_searchText;

    std::unique_ptr<HelpBook> m_helpBook;

    /**
     * The tile the palette occupies while it is open, or kNoTile.
     *
     * A tile, not an overlay -- UI.md section 4. Dialogs obey the same
     * solver as everything else, so they cannot land off-screen or clip at
     * 80x24: a class of bug that simply does not arise.
     */
    TileId m_paletteTile = kNoTile;
    BufferId m_paletteBuffer = kNoBuffer;
    PromptAccept m_promptAccept;
    BufferId m_helpBuffer = kNoBuffer;

    /// The tile help borrowed, and what it was showing. See openHelp().
    TileId   m_borrowedTile = kNoTile;
    BufferId m_displacedBuffer = kNoBuffer;

    MenuBarState m_menu;

    CatalogueState   m_catalogue;
    SourceDefinition m_definition;
    WorldUndoState   m_undo;
    SourceShows      m_sourceShows = SourceShows::Nothing;
    std::vector<CommandRequest> m_outbox;

    ResultsState     m_results;
    InspectorState   m_inspector;
    DiagnosticsState m_diagnostics;
    SourceLocation   m_source;

    DebugState       m_debug;

    ImageState       m_image;
    TileId           m_confirmTile = kNoTile;
    TileId           m_confirmFrom = kNoTile;   ///< who gets the keyboard back, if not its neighbour
    ConfirmKind      m_confirmKind = ConfirmKind::Load;
    BufferId         m_confirmBuffer = kNoBuffer;
    us::PredicateKey m_confirmKey;   ///< DropEdit: what to open; DeleteRule: what goes
    std::string      m_confirmObstacle;   ///< DeleteRule: why undo could not help

    RuleChange       m_rule;

    us::Capabilities m_caps;

    /* mutable: made on first use, by a const reader as much as by fold. */
    mutable std::map<std::string, std::unique_ptr<ModuleState>> m_moduleStates;

    bool        m_degraded = false;
    std::string m_degradedWhy;

    /** sessionBack()'s half for Expired and Replaced. */
    void resyncSession( bool replaced, const std::vector<us::QueryId>& starting );
};

/**
 * Fold one event into the model, returning the requests it wants issued.
 *
 * Total: an unrecognised key is not an error, it is a key that is not bound.
 */
std::vector<CommandRequest> fold( Model& model, const Event& event );

/**
 * Submit one transcript line, as Enter does.
 *
 * Exposed because `F5` re-runs a past line (G2.5) and must issue the
 * IDENTICAL request -- routing it through the same function is the only way
 * to be sure of that, rather than the only way that is convenient.
 */
std::vector<CommandRequest> submitTranscriptLine( Model& model, Buffer& buffer,
                                                  const std::string& line,
                                                  bool traced = false );

/**
 * Register the shell's own commands and every module's -- in that order,
 * but for the shell's last few, which close the table (module.hpp).
 */
void registerShellCommands( Model& model );

/**
 * What every model starts with: the commands (registerShellCommands), the
 * default key bindings -- the shell's and every module's -- and the help
 * built from both. The composition root and every test that wants "lens as
 * shipped" call this one function, so none of them can forget a module.
 */
void installDefaults( Model& model );

} // namespace lens

#endif // _LENS_MODEL_MODEL_HPP
