/**
 * @file rule-change.cpp
 *
 * Model's half of renaming and deleting a rule -- see rule-change.hpp.
 */

#include "model.hpp"
#include "completion.hpp"
#include "rule-text.hpp"

#include <algorithm>

namespace lens {

namespace {

/** One of the clauses has no text of its own: a running program asserted it. */
bool textless( const std::vector<us::ClauseSpan>& spans )
{
    return std::any_of( spans.begin(), spans.end(),
                        []( const us::ClauseSpan& s ) { return s.line == 0; } );
}

const char* const kNoText = "a running program added clauses that have no text of their own";

std::string trimmed( const std::string& text )
{
    const std::size_t from = text.find_first_not_of( " \t" );
    return from == std::string::npos
               ? std::string()
               : text.substr( from, text.find_last_not_of( " \t" ) - from + 1 );
}

std::string nameList( const std::vector<us::PredicateKey>& keys )
{
    std::string out;
    for( const us::PredicateKey& key : keys ) {
        out += ( out.empty() ? "" : ", " ) + predicateName( key );
    }
    return out;
}

} // namespace


bool Model::ruleAtHand( us::PredicateKey& key, us::Origin& origin ) const
{
    const Buffer* focused = focusedBuffer();
    if( focused && focused->kind == PanelKind::Source
        && m_sourceShows == SourceShows::Definition && m_definition.set ) {
        key = m_definition.key;
        origin = m_definition.origin;
        return !m_definition.fresh;
    }
    const std::vector<CatalogueRow> rows = catalogueRows();
    if( m_catalogue.selected < 0 || m_catalogue.selected >= (int) rows.size() ) {
        return false;
    }
    const int entry = rows[ (std::size_t) m_catalogue.selected ].entry;
    if( entry < 0 ) {
        return false;
    }
    key = m_catalogue.entries[ (std::size_t) entry ].key;
    origin = m_catalogue.entries[ (std::size_t) entry ].origin;
    return true;
}


bool Model::ruleCanChange() const
{
    us::PredicateKey key;
    us::Origin origin;
    return ruleAtHand( key, origin ) && !isEnginesOwn( origin );
}


bool Model::ruleChangeWaits()
{
    if( m_rule.stage == RuleChange::Stage::Looking ) {
        m_message = "still looking who calls " + predicateName( m_rule.key );
        return true;
    }
    if( m_rule.busy() ) {
        m_message = std::string( "still " )
                  + ( m_rule.kind == RuleChange::Kind::Rename ? "renaming " : "deleting " )
                  + predicateName( m_rule.key );
        return true;
    }
    if( m_undo.undoPending || m_definition.redefinePending ) {
        m_message = "the last change is still on its way";
        return true;
    }
    return false;
}


std::string Model::undoObstacle( const us::PredicateKey& key, const us::Origin& origin ) const
{
    /*
     * Known not to be enough before anything is sent. An asserted clause
     * has no text of its own (the core sends its debug form), and
     * a definition is taken away in EVERY module, while undo can put its
     * text back in one.
     */
    if( origin.kind == us::Origin::Kind::Asserted || isEnginesOwn( origin ) ) {
        return predicateName( key ) + "'s clauses have no text of their own to put back";
    }
    for( const us::CatalogueEntry& e : m_catalogue.entries ) {
        if( samePredicate( e.key, key ) && e.key.module != key.module && e.clauseCount > 0 ) {
            return predicateName( key ) + " also has clauses in " + catalogueGroupOf( e );
        }
    }
    return std::string();
}


// -- rename ------------------------------------------------------------------

void Model::askRenameRule()
{
    us::PredicateKey key;
    us::Origin origin;
    if( !ruleAtHand( key, origin ) ) {
        m_message = "select a rule in the Catalogue first";
        return;
    }
    if( isEnginesOwn( origin ) ) {
        m_message = predicateName( key ) + " is the engine's own; it cannot be renamed";
        return;
    }
    if( ruleChangeWaits() ) {
        return;
    }
    if( m_definition.set && m_definition.dirty && !m_definition.fresh
        && samePredicate( m_definition.key, key ) ) {
        m_message = "Source holds an unsent edit of " + predicateName( key )
                  + ": F3 sends it, C-z takes it back";
        return;
    }
    const std::string obstacle = undoObstacle( key, origin );
    if( !obstacle.empty() ) {
        /* It would come out as one definition in one place, or not parse. */
        m_message = "not renamed: " + obstacle;
        return;
    }
    openPrompt( "Rename " + predicateName( key ) + " to: ", key.name,
                [ key ]( Model& m, const std::string& typed ) {
                    return m.renameRule( key, trimmed( typed ) );
                } );
}


std::vector<CommandRequest> Model::renameRule( const us::PredicateKey& key,
                                               const std::string& name )
{
    std::vector<CommandRequest> requests;
    if( name.empty() || name == key.name ) {
        m_message = "not renamed: " + predicateName( key ) + " keeps its name";
        return requests;
    }
    if( !isRuleName( name ) ) {
        m_message = "'" + name + "' is not a name: letters, digits and _, "
                    "and no digit first";
        return requests;
    }
    us::PredicateKey wanted = key;
    wanted.name = name;
    for( const us::PredicateKey& builtin : m_caps.builtins ) {
        if( samePredicate( builtin, wanted ) ) {
            m_message = "not renamed: " + predicateName( wanted ) + " is a builtin";
            return requests;
        }
    }
    for( const us::CatalogueEntry& e : m_catalogue.entries ) {
        if( samePredicate( e.key, wanted ) ) {
            m_message = "not renamed: " + predicateName( wanted )
                      + ( e.origin.kind == us::Origin::Kind::Builtin ? " is a builtin"
                                                                     : " already exists" );
            return requests;
        }
    }
    /* The reserved words are the pages the language's documents have. */
    if( m_helpBook && m_helpBook->topic( "keyword." + name ) ) {
        m_message = "not renamed: " + name + " is a word of the language";
        return requests;
    }
    if( ruleChangeWaits() ) {
        return requests;
    }
    requests.push_back( startRuleChange( RuleChange::Kind::Rename, key ) );
    m_rule.newName = name;
    m_message = "renaming " + predicateName( key ) + " to " + predicateName( wanted );
    return requests;
}


/** Whatever it is, it begins with the text as the core holds it now. */
CommandRequest Model::startRuleChange( RuleChange::Kind kind, const us::PredicateKey& key )
{
    m_rule = RuleChange();
    m_rule.kind = kind;
    m_rule.key = key;
    m_rule.stage = RuleChange::Stage::Fetching;
    CommandRequest request;
    request.kind = "rule-source";
    request.text = key.name;
    request.index = key.arity;
    request.handle = (std::uint64_t) key.module;
    return request;
}


// -- F3 on a text whose name was changed -------------------------------------

std::vector<us::PredicateKey> Model::namesInstead() const
{
    std::vector<us::PredicateKey> names;
    if( !m_definition.set || m_definition.fresh ) {
        return names;
    }
    for( const us::PredicateKey& head : clauseHeads( m_definition.editor.text() ) ) {
        if( samePredicate( head, m_definition.key ) ) {
            return std::vector<us::PredicateKey>();
        }
        if( std::none_of( names.begin(), names.end(), [ & ]( const us::PredicateKey& k ) {
                return samePredicate( k, head ); } ) ) {
            names.push_back( head );
        }
    }
    return names;
}


void Model::askNameChanged()
{
    if( ruleChangeWaits() ) {
        return;
    }
    const SourceDefinition& d = m_definition;
    m_confirmObstacle = textless( d.spans ) ? kNoText : undoObstacle( d.key, d.origin );
    openConfirmTile( ConfirmKind::NameChanged, "Rename it?" );
}


void Model::beginAsNewRule()
{
    m_definition.fresh = true;
    m_definition.key = us::PredicateKey();
    m_definition.text.clear();
    m_definition.spans.clear();
    m_definition.highlight = -1;
}


bool Model::answerNameChanged( bool rename, std::vector<CommandRequest>& requests )
{
    if( m_confirmKind != ConfirmKind::NameChanged ) {
        return false;
    }
    closeConfirm();
    showPanel( PanelKind::Source );
    if( rename && !namesInstead().empty() ) {
        requests = renameByEdit();
        return true;
    }
    if( !rename && !namesInstead().empty() ) {
        beginAsNewRule();
    }
    /* F3 again: on a text changed meanwhile it asks what it has to. */
    if( const Command* send = m_commands.find( "source.redefine" ) ) {
        requests = send->run( *this );
    }
    return true;
}


std::vector<CommandRequest> Model::renameByEdit()
{
    std::vector<CommandRequest> requests;
    if( ruleChangeWaits() ) {
        return requests;
    }
    const SourceDefinition& d = m_definition;
    m_rule = RuleChange();
    m_rule.kind = RuleChange::Kind::Rename;
    m_rule.edited = true;
    m_rule.key = d.key;
    m_rule.oldText = d.text;
    m_rule.oldOrigin = d.origin;
    m_rule.obstacle = textless( d.spans ) ? kNoText : undoObstacle( d.key, d.origin );
    /* Typed by a person, as every F3's text is, wherever the old came from. */
    m_rule.newText = d.editor.text() + "\n";
    m_rule.newOrigin.kind = us::Origin::Kind::Transcript;
    m_rule.stage = RuleChange::Stage::Defining;
    m_message = "renaming " + predicateName( d.key ) + " to " + nameList( namesInstead() );
    CommandRequest request;
    request.kind = "rule-define";
    requests.push_back( request );
    return requests;
}


// -- delete ------------------------------------------------------------------

void Model::askDeleteRule()
{
    us::PredicateKey key;
    us::Origin origin;
    if( !ruleAtHand( key, origin ) ) {
        m_message = "select a rule in the Catalogue first";
        return;
    }
    if( isEnginesOwn( origin ) ) {
        m_message = predicateName( key ) + " is the engine's own; it cannot be deleted";
        return;
    }
    if( ruleChangeWaits() ) {
        return;
    }
    openDeleteConfirm( key, undoObstacle( key, origin ) );
}


void Model::openDeleteConfirm( const us::PredicateKey& key, const std::string& obstacle )
{
    m_confirmKey = key;
    m_confirmObstacle = obstacle;
    /*
     * Not in the Catalogue's column, where the question and what it costs
     * would be cut off -- but the keyboard goes back there afterwards.
     */
    closeConfirm();
    const TileId from = m_layout.focused();
    m_layout.focus( largestTile() );
    openConfirmTile( ConfirmKind::DeleteRule, "Delete the rule?" );
    m_confirmFrom = from;
}


// -- the answers -------------------------------------------------------------

void Model::noteRuleRequest( us::RequestId req, const std::string& kind )
{
    if( m_rule.stage == RuleChange::Stage::Looking ) {
        m_rule.looking.insert( req );
        return;
    }
    m_rule.req = req;
    if( kind != "rule-source" ) {
        m_undo.outstanding.insert( req );
    }
}


bool Model::foldRuleChange( const us::Event& event )
{
    using Stage = RuleChange::Stage;
    RuleChange& r = m_rule;
    if( !r.busy() ) {
        return false;
    }
    const us::SourceText* text = std::get_if<us::SourceText>( &event.body );
    const us::Defined* defined = std::get_if<us::Defined>( &event.body );
    const us::Failed* failed = std::get_if<us::Failed>( &event.body );
    const us::RequestId req = text ? text->req : defined ? defined->req
                            : failed ? failed->req : us::kNoRequest;
    if( req == us::kNoRequest ) {
        return false;
    }

    if( r.stage == Stage::Looking ) {
        if( !r.looking.erase( req ) ) {
            return false;
        }
        if( text && callsRule( text->text, r.key ) ) {
            r.callers.push_back( predicateName( text->key ) );
        }
        lookForCallers();
        return true;   /* a rule gone meanwhile is nobody's error */
    }
    if( req != r.req ) {
        return false;
    }

    const std::string verb = r.kind == RuleChange::Kind::Rename ? "renamed" : "deleted";
    if( failed ) {
        const bool half = r.stage == Stage::Removing && !r.created.empty();
        m_message = half ? nameList( r.created ) + " is defined, but " + predicateName( r.key )
                               + " could not be taken away: " + failed->reason
                         : "not " + verb + ": " + failed->reason;
        r = RuleChange();
        return false;   /* the transcript says it too */
    }
    if( text && r.stage == Stage::Fetching ) {
        ruleTextArrived( *text );
        return true;
    }
    if( defined && r.stage == Stage::Defining ) {
        std::vector<us::PredicateKey> keys = defined->added;
        keys.insert( keys.end(), defined->replaced.begin(), defined->replaced.end() );
        if( defined->errorCount > 0 || keys.empty() ) {
            m_message = "not renamed: " + ( defined->errorCount > 0
                            ? "the text has errors; " + predicateName( r.key )
                                  + " is as it was" + ( r.edited ? ", and your edit stays here" : "" )
                            : std::string( "the text defines nothing" ) );
            r = RuleChange();
            return false;
        }
        for( const us::PredicateKey& k : keys ) {
            if( clausesOf( m_catalogue, k ) > 0 && !samePredicate( k, r.key )
                && r.obstacle.empty() && !defined->replaced.empty() ) {
                r.obstacle = predicateName( k ) + " had clauses lens had not fetched";
            }
        }
        if( defined->queriesRun > 0 ) {
            r.obstacle = "its text ran a query, and what a query did cannot be taken back";
        }
        r.created = keys;
        r.stage = Stage::Removing;
        CommandRequest request;
        request.kind = "rule-undefine";
        m_outbox.push_back( request );
        return false;
    }
    if( defined && r.stage == Stage::Removing ) {
        finishRuleChange();
    }
    return false;
}


void Model::ruleTextArrived( const us::SourceText& text )
{
    RuleChange& r = m_rule;
    r.oldText = text.text;
    r.oldOrigin = text.origin;
    r.obstacle = textless( text.clauses ) ? kNoText : undoObstacle( r.key, text.origin );

    CommandRequest request;
    if( r.kind == RuleChange::Kind::Delete ) {
        if( !r.obstacle.empty() && m_confirmObstacle.empty() ) {
            /* Only the text could say so, and `y` was to something else. */
            const us::PredicateKey key = r.key;
            const std::string obstacle = r.obstacle;
            r = RuleChange();
            openDeleteConfirm( key, obstacle );
            return;
        }
        r.stage = RuleChange::Stage::Removing;
        request.kind = "rule-undefine";
        m_outbox.push_back( request );
        return;
    }
    if( !r.obstacle.empty() ) {
        m_message = "not renamed: " + r.obstacle;
        r = RuleChange();
        return;
    }
    r.newText = renamedRule( text.text, r.key, r.newName );
    r.newOrigin = text.origin;   /* a module's rule stays in its module */
    r.stage = RuleChange::Stage::Defining;
    request.kind = "rule-define";
    m_outbox.push_back( request );
}


void Model::finishRuleChange()
{
    RuleChange& r = m_rule;
    const bool renamed = r.kind == RuleChange::Kind::Rename;

    UndoEntry entry;
    entry.ruleChange = true;
    entry.key = r.key;
    entry.label = predicateName( r.key )
                + ( renamed ? " renamed to " + nameList( r.created ) : " deleted" );
    entry.touched = r.created;
    entry.touched.push_back( r.key );
    for( const us::PredicateKey& k : r.created ) {
        UndoInverse inverse;
        inverse.kind = UndoInverse::Kind::Undefine;
        inverse.key = k;
        entry.inverse.push_back( inverse );
    }
    UndoInverse restore;
    restore.kind = UndoInverse::Kind::Define;
    restore.text = r.oldText;
    restore.origin = r.oldOrigin;
    entry.inverse.push_back( restore );
    entry.undoable = r.obstacle.empty();
    entry.reason = r.obstacle;

    SourceDefinition& d = m_definition;
    const bool shown = d.set && !d.fresh && samePredicate( d.key, r.key );
    if( renamed ) {
        const us::PredicateKey now = r.created.front();
        entry.renamedTo = now;
        m_catalogue.follow = now;
        if( shown ) {
            /* What was sent is what the core holds; then its own text of it. */
            d.key = now;
            d.text = r.newText;
            d.origin = r.newOrigin;
            if( r.edited ) {
                d.baseline = r.newText.substr( 0, r.newText.size() - 1 );
                d.dirty = d.editor.text() != d.baseline;
            }
            d.pending = true;
            d.pendingKey = now;
            CommandRequest request;
            request.kind = "source";
            request.text = now.name;
            request.index = now.arity;
            request.handle = (std::uint64_t) now.module;
            m_outbox.push_back( request );
        }
    } else if( shown || ( d.pending && samePredicate( d.pendingKey, r.key ) ) ) {
        m_definition = SourceDefinition();
        if( m_sourceShows == SourceShows::Definition ) {
            m_sourceShows = SourceShows::Nothing;
        }
    }

    m_undo.entries.push_back( entry );
    while( m_undo.entries.size() > WorldUndoState::kDepth ) {
        m_undo.entries.pop_front();
    }
    sayInTranscript( "-- " + entry.label );
    r.label = entry.label;
    r.outcome = entry.label + ( entry.undoable ? "; C-x C-z takes that back"
                                               : "; this cannot be undone: " + entry.reason );
    m_message = r.outcome;

    r.stage = RuleChange::Stage::Looking;
    for( const us::CatalogueEntry& e : m_catalogue.entries ) {
        /* One text per name: the core's holds every module's clauses. */
        const auto same = [ & ]( const us::PredicateKey& k ) { return samePredicate( k, e.key ); };
        if( !isEnginesOwn( e.origin ) && !samePredicate( e.key, r.key )
            && std::none_of( r.created.begin(), r.created.end(), same )
            && ( r.toLook.empty() || !same( r.toLook.back() ) ) ) {
            r.toLook.push_back( e.key );
        }
    }
    lookForCallers();
}


void Model::sayInTranscript( const std::string& line )
{
    if( Buffer* buffer = transcript() ) {
        TranscriptEntry entry;
        entry.kind = TranscriptEntry::Kind::Status;
        entry.text = line;
        buffer->transcript.entries.push_back( entry );
    }
}


void Model::lookForCallers()
{
    RuleChange& r = m_rule;
    if( !r.looking.empty() ) {
        return;   /* one batch at a time */
    }
    if( !r.toLook.empty() ) {
        const std::size_t n = std::min( r.toLook.size(), RuleChange::kLookAtOnce );
        for( std::size_t i = 0; i < n; ++i ) {
            const us::PredicateKey& key = r.toLook[i];
            CommandRequest request;
            request.kind = "rule-source";
            request.text = key.name;
            request.index = key.arity;
            request.handle = (std::uint64_t) key.module;
            m_outbox.push_back( request );
        }
        r.toLook.erase( r.toLook.begin(), r.toLook.begin() + (std::ptrdiff_t) n );
        return;
    }

    if( callsRule( "query { " + m_image.startupGoal + "; }", r.key ) ) {
        r.callers.push_back( "the startup goal" );
    }
    if( !r.callers.empty() ) {
        std::sort( r.callers.begin(), r.callers.end() );
        r.callers.erase( std::unique( r.callers.begin(), r.callers.end() ), r.callers.end() );
        const std::string name = predicateName( r.key );
        sayInTranscript( "-- " + name + " is still called by:" );
        for( const std::string& caller : r.callers ) {
            sayInTranscript( "--   " + caller );
        }
        if( m_message == r.outcome ) {
            /* Not over what a later key said. */
            m_message = r.label + "; still called by "
                      + ( r.callers.size() == 1
                              ? r.callers.front()
                              : std::to_string( r.callers.size() )
                                    + " others: see the transcript" );
        }
    }
    r = RuleChange();
}

} // namespace lens
