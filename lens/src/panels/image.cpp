/**
 * @file panels/image.cpp
 *
 * The Image panel -- G4: what this world's image is, whether the world has
 * moved since, its startup goal, the insert policy.
 *
 * A module like any other (model/module.hpp): its view and its keys, its
 * commands and their default bindings, and its help pages. What it shows
 * lives in the Model, which folds the session's events into it.
 */

#include "../model/module.hpp"
#include "../model/panel-kit.hpp"
#include "../model/scroll.hpp"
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

/** The insert policy one step along: replace, append, fail, round again. */
void stepInsertPolicy( Model& model, int step )
{
    static const int kOrder[] = { kPolicyReplace, kPolicyAppend, kPolicyFail };
    int at = 0;
    for( int i = 0; i < 3; ++i ) {
        if( kOrder[i] == model.image().policy ) { at = i; }
    }
    at = ( at + step + 3 ) % 3;
    model.image().policy = kOrder[at];
    model.setMessage( std::string( "insert will " )
                      + ( kOrder[at] == kPolicyReplace
                              ? "replace the predicates the file defines"
                          : kOrder[at] == kPolicyAppend
                              ? "append to the predicates the file defines"
                              : "refuse a file that defines an existing predicate" ) );
}

/**
 * The Image panel's own keys: one letter per action, named on its last
 * line, and Left/Right for the policy as the Source panel's selector has.
 * The same commands the menu and M-x run, so there is one path each.
 */
std::vector<CommandRequest> foldImagePanel( Model& model, const Key& key )
{
    ImageState& im = model.image();
    const int moved = moveListCursor( key, im.changeSelected,
                                      (int) im.history.changes.size(), 10 );
    if( moved >= 0 ) {
        im.changeSelected = moved;
        return {};
    }
    if( key.code == Key::Code::Left )  { stepInsertPolicy( model, -1 ); return {}; }
    if( key.code == Key::Code::Right ) { stepInsertPolicy( model, +1 ); return {}; }
    if( key.code != Key::Code::Char || key.ctrl || key.alt ) {
        return std::vector<CommandRequest>();
    }
    switch( key.ch ) {
    case U's': return runCommand( model, "image.save" );
    case U'c': return runCommand( model, "image.compact" );
    case U'l': return runCommand( model, "image.load" );
    case U'i': return runCommand( model, "image.insert" );
    case U'g': return runCommand( model, "image.startup" );
    case U'p': return runCommand( model, "image.policy" );
    case U'r': return runCommand( model, "image.check" );
    default:   break;
    }
    return std::vector<CommandRequest>();
}

/** A prompt's answer with the blanks round it gone; empty for none. */
std::string trimmed( const std::string& text )
{
    const std::string::size_type first = text.find_first_not_of( " \t" );
    if( first == std::string::npos ) {
        return std::string();
    }
    const std::string::size_type last = text.find_last_not_of( " \t" );
    return text.substr( first, last - first + 1 );
}

/** Where a save or load is offered first: where this world came from. */
std::string offeredImagePath( const Model& model )
{
    return model.image().path.empty() ? std::string( "world.ufyimg" )
                                      : model.image().path;
}

/**
 * The save prompt, for image.save and image.compact: the file, offered as
 * the one this world came from, and a `save` asking to compact or not
 * (`index` 1 or 0) with the startup goal.
 */
void promptSave( Model& m, bool compact )
{
    m.openPrompt( compact ? "Save compacted image to: " : "Save image to: ",
                  offeredImagePath( m ),
        [compact]( Model& model, const std::string& answer ) {
            std::vector<CommandRequest> requests;
            const std::string path = trimmed( answer );
            if( path.empty() ) {
                model.setMessage( "no file name given; nothing saved" );
                return requests;
            }
            CommandRequest request;
            request.kind = "save";
            request.path = path;
            request.text = model.image().startupGoal;
            request.index = compact ? 1 : 0;
            requests.push_back( request );
            model.setMessage( ( compact ? "saving compacted " : "saving " ) + path );
            return requests;
        } );
}

/** A line of the panel's upper part: what it is, and what it says. */
struct ImageLine {
    std::string name;
    std::string value;
    Attr        attr;
};

const int kNameWidth = 10;

/** Where things are in a tile of this size: drawing and scrolling agree. */
struct ImageLayout {
    std::vector<ImageLine> lines;   //!< the upper part, from the first row
    int listRow = 0;                //!< the first change's row, from the top
    int listRows = 0;               //!< how many changes fit; 0 for none shown
};

