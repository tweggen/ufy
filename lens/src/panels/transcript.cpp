/**
 * @file panels/transcript.cpp
 *
 * The Transcript -- UI.md section 3: the REPL, its history, and past lines
 * run again in place.
 *
 * A module like any other (model/module.hpp): its view and its keys, its
 * commands and their default bindings, and its help pages. What it shows
 * lives in the Model, which folds the session's events into it.
 */

#include "../model/module.hpp"
#include "../model/panel-kit.hpp"
#include "../model/completion.hpp"
#include "../model/text-wrap.hpp"
#include "../model/unicode.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

namespace lens {

namespace {

/**
 * The identifier the cursor is in or just after, or empty.
 *
 * "Just after" counts, because that is where the cursor is when you have
 * just typed a name and want to know what it does. A `$variable` is not a
 * name anything documents, so the `$` ends the word rather than joining it.
 */
std::string wordAt( const std::string& text, std::size_t cursor )
{
    const auto isWord = []( char c ) {
        return std::isalnum( (unsigned char) c ) || c == '_';
    };
    if( cursor > text.size() ) {
        cursor = text.size();
    }
    std::size_t begin = cursor;
    while( begin > 0 && isWord( text[ begin - 1 ] ) ) {
        --begin;
    }
    std::size_t end = cursor;
    while( end < text.size() && isWord( text[end] ) ) {
        ++end;
    }
    if( begin == end || ( begin > 0 && text[ begin - 1 ] == '$' ) ) {
        return std::string();
    }
    return text.substr( begin, end - begin );
}

/** The Input entry before `from`, or -1. */
int previousInput( const TranscriptState& t, int from )
{
    for( int i = from - 1; i >= 0; --i ) {
        if( t.entries[ (std::size_t) i ].kind == TranscriptEntry::Kind::Input ) {
            return i;
        }
    }
    return -1;
}

/** The Input entry after `from`, or -1 -- which is the prompt. */
int nextInput( const TranscriptState& t, int from )
{
    for( int i = from + 1; i < (int) t.entries.size(); ++i ) {
        if( t.entries[ (std::size_t) i ].kind == TranscriptEntry::Kind::Input ) {
            return i;
        }
    }
    return -1;
}

/** Where the view sits when it is pinned to the newest line. */
int pinnedTop( const TranscriptState& t, int rows )
{
    const int top = (int) t.entries.size() - rows;
    return top > 0 ? top : 0;
}

// -- Tab at the prompt ----------------------------------------------------------

/** Above this many names Tab asks before it lists them, as readline does. */
const std::size_t kListWithoutAsking = 100;

/** What Tab completes at the prompt now. */
Completion completionAtPrompt( const Model& model, const TranscriptState& t )
{
    /* The reserved words are the pages the language's documents have. */
    static const std::string kKeyword = "keyword.";
    std::vector<std::string> words;
    if( const HelpBook* book = model.helpBook() ) {
        for( const HelpTopic& topic : book->topics() ) {
            if( topic.id.compare( 0, kKeyword.size(), kKeyword ) == 0 ) {
                words.push_back( topic.id.substr( kKeyword.size() ) );
            }
        }
    }
    return completeAt( t.input, t.cursor, callablePredicates( model ), words,
                       EmptyName::Offer );
}

/**
 * What follows a name written out in full, so typing can go on: bash's
 * space, or for something that is called, its parenthesis.
 */
std::string afterName( const Model& model, const std::string& name )
{
    if( name[0] == '$' ) {
        return " ";
    }
    bool known = false, arguments = false;
    for( const us::PredicateKey& k : callablePredicates( model ) ) {
        if( k.name == name ) {
            known = true;
            arguments = arguments || k.arity > 0;
        }
    }
    if( known ) {
        return arguments ? "( " : "()";
    }
    /* A reserved word: its page shows whether it is written `word( ... )`. */
    const HelpBook* book = model.helpBook();
    if( const HelpTopic* topic = book ? book->topic( "keyword." + name ) : NULL ) {
        for( const std::string& line : topic->lines ) {
            if( line.find( name + "(" ) != std::string::npos ) {
                return "( ";
            }
        }
    }
    return " ";
}

/** The names above the prompt, in columns: down, then across, as `ls`. */
void listNames( const Model& model, TranscriptState& t,
                const std::vector<std::string>& names )
{
    std::size_t widest = 0;
    for( const std::string& name : names ) {
        widest = std::max( widest, name.size() );
    }
    const std::size_t column = widest + 2;
    const int inner = model.innerRectOf( model.layout().focused() ).w;
    const std::size_t across =
        std::max<std::size_t>( 1, (std::size_t) std::max( inner, 0 ) / column );
    const std::size_t rows = ( names.size() + across - 1 ) / across;

    for( std::size_t row = 0; row < rows; ++row ) {
        TranscriptEntry entry;
        entry.kind = TranscriptEntry::Kind::Info;
        for( std::size_t i = row; i < names.size(); i += rows ) {
            if( i != row ) {
                entry.text.append( column - names[ i - rows ].size(), ' ' );
            }
            entry.text += names[i];
        }
        t.entries.push_back( entry );
    }
}

/**
 * Tab at the prompt, by bash's rules: write as much as every name that fits
 * agrees on, and if only one fits, what follows it too. With nothing to add,
 * a second Tab in a row lists the names, after a question if they are very
 * many. Where bash rings the bell, the message line says why.
 */
void completeAtPrompt( Model& model, TranscriptState& t )
{
    t.selected = -1;   /* Tab is aimed at the prompt, like any other key. */

    const Completion c = completionAtPrompt( model, t );
    if( c.kind == Completion::Kind::Nothing ) {
        model.setMessage( c.why );
        return;
    }
    if( c.candidates.empty() ) {
        model.setMessage( c.kind == Completion::Kind::Any
                              ? std::string( "there are no names yet" )
                              : "nothing begins with " + c.prefix );
        return;
    }

    std::string added = c.common.substr( c.prefix.size() );
    if( c.candidates.size() == 1 && t.cursor == t.input.size() ) {
        added += afterName( model, c.candidates[0] );
    }
    if( !added.empty() ) {
        t.input.insert( t.cursor, added );
        t.cursor += added.size();
    }
    if( c.candidates.size() == 1 ) {
        return;
    }

    const std::string fit = std::to_string( c.candidates.size() ) + " names fit; ";
    if( !added.empty() ) {
        model.setMessage( fit + "Tab twice lists them" );
        return;
    }
    const bool again = t.tabAt != 0 && model.keyCount() == t.tabAt + 1;
    t.tabAt = model.keyCount();
    if( !again ) {
        model.setMessage( fit + "Tab again lists them" );
    } else if( c.shown.size() > kListWithoutAsking ) {
        t.listAskedAt = model.keyCount();
        model.setMessage( "list all " + std::to_string( c.shown.size() )
                          + "? y lists them, n does not" );
    } else {
        listNames( model, t, c.shown );
    }
}

/**
 * The key after "list all of them?". True if it was the answer; anything
 * but y, Space, n, Backspace and Esc is not, and does what it always does.
 */
bool answerListQuestion( Model& model, TranscriptState& t, const Key& key )
{
    if( t.listAskedAt == 0 || model.keyCount() != t.listAskedAt + 1 ) {
        return false;
    }
    const bool plain = key.code == Key::Code::Char && !key.ctrl && !key.alt;
    if( plain && ( key.ch == U'y' || key.ch == U'Y' || key.ch == U' ' ) ) {
        listNames( model, t, completionAtPrompt( model, t ).shown );
        return true;
    }
    return ( plain && ( key.ch == U'n' || key.ch == U'N' ) )
        || key.code == Key::Code::Backspace || key.code == Key::Code::Escape;
}


/**
 * The transcript's keys.
 *
 * Most keys in a transcript are text, so this runs for anything the global
 * keymap did not claim -- which is why the shell binds chords and function
 * keys and leaves the alphabet alone.
 */
std::vector<CommandRequest> foldTranscript( Model& model, Buffer& buffer,
                                            const Key& key )
{
    std::vector<CommandRequest> requests;
    TranscriptState& t = buffer.transcript;

    if( answerListQuestion( model, t, key ) ) {
        return requests;
    }

    /*
     * G2.5: the cursor over past input. PageUp and PageDown rather than the
     * arrows, because Up and Down already walk the history into the prompt
     * -- which is the other way to get an old line back, for when you want
     * to edit it first.
     */
    if( key.code == Key::Code::PageUp && !key.ctrl && !key.alt ) {
        const int from = t.selected >= 0 ? t.selected
                                         : (int) t.entries.size();
        const int found = previousInput( t, from );
        if( found < 0 ) {
            model.setMessage( t.selected < 0 ? "no earlier input to re-run"
                                             : "this is the oldest input" );
            return requests;
        }
        if( t.selected < 0 ) {
            /* Start from where the eye already is: the pinned bottom. */
            t.top = pinnedTop( t, transcriptHistoryRows(
                model.innerRectOf( model.layout().focused() ).h ) );
        }
        t.selected = found;
        return requests;
    }
    if( key.code == Key::Code::PageDown && !key.ctrl && !key.alt ) {
        if( t.selected >= 0 ) {
            t.selected = nextInput( t, t.selected );
        }
        return requests;
    }
    if( t.selected >= 0 ) {
        if( key.code == Key::Code::Escape ) {
            t.selected = -1;
            return requests;
        }
        /* Anything else is aimed at the prompt: go back there, then do it. */
        t.selected = -1;
    }

    if( key.code == Key::Code::Enter ) {
        const std::string line = t.input;
        if( line.find_first_not_of( " \t" ) == std::string::npos ) {
            t.input.clear();
            t.cursor = 0;
            return requests;
        }

        return submitTranscriptLine( model, buffer, line );
    }

    if( key.code == Key::Code::Backspace ) {
        if( t.cursor > 0 ) {
            /* Back over a whole character, not a byte or a codepoint:
             * half a multi-byte character is invalid UTF-8, and a letter
             * without its accent is a different letter (G3.6). */
            const std::size_t at = previousCluster( t.input, t.cursor );
            t.input.erase( at, t.cursor - at );
            t.cursor = at;
        }
        return requests;
    }

    if( key.code == Key::Code::Delete ) {
        if( t.cursor < t.input.size() ) {
            t.input.erase( t.cursor, nextCluster( t.input, t.cursor ) - t.cursor );
        }
        return requests;
    }

    if( key.code == Key::Code::Left ) {
        t.cursor = previousCluster( t.input, t.cursor );
        return requests;
    }
    if( key.code == Key::Code::Right ) {
        t.cursor = nextCluster( t.input, t.cursor );
        return requests;
    }
    if( key.code == Key::Code::Home ) { t.cursor = 0; return requests; }
    if( key.code == Key::Code::End ) { t.cursor = t.input.size(); return requests; }

    if( key.code == Key::Code::Up ) {
        if( t.historyIndex > 0 ) {
            --t.historyIndex;
            t.input = t.history[ t.historyIndex ];
            t.cursor = t.input.size();
        }
        return requests;
    }
    if( key.code == Key::Code::Down ) {
        if( t.historyIndex < t.history.size() ) {
            ++t.historyIndex;
            t.input = ( t.historyIndex < t.history.size() )
                          ? t.history[ t.historyIndex ]
                          : std::string();
            t.cursor = t.input.size();
        }
        return requests;
    }

    if( key.code == Key::Code::Char && !key.ctrl && !key.alt && key.ch >= 0x20 ) {
        const std::string encoded = encodeUtf8( key.ch );
        t.input.insert( t.cursor, encoded );
        t.cursor += encoded.size();
        return requests;
    }

    return requests;
}

/** The Transcript: what happened, then the prompt at the bottom. */
void drawTranscript( CellGrid& grid, const Buffer& buffer, const Rect& inner,
                     bool focused )
{
    const TranscriptState& t = buffer.transcript;

    /*
     * The prompt owns the last row and the history fills upward from it, so
     * the newest line is always adjacent to where you are typing. A
     * transcript that scrolled the prompt off the bottom would be a log, not
     * a REPL.
     */
    const int promptRow = inner.y + inner.h - 1;
    const int historyRows = transcriptHistoryRows( inner.h );

    /*
     * Pinned to the newest line at the prompt; while a past line is
     * selected, wherever fold left the viewport -- clamped, so a resize
     * between keystrokes cannot leave the cursor off screen. The same rule
     * as every other list panel (scroll.hpp).
     */
    const int total = (int) t.entries.size();
    const bool browsing = t.selected >= 0 && t.selected < total;
    int first = total - historyRows;
    if( browsing ) {
        first = ensureVisible( t.selected, total, historyRows, t.top );
    }
    if( first < 0 ) { first = 0; }

    for( int row = 0; row < historyRows; ++row ) {
        const int index = first + row;
        if( index >= total ) { break; }

        const TranscriptEntry& entry = t.entries[ (std::size_t) index ];

        Attr attr;
        switch( entry.kind ) {
        case TranscriptEntry::Kind::Input:
            attr.bold = true;
            break;
        case TranscriptEntry::Kind::Diagnostic:
            /* Underlined as well as coloured: no meaning by colour alone. */
            attr.colour = Colour::Error;
            attr.underline = true;
            break;
        case TranscriptEntry::Kind::Status:
        case TranscriptEntry::Kind::Info:
            attr.colour = Colour::Dim;
            break;
        case TranscriptEntry::Kind::Output:
        case TranscriptEntry::Kind::Solution:
            break;
        }
        if( browsing && index == t.selected ) {
            attr.reverse = true;
        }

        grid.drawText( inner.x, inner.y + row, entry.text, inner.w, attr );
    }

    /* The prompt, the input, and a block cursor when this tile has focus. */
    Attr promptAttr;
    promptAttr.bold = true;
    const int promptWidth =
        grid.drawText( inner.x, promptRow, kTranscriptPrompt, inner.w,
                       promptAttr );

    const std::string before = t.input.substr( 0, t.cursor );
    const std::string after = t.input.substr( t.cursor );

    int at = promptWidth;
    at += grid.drawText( inner.x + at, promptRow, before, inner.w - at, Attr() );

    /* One cursor on screen at a time: while a past line is selected, the
     * highlight is on it and the prompt shows no block. */
    if( focused && !browsing ) {
        Attr cursor;
        cursor.reverse = true;
        /* The whole character under the cursor: it was one BYTE, which on
         * anything outside ASCII drew U+FFFD (found by G3.6's width test). */
        const std::size_t underEnd = nextCluster( after, 0 );
        const std::string under = after.empty() ? " " : after.substr( 0, underEnd );
        at += grid.drawText( inner.x + at, promptRow, under, inner.w - at,
                             cursor );
        if( !after.empty() ) {
            grid.drawText( inner.x + at, promptRow, after.substr( underEnd ),
                           inner.w - at, Attr() );
        }
    } else {
        grid.drawText( inner.x + at, promptRow, after, inner.w - at, Attr() );
    }
}


class TranscriptPanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Transcript; }
    std::string title() const override { return "Transcript"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        /*
         * UI.md section 5.2: in the transcript, F1 answers for the word
         * under the cursor -- a builtin, a reserved word -- because that is
         * the question being asked when someone presses it mid-line.
         */
        const std::string word = wordAt( buffer.transcript.input,
                                         buffer.transcript.cursor );
        const HelpBook* book = model.helpBook();
        if( !word.empty() && book ) {
            if( book->topic( "builtin." + word ) ) {
                return "builtin." + word;
            }
            if( book->topic( "keyword." + word ) ) {
                return "keyword." + word;
            }
        }
        return "transcript";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        return foldTranscript( model, buffer, key );
    }

