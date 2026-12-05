#if !defined( _LENS_TERM_ITERMINAL_HPP )
#define _LENS_TERM_ITERMINAL_HPP

/**
 * @file iterminal.hpp
 *
 * The seam the terminal library sits behind -- ARCHITECTURE.md section 6.1.
 *
 * Two methods, one value type in and one out. FTXUI appears only under
 * `src/term/`, behind this interface, and gate G1.5 greps for that. The
 * containment is the mitigation for having chosen FTXUI from its
 * documentation rather than from use: if it disappoints on Windows, or its
 * input decoding fights the design, swapping it for hand-rolled ANSI is a
 * change to one implementation file.
 *
 * THIS HEADER MUST NOT INCLUDE AN FTXUI HEADER. It is the boundary, not the
 * far side of it -- the same discipline, and the same reason, as
 * vault-unify-session.hpp.
 */

#include "../model/cell-grid.hpp"
#include "../modreg/keymap.hpp"

#include <cstddef>
#include <memory>
#include <string>

namespace lens {

/** Something that happened at the terminal. */
struct TerminalEvent {
    enum class Kind {
        None,      //!< poll timed out; nothing happened
        Key,
        Resize,
        Paste,
        Closed     //!< the terminal went away; the app should exit
    };

    Kind        kind = Kind::None;
    Key         key;
    int         width = 0;    //!< Resize
    int         height = 0;   //!< Resize
    std::string text;         //!< Paste
};

/**
 * What the terminal can do -- ARCHITECTURE.md section 6.2's three tiers.
 *
 * Reported rather than assumed, and the model reacts to it: every panel must
 * be legible in the monochrome tier, so this changes how colour is resolved
 * and never what is drawn.
 */
struct TerminalCapabilities {
    enum class ColourTier {
        Monochrome,   //!< attributes only: bold, reverse, underline
        Ansi256,
        TrueColour
    };

    ColourTier colour = ColourTier::Monochrome;
    bool       unicode = true;
    int        width = 80;
    int        height = 24;
};

/** What `--color=WHEN` (or `--no-color`) asked for. */
enum class ColourChoice {
    Auto,         //!< chooseColourTier() decides
    Monochrome,   //!< --color=mono, --no-color
    Ansi256,      //!< --color=256
    TrueColour    //!< --color=truecolor
};

/** Read a `--color` value; false, and `out` untouched, if it is none of them. */
inline bool parseColourChoice( const std::string& text, ColourChoice& out )
{
    if( text == "auto" )      { out = ColourChoice::Auto;       return true; }
    if( text == "mono" )      { out = ColourChoice::Monochrome; return true; }
    if( text == "256" )       { out = ColourChoice::Ansi256;    return true; }
    if( text == "truecolor" ) { out = ColourChoice::TrueColour; return true; }
    return false;
}

/**
 * The tier to draw in -- pure, so it is tested without a terminal.
 *
 * In order: an explicit `--color` wins; then NO_COLOR, set and not empty,
 * means monochrome (no-color.org); then a Windows console that accepted
 * virtual terminal processing is truecolour -- conhost and Windows Terminal
 * both render 24-bit colour, and neither sets TERM or COLORTERM, so asking
 * the POSIX question there would put every Windows user in the monochrome
 * tier. Otherwise COLORTERM is the only widely honoured signal for
 * truecolour, and TERM carrying "256color" for the middle tier. Anything
 * else is monochrome -- the pessimistic default on purpose: a wrong guess
 * upward produces unreadable output, a wrong guess downward plain output
 * that still works.
 */
inline TerminalCapabilities::ColourTier
chooseColourTier( ColourChoice choice, const char* noColor,
                  const char* colorterm, const char* term,
                  bool windowsVtConsole )
{
    using Tier = TerminalCapabilities::ColourTier;
    switch( choice ) {
    case ColourChoice::Monochrome: return Tier::Monochrome;
    case ColourChoice::Ansi256:    return Tier::Ansi256;
    case ColourChoice::TrueColour: return Tier::TrueColour;
    case ColourChoice::Auto:       break;
    }
    if( noColor != NULL && noColor[0] != '\0' ) {
        return Tier::Monochrome;
    }
    if( windowsVtConsole ) {
        return Tier::TrueColour;
    }
    const std::string colortermValue = colorterm ? colorterm : "";
    const std::string termValue = term ? term : "";
    if( colortermValue == "truecolor" || colortermValue == "24bit" ) {
        return Tier::TrueColour;
    }
    if( termValue.find( "256color" ) != std::string::npos ) {
        return Tier::Ansi256;
    }
    return Tier::Monochrome;
}

/**
 * The one line lens prints, and exits, when there is no terminal to draw on
 * -- gate G8.3, pinned by test/golden/no-console.expected.
 *
 * The case it is written for is Git Bash: mintty is a pty front end, not a
 * Win32 console, so a native console application started there has pipes
 * where its console should be (ARCHITECTURE.md section 6.3). The same line
 * serves a POSIX lens whose input or output is not a tty, which is what
 * piping into it by mistake looks like.
 */
inline const char* noConsoleMessage()
{
    return "unify-lens: no terminal to draw on (Git Bash's mintty is not one)"
           " -- run `winpty unify-lens`, or `unify-run -i` for the plain REPL";
}

class ITerminal {
public:
    virtual ~ITerminal() = default;

    virtual TerminalCapabilities capabilities() const = 0;

    /** Present a frame. The grid is the whole screen. */
    virtual void draw( const CellGrid& grid ) = 0;

    /**
     * Wait up to `timeoutMs` for an event.
     *
     * Returns Kind::None on timeout, which is how the UI loop stays
     * responsive to session events arriving on its other input without
     * needing the terminal to know anything about them.
     */
    virtual TerminalEvent poll( int timeoutMs ) = 0;
};

/**
 * Build the real terminal, or return nothing with a reason.
 *
 * Failure is a first-class outcome here rather than an exception, because
 * one of its causes is expected and has a defined behaviour: under Git Bash
 * (mintty) a native console application gets no real console handle, and
 * ARCHITECTURE.md section 6.3 requires lens to print one line naming the
 * problem and the `winpty` workaround rather than drawing a broken screen.
 */
std::unique_ptr<ITerminal> makeTerminal( ColourChoice colour,
                                         std::string& out_error );

} // namespace lens

#endif // _LENS_TERM_ITERMINAL_HPP
