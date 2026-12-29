/**
 * @file vault-unify-world.cpp
 *
 * @author Timo Weggen
 *
 * Implementation of unification engine.
 */

#include <algorithm>
#include <string>
 
#include <boost/shared_ptr.hpp>
#include <boost/thread.hpp>

#include <list>

#include <vault-unification.hpp>

#include <vault-unify-clause-builtin.hpp>
#include <vault-unify-debug.hpp>
#include "vault-unify-clause-standard.hpp"

#include <set>

namespace vault {
namespace unify {


/**
 * ROADMAP Phase 1 (Ownership model), pass 2: program-lifetime cleanup.
 *
 * Order matters here only in the sense that everything below must run
 * BEFORE m_rootState (an ExecutionState held by value) and everything it
 * owns are destroyed automatically once this destructor's body returns
 * (normal member-destruction order): ExecutionState::~ExecutionState() /
 * Clause::~Clause() / StandardClause::~StandardClause() no longer touch
 * term memory themselves (see their comments), relying on this pass having
 * already freed it.
 *
 * 1) TermDebugInfo/FileDebugInfo. Every TermDebugInfo is exclusively owned
 *    by World (ExecutionState::appendClause() and AnyTermFactory::
 *    operator()(ConsTermInput), vault-unify-parser.cpp, both always
 *    construct a fresh one). FileDebugInfo is different: since ROADMAP
 *    Phase 2 ("File imports / include") gave parseExecuteSegment() a real,
 *    non-NULL pFileDebugInfo (unify-run.cpp for the main program, and
 *    RuntimeContext itself for each imported file -- forwarded via
 *    PrologParser::Context::setFileDebugInfo()), the SAME FileDebugInfo
 *    pointer is now genuinely aliased across every TermDebugInfo built while
 *    parsing that one file (AnyTermFactory::operator()(ConsTermInput) reads
 *    it back via Context::getFileDebugInfo() for each), so de-duplicating
 *    before deleting is load-bearing here, not merely defensive. It is not
 *    sufficient on its own, though: a file that never builds a single term
 *    (e.g. one containing only further `import` statements or comments)
 *    would never be reached by this discovery at all -- see
 *    adoptFileDebugInfo()'s comment (include/vault-unify.hpp) for the
 *    explicit registry that closes that gap, swept together with this one
 *    below via the same de-duplicating set. This whole pass runs first,
 *    while every AbstractTerm* map key (whatever it points at, or used to)
 *    is still exactly the value it was inserted with; nothing here
 *    dereferences a key, only the mapped TermDebugInfo / FileDebugInfo
 *    pointer values.
 *
 * 2) Clause database term trees. Every clause's head term, and (for
 *    StandardClause) every term in its body Goal's list, across the WHOLE
 *    ExecutionState tree (root + any child states), collected into ONE
 *    de-duplicated set and deleted exactly once -- see the ownership note
 *    on collectTermTree()/deleteTermTree() in vault-unify.hpp for why a
 *    per-clause pass would risk a double free (a clause's own head and
 *    body can still share a repeated variable's VarTerm*). `if` statement
 *    desugaring (AnyTermFactory::operator()(IfStatementInput),
 *    vault-unify-parser.cpp) used to also alias a VarTerm between sibling
 *    clauses -- and into whichever query the `if` appeared in -- but no
 *    longer does: it clones cond/body into fresh variables private to
 *    each synthesized clause (cloneTermTree(), declared next to
 *    collectTermTree()/deleteTermTree()), so that is no longer a reason
 *    this pass has to span the whole ExecutionState tree in one set --
 *    it still does, but only for the intra-clause reason above (and
 *    because a single wide pass is simpler than one pass per clause).
 *
 * Deliberately NOT freed here: query Goal term trees. These are owned by
 * whichever SolveJob solved that query and are actually gone by the time
 * World is destroyed now -- ~SolveJob() (vault-unify-solvejob.cpp) frees
 * them itself, which is only safe because the clause database no longer
 * aliases into them (see the previous paragraph); see the comment on
 * SolveJob's m_arenaGoals cleanup there for the detail.
 */
World::~World()
{
    /*
     * De-duplicate the TermDebugInfo values as well as the FileDebugInfos:
     * the '->' desugaring in vault-unify-parser.cpp registers one
     * TermDebugInfo under SEVERAL term keys (pre-goal and replacement
     * terms share the same info object), so deleting per map entry would
     * double-free (found as a heap-use-after-free by the ASan leak run).
     */
    std::set<const TermDebugInfo*> visitedTermDebugInfos;
    std::set<const FileDebugInfo*> visitedFileDebugInfos;
    std::list<TermDebugInfo*> lsAllDebugInfos( m_lsRetiredDebugInfos );
    TermDebugMap::const_iterator itTDI, itTDIEnd = m_mapDebugInfos.end();
    for( itTDI = m_mapDebugInfos.begin(); itTDI != itTDIEnd; ++itTDI ) {
        lsAllDebugInfos.push_back( itTDI->second );
    }
    std::list<TermDebugInfo*>::const_iterator itAll, itAllEnd = lsAllDebugInfos.end();
    for( itAll = lsAllDebugInfos.begin(); itAll != itAllEnd; ++itAll ) {
        TermDebugInfo* pTermDebugInfo = *itAll;
        if( !pTermDebugInfo ) {
            continue;
        }
        if( !visitedTermDebugInfos.insert( pTermDebugInfo ).second ) {
            // Already freed via another key or the retired list.
            continue;
        }
        const FileDebugInfo* pFileDebugInfo = pTermDebugInfo->getFileDebugInfo();
        if( pFileDebugInfo && visitedFileDebugInfos.insert( pFileDebugInfo ).second ) {
            delete pFileDebugInfo;
        }
        delete pTermDebugInfo;
    }
    m_mapDebugInfos.clear();
    m_lsRetiredDebugInfos.clear();

    /*
     * ROADMAP Phase 2 ("File imports / include", SPEC.md section 15):
     * adoptFileDebugInfo()-registered FileDebugInfos (see that method's
     * comment, include/vault-unify.hpp) -- one per file parseExecuteSegment
     * is ever handed (the main program, each distinct imported file). Fed
     * into the SAME visitedFileDebugInfos set as the TermDebugInfo-reachable
     * ones above, so a FileDebugInfo discovered both ways (the common case:
     * a file that built at least one term) is still deleted exactly once,
     * while one discovered ONLY here (a file that built zero terms, e.g. an
     * import-only or comment-only file) is no longer left leaked.
     */
    std::list<FileDebugInfo*>::const_iterator itOwnedFDI, itOwnedFDIEnd = m_lsOwnedFileDebugInfos.end();
    for( itOwnedFDI = m_lsOwnedFileDebugInfos.begin(); itOwnedFDI != itOwnedFDIEnd; ++itOwnedFDI ) {
        const FileDebugInfo* pFileDebugInfo = *itOwnedFDI;
        if( pFileDebugInfo && visitedFileDebugInfos.insert( pFileDebugInfo ).second ) {
            delete pFileDebugInfo;
        }
    }
    m_lsOwnedFileDebugInfos.clear();

    std::set<const AbstractTerm*> visitedTerms;
    m_rootState.collectAllTermTrees( visitedTerms );
    std::set<const AbstractTerm*>::const_iterator itTerm, itTermEnd = visitedTerms.end();
    for( itTerm = visitedTerms.begin(); itTerm != itTermEnd; ++itTerm ) {
        delete *itTerm;
    }

    // m_rootState and everything it recursively owns (child ExecutionStates,
    // Clause objects) are destroyed automatically right after this body
    // returns -- see ExecutionState::~ExecutionState().
}


void World::setTermDebugInfo( const AbstractTerm* pTerm, TermDebugInfo* pTermDebugInfo )
{
    // Engine item E14: this is the lock the two TXWTODO comments asked for.
    //
    // LOCK ORDER: ExecutionState::appendClause() calls this while already
    // holding clauseDbMutex(), so m_mutexDebugInfos is always taken SECOND
    // and must never be held while taking the clause-db lock.
    // Engine item E12: a staged parse's debug info waits with its clauses.
    if( Staging* pStaging = staging() ) {
        // A value replaced while staging is retired, as below. A variable
        // met twice in a clause is one VarTerm given a value each time, so
        // dropping the old value leaked one TermDebugInfo per repeat on
        // every insert.
        TermDebugInfo*& rSlot = pStaging->debugInfos[pTerm];
        if( rSlot && rSlot != pTermDebugInfo ) {
            Guard g( m_mutexDebugInfos );
            m_lsRetiredDebugInfos.push_back( rSlot );
        }
        rSlot = pTermDebugInfo;
        return;
    }

    Guard g( m_mutexDebugInfos );

    /*
     * Do NOT delete a replaced value here: TermDebugInfo objects can be
     * registered under several term keys (see the '->' desugaring in
     * vault-unify-parser.cpp), so the old value may still be referenced by
     * another entry. Park it on the retired list instead; the
     * de-duplicating sweep in ~World() reclaims it exactly once.
     */
    TermDebugMap::iterator it = m_mapDebugInfos.find( pTerm );
    if( it != m_mapDebugInfos.end() && it->second && it->second != pTermDebugInfo ) {
        m_lsRetiredDebugInfos.push_back( it->second );
    }
    m_mapDebugInfos[pTerm] = pTermDebugInfo;
}


void World::forgetTermDebugInfo( const AbstractTerm* pTerm )
{
    if( Staging* pStaging = staging() ) {
        std::map<const AbstractTerm*, TermDebugInfo*>::iterator itStaged
            = pStaging->debugInfos.find( pTerm );
        if( itStaged != pStaging->debugInfos.end() ) {
            Guard g( m_mutexDebugInfos );
            if( itStaged->second ) {
                m_lsRetiredDebugInfos.push_back( itStaged->second );
            }
            pStaging->debugInfos.erase( itStaged );
        }
    }

    Guard g( m_mutexDebugInfos );
    TermDebugMap::iterator it = m_mapDebugInfos.find( pTerm );
    if( it != m_mapDebugInfos.end() ) {
        if( it->second ) {
            m_lsRetiredDebugInfos.push_back( it->second );
        }
        m_mapDebugInfos.erase( it );
    }
}


size_t World::termDebugInfoCount()
{
    Guard g( m_mutexDebugInfos );
    return m_mapDebugInfos.size();
}


TermDebugInfo* World::getTermDebugInfo( const AbstractTerm* pTerm )
{
    // Engine item E14. The reader needs the lock as much as the writer:
    // a std::map lookup concurrent with a std::map insert is undefined
    // behaviour outright, not a benign word-sized race, and this lookup is
    // reachable from the debugger's thread while the parser is inserting.
    if( Staging* pStaging = staging() ) {
        std::map<const AbstractTerm*, TermDebugInfo*>::const_iterator itStaged
            = pStaging->debugInfos.find( pTerm );
        if( itStaged != pStaging->debugInfos.end() ) {
            return itStaged->second;
        }
    }

    Guard g( m_mutexDebugInfos );

    TermDebugMap::iterator it = m_mapDebugInfos.find( pTerm );
    if( it != m_mapDebugInfos.end() ) {
        return it->second;
    } else {
        return NULL;
    }
}


#if 0
int World::appendRootClause( const Clause* pClause, ClauseId& out_uid )
{
    static ClauseId nextClauseId;
    m_rootClauses.push_back( pClause );
    out_uid = ++nextClauseId;
    return 0;
}
#endif


void World::init()
{
    // Engine item E1: builtins belong to no module and have no source
    // file. In particular NOT their own C++ file -- every builtin calls
    // setDebugLocation( "file://" __FILE__, ... ) in its constructor, so
    // taking the origin from there would register a "module" per builtin
    // implementation file and attribute engine internals to it.
    ClauseOrigin originBuiltin;
    originBuiltin.kind = ClauseOrigin::BUILTIN;

    WorldPtr spWorld = shared_from_this();
    m_rootState.appendClause( spWorld, new UnifyBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new PrintBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new EmitBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new MemberBuiltinClause(), originBuiltin );
    // ROADMAP Phase 2: Arithmetic and comparison builtins (SPEC.md).
    m_rootState.appendClause( spWorld, new ArithEvalBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new CompareBuiltinClause(), originBuiltin );
    // ROADMAP ("for"/"foreach" loops + ranges, language owner request
    // 2026-08-21, SPEC.md): what `foreach`'s synthesized clause and a
    // variable-bounds range desugar to, respectively.
    m_rootState.appendClause( spWorld, new ArrayAtBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new RangeBuiltinClause(), originBuiltin );
    // ROADMAP Phase 2: String operations (concat, compare, match), SPEC.md.
    // Compare already exists via the comparison operators (CompareBuiltinClause
    // above); this adds concat/strlen (parser-recognized, like findall) and
    // the contains/startswith/endswith plain goal builtins (soft-reserved by
    // clause order -- see vault-unify-clause-builtin.hpp's class comments).
    m_rootState.appendClause( spWorld, new ConcatBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new StrlenBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new ContainsBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new StartswithBuiltinClause(), originBuiltin );
    m_rootState.appendClause( spWorld, new EndswithBuiltinClause(), originBuiltin );
}


World::World()
        : m_rootState( NULL, this )
        , m_mutationGeneration( 0 )
        , m_pReplayHooks( NULL )
{
}


/** 
 * Trigger shutdown of this world. 
 *
 * @param spWorld
 *    A shared poin the to this world.
 *    If the shared pointer leaves scope, the world can be considered to
 *    be deleted.
 */
int World::asyncShutdown( WorldPtr spWorld )
{
    if( this != spWorld.get() ) {
        return -EINVAL;
    }
    /// TODO: Trigger shutdown of world object, interrupting all async
    /// Execution states recursively.
    return 0;
}


/*
 * Engine item E1 (clause provenance): the module registry.
 *
 * A vector for the id space and a map for the lookup, rather than one
 * std::map<std::string,ModuleId> that also has to be reverse-searched:
 * moduleFile() is on the catalogue's path, and scanning a map to turn an id
 * back into a file would make listing a large world quadratic for no reason.
 *
 * No locking here -- appendClause() holds World::clauseDbMutex() across the
 * call. See moduleIdForFile()'s declaration for why that is deliberate.
 */
ModuleId World::moduleIdForFile( const std::string& uriFile )
{
    if( uriFile.empty() ) {
        return NO_MODULE;
    }

    std::map<std::string, ModuleId>::const_iterator it
        = m_mapModuleIds.find( uriFile );
    if( it != m_mapModuleIds.end() ) {
        return it->second;
    }

    m_lsModuleFiles.push_back( uriFile );
    const ModuleId id = (ModuleId) m_lsModuleFiles.size();
    m_mapModuleIds[uriFile] = id;
    return id;
}


const std::string& World::moduleFile( ModuleId id ) const
{
    static const std::string strEmpty;
    if( id == NO_MODULE || id > m_lsModuleFiles.size() ) {
        return strEmpty;
    }
    return m_lsModuleFiles[(size_t)(id - 1)];
}



/*
 * Engine item E2 (definition catalogue).
 *
 * Maintained incrementally at the two points where the clause database
 * changes -- appendClause() and retract's retire() -- rather than rebuilt
 * on demand. Rebuilding means walking every clause in the World to answer
 * "what is defined?", which is what the REPL's `:list` does and what makes
 * it O(database) per keystroke in a browser that asks after every edit.
 *
 * No locking in catalogueAppend()/catalogueRetire(): both are called from
 * inside a critical section that already holds clauseDbMutex(). The reader
 * (copyCatalogue) takes it, which is the reader-safety half of engine item
 * E14 -- see that function's declaration.
 */
static bool catalogueKeyForClause(
        const vault::unify::Clause* pClause,
        vault::unify::PredicateKey& out_key )
{
    if( !pClause ) {
        return false;
    }
    const vault::unify::ConsTerm* pHead = pClause->leftHandTerm();
    if( !pHead ) {
        return false;
    }
    out_key.name = pHead->getName().value();
    out_key.arity = pHead->getArity();
    out_key.module = pClause->getOrigin().module;
    return true;
}


void World::catalogueAppend( const Clause* pClause )
{
    PredicateKey key;
    if( !catalogueKeyForClause( pClause, key ) ) {
        return;
    }

    std::map<PredicateKey, CatalogueEntry>::iterator it
        = m_mapCatalogue.find( key );
    if( it == m_mapCatalogue.end() ) {
        CatalogueEntry entry;
        entry.key = key;
        entry.kind = pClause->getOrigin().kind;
        entry.uriFile = pClause->getOrigin().uriFile;
        entry.firstLine = pClause->getOrigin().line;
        entry.clauseCount = 1;
        entry.retiredCount = 0;
        entry.generation = pClause->getAppendGeneration();
        m_mapCatalogue[key] = entry;
        return;
    }

    ++it->second.clauseCount;
    it->second.generation = pClause->getAppendGeneration();
}


void World::catalogueRetire( const Clause* pClause )
{
    PredicateKey key;
    if( !catalogueKeyForClause( pClause, key ) ) {
        return;
    }

    std::map<PredicateKey, CatalogueEntry>::iterator it
        = m_mapCatalogue.find( key );
    if( it == m_mapCatalogue.end() ) {
        return;
    }

    if( it->second.clauseCount > 0 ) {
        --it->second.clauseCount;
    }
    ++it->second.retiredCount;
    it->second.generation = pClause->getRetireGeneration();

    // The entry is deliberately NOT erased when clauseCount reaches zero.
    // A predicate every clause of which has been retracted still exists as
    // far as the database is concerned -- its tombstones are still walked
    // by every goal -- and a browser that made such a predicate vanish
    // would hide exactly the state a user is most likely to be debugging.
    // retiredCount is what says what happened.
}


size_t World::retirePredicate( const std::string& strName, int nArity,
                               size_t beforeIndex )
{
    Guard g( clauseDbMutex() );
    return retirePredicateLocked( strName, nArity, beforeIndex );
}


size_t World::retirePredicateLocked( const std::string& strName, int nArity,
                                     size_t beforeIndex, uint64_t generation )
{
    ExecutionState* pRoot = getRootState();
    const size_t nEnd = std::min( beforeIndex, pRoot->m_clauseStore.size() );

    /* First find them, so a retirement of nothing bumps no generation. */
    std::vector<Clause*> lsVictims;
    for( size_t i = 0; i < nEnd; ++i ) {
        Clause* pClause = pRoot->m_clauseStore.at( i );
        if( !pClause || pClause->isRetired() ) {
            continue;
        }
        if( pClause->getOrigin().kind == ClauseOrigin::BUILTIN ) {
            continue;
        }
        const ConsTerm* pHead = pClause->leftHandTerm();
        if( !pHead || pHead->getArity() != nArity
            || pHead->getName().value() != strName ) {
            continue;
        }
        lsVictims.push_back( pClause );
    }
    if( lsVictims.empty() ) {
        return 0;
    }

    const uint64_t gen = generation ? generation : bumpGeneration();
    for( size_t i = 0; i < lsVictims.size(); ++i ) {
        lsVictims[i]->retire( gen );
        catalogueRetire( lsVictims[i] );
    }
    return lsVictims.size();
}


size_t World::retireAppendedSince( size_t fromIndex )
{
    Guard g( clauseDbMutex() );

    ExecutionState* pRoot = getRootState();
    std::vector<Clause*> lsVictims;
    for( size_t i = fromIndex; i < pRoot->m_clauseStore.size(); ++i ) {
        Clause* pClause = pRoot->m_clauseStore.at( i );
        // An assert a query made meanwhile is not the define's to take
        // back: it would be taken back or not depending on whether the
        // worker ran before this, which no replay could say.
        if( !pClause || pClause->isRetired()
            || pClause->getOrigin().kind == ClauseOrigin::BUILTIN
            || pClause->getOrigin().kind == ClauseOrigin::ASSERTED ) {
            continue;
        }
        lsVictims.push_back( pClause );
    }
    if( lsVictims.empty() ) {
        return 0;
    }
    const uint64_t gen = bumpGeneration();
    for( size_t i = 0; i < lsVictims.size(); ++i ) {
        lsVictims[i]->retire( gen );
        catalogueRetire( lsVictims[i] );
    }
    return lsVictims.size();
}


size_t World::clauseStoreSize()
{
    Guard g( clauseDbMutex() );
    return getRootState()->m_clauseStore.size();
}


size_t World::undefinePredicate( const std::string& strName, int nArity )
{
    Guard g( clauseDbMutex() );
    const size_t retired = retirePredicateLocked(
        strName, nArity, getRootState()->m_clauseStore.size() );
    if( retired > 0 ) {
        m_changeLog.noteUndefine( strName, nArity, (uint32_t) retired,
                                  currentGeneration() );
    }
    return retired;
}


uint32_t World::beginText( bool moduleText, const std::string& uri,
                           const boost::shared_ptr<const std::string>& text,
                           ChangeEntry::Policy policy,
                           const std::string& canonicalKey, bool wholeFile )
{
    if( Staging* pStaging = staging() ) {
        Staging::Event e;
        e.kind = Staging::Event::OPEN;
        e.moduleText = moduleText;
        e.uri = uri;
        e.text = text;
        e.policy = policy;
        e.key = canonicalKey;
        e.wholeFile = wholeFile;
        pStaging->events.push_back( e );
        return (uint32_t) pStaging->events.size();
    }
    Guard g( clauseDbMutex() );
    return m_changeLog.openText( moduleText, uri, text, policy,
                                 currentGeneration(), canonicalKey, wholeFile );
}


void World::endText( uint32_t id, uint32_t errors )
{
    if( Staging* pStaging = staging() ) {
        Staging::Event e;
        e.kind = Staging::Event::CLOSE;
        e.errors = errors;
        pStaging->events.push_back( e );
        return;
    }
    Guard g( clauseDbMutex() );
    m_changeLog.closeText( id, errors );
}


void World::noteImportAlias( const std::string& canonicalKey,
                             const std::string& resolvedPath )
{
    if( Staging* pStaging = staging() ) {
        Staging::Event e;
        e.kind = Staging::Event::ALIAS;
        e.key = canonicalKey;
        e.path = resolvedPath;
        pStaging->events.push_back( e );
        return;
    }
    Guard g( clauseDbMutex() );
    m_changeLog.noteImportAlias( canonicalKey, resolvedPath );
}


void World::snapshotChangeLog( std::vector<ChangeEntry>& out_lsEntries,
                               uint64_t& out_generation )
{
    Guard g( clauseDbMutex() );
    out_lsEntries = m_changeLog.entries();
    out_generation = currentGeneration();
}


void World::snapshotChangeLog( std::vector<ChangeEntry>& out_lsEntries,
                               uint64_t& out_generation,
                               std::vector<SnapshotClause>& out_lsClauses )
{
    Guard g( clauseDbMutex() );
    out_lsEntries = m_changeLog.entries();
    out_generation = currentGeneration();
    out_lsClauses.clear();
    ExecutionState* pRoot = getRootState();
    const size_t n = pRoot->m_clauseStore.size();
    for( size_t i = 0; i < n; ++i ) {
        const Clause* pClause = pRoot->m_clauseStore.at( i );
        if( pClause && pClause->getOrigin().changeEntry ) {
            out_lsClauses.push_back( SnapshotClause( pClause, !pClause->isRetired() ) );
        }
    }
}


void World::copyHistory( size_t offset, size_t limit,
                         std::vector<std::pair<uint32_t, ChangeEntry> >& out_lsNewest,
                         std::vector<ChangeEntry>& out_lsModuleTexts,
                         size_t& out_total, uint64_t& out_generation )
{
    out_lsNewest.clear();
    out_lsModuleTexts.clear();
    Guard g( clauseDbMutex() );
    const std::vector<ChangeEntry>& entries = m_changeLog.entries();
    out_total = entries.size();
    out_generation = currentGeneration();
    for( size_t i = offset; i < entries.size() && out_lsNewest.size() < limit; ++i ) {
        const size_t at = entries.size() - 1 - i;
        out_lsNewest.push_back( std::make_pair( (uint32_t) ( at + 1 ), entries[at] ) );
    }
    for( size_t i = 0; i < entries.size(); ++i ) {
        if( entries[i].kind == ChangeEntry::TEXT && entries[i].moduleText ) {
            out_lsModuleTexts.push_back( entries[i] );
        }
    }
}


void World::changeLogAppend( const Clause* pClause, ClauseOrigin& io_origin )
{
    m_changeLog.noteAppend( pClause,
                            io_origin.kind == ClauseOrigin::ASSERTED,
                            currentGeneration(),
                            io_origin.changeEntry, io_origin.changeOrdinal );
}


void World::changeLogRetract( const Clause* pClause )
{
    const ClauseOrigin& origin = pClause->getOrigin();
    m_changeLog.noteRetract( pClause, origin.changeEntry, origin.changeOrdinal,
                             currentGeneration() );
}


void World::changeLogPosition( uint32_t& out_entry, uint32_t& out_clauses )
{
    Guard g( clauseDbMutex() );
    m_changeLog.position( out_entry, out_clauses );
}


bool World::retractClause( Clause* pClause )
{
    Guard g( clauseDbMutex() );
    if( pClause->isRetired() ) {
        return false;
    }
    pClause->retire( bumpGeneration() );
    // Engine item E2: the catalogue in step with the tombstone, inside the
    // same critical section, so no reader sees a count that disagrees with
    // the clause list. Lens gate G4: and the change log, the same way.
    catalogueRetire( pClause );
    changeLogRetract( pClause );
    return true;
}


void World::replacePredicatesSince( size_t boundary,
                                    std::set<std::pair<std::string, int> >& out_replaced )
{
    Guard g( clauseDbMutex() );

    std::set<std::pair<std::string, int> > defined;
    ExecutionState* pRoot = getRootState();
    for( size_t i = boundary; i < pRoot->m_clauseStore.size(); ++i ) {
        const Clause* pClause = pRoot->m_clauseStore.at( i );
        if( !pClause || !pClause->leftHandTerm() ) {
            continue;
        }
        const ClauseOrigin::Kind kind = pClause->getOrigin().kind;
        if( kind == ClauseOrigin::BUILTIN || kind == ClauseOrigin::SYNTHESIZED
            || kind == ClauseOrigin::ASSERTED ) {
            continue;
        }
        defined.insert( std::make_pair( pClause->leftHandTerm()->getName().value(),
                                        pClause->leftHandTerm()->getArity() ) );
    }
    for( std::set<std::pair<std::string, int> >::const_iterator it = defined.begin();
         it != defined.end(); ++it ) {
        if( retirePredicateLocked( it->first, it->second, boundary ) > 0 ) {
            out_replaced.insert( *it );
        }
    }
}


bool World::claimImport( const std::string& key )
{
    if( Staging* pStaging = staging() ) {
        return !m_importedFiles.count( key ) && pStaging->claims.insert( key ).second;
    }
    return m_importedFiles.insert( key ).second;
}


void World::adoptFileDebugInfo( FileDebugInfo* pFileDebugInfo )
{
    // Not staged: a staged parse's file is the world's to free either way,
    // and owning it changes nothing a reader of the world can see.
    m_lsOwnedFileDebugInfos.push_back( pFileDebugInfo );
}


// ---------------------------------------------------------------------------
// Engine item E12: staged parse and commit
// ---------------------------------------------------------------------------

namespace {

/**
 * The staging this thread has begun, if any. Thread-local, so no other
 * thread -- a query asserting on the worker, the debugger reading debug
 * info -- ever sees it, and nothing needs a lock to read it.
 */
thread_local Staging* t_pStaging = NULL;

} // namespace


void World::beginStaging( Staging& staging )
{
    t_pStaging = &staging;
}


void World::endStaging()
{
    t_pStaging = NULL;
}


Staging* World::staging() const
{
    return ( t_pStaging && t_pStaging->world() == this ) ? t_pStaging : NULL;
}


bool World::commitStaging( Staging& s, bool replace, bool failIfDefined,
                           std::set<std::pair<std::string, int> >& out_replaced,
                           std::set<std::pair<std::string, int> >& out_conflicts )
{
    Guard g( clauseDbMutex() );

    std::set<std::pair<std::string, int> > defined;
    for( size_t i = 0; i < s.events.size(); ++i ) {
        const Staging::Event& e = s.events[i];
        // A desugared clause's name is unique to it, so it never replaces
        // or clashes with anything; and a staged parse asserts nothing.
        if( e.kind == Staging::Event::CLAUSE && e.pClause->leftHandTerm() ) {
            defined.insert( std::make_pair( e.pClause->leftHandTerm()->getName().value(),
                                            e.pClause->leftHandTerm()->getArity() ) );
        }
    }

    if( failIfDefined ) {
        std::map<PredicateKey, CatalogueEntry>::const_iterator it;
        for( it = m_mapCatalogue.begin(); it != m_mapCatalogue.end(); ++it ) {
            if( it->second.clauseCount > 0
                && defined.count( std::make_pair( it->first.name, it->first.arity ) ) ) {
                out_conflicts.insert( std::make_pair( it->first.name, it->first.arity ) );
            }
        }
        if( !out_conflicts.empty() ) {
            return false;
        }
    }

    /*
     * One generation for all of it, published LAST. Every clause is stamped
     * with it and every retirement too, but the world's own counter moves
     * to it only once the last of them is in place: a query that starts
     * meanwhile snapshots the generation before, and sees none of this --
     * the new clauses are too new for it, the retired ones not yet retired.
     */
    const uint64_t generation = currentGeneration() + 1;
    ExecutionState* pRoot = getRootState();
    const size_t boundary = pRoot->m_clauseStore.size();
    std::vector<uint32_t> open;
    for( size_t i = 0; i < s.events.size(); ++i ) {
        Staging::Event& e = s.events[i];
        switch( e.kind ) {
        case Staging::Event::OPEN:
            open.push_back( m_changeLog.openText( e.moduleText, e.uri, e.text, e.policy,
                                                  generation, e.key, e.wholeFile ) );
            break;
        case Staging::Event::CLAUSE:
            pRoot->appendClauseLocked( this, e.pClause, e.origin, generation );
            e.pClause = NULL;
            break;
        case Staging::Event::CLOSE:
            if( !open.empty() ) {
                m_changeLog.closeText( open.back(), e.errors );
                open.pop_back();
            }
            break;
        case Staging::Event::ALIAS:
            m_changeLog.noteImportAlias( e.key, e.path );
            break;
        }
    }
    if( replace ) {
        for( std::set<std::pair<std::string, int> >::const_iterator it = defined.begin();
             it != defined.end(); ++it ) {
            if( retirePredicateLocked( it->first, it->second, boundary, generation ) > 0 ) {
                out_replaced.insert( *it );
            }
        }
    }
    m_importedFiles.insert( s.claims.begin(), s.claims.end() );
    {
        Guard gDebug( m_mutexDebugInfos );
        for( std::map<const AbstractTerm*, TermDebugInfo*>::const_iterator it = s.debugInfos.begin();
             it != s.debugInfos.end(); ++it ) {
            TermDebugMap::iterator itOld = m_mapDebugInfos.find( it->first );
            if( itOld != m_mapDebugInfos.end() && itOld->second && itOld->second != it->second ) {
                m_lsRetiredDebugInfos.push_back( itOld->second );
            }
            m_mapDebugInfos[ it->first ] = it->second;
        }
    }
    m_mutationGeneration.store( generation );

    s.events.clear();
    s.queries.clear();
    s.claims.clear();
    s.debugInfos.clear();
    return true;
}


void World::discardStaging( Staging& s )
{
    // The clauses' terms, each once: a tree may be shared within a clause.
    std::set<const AbstractTerm*> terms;
    for( size_t i = 0; i < s.events.size(); ++i ) {
        const Staging::Event& e = s.events[i];
        if( e.kind != Staging::Event::CLAUSE || !e.pClause ) {
            continue;
        }
        collectTermTree( e.pClause->leftHandTerm(), terms );
        const StandardClause* pStandard = dynamic_cast<const StandardClause*>( e.pClause );
        if( pStandard && pStandard->rightHandGoal() ) {
            const Goal* pGoal = pStandard->rightHandGoal();
            for( std::list<const AbstractTerm*>::const_iterator it = pGoal->m_listAbstractTerms.begin();
                 it != pGoal->m_listAbstractTerms.end(); ++it ) {
                collectTermTree( *it, terms );
            }
        }
    }
    for( std::set<const AbstractTerm*>::const_iterator it = terms.begin(); it != terms.end(); ++it ) {
        delete *it;
    }
    for( size_t i = 0; i < s.events.size(); ++i ) {
        if( s.events[i].kind == Staging::Event::CLAUSE ) {
            delete s.events[i].pClause;
        }
    }

    // Debug info is shared in ways only ~World()'s de-duplicating sweep
    // undoes safely, so it goes to the lists that sweep reads. Nothing a
    // reader sees: the term map is as it was.
    {
        Guard gDebug( m_mutexDebugInfos );
        for( std::map<const AbstractTerm*, TermDebugInfo*>::const_iterator it = s.debugInfos.begin();
             it != s.debugInfos.end(); ++it ) {
            m_lsRetiredDebugInfos.push_back( it->second );
        }
    }

    s.events.clear();
    s.queries.clear();
    s.claims.clear();
    s.debugInfos.clear();
}


void World::noteImportSpelling( const std::string& spelling, const std::string& key )
{
    m_importSpellings.insert( std::make_pair( spelling, key ) );
}


bool World::importKeyForSpelling( const std::string& spelling,
                                  std::string& out_key ) const
{
    std::map<std::string, std::string>::const_iterator it
        = m_importSpellings.find( spelling );
    if( it == m_importSpellings.end() ) {
        return false;
    }
    out_key = it->second;
    return true;
}


std::vector<std::string> World::spelledImportKeys() const
{
    std::set<std::string> keys;
    for( std::map<std::string, std::string>::const_iterator it = m_importSpellings.begin();
         it != m_importSpellings.end(); ++it ) {
        keys.insert( it->second );
    }
    return std::vector<std::string>( keys.begin(), keys.end() );
}


void World::copyCatalogue( std::vector<CatalogueEntry>& out_lsEntries )
{
    Guard g( clauseDbMutex() );

    out_lsEntries.clear();
    out_lsEntries.reserve( m_mapCatalogue.size() );
    std::map<PredicateKey, CatalogueEntry>::const_iterator it;
    for( it = m_mapCatalogue.begin(); it != m_mapCatalogue.end(); ++it ) {
        out_lsEntries.push_back( it->second );
    }
}


bool World::findCatalogueEntry( const PredicateKey& key,
                                CatalogueEntry& out_entry )
{
    Guard g( clauseDbMutex() );

    std::map<PredicateKey, CatalogueEntry>::const_iterator it
        = m_mapCatalogue.find( key );
    if( it == m_mapCatalogue.end() ) {
        return false;
    }
    out_entry = it->second;
    return true;
}


namespace {

/** Letters to add, drop or change to make one of the other; `most`+1 if more. */
size_t editDistance( const std::string& a, const std::string& b, size_t most )
{
    if( a.size() > b.size() + most || b.size() > a.size() + most ) {
        return most + 1;
    }
    std::vector<size_t> row( b.size() + 1 );
    for( size_t j = 0; j <= b.size(); ++j ) { row[j] = j; }
    for( size_t i = 1; i <= a.size(); ++i ) {
        size_t diagonal = row[0];
        row[0] = i;
        for( size_t j = 1; j <= b.size(); ++j ) {
            const size_t changed = diagonal + ( a[i - 1] == b[j - 1] ? 0 : 1 );
            diagonal = row[j];
            row[j] = std::min( changed, std::min( row[j], row[j - 1] ) + 1 );
        }
    }
    return row[ b.size() ];
}

} // anonymous namespace


bool World::knowsPredicate( const std::string& name, int arity, std::string& out_similar )
{
    out_similar.clear();
    // Short names are near everything; one letter in three is a slip.
    size_t best = std::min<size_t>( name.size() / 3, 2 ) + 1;

    Guard g( clauseDbMutex() );
    bool sameName = false;
    for( const auto& known : m_mapCatalogue ) {
        const PredicateKey& key = known.first;
        if( key.name == name && key.arity == arity ) {
            out_similar.clear();
            return true;
        }
        if( 0 == known.second.clauseCount || key.name.compare( 0, 2, "__" ) == 0 ) {
            continue;
        }
        if( key.name == name ) {
            if( !sameName ) {
                out_similar = key.name + "/" + std::to_string( key.arity );
            }
            sameName = true;
        } else if( !sameName && key.arity == arity && best > 0 ) {
            const size_t distance = editDistance( name, key.name, best - 1 );
            if( distance < best ) {
                best = distance;
                out_similar = key.name + "/" + std::to_string( key.arity );
            }
        }
    }
    return false;
}



};

};