    /** At an empty prompt Tab moves on, so it still goes round the tiles. */
    bool complete( Model& model, Buffer& buffer ) const override
    {
        if( buffer.transcript.input.empty() ) {
            return false;
        }
        completeAtPrompt( model, buffer.transcript );
        return true;
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        TranscriptState& t = buffer.transcript;
        if( t.selected < 0 ) {
            return;
        }
        t.top = ensureVisible( t.selected, (int) t.entries.size(),
                               transcriptHistoryRows( inner.h ), t.top );
        (void) model;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& view ) const override
    {
        /*
         * Only while a past line is selected. At the prompt the transcript
         * is a log pinned to its newest line with the cursor in the input,
         * not a list with a line cursor, and reporting one would make the
         * invariants assert about a cursor nobody can see.
         */
        const TranscriptState& t = buffer.transcript;
        if( t.selected < 0 ) {
            return false;
        }
        view.cursorLine = t.selected;
        view.topLine = t.top;
        view.viewportRows = transcriptHistoryRows( inner.h );
        view.totalLines = (int) t.entries.size();
        (void) model;
        return view.viewportRows > 0;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawTranscript( grid, buffer, inner, focused );
        (void) model;
    }
};


class TranscriptModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "transcript";
        info.title = "Transcript";
        info.order = 100;
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        table.add( Command( "transcript.rerun", "Run line",
                            "Run the past input line under the transcript cursor "
                            "again -- PageUp and PageDown move it -- exactly as it "
                            "was first submitted. With no past line selected, run "
                            "what is typed at the prompt." )
                       .menu( "Run", 20 )
                       .helpTopic( "transcript" )
                       .onRun( []( Model& m ) { return rerunTranscriptLine( m ); } ) );

        table.add( Command( "view.transcript", "Transcript",
                            "Show the Transcript, with its prompt: goals and "
                            "definitions are typed there, and answered there." )
                       .menu( "View", 12 )
                       .helpTopic( "transcript" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Transcript );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "transcript.write-file", "Write transcript\xe2\x80\xa6",
                            "Save the transcript as plain text, one line per "
                            "line on screen: what was typed, what came back, and "
                            "what went wrong. Asks for the file name." )
                       .menu( "File", 30 )
                       .helpTopic( "transcript" )
                       .enabledWhen( []( const Model& m ) { return m.transcript() != NULL; } )
                       .onRun( []( Model& m ) {
                           m.openPrompt( "Write transcript to: ", "transcript.txt",
                               []( Model& model, const std::string& path ) {
                                   std::vector<CommandRequest> requests;
                                   if( path.find_first_not_of( " \t" )
                                       == std::string::npos ) {
                                       model.setMessage( "no file name given; "
                                                         "nothing written" );
                                       return requests;
                                   }
                                   const Buffer* transcript = model.transcript();
                                   if( !transcript ) {
                                       return requests;
                                   }
                                   CommandRequest request;
                                   request.kind = "write-file";
                                   request.path = path;
                                   request.text =
                                       transcriptText( transcript->transcript );
                                   requests.push_back( request );
                                   return requests;
                               } );
                           return std::vector<CommandRequest>();
                       } ) );
    }

    void bindKeys( Keymap& keymap ) const override
    {
        bindDefault( keymap, "F5", "transcript.rerun" );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "transcript", "The transcript", {
            "The REPL. Type a goal and press Enter to solve it; type a",
            "definition -- a line ending in ; or containing { -- to add it to",
            "the world. What comes back is shown underneath: one row per",
            "solution, the program's own output, and any errors.",
            "",
            "  Enter        solve or define the line",
            "  Up / Down    walk back and forth through earlier input",
            "  Tab          complete the name before the cursor, as bash does:",
            "               a predicate, a reserved word, or a $variable of the",
            "               line. Several fit: it goes as far as they agree,",
            "               and Tab twice more lists them here",
            "  PageUp       put the cursor on an earlier input line",
            "  PageDown     a later one; past the newest, back to the prompt",
            "  F5           run the line under the cursor again, exactly as it",
            "               was first submitted; at the prompt, like Enter",
            "  Esc          leave the earlier line, back to the prompt",
            "  C-c          stop the running query",
            "  C-g          abort: stops the running query too",
            "",
            "Tab at an empty prompt moves to the next tile; C-x o and S-Tab",
            "leave the transcript whatever is typed.",
            "",
            "Text is executable: any line you typed before can be run again",
            "where it stands, without retyping it. Up brings an old line into",
            "the prompt instead, for when you want to change it first. What you",
            "were halfway through typing is kept either way.",
            "",
            "Solutions arrive one batch at a time, so a goal with ten thousand",
            "answers cannot freeze the screen. When a batch ends with more to",
            "come, the transcript says so; M-x query.more fetches the next one.",
            "With \"demand\" on the status line the engine itself stops there,",
            "one answer ahead of the batch, and waits to be asked (\"waiting\"):",
            "a goal with endless answers shows its first twenty and waits.",
            "",
            "C-c stops a query: the transcript lets go of it at once, and the",
            "engine stops it at its next step -- a goal that runs on without",
            "ever finding an answer too -- so the next query does not wait",
            "behind it. An engine that cannot do that says \"cancel detaches",
            "only\" on the status line: there, stopping a query only stops",
            "lens listening to it.",
            "",
            "History is kept in $HOME/.unify_history -- the same file, in the",
            "same format, as unify-run -i -- so Up recalls what you typed last",
            "time in either program. unify-run's query shorthand works here",
            "too: ? colour( $x ); is the goal colour( $x ).",
            "",
            "M-x transcript.write-file saves the transcript as plain text,",
            "exactly the lines on screen, to a file you name.",
            "",
            "F1 with the cursor on a builtin or a reserved word -- print,",
            "findall, foreach -- opens that word's page, taken from the",
            "language's own documents. [[language]] lists them all.",
            "",
            "See [[keys]] for every binding and [[getting-started]].",
        } );
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    TranscriptPanel m_panel;
};

} // namespace

LENS_MODULE( TranscriptModule );

} // namespace lens