/**
 * G4: the Image panel. What this world's image is, whether the world has
 * moved since, what a save would write as its startup goal, what an
 * insert would do, the files the world was built from and whether the disk
 * still agrees; then what was done to the world, newest first.
 */
ImageLayout layoutImage( const Model& model, const Rect& inner )
{
    ImageLayout out;
    const ImageState& im = model.image();
    Attr dim;
    dim.colour = Colour::Dim;

    const int rows = inner.h > 1 ? inner.h - 1 : inner.h;   /* the key line */

    const auto row = [ & ]( const char* name, const std::string& value,
                            const Attr& attr ) {
        ImageLine line;
        line.name = name;
        line.value = value;
        line.attr = attr;
        out.lines.push_back( line );
    };

    /* A path's end names the file; its start is what a narrow tile drops. */
    const int valueWidth = std::max( 1, inner.w - kNameWidth );
    if( im.path.empty() ) {
        row( "image", "none yet \xc2\xb7 s saves this world as one", dim );
    } else if( im.pathNew ) {
        const std::string verb = "new, to be saved as ";
        row( "image", verb + elideFront( im.path, valueWidth - displayWidth( verb ) ), dim );
    } else {
        const std::string verb = im.pathLoaded ? "loaded from " : "saved to ";
        row( "image", verb + elideFront( im.path, valueWidth - displayWidth( verb ) ),
             Attr() );
    }
    if( model.capabilities().location != "local"
        && !model.capabilities().location.empty() ) {
        /* SESSION-API.md section 7: paths are the core's. */
        row( "", "paths are on " + model.capabilities().location, dim );
    }

    if( !im.generationKnown ) {
        row( "state", "no session", dim );
    } else if( hasUnsavedChanges( im ) ) {
        Attr warn;
        warn.colour = Colour::Warning;
        warn.bold = true;
        std::ostringstream os;
        if( im.recovered ) {
            os << "unsaved \xc2\xb7 recovered from its journal, never saved since";
        } else if( im.generation <= im.cleanGeneration ) {
            os << "unsaved \xc2\xb7 the startup goal was changed";
        } else {
            os << "unsaved \xc2\xb7 changed since generation " << im.cleanGeneration
               << ", now " << im.generation;
        }
        row( "state", os.str(), warn );
    } else {
        row( "state", im.path.empty() || im.pathNew ? "unchanged since lens started"
                                      : ( im.pathLoaded ? "unchanged since loaded"
                                                        : "unchanged since saved" ),
             Attr() );
    }

    if( model.capabilities().journal ) {
        /* G4.13: where a crash would leave this session. */
        row( "journal", im.journal.empty()
                            ? std::string( "off \xc2\xb7 a crash loses what is unsaved" )
                            : elideFront( im.journal, valueWidth ),
             im.journal.empty() ? dim : Attr() );
    }
    row( "startup", im.startupGoal.empty() ? std::string( "(none) \xc2\xb7 g sets one" )
                                           : im.startupGoal,
         im.startupGoal.empty() ? dim : Attr() );
    row( "insert", std::string( "\xe2\x97\x82 " ) + policyName( im.policy ) + " \xe2\x96\xb8",
         Attr() );
    if( model.catalogue().loaded ) {
        /* What the program holds: the engine's builtins and the helpers
         * desugaring makes are not what anyone means by "the world". */
        std::uint32_t predicates = 0;
        std::uint32_t clauses = 0;
        for( const us::CatalogueEntry& e : model.catalogue().entries ) {
            if( e.origin.kind == us::Origin::Kind::Builtin
                || e.origin.kind == us::Origin::Kind::Synthesized
                || e.clauseCount == 0 ) {
                continue;
            }
            ++predicates;
            clauses += e.clauseCount;
        }
        std::ostringstream os;
        os << predicates << ( predicates == 1 ? " predicate, " : " predicates, " )
           << clauses << ( clauses == 1 ? " clause" : " clauses" );
        row( "world", os.str(), Attr() );
    }
    if( !im.lastOutcome.empty() ) {
        Attr outcome;
        if( im.lastFailed ) {
            outcome.colour = Colour::Error;
            outcome.bold = true;   /* G8.4: not by hue alone */
        }
        row( "last", im.lastOutcome, outcome );
    }

    /*
     * The files the world was built from: as the core compared them with the
     * disk, those that differ first, so that they are never the ones a short
     * tile leaves out. Without a history, as the catalogue knows them, by
     * module, in the order they were read.
     */
    std::vector<us::ModuleFile> files;
    if( im.historyKnown ) {
        files = im.history.files;
        std::stable_partition( files.begin(), files.end(), []( const us::ModuleFile& f ) {
            return f.state != us::ModuleFile::State::Same;
        } );
    } else {
        std::vector<std::pair<us::ModuleId, std::string>> modules;
        for( const us::CatalogueEntry& e : model.catalogue().entries ) {
            if( e.origin.kind != us::Origin::Kind::Module || e.origin.file.empty() ) {
                continue;
            }
            bool seen = false;
            for( const auto& m : modules ) {
                if( m.second == e.origin.file ) { seen = true; break; }
            }
            if( !seen ) { modules.emplace_back( e.key.module, e.origin.file ); }
        }
        std::sort( modules.begin(), modules.end() );
        for( const auto& m : modules ) {
            us::ModuleFile file;
            file.file = m.second;
            files.push_back( file );
        }
    }

    row( "", "", Attr() );
    const int changes = im.historyKnown ? (int) im.history.changes.size() : 0;
    if( files.empty() ) {
        row( "modules", im.historyKnown || model.catalogue().loaded
                            ? "(none: nothing was read from a file)" : "(no listing yet)", dim );
    } else {
        /* With changes to show below, the files leave them half the room. */
        const int room = rows - (int) out.lines.size();
        const int most = changes > 0 ? std::max( 1, ( room - 2 ) / 2 ) : std::max( 1, room );
        for( std::size_t i = 0; i < files.size(); ++i ) {
            const char* const name = i == 0 ? "modules" : "";
            if( (int) i == most - 1 && i + 1 < files.size() && i > 0 ) {
                std::ostringstream os;
                os << "(+" << ( files.size() - i ) << " more)";
                row( name, os.str(), dim );
                break;
            }
            Attr attr;
            std::string mark;
            if( files[i].state == us::ModuleFile::State::Differs ) {
                attr.colour = Colour::Warning;
                attr.bold = true;   /* G8.4: not by hue alone */
                mark = "  differs on disk";
            } else if( files[i].state == us::ModuleFile::State::Missing ) {
                attr = dim;
                mark = "  not on disk";
            }
            row( name, elideFront( files[i].file,
                                   std::max( 1, valueWidth - displayWidth( mark ) ) ) + mark, attr );
        }
    }

    if( changes > 0 && rows - (int) out.lines.size() >= 3 ) {
        row( "", "", Attr() );
        std::ostringstream os;
        os << im.history.total << ", newest first";
        row( "changes", os.str(), Attr() );
        out.listRow = (int) out.lines.size();
        out.listRows = rows - out.listRow;
    }
    return out;
}


