/**
 * @file profile.cpp
 */

#include "profile.hpp"

namespace lens {

namespace {

/*
 * Turbo Pascal 5.5's window keys, and its editor's. F1, F2 and F10 already
 * mean here what they meant there, and so do the debugger's F4, F7 and F8.
 *
 * Splitting and "make it the only tile" have no Borland key, so they keep
 * C-x 2, C-x 3 and C-x 1, and world undo keeps C-x C-z. That is why C-x, and
 * with it the rest of WordStar's cursor diamond, is not "line down" here: the
 * arrows are, as they were in Turbo Pascal too.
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
    { "C-k",     "" },              /* first: it begins the next nine */
    { "C-k b",   "edit.block-begin" },
    { "C-k k",   "edit.block-end" },
    { "C-k t",   "edit.block-word" },
    { "C-k c",   "edit.block-copy" },
    { "C-k v",   "edit.block-move" },
    { "C-k y",   "edit.block-delete" },
    { "C-k h",   "edit.block-hide" },
    { "C-k w",   "edit.block-write" },
    { "C-k r",   "edit.block-read" },
    { "C-q f",   "edit.find" },
    { "C-q a",   "edit.replace" },
    { "C-l",     "edit.find-next" },
    { "C-y",     "edit.delete-line" },
    { "C-t",     "edit.delete-word" },
    { "C-n",     "edit.open-line" },
    { "C-q y",   "edit.kill-line" },
    { "C-u",     "edit.yank" },       /* WordStar's "undo": the last thing erased */
    /* What those displaced. */
    { "S-F1",    "command.palette" },
    { "S-F9",    "tests.run" },
    /* What they replace. */
    { "C-x 0",   "" },
    { "C-x o",   "" },
    { "C-x C-c", "" },
    { "C-s",     "" },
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
    std::vector<std::pair<KeySeq, std::string>> held;
    for( const ProfileBinding& b : keyProfileBindings( name ) ) {
        KeySeq seq;
        if( !parseKeySeq( b.keys, seq ) ) {
            return std::string( "profile " ) + name + ": cannot read the key '" + b.keys + "'";
        }
        if( seq.size() == 2 && seq[0].ctrl && seq[1].code == Key::Code::Char
            && !seq[1].ctrl && !seq[1].alt && b.command[0] != '\0' ) {
            KeySeq both = seq;
            both[1].ctrl = true;
            held.push_back( std::make_pair( both, std::string( b.command ) ) );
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
    /* C-k C-b for C-k b: hands that chord quickly do not let go of Ctrl, and
     * WordStar and Turbo Pascal took either. */
    for( const auto& b : held ) {
        if( commands.find( b.second ) && keymap.lookup( b.first ).empty() ) {
            const std::string why = keymap.bind( b.first, b.second );
            if( !why.empty() ) {
                return "profile " + name + ": " + why;
            }
        }
    }
    return std::string();
}

} // namespace lens
