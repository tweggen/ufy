/**
 * @file profile.cpp
 */

#include "profile.hpp"

namespace lens {

namespace {

/*
 * Turbo Pascal 5.5's window keys. F1, F2 and F10 already mean here what they
 * meant there, and so do the debugger's F4, F7 and F8.
 *
 * Splitting and "make it the only tile" have no Borland key, so they keep
 * C-x 2, C-x 3 and C-x 1, and world undo keeps C-x C-z.
 */
const ProfileBinding kBorland[] = {
    { "F5",      "window.zoom" },
    { "F6",      "window.focus-next" },
    { "S-F6",    "window.focus-prev" },
    { "M-F3",    "window.close" },
    { "M-x",     "app.quit" },
    { "C-F9",    "transcript.rerun" },
    { "M-1",     "window.tile-1" },
    { "M-2",     "window.tile-2" },
    { "M-3",     "window.tile-3" },
    { "M-4",     "window.tile-4" },
    { "M-5",     "window.tile-5" },
    { "M-6",     "window.tile-6" },
    { "M-7",     "window.tile-7" },
    { "M-8",     "window.tile-8" },
    { "M-9",     "window.tile-9" },
    /* What those displaced. */
    { "S-F1",    "command.palette" },
    { "S-F9",    "tests.run" },
    /* What they replace. */
    { "C-x 0",   "" },
    { "C-x o",   "" },
    { "C-x C-c", "" },
};

} // namespace


std::vector<std::string> keyProfileNames()
{
    return { "emacs", "borland" };
}


bool isKeyProfile( const std::string& name )
{
    for( const std::string& known : keyProfileNames() ) {
        if( known == name ) {
            return true;
        }
    }
    return false;
}


std::vector<ProfileBinding> keyProfileBindings( const std::string& name )
{
    if( name == "borland" ) {
        return std::vector<ProfileBinding>( std::begin( kBorland ), std::end( kBorland ) );
    }
    return {};
}


std::string applyKeyProfile( const std::string& name, const CommandTable& commands,
                             Keymap& keymap )
{
    if( !isKeyProfile( name ) ) {
        std::string known;
        for( const std::string& n : keyProfileNames() ) {
            known += ( known.empty() ? "" : ", " ) + n;
        }
        return "no key profile '" + name + "'; there is " + known;
    }
    for( const ProfileBinding& b : keyProfileBindings( name ) ) {
        KeySeq seq;
        if( !parseKeySeq( b.keys, seq ) ) {
            return std::string( "profile " ) + name + ": cannot read the key '" + b.keys + "'";
        }
        const std::string command = b.command;
        if( !command.empty() && !commands.find( command ) ) {
            continue;
        }
        keymap.unbind( seq );
        if( command.empty() ) {
            continue;
        }
        const std::string why = keymap.bind( seq, command );
        if( !why.empty() ) {
            return "profile " + name + ": " + why;
        }
    }
    return std::string();
}

} // namespace lens