void drawImage( CellGrid& grid, const Model& model, const Rect& inner, bool focused )
{
    const ImageState& im = model.image();
    const ImageLayout at = layoutImage( model, inner );
    Attr dim;
    dim.colour = Colour::Dim;
    const int rows = inner.h > 1 ? inner.h - 1 : inner.h;

    for( int i = 0; i < (int) at.lines.size() && i < rows; ++i ) {
        const ImageLine& line = at.lines[ (std::size_t) i ];
        grid.drawText( inner.x, inner.y + i, line.name, inner.w, dim );
        grid.drawText( inner.x + kNameWidth, inner.y + i, line.value,
                       inner.w - kNameWidth, line.attr );
    }

    const int total = (int) im.history.changes.size();
    const int top = ensureVisible( im.changeSelected, total, at.listRows, im.changeTop );
    const int idWidth = (int) std::to_string( im.history.total ).size();
    for( int i = 0; i < at.listRows && top + i < total; ++i ) {
        const us::Change& change = im.history.changes[ (std::size_t) ( top + i ) ];
        const int y = inner.y + at.listRow + i;
        Attr attr;
        if( top + i == im.changeSelected && focused ) {
            attr.reverse = true;
            grid.fill( inner.x, y, inner.w, 1, U' ', attr );
        }
        const std::string id = std::to_string( change.id );
        grid.drawText( inner.x, y,
                       "  " + std::string( (std::size_t) std::max( 0, idWidth - (int) id.size() ), ' ' )
                           + id + "  " + changeLine( change, inner.w - idWidth - 4 ),
                       inner.w, attr );
    }

    /* Kept whatever else has to go: the panel says how to use it. */
    if( inner.h > 1 ) {
        grid.drawText( inner.x, inner.y + inner.h - 1,
                       model.keymap().respell(
                           "s Save  c Compact  l Load  i Insert  g Startup goal  "
                           "\xe2\x97\x82\xe2\x96\xb8 Policy  F1 Help" ),
                       inner.w, dim );
    }
}


class ImagePanel final : public Panel {
public:
    PanelKind kind() const override { return PanelKind::Image; }
    std::string title() const override { return "Image"; }

    std::string helpTopic( const Model& model, const Buffer& buffer ) const override
    {
        (void) model; (void) buffer;
        return "image";
    }

    std::vector<CommandRequest> fold( Model& model, Buffer& buffer,
                                      const Key& key ) const override
    {
        (void) buffer;
        return foldImagePanel( model, key );
    }

    void followCursor( Model& model, Buffer& buffer, const Rect& inner ) const override
    {
        ImageState& im = model.image();
        const int total = (int) im.history.changes.size();
        im.changeSelected = std::max( 0, std::min( im.changeSelected, total - 1 ) );
        im.changeTop = ensureVisible( im.changeSelected, total,
                                      layoutImage( model, inner ).listRows, im.changeTop );
        (void) buffer;
    }

    bool observeScroll( const Model& model, const Buffer& buffer,
                        const Rect& inner, ScrollView& out ) const override
    {
        const ImageState& im = model.image();
        out.cursorLine = im.changeSelected;
        out.topLine = im.changeTop;
        out.viewportRows = layoutImage( model, inner ).listRows;
        out.totalLines = (int) im.history.changes.size();
        (void) buffer;
        return out.viewportRows > 0;
    }

    void view( CellGrid& grid, const Model& model, const Buffer& buffer,
               const Rect& inner, bool focused ) const override
    {
        drawImage( grid, model, inner, focused );
        (void) buffer;
    }
};


class ImageModule final : public Module {
public:
    ModuleInfo info() const override
    {
        ModuleInfo info;
        info.id = "image";
        info.title = "Image";
        info.order = 500;
        return info;
    }

    void registerCommands( CommandTable& table ) const override
    {
        /*
         * G4: the image. In the order a session uses them, the panel first,
         * since it is where the rest are explained; in the menus the panel is
         * under View, and what acts on files is under File.
         */
        const auto imagesUsable = []( const Model& m ) { return m.capabilities().images; };

        table.add( Command( "view.image", "Image",
                            "Show the Image panel: the image this world was "
                            "saved to or loaded from, whether it has changed "
                            "since, the startup goal and the insert policy." )
                       .menu( "View", 31 )
                       .helpTopic( "image" )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Image );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.save", "Save image\xe2\x80\xa6",
                            "Write the whole world to an image file: the texts "
                            "it was built from and every change since, with the "
                            "startup goal. Asks for the file name." )
                       .menu( "File", 20 )
                       .helpTopic( "image.save" )
                       .enabledWhen( imagesUsable )
                       .onRun( []( Model& m ) {
                           promptSave( m, false );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.compact", "Save image compacted\xe2\x80\xa6",
                            "Save the world with its changes folded into the "
                            "files' text: each file as the world now has it, "
                            "and no change log. Loads to the same world as a "
                            "save. Asks for the file name." )
                       .menu( "File", 21 )
                       .helpTopic( "image.compact" )
                       .enabledWhen( []( const Model& m ) {
                           return m.capabilities().images && m.capabilities().compact;
                       } )
                       .onRun( []( Model& m ) {
                           promptSave( m, true );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.load", "Load image\xe2\x80\xa6",
                            "Replace the world with an image's. Asks for the "
                            "file name, and first asks whether to go on when the "
                            "world holds changes no image has. Waits for running "
                            "queries; runs the image's startup goal." )
                       .menu( "File", 11 )
                       .helpTopic( "image.load" )
                       .enabledWhen( imagesUsable )
                       .onRun( []( Model& m ) {
                           m.openPrompt( "Load image: ", offeredImagePath( m ),
                               []( Model& model, const std::string& answer ) {
                                   const std::string path = trimmed( answer );
                                   if( path.empty() ) {
                                       model.setMessage( "no file name given; nothing loaded" );
                                       return std::vector<CommandRequest>();
                                   }
                                   return model.requestLoad( path );
                               } );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.insert", "Insert file\xe2\x80\xa6",
                            "Add a Unify source file to the world under the "
                            "insert policy -- all of it or, if it has an error "
                            "or a query, none of it. Asks for the file name." )
                       .menu( "File", 12 )
                       .helpTopic( "image.insert" )
                       .enabledWhen( imagesUsable )
                       .onRun( []( Model& m ) {
                           m.openPrompt( "Insert file: ", m.image().insertPath,
                               []( Model& model, const std::string& answer ) {
                                   std::vector<CommandRequest> requests;
                                   const std::string path = trimmed( answer );
                                   if( path.empty() ) {
                                       model.setMessage( "no file name given; nothing inserted" );
                                       return requests;
                                   }
                                   CommandRequest request;
                                   request.kind = "insert";
                                   request.path = path;
                                   request.index = (std::uint64_t) model.image().policy;
                                   requests.push_back( request );
                                   model.setMessage( "inserting " + path + " ("
                                                     + policyName( model.image().policy ) + ")" );
                                   return requests;
                               } );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.startup", "Startup goal\xe2\x80\xa6",
                            "Set the goal the next save writes into the image, "
                            "to be run each time it is loaded. Empty for none." )
                       .menu( "Run", 30 )
                       .helpTopic( "image.startup" )
                       .onRun( []( Model& m ) {
                           m.openPrompt( "Startup goal: ", m.image().startupGoal,
                               []( Model& model, const std::string& answer ) {
                                   model.image().startupGoal = trimmed( answer );
                                   model.setMessage( model.image().startupGoal.empty()
                                       ? std::string( "no startup goal; the next save writes none" )
                                       : "the next save runs " + model.image().startupGoal
                                             + " on load" );
                                   std::vector<CommandRequest> requests;
                                   if( model.capabilities().journal ) {
                                       /* So a crash before that save keeps it. */
                                       CommandRequest request;
                                       request.kind = "startup";
                                       request.text = model.image().startupGoal;
                                       requests.push_back( request );
                                   }
                                   return requests;
                               } );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.policy", "Insert policy",
                            "Choose what insert does with a predicate the file "
                            "defines that already exists: replace it (the "
                            "default), append to it, or refuse the file." )
                       .menu( "File", 13 )
                       .helpTopic( "image.insert" )
                       .onRun( []( Model& m ) {
                           stepInsertPolicy( m, +1 );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.check", "Check files against the disk",
                            "Compare the files the world was built from with "
                            "what the disk holds now. The Image panel marks "
                            "those that differ, and those that are gone." )
                       .menu( "File", 40 )
                       .helpTopic( "image" )
                       .enabledWhen( []( const Model& m ) { return m.capabilities().history; } )
                       .onRun( []( Model& m ) {
                           m.showPanel( PanelKind::Image );
                           m.image().historyStale = true;
                           m.setMessage( "comparing the files with the disk" );
                           return std::vector<CommandRequest>();
                       } ) );

        table.add( Command( "image.recover", "Recover a session\xe2\x80\xa6",
                            "Ask again about the journal a session left when it "
                            "ended without saving -- the one beside the image "
                            "lens was started with, or world.ufyjournal -- and "
                            "recover it or set it aside." )
                       .menu( "File", 41 )
                       .helpTopic( "image.journal" )
                       .enabledWhen( []( const Model& m ) { return m.capabilities().journal; } )
                       .onRun( []( Model& m ) {
                           std::vector<CommandRequest> requests;
                           const std::string home = m.image().journalHome.empty()
                               ? std::string( "world.ufyjournal" ) : m.image().journalHome;
                           CommandRequest request;
                           request.kind = "journal";
                           request.path = home;
                           requests.push_back( request );
                           m.setMessage( "looking for " + home );
                           return requests;
                       } ) );
    }

    void bindKeys( Keymap& keymap ) const override
    {
        bindDefault( keymap, "F2", "image.save" );
    }

    std::vector<HelpTopic> helpTopics() const override
    {
        std::vector<HelpTopic> topics;
        addTopic( topics, "image", "The image", {
            "A world can be kept: saved to an image file, loaded back later",
            "-- here or in another session -- and added to from source files.",
            "The Image panel (M-x view.image, or View > Image) shows:",
            "",
            "  image     the file this world was last saved to or loaded from",
            "  state     unsaved, if the world changed since; and since when",
            "  journal   where a crash would leave what is unsaved",
            "  startup   the goal the next save writes, run on every load",
            "  insert    what insert does to a predicate that exists",
            "  world     how many predicates and clauses it holds",
            "  last      what the last save, load or insert did",
            "  modules   the source files the world was built from; marked, if",
            "            the disk has another text now, or none",
            "  changes   what was done to the world, newest first: files read,",
            "            definitions typed, facts queries asserted, ...",
            "",
            "Its keys:",
            "",
            "  s            save              (F2 anywhere)",
            "  c            save compacted",
            "  l            load",
            "  i            insert a source file",
            "  g            set the startup goal",
            "  Left/Right   change the insert policy  (p steps it too)",
            "  Up/Down      go through the changes",
            "  r            compare the files with the disk again",
            "",
            "The files are compared when the panel appears and when the world",
            "changes, not when a file does: press r after editing one. The",
            "world keeps the text it read; i reads the file again.",
            "",
            "An image is text: the files the world was built from, byte for",
            "byte, then every change made since, in order -- definitions typed",
            "at the prompt, F3's redefinitions, facts queries asserted and",
            "retracted. Loading replays it, so the loaded world answers as the",
            "saved one did, in the same order.",
            "",
            "See [[image.save]], [[image.compact]], [[image.load]],",
            "[[image.insert]], [[image.startup]] and [[image.journal]]; with",
            "an engine in another process, [[remote]].",
        } );

        addTopic( topics, "image.journal", "The journal, and recovering a session", {
            "While the world holds changes no image has, lens keeps it in a",
            "journal: a file beside the image, written as the world changes.",
            "If lens is killed, or the machine loses power, before you save,",
            "the journal still holds the world -- everything you saw happen.",
            "",
            "Where it is:",
            "",
            "  unify-lens world.ufyimg   world.ufyjournal, beside the image",
            "  unify-lens                world.ufyjournal, here",
            "",
            "After a save or a load the journal is the image's. While the world",
            "is as saved there is no journal file at all, so finding one means",
            "a session ended without saving.",
            "",
            "When lens starts and finds one, it asks:",
            "",
            "  y            recover it: the world is the one that session left,",
            "               unsaved -- F2 saves it, to the image lens was",
            "               started with",
            "  n, Esc, C-g  set it aside as <journal>.declined, replacing an",
            "               older one, and start as usual. Nothing is deleted:",
            "               it can be recovered later by renaming it back.",
            "",
            "A recovered world does not run the image's startup goal: it ran",
            "in the session the journal kept. If lens was killed in the middle",
            "of writing the journal, the part cut short is left out and the",
            "dialog says how much.",
            "",
            "M-x image.recover asks again. A load or save that would put the",
            "journal where another session left one sets that one aside too,",
            "and the transcript says so. unify-lens --no-journal keeps none.",
            "",
            "See [[image]], [[image.save]] and [[image.load]].",
        } );

        addTopic( topics, "image.save", "Saving an image", {
            "F2, s in the Image panel, or M-x image.save. Asks for the file;",
            "offers the one this world came from. An image ends in .ufyimg",
            "by convention, though nothing insists.",
            "",
            "The whole world is saved; there is no way to leave part out. A",
            "later change can name a clause an earlier one made, so an image",
            "missing the earlier one would load to a wrong world, not a",
            "smaller one.",
            "",
            "Saving writes to a temporary file and renames it into place, so",
            "the file holds the old image or the new one, never half of",
            "either -- whatever stops lens part way.",
            "",
            "The startup goal is written into the image: see",
            "[[image.startup]]. A query that is running keeps running; what",
            "it changes after the save began is not in the image, and the",
            "Image panel says unsaved again.",
            "",
            "See [[image]], [[image.compact]] and [[image.load]].",
        } );

        addTopic( topics, "image.compact", "Saving an image compacted", {
            "c in the Image panel, or M-x image.compact. Saves as F2 does, but",
            "with the changes folded into the files' text, so the image says",
            "what the world is rather than how it got there:",
            "",
            "  - each file the world was built from, as the world now has it:",
            "    a retracted clause gone, a redefined predicate's new clauses",
            "    where its old ones were, an asserted fact after the clauses",
            "    of its predicate -- in the order queries try them",
            "  - comments, imports and the layout around them, as they were",
            "  - what no file ever defined -- typed at the prompt, or only",
            "    asserted -- after the files, one block for each origin",
            "",
            "The image loads to the same world a save's does: the same",
            "predicates answering the same queries in the same order. Only",
            "the history is gone -- which change made what -- so a compacted",
            "image is smaller and reads like source. The files on disk are",
            "not touched.",
            "",
            "If the world cannot be compacted, nothing is written and the",
            "transcript says why; F2 still saves it.",
            "",
            "See [[image.save]] and [[image]].",
        } );

        addTopic( topics, "image.load", "Loading an image", {
            "M-x image.load, or l in the Image panel. Asks for the file.",
            "",
            "A load REPLACES the world: everything in it now is gone, and",
            "the image's world takes its place. So if the world has changed",
            "since it was last saved or loaded -- or the Source panel holds an",
            "edit you never sent -- lens asks first, and lists what would be",
            "lost:",
            "",
            "  y            load it",
            "  n, Esc, C-g  keep this world; nothing is sent, nothing changes",
            "",
            "To keep the changes, answer n and save first (F2).",
            "",
            "What else a load does:",
            "",
            "  - It waits for running queries to finish, and requests made",
            "    meanwhile wait for it. A query waiting for more answers to be",
            "    asked for, or halted in the debugger, is ended instead. One",
            "    that runs on without finding an answer holds it up for good:",
            "    this engine cannot stop it (the status line says so).",
            "  - It reads the whole file before changing anything. A file",
            "    that is not an image, or a newer format, is refused, and",
            "    the world stays exactly as it was.",
            "  - It does not read the source files the image was saved from:",
            "    their text is in the image. An import of one of them later is",
            "    answered from the image too.",
            "  - It runs the image's startup goal, as if you had typed it at",
            "    the prompt: its output and answers appear in the",
            "    transcript. If it fails, it says so there -- the load has",
            "    happened all the same. See [[image.startup]].",
            "  - World undo does not reach back across it: C-x C-z has",
            "    nothing to take back in the new world.",
            "",
            "See [[image]], [[image.save]] and [[world-undo]].",
        } );

        addTopic( topics, "image.insert", "Inserting a file", {
            "M-x image.insert, or i in the Image panel. Asks for a Unify",
            "source file and adds its definitions to the world -- all of",
            "them, or none:",
            "",
            "  - a parse error anywhere, in the file or in a file it imports,",
            "    and nothing is added and nothing replaced;",
            "  - a query { ... } block, and the same: a query cannot be taken",
            "    back once run. To run a file's queries, type its text at the",
            "    prompt instead;",
            "  - otherwise everything lands at once. A query running",
            "    meanwhile sees the old definitions or the new, never a mix.",
            "",
            "The policy says what happens to a predicate the file defines",
            "that is already in the world. Left and Right in the Image panel",
            "change it:",
            "",
            "  replace   the default: its old clauses go, the file's are the",
            "            definition. Predicates the file does not define are",
            "            not touched.",
            "  append    the file's clauses go after the old ones.",
            "  fail      the file is refused if it defines any predicate",
            "            that already exists.",
            "",
            "The transcript says what was defined and replaced, or why",
            "nothing was; the errors go to Diagnostics.",
            "",
            "See [[image]] and [[overwrite-policies]].",
        } );

        addTopic( topics, "image.startup", "The startup goal", {
            "A goal saved with the image and run each time it is loaded --",
            "to start a program, open a device, print a greeting.",
            "",
            "g in the Image panel, or M-x image.startup, sets it; an empty",
            "answer clears it. The NEXT save writes it. Loading an image",
            "takes the image's goal, so saving again keeps it. Until that",
            "save the world counts as changed, and the journal has the goal:",
            "see [[image.journal]].",
            "",
            "On load it runs exactly as if typed at the prompt: it appears",
            "in the transcript as an input line, its answers and output",
            "under it, and F5 runs it again. A startup goal that fails, or",
            "names a predicate that does not exist, says so there -- and the",
            "world is loaded all the same.",
            "",
            "One line, one goal. Its effects are not part of the image: an",
            "image holds what the world was, and the goal runs afresh.",
            "",
            "See [[image.load]] and [[image]].",
        } );
        return topics;
    }

    std::vector<const Panel*> panels() const override { return { &m_panel }; }

private:
    ImagePanel m_panel;
};

} // namespace

LENS_MODULE( ImageModule );

} // namespace lens
