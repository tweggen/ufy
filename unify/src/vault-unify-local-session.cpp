/**
 * @file vault-unify-local-session.cpp
 *
 * See the header for the threading rules. The short version: public methods
 * run on the caller's thread and do nothing but allocate an id and post
 * work; everything else runs on the session thread; the engine worker only
 * ever pushes onto a queue.
 */

#include "vault-unify-local-session.hpp"
#include "vault-unify-session-value.hpp"

#include "vault-unify-debug.hpp"
#include "vault-unify-solvejob.hpp"
#include "vault-unify-term-value.hpp"
#include "vault-unify-image.hpp"

#include <boost/filesystem.hpp>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>

namespace vault {
namespace unify {
namespace session {

namespace {

const char* const kSessionFileUri = "<session>";

/**
 * How many lines of a clause's kept text come before its head -- lens G6.2.
 *
 * ClauseOrigin::line is the line the head is on, but the kept text starts
 * with whatever comments were written above the clause (engine item E5),
 * so the text's first line is that many lines earlier. What comes before
 * the head is all blank space and comments, exactly as ufy_skipper
 * (vault-unify-parser.hpp) reads them: a block comment, and a line comment
 * to its end of line.
 */
std::uint32_t linesBeforeHead( const std::string& strText )
{
    std::uint32_t lines = 0;
    std::string::size_type i = 0;
    while( i < strText.size() ) {
        const char c = strText[i];
        if( c == '\n' ) {
            ++lines;
            ++i;
        } else if( c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v' ) {
            ++i;
        } else if( 0 == strText.compare( i, 2, "/*" ) ) {
            const std::string::size_type end = strText.find( "*/", i + 2 );
            const std::string::size_type stop =
                end == std::string::npos ? strText.size() : end + 2;
            lines += (std::uint32_t) std::count( strText.begin() + (std::ptrdiff_t) i,
                                                 strText.begin() + (std::ptrdiff_t) stop,
                                                 '\n' );
            i = stop;
        } else if( 0 == strText.compare( i, 2, "//" ) ) {
            const std::string::size_type end = strText.find( '\n', i );
            i = end == std::string::npos ? strText.size() : end;
        } else {
            break;
        }
    }
    return lines;
}

std::vector<std::string> splitGoalLines( const std::string& strGoal )
{
    std::vector<std::string> lines;
    std::string line;
    std::istringstream in( strGoal );
    while( std::getline( in, line ) ) {
        if( !line.empty() && '\r' == line[ line.size() - 1 ] ) {
            line.erase( line.size() - 1 );
        }
        lines.push_back( line );
    }
    return lines;
}

/**
 * Wrap a goal in a `query { ... }` block unless it already is one.
 *
 * `solve` takes a goal, but the only way into the engine is the parser, and
 * the parser's entry point for "run this" is a query block. Rather than
 * building a Goal term tree by hand -- which would duplicate the parser and
 * get the desugaring wrong -- the text is wrapped and handed to the same
 * parseExecuteSegment() a file goes through.
 */
std::string wrapGoal( const std::string& strGoal )
{
    std::string strTrimmed = strGoal;
    const std::string::size_type first = strTrimmed.find_first_not_of( " \t\r\n" );
    if( std::string::npos == first ) {
        return "query { }\n";
    }
    strTrimmed = strTrimmed.substr( first );

    if( 0 == strTrimmed.compare( 0, 5, "query" ) ) {
        return strTrimmed + "\n";
    }

    std::string strBody = strTrimmed;
    const std::string::size_type last = strBody.find_last_not_of( " \t\r\n" );
    if( std::string::npos != last ) {
        strBody = strBody.substr( 0, last + 1 );
    }
    if( strBody.empty() || strBody[ strBody.size() - 1 ] != ';' ) {
        strBody += ";";
    }
    return "query {\n" + strBody + "\n}\n";
}

/**
 * Turn `diag`, a parse error in wrapGoal( strGoal ), into one in strGoal.
 *
 * What the user reads must be what the user typed: an error at 1:1 of a
 * `query {` they never wrote points at nothing. A position in the wrapper
 * itself -- where the parser gives up on the block as a whole -- is the
 * goal's beginning, and one past the goal is its end.
 */
void unwrapGoalPosition( const std::string& strGoal, Diagnostic& diag )
{
    const std::string::size_type first = strGoal.find_first_not_of( " \t\r\n" );
    if( std::string::npos == first ) {
        return;
    }
    const std::vector<std::string> lines = splitGoalLines( strGoal );
    const std::size_t firstLine =
        (std::size_t) std::count( strGoal.begin(), strGoal.begin() + (std::ptrdiff_t) first, '\n' );
    const std::string::size_type lineBegin =
        first == 0 ? std::string::npos : strGoal.rfind( '\n', first - 1 );
    const std::uint32_t indent = (std::uint32_t)
        ( std::string::npos == lineBegin ? first : first - lineBegin - 1 );
    const bool wrapped = 0 != strGoal.compare( first, 5, "query" );

    /* The segment's line, counted from the goal's first with text. */
    long line = (long) diag.line - ( wrapped ? 2 : 1 );
    std::uint32_t column = diag.column;
    if( line < 0 ) {
        line = 0;
        column = 1;
    }
    std::size_t index = firstLine + (std::size_t) line;
    if( index >= lines.size() ) {
        index = lines.size() - 1;
        column = (std::uint32_t) lines[index].size() + 1;
    } else if( 0 == line ) {
        column += indent;   /* wrapGoal() took the blanks before the goal */
    }
    diag.line = (std::uint32_t) index + 1;
    diag.column = column;
    diag.sourceLine = lines[index];
}

/**
 * True for variables the parser invents while desugaring (`$__0`, ...).
 *
 * They appear in a solution exactly like the ones the user typed, and are
 * an implementation detail of if/for/foreach lowering. unify-run's REPL
 * filters them out of its own output; a front end must not be handed them
 * either, or every `foreach` query grows noise bindings.
 */
bool isInternalVarName( const std::string& strName )
{
    return 0 == strName.compare( 0, 3, "$__" );
}

/*
 * A note on what the solutions ARE, since the shape of onJobFinished()
 * below no longer says it on its own.
 *
 * Every binding crosses this boundary as a TREE. onJobFinished() takes
 * SolveJob::getGroundedSolutions() -- clones of the bound terms that own
 * themselves and outlive the job's arena (engine item E7.2) -- and runs
 * each one through toSessionValue() (E7.1), so a binding to `point( 1, 2 )`
 * arrives as a Cons with two Int children and not as nine characters
 * somebody downstream has to re-parse. Capabilities::structuredSolutions
 * is true, and it is true because of these two calls; if either is ever
 * backed out, that flag goes with it.
 *
 * Two consequences worth knowing before reading further:
 *
 *  - Kind::Str and Kind::Float never appear from THIS session. The engine
 *    has no types at term level -- `1`, `red` and `"red"` are byte-
 *    identical after parsing -- so toSessionValue() decides Int by
 *    parseInt64() and calls everything else Atom. Both kinds stay in the
 *    wire format for remote cores and for the fake session, which does
 *    produce them. The full table is in vault-unify-term-value.hpp; do not
 *    reconstruct it from the switch statements here.
 *  - inspect() now has something below the root to expand, because
 *    QueryState::solutions keeps the UNTRUNCATED value and only the copy
 *    handed to a subscriber goes through applyBudget(). See the budget
 *    note at pump()'s applyBudget() call for what that costs and why the
 *    limits are where they are.
 *
 * What has NOT changed: unbound variables are still omitted from a
 * solution entirely rather than emitted as Kind::Var rows. That is
 * SolveJob's behaviour (vault-unify-solvejob.cpp logs and falls through),
 * it is visible in binding CARDINALITY and therefore in the UI, and it is
 * engine item E7.4's to change -- not something to sneak in here.
 */

} // namespace

// ---------------------------------------------------------------------------
// Sinks -- the engine's output and diagnostics, forwarded as events.
// ---------------------------------------------------------------------------

class LocalSession::Sinks
    : public OutputSink
    , public DiagnosticSink
{
public:
    explicit Sinks( LocalSession* pOwner ) : m_pOwner( pOwner ) {}

    virtual void onOutput( const std::string& strStream,
                           const std::string& strText )
    {
        m_pOwner->onEngineOutput( strStream, strText );
    }

    virtual void onDiagnostic( const vault::unify::Diagnostic& diagnostic )
    {
        m_pOwner->onEngineDiagnostic( diagnostic );
    }

private:
    LocalSession* m_pOwner;
};

/**
 * The TraceHook a query's job is given when the debugger is attached
 * (doSolve()). It knows its query only by id, so a query that has gone
 * costs a lookup and nothing else.
 */
class LocalSession::QueryHook
    : public vault::unify::TraceHook
{
public:
    QueryHook( LocalSession* pOwner, QueryId qid )
        : m_pOwner( pOwner ), m_qid( qid ) {}

    virtual bool onPort( vault::unify::SolveJob& job,
                         const vault::unify::TracePort& port )
    {
        return m_pOwner->onTracePort( m_qid, job, port );
    }

private:
    LocalSession* m_pOwner;
    QueryId       m_qid;
};


/** Engine item E11: a query's solutions, told as its job finds them. */
class LocalSession::QueryDemand
    : public vault::unify::SolutionHook
{
public:
    QueryDemand( LocalSession* pOwner, QueryId qid )
        : m_pOwner( pOwner ), m_qid( qid ) {}

    virtual bool onSolution( vault::unify::SolveJob& job, std::size_t index )
    {
        return m_pOwner->onSolution( m_qid, job, index );
    }

private:
    LocalSession* m_pOwner;
    QueryId       m_qid;
};


// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

LocalSession::LocalSession()
    : m_started( false )
    , m_closed( false )
    , m_stopping( false )
    , m_pDefineFileDebugInfo( NULL )
    , m_pSinks( NULL )
    , m_currentRequest( kNoRequest )
    , m_pSink( NULL )
    , m_seq( 0 )
    , m_nextRequest( 1 )
    , m_nextQuery( 1 )
    , m_pendingJobs( 0 )
    , m_busy( false )
    , m_delivering( false )
    , m_holding( false )
{
}


LocalSession::~LocalSession()
{
    close();

    {
        Guard g( m_mutex );
        m_stopping = true;
        m_cond.notify_all();
    }
    if( m_sessionThread.joinable() ) {
        m_sessionThread.join();
    }

    if( m_pSinks ) {
        // The worker writes to the sinks and calls back into this object,
        // so it stops first; close() has already stopped the queries.
        if( m_started ) {
            m_rt.getEngine()->shutdown();
            m_rt.getEngine()->setOutputSink( NULL );
            m_rt.getEngine()->setDiagnosticSink( NULL );
        }
        delete m_pSinks;
        m_pSinks = NULL;
    }
}


int LocalSession::start()
{
    if( m_started ) {
        return -EINVAL;
    }

    const int rc = m_rt.setupDone();
    if( 0 != rc ) {
        return rc;
    }
    m_started = true;

    m_pDefineFileDebugInfo = new vault::unify::FileDebugInfo( kSessionFileUri );
    m_rt.getWorld()->adoptFileDebugInfo( m_pDefineFileDebugInfo );

    m_pSinks = new Sinks( this );
    m_rt.getEngine()->setOutputSink( m_pSinks );
    m_rt.getEngine()->setDiagnosticSink( m_pSinks );

    // The world the session starts with is the one a journal is kept
    // against until something is saved or loaded: nothing to recover
    // until it changes.
    m_journal.cleanGeneration = m_rt.getWorld()->currentGeneration();
    m_journal.syncedGeneration = m_journal.cleanGeneration;

    m_sessionThread = boost::thread( &LocalSession::sessionLoop, this );
    m_sessionThreadId = m_sessionThread.get_id();
    return 0;
}


void LocalSession::sessionLoop()
{
    for( ;; ) {
        std::function<void()> work;
        Event event;
        bool haveWork = false;
        bool haveEvent = false;
        EventSink* pSink = NULL;
        bool journalDue = false;

        {
            Guard g( m_mutex );
            // While a load waits for the engine (m_holding), requests wait
            // too; events do not.
            while( !m_stopping && ( m_requests.empty() || m_holding )
                   && m_events.empty() ) {
                /*
                 * A query asserting for minutes sends nothing a sync could
                 * ride on, so while there is a journal the wait wakes now
                 * and then to bring it up to date: a crash loses at most
                 * about this much of what a running query did.
                 */
                if( m_journal.path.empty() ) {
                    m_cond.wait( g );
                } else if( !m_cond.timed_wait( g, boost::posix_time::milliseconds( 500 ) )
                           && m_rt.getWorld()->currentGeneration()
                                  > m_journal.syncedGeneration ) {
                    journalDue = true;
                    m_busy = true;   // waitUntilQuiet() waits for the write
                    break;
                }
            }
            if( m_stopping ) {
                return;
            }

            if( !journalDue ) {
                // Events before requests: a front end that is behind should not
                // be made to fall further behind by new work, and delivering
                // first keeps the queue bounded.
                if( !m_events.empty() ) {
                    event = m_events.front();
                    m_events.pop_front();
                    pSink = m_pSink;
                    haveEvent = true;
                    // Popping is not delivering. The sink callback runs below
                    // with the lock released, so without this flag the queue
                    // reads empty while an event is still being handed to the
                    // front end -- and waitUntilQuiet() would return while the
                    // caller's sink was still being written to. That is not a
                    // theoretical gap: ThreadSanitizer reported the contract
                    // suite's recorder being read by the test thread and
                    // written by this one at the same moment.
                    m_delivering = true;
                } else {
                    work = m_requests.front();
                    m_requests.pop_front();
                    m_busy = true;
                    haveWork = true;
                }
            }
        }

        if( journalDue ) {
            syncJournal();
            Guard g( m_mutex );
            m_busy = false;
            m_cond.notify_all();
            continue;
        }

        if( haveEvent ) {
            syncJournalBefore( event );
            if( pSink ) {
                // Delivered WITHOUT the lock: a front end folding an event
                // and issuing a request from that fold is the normal case,
                // and holding the lock across the callback would deadlock
                // on it.
                pSink->onEvent( event );
            }
            // And notify AFTER, because draining the last event is a state
            // change someone may be waiting on. Omitting this deadlocks
            // waitUntilQuiet(): the queue goes empty inside the pop above,
            // with nothing to wake a waiter that had already checked.
            Guard g( m_mutex );
            m_delivering = false;
            m_cond.notify_all();
        }

        if( haveWork ) {
            work();
            Guard g( m_mutex );
            m_busy = false;
            m_cond.notify_all();
        }
    }
}


void LocalSession::post( const std::function<void()>& work )
{
    Guard g( m_mutex );
    if( m_closed ) {
        return;
    }
    m_requests.push_back( work );
    m_cond.notify_all();
}


void LocalSession::emit( const EventBody& body )
{
    Guard g( m_mutex );

    Event event;
    event.header.seq = ++m_seq;
    event.header.worldGeneration =
        m_started ? m_rt.getWorld()->currentGeneration() : 0;
    event.body = body;

    m_events.push_back( event );
    m_cond.notify_all();
}


void LocalSession::emitForQuery( QueryId query, const EventBody& body )
{
    Guard g( m_mutex );
    emitForQueryLocked( query, body );
}


void LocalSession::emitForQueryLocked( QueryId query, const EventBody& body )
{
    Event event;
    event.header.seq = ++m_seq;
    event.header.worldGeneration =
        m_started ? m_rt.getWorld()->currentGeneration() : 0;
    event.header.query = query;
    event.header.querySeq = ++m_queries[ query ].querySeq;
    event.body = body;

    m_events.push_back( event );
    m_cond.notify_all();
}


void LocalSession::waitUntilQuiet()
{
    for( ;; ) {
        {
            Guard g( m_mutex );
            while( !m_requests.empty() || m_busy || m_delivering ) {
                m_cond.wait( g );
            }
        }

        // A barrier job: queued behind everything already submitted, and
        // therefore finished only once they are. This is the one place the
        // barrier trick is used, and it is a harness hook -- see the
        // header for why the session itself must never do this.
        if( m_started ) {
            boost::mutex waitMutex;
            boost::condition_variable waitCond;
            bool barrierDone = false;

            submitBarrier(
                [&waitMutex, &waitCond, &barrierDone](
                        boost::shared_ptr<vault::unify::Job> ) {
                    vault::unify::Guard g( waitMutex );
                    barrierDone = true;
                    waitCond.notify_one();
                } );

            vault::unify::Guard g( waitMutex );
            while( !barrierDone ) {
                waitCond.wait( g );
            }
        }

        {
            Guard g( m_mutex );
            // A finished job posts events, and those events may post more
            // requests; loop until everything really has drained.
            if( m_requests.empty() && m_events.empty()
                && !m_busy && !m_delivering && 0 == m_pendingJobs ) {
                return;
            }
            while( !m_events.empty() || m_busy || m_delivering ) {
                m_cond.wait( g );
            }
        }
    }
}


std::size_t LocalSession::stoppedJobs() const
{
    Guard g( m_mutex );
    std::size_t n = 0;
    for( std::map<QueryId, QueryState>::const_iterator it = m_queries.begin();
         it != m_queries.end(); ++it ) {
        if( it->second.pausedJob ) {
            ++n;
        }
    }
    return n;
}


void LocalSession::submitBarrier(
        const boost::function<void (boost::shared_ptr<vault::unify::Job>)>& onFinished )
{
    // A job with an empty goal: it does nothing, and the single FIFO
    // worker reaches it only once every job queued before it has finished.
    vault::unify::SolveJob* pBarrier = new vault::unify::SolveJob();
    pBarrier->setWorld( m_rt.getWorld() );
    {
        vault::unify::Goal* pBarrierGoal = new vault::unify::Goal();
        pBarrier->setGoal( pBarrierGoal );
        pBarrier->adoptGoal( pBarrierGoal );
    }
    pBarrier->onFinished( onFinished );
    pBarrier->startJob( m_rt.getEngine() );
    m_rt.getEngine()->addJob( boost::shared_ptr<vault::unify::Job>( pBarrier ) );
}


void LocalSession::close()
{
    // Stopped queries' jobs, freed once the lock is let go.
    std::vector<boost::shared_ptr<vault::unify::Job> > stopped;

    Guard g( m_mutex );
    if( m_closed ) {
        return;
    }
    m_closed = true;
    m_pSink = NULL;
    m_requests.clear();
    m_events.clear();

    for( std::map<QueryId, QueryState>::iterator it = m_queries.begin();
         it != m_queries.end(); ++it ) {
        it->second.retained = false;
        it->second.released = true;
        it->second.solutions.clear();
        // A query stopped in the debugger goes no further: nobody is left
        // to step it. One still running stops at its next step (E8), even
        // one that would never have found a solution.
        it->second.cancelled = true;
        it->second.stopJob();
        if( it->second.pausedJob ) {
            stopped.push_back( it->second.pausedJob );
            it->second.pausedJob.reset();
        }
    }
    // `g` goes before `stopped`, which was declared first.
}


void LocalSession::subscribe( EventSink& sink, Seq resumeFrom )
{
    Guard g( m_mutex );
    // A hand-over: once this returns, the previous sink is not called again.
    // An event already taken off the queue is handed to it without the
    // lock, so wait until that is done -- unless this IS that hand, a sink
    // resubscribing from its own onEvent(). Lens G7: a SessionServer lets
    // its session go by subscribing elsewhere, and is destroyed after.
    if( boost::this_thread::get_id() != m_sessionThreadId ) {
        while( m_delivering ) {
            m_cond.wait( g );
        }
    }
    m_pSink = &sink;

    if( 0 != resumeFrom ) {
        // No replay buffer in v1: an in-process session cannot lose its
        // connection, so the honest answer to "resume from N" is that the
        // resume point is gone. The front end's recovery is a full refresh,
        // which is a supported path -- see the contract suite.
        Event event;
        event.header.seq = ++m_seq;
        event.body = Failed{ kNoRequest, "resume point expired", false };
        m_events.push_back( event );
        m_cond.notify_all();
    }
}

// ---------------------------------------------------------------------------
// describe
// ---------------------------------------------------------------------------

Capabilities LocalSession::describe() const
{
    Guard g( m_mutex );

    Capabilities caps;
    caps.coreName = "vault-unify-core";
    caps.coreVersion = "0";
    caps.location = "local";

    // Stated as they actually are, not as we would like them. Every one of
    // these falses is an engine item the plan names, and a front end reads
    // them to decide what to promise the user. structuredSolutions is the
    // one that has been earned: see the note at the top of this file.
    caps.debug = true;                  // G6: traced queries, breakpoints, steps
    caps.structuredSolutions = true;    // E7.3: bindings arrive as term trees
    caps.realDemand = true;             // E11: a query waits to be asked
    caps.realCancel = true;             // E8: a running goal stops at its next step
    caps.images = true;                 // save, load and insert (lens G4)
    caps.journal = true;                // IMAGE-FORMAT.md section 8
    caps.compact = true;                // SaveOptions::compact, gate G4.14
    caps.retention = true;              // solutions are copied out and kept
    caps.history = true;                // the change log, and files against disk

    if( m_started ) {
        std::vector<vault::unify::CatalogueEntry> entries;
        // const_cast: copyCatalogue takes the clause-db lock and so cannot
        // be const, but reading the catalogue is logically a const
        // operation and describe() is const by contract.
        const_cast<LocalSession*>( this )->m_rt.getWorld()
            ->copyCatalogue( entries );
        for( size_t i = 0; i < entries.size(); ++i ) {
            if( entries[i].kind == vault::unify::ClauseOrigin::BUILTIN ) {
                caps.builtins.push_back( toPredicateKey( entries[i].key ) );
            }
        }
    }

    for( std::map<QueryId, QueryState>::const_iterator it = m_queries.begin();
         it != m_queries.end(); ++it ) {
        if( it->second.retained && !it->second.released ) {
            ++caps.retainedQueries;
        }
    }
    caps.liveRequests = m_requests.size();

    return caps;
}

// ---------------------------------------------------------------------------
// Conversions
// ---------------------------------------------------------------------------

PredicateKey LocalSession::toPredicateKey(
        const vault::unify::PredicateKey& k ) const
{
    PredicateKey key;
    key.name = k.name;
    key.arity = (std::uint32_t) k.arity;
    key.module = (ModuleId) k.module;
    return key;
}


CatalogueEntry LocalSession::toCatalogueEntry(
        const vault::unify::CatalogueEntry& e ) const
{
    CatalogueEntry entry;
    entry.key = toPredicateKey( e.key );
    entry.clauseCount = e.clauseCount;
    entry.generation = e.generation;

    switch( e.kind ) {
    case vault::unify::ClauseOrigin::MODULE:
        entry.origin.kind = Origin::Kind::Module; break;
    case vault::unify::ClauseOrigin::ASSERTED:
        entry.origin.kind = Origin::Kind::Asserted; break;
    case vault::unify::ClauseOrigin::BUILTIN:
        entry.origin.kind = Origin::Kind::Builtin; break;
    case vault::unify::ClauseOrigin::SYNTHESIZED:
        entry.origin.kind = Origin::Kind::Synthesized; break;
    case vault::unify::ClauseOrigin::TRANSCRIPT:
        entry.origin.kind = Origin::Kind::Transcript; break;
    }

    entry.origin.module = (ModuleId) e.key.module;
    entry.origin.file = e.uriFile;
    entry.origin.line = (std::uint32_t) e.firstLine;
    return entry;
}

// ---------------------------------------------------------------------------
// Engine callbacks (worker thread)
// ---------------------------------------------------------------------------

QueryId LocalSession::currentQuery() const
{
    // Caller holds m_mutex.
    return m_running.empty() ? kNoQuery : m_running.front();
}


void LocalSession::onEngineOutput( const std::string& strStream,
                                   const std::string& strText )
{
    QueryId qid = kNoQuery;
    {
        Guard g( m_mutex );
        qid = currentQuery();
    }

    Output out;
    out.stream = strStream;
    out.text = strText;

    if( kNoQuery != qid ) {
        emitForQuery( qid, out );
    } else {
        emit( out );
    }
}


void LocalSession::onEngineDiagnostic( const vault::unify::Diagnostic& d )
{
    /*
     * Two sources, two attributions, told apart by which thread we are on.
     *
     * A parse diagnostic is produced synchronously inside
     * parseExecuteSegment() on the SESSION thread, and belongs to the
     * request that asked for the parse. A runtime diagnostic comes from a
     * job on the ENGINE WORKER thread, and belongs to the query that is
     * running. Guessing from content would be fragile; the thread is a
     * fact.
     */
    const bool onSessionThread =
        ( boost::this_thread::get_id() == m_sessionThreadId );

    Diagnostic diag;
    switch( d.severity ) {
    case vault::unify::Diagnostic::NOTE:    diag.sev = Severity::Note; break;
    case vault::unify::Diagnostic::WARNING: diag.sev = Severity::Warning; break;
    case vault::unify::Diagnostic::ERROR:   diag.sev = Severity::Error; break;
    }
    diag.file = d.uriFile;
    diag.line = (std::uint32_t) d.line;
    diag.column = (std::uint32_t) d.column;
    diag.message = d.message;
    diag.sourceLine = d.sourceLine;
    if( onSessionThread && m_pParsingGoal && diag.file == kSessionFileUri ) {
        unwrapGoalPosition( *m_pParsingGoal, diag );
    }

    QueryId qid = kNoQuery;
    RequestId req = kNoRequest;
    {
        Guard g( m_mutex );
        if( onSessionThread ) {
            req = m_currentRequest;
        } else {
            qid = currentQuery();
        }
    }

    if( kNoRequest != req ) {
        diag.req = req;
        emit( diag );
    } else if( kNoQuery != qid ) {
        emitForQuery( qid, diag );
    } else {
        emit( diag );
    }
}


void LocalSession::onJobFinished( QueryId qid, boost::shared_ptr<Job> spJob )
{
    vault::unify::SolveJob* pSolveJob =
        dynamic_cast<vault::unify::SolveJob*>( spJob.get() );

    /*
     * Engine item E11: the solutions are not read here. Each was copied
     * out of the job's arena as the job found it (onSolution()), which is
     * the only safe time to: Engine::executionLoop() drops the last
     * reference to the job as soon as this callback returns, and ~SolveJob
     * frees the arena with it. What is left to take is the error count.
     */
    std::uint32_t errorCount = 0;
    if( pSolveJob ) {
        errorCount = (std::uint32_t) pSolveJob->getErrorCount();
    }

    {
        Guard g( m_mutex );

        std::deque<QueryId>::iterator itRunning =
            std::find( m_running.begin(), m_running.end(), qid );
        if( itRunning != m_running.end() ) {
            m_running.erase( itRunning );
        }

        std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
        if( it != m_queries.end() ) {
            it->second.errorCount = errorCount;
            it->second.finished = true;
        }

        if( m_pendingJobs > 0 ) {
            --m_pendingJobs;
        }
        m_cond.notify_all();
    }

    // Deliver what is owed, and say how the query ended.
    QueryId captured = qid;
    post( [this, captured]() { pump( captured ); } );
}


void LocalSession::copySolutions( const vault::unify::SolveJob& job,
                                  std::size_t first,
                                  std::vector<Bindings>& out_solutions ) const
{
    /*
     * getGroundedSolutions() rather than getSolutionList(): the latter
     * renders every binding with toString() and hands back text, which is
     * exactly the loss engine item E7 exists to undo. The grounded form
     * clones each bound term with resolveTermGrounded(), so the pointers
     * below do NOT aim into the job's arena -- they aim into `grounded`,
     * which owns them.
     *
     * `grounded` is move-only and it frees what it holds, so it is a local
     * and it dies at the closing brace, after every term has been copied
     * into a Value. Do not stash it: the values are the durable form, the
     * terms are not.
     */
    vault::unify::SolveJob::GroundedSolutions grounded =
        job.getGroundedSolutions( first );

    out_solutions.reserve( out_solutions.size() + grounded.size() );
    for( size_t idx = 0; idx < grounded.size(); ++idx ) {
        const vault::unify::SolveJob::GroundedSolutions::BindingMap&
            mapBindings = grounded.at( idx );

        Bindings bindings;
        vault::unify::SolveJob::GroundedSolutions::BindingMap::const_iterator
            itVar;
        for( itVar = mapBindings.begin(); itVar != mapBindings.end();
             ++itVar ) {
            if( isInternalVarName( itVar->first ) ) {
                continue;
            }
            bindings.push_back( std::make_pair(
                itVar->first, toSessionValue( itVar->second ) ) );
        }
        out_solutions.push_back( bindings );
    }
}

// ---------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------

RequestId LocalSession::define( std::string text, Origin origin,
                                OverwritePolicy policy )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, text, origin, policy]() {
        doDefine( req, text, origin, policy );
    } );
    return req;
}


const vault::unify::FileDebugInfo*
LocalSession::moduleFileDebugInfo( const std::string& file )
{
    std::map<std::string, vault::unify::FileDebugInfo*>::const_iterator it
        = m_moduleFileInfos.find( file );
    if( it != m_moduleFileInfos.end() ) {
        return it->second;
    }
    vault::unify::FileDebugInfo* pInfo = new vault::unify::FileDebugInfo( file );
    m_rt.getWorld()->adoptFileDebugInfo( pInfo );
    m_moduleFileInfos[ file ] = pInfo;
    return pInfo;
}


void LocalSession::doDefine( RequestId req, std::string text, Origin origin,
                             OverwritePolicy policy )
{
    if( OverwritePolicy::Fail == policy ) {
        // "Refuse if anything the text defines exists" has to know what the
        // text defines BEFORE any of it is committed. `insert` stages its
        // parse for that (engine item E12); a define cannot, because it runs
        // the queries its text holds as it parses, and those cannot be
        // taken back if the define then refused.
        emit( Failed{ req,
            "define does not take the Fail policy, because it runs a text's queries "
            "as it parses; insert takes it", false } );
        return;
    }

    /*
     * Engine item E3. ReplacePredicates on an engine that appends as it
     * parses: remember where the store ends, parse (the new clauses land at
     * or after that index), then retire the EARLIER clauses of every
     * predicate the new text defined. A text that fails to parse has its
     * own clauses taken back instead, so the world is left as it was
     * rather than holding half a new definition beside the whole old one.
     *
     * Not atomic against a query that STARTS between the append and the
     * retirement, which can see both definitions for that moment. A query
     * already running keeps the view it started with (both steps are
     * generation-stamped tombstones). Closing the window entirely is E12.
     */
    const bool replacing = OverwritePolicy::ReplacePredicates == policy;
    const size_t boundary = m_rt.getWorld()->clauseStoreSize();
    const uint64_t generationBefore = m_rt.getWorld()->currentGeneration();

    std::vector<vault::unify::CatalogueEntry> before;
    m_rt.getWorld()->copyCatalogue( before );

    vault::unify::ClauseOrigin::Kind kind = vault::unify::ClauseOrigin::MODULE;
    if( Origin::Kind::Transcript == origin.kind ) {
        kind = vault::unify::ClauseOrigin::TRANSCRIPT;
    }

    /*
     * A module origin that names its file is honoured: the clauses land in
     * that file's module, at that line. Lens G3.8 depends on it -- undoing a
     * redefinition of a module's predicate sends the old text back with the
     * old origin, and the clauses must return to their module rather than
     * to the session's pseudo-module, or an image would file them as
     * transcript text. The line is honoured by starting the parse that many
     * lines down (the parser counts lines itself and has no offset), so
     * the FIRST clause is exact and later ones keep their distance from it
     * as the text has them -- which is the original distance only if the
     * text kept the blank lines between clauses.
     */
    const vault::unify::FileDebugInfo* pFileInfo = m_pDefineFileDebugInfo;
    if( Origin::Kind::Module == origin.kind && !origin.file.empty() ) {
        pFileInfo = moduleFileDebugInfo( origin.file );
        if( origin.line > 1 ) {
            text.insert( 0, std::string( origin.line - 1, '\n' ) );
        }
    }
    const uint64_t queriesBefore = m_rt.queriesLaunched();

    /*
     * Deliberately NOT counted in m_pendingJobs. Defined text may contain
     * `query { ... }` blocks, and parseExecuteSegment() gives no way to know
     * how many jobs it will start before it starts them -- so an increment
     * here could not be balanced against the callbacks, and would corrupt
     * the count a concurrent solve depends on. waitUntilQuiet()'s barrier
     * job is what actually establishes that these have finished: it is
     * queued behind them and the engine drains FIFO.
     */
    {
        Guard g( m_mutex );
        m_currentRequest = req;
    }

    /*
     * Lens gate G4: the text is logged exactly as it is parsed -- the lines
     * a module origin's line added included, which is how a replay puts the
     * clauses on the same lines -- and stays open until the policy below has
     * done its retiring, so a mutation that lands meanwhile is anchored
     * inside it.
     */
    boost::shared_ptr<const std::string> spText( new std::string( text ) );
    const uint32_t textId = m_rt.getWorld()->beginText(
        kind == vault::unify::ClauseOrigin::MODULE,
        pFileInfo ? pFileInfo->getFileUri() : std::string(),
        spText,
        replacing ? vault::unify::ChangeEntry::REPLACE_PREDICATES
                  : vault::unify::ChangeEntry::APPEND );

    const int errorCount = m_rt.parseExecuteSegment(
        spText->begin(), spText->end(),
        [this]( boost::shared_ptr<vault::unify::Job> ) {
            Guard g( m_mutex );
            m_cond.notify_all();
        },
        pFileInfo, kind );
    const uint64_t queriesRun = m_rt.queriesLaunched() - queriesBefore;

    {
        Guard g( m_mutex );
        m_currentRequest = kNoRequest;
    }

    std::set<std::pair<std::string, int> > replacedKeys;
    if( replacing ) {
        if( 0 != errorCount ) {
            m_rt.getWorld()->retireAppendedSince( boundary );
        } else {
            m_rt.getWorld()->replacePredicatesSince( boundary, replacedKeys );
        }
    }

    m_rt.getWorld()->endText( textId, (uint32_t) errorCount );

    reportDefinition( req, origin.module, before, replacedKeys, (std::uint32_t) errorCount,
                      (std::uint32_t) queriesRun, generationBefore );
}


void LocalSession::reportDefinition(
        RequestId req, ModuleId module,
        const std::vector<vault::unify::CatalogueEntry>& before,
        const std::set<std::pair<std::string, int> >& replacedKeys,
        std::uint32_t errorCount, std::uint32_t queriesRun,
        std::uint64_t generationBefore )
{
    std::vector<vault::unify::CatalogueEntry> after;
    m_rt.getWorld()->copyCatalogue( after );

    Defined defined;
    defined.req = req;
    defined.module = module;
    defined.errorCount = errorCount;
    defined.queriesRun = queriesRun;

    // Diff the catalogue rather than asking the parser what it did: the
    // parser reports a count, and a clause it desugars produces predicates
    // nobody named in the text. The catalogue is the ground truth for what
    // the database now holds.
    std::map<vault::unify::PredicateKey, std::uint32_t> countBefore;
    for( size_t i = 0; i < before.size(); ++i ) {
        countBefore[ before[i].key ] = before[i].clauseCount;
    }
    for( size_t i = 0; i < after.size(); ++i ) {
        if( after[i].kind == vault::unify::ClauseOrigin::BUILTIN
            || after[i].kind == vault::unify::ClauseOrigin::SYNTHESIZED ) {
            continue;
        }
        std::map<vault::unify::PredicateKey, std::uint32_t>::const_iterator
            itBefore = countBefore.find( after[i].key );
        if( replacedKeys.count( std::make_pair( after[i].key.name,
                                                after[i].key.arity ) ) ) {
            /* Only the entry holding the NEW clauses is the replacement;
             * an old module's emptied entry is what was replaced. */
            if( after[i].clauseCount > 0 ) {
                defined.replaced.push_back( toPredicateKey( after[i].key ) );
                defined.replacedClauses.push_back( after[i].clauseCount );
            }
            continue;
        }
        if( itBefore == countBefore.end()
            || itBefore->second != after[i].clauseCount ) {
            /*
             * `added`, not `replaced`, even when the predicate already
             * existed. Under OverwritePolicy::Append a second `colour( x );`
             * ADDS a clause -- reporting that as "replaced" tells the user
             * their first clause is gone, which is the opposite of what
             * happened. `replaced` is reserved for ReplacePredicates, which
             * needs engine item E3 and currently answers Failed rather than
             * pretending.
             */
            defined.added.push_back( toPredicateKey( after[i].key ) );
        }
    }

    emit( defined );

    /*
     * Whenever the database moved -- not only when the text was clean. The
     * parser appends as it parses, so a text with an error after some good
     * clauses has changed the world (Append keeps them), and a replacement
     * taken back has bumped its generation. A front end told nothing would
     * show a catalogue that no longer matches the engine.
     */
    if( m_rt.getWorld()->currentGeneration() != generationBefore ) {
        WorldChanged changed;
        changed.generation = m_rt.getWorld()->currentGeneration();
        changed.predicateCount = (std::uint32_t) after.size();
        for( size_t i = 0; i < after.size(); ++i ) {
            changed.clauseCount += after[i].clauseCount;
        }
        emit( changed );
    }
}


RequestId LocalSession::undefine( PredicateKey key, ModuleId scope )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, key, scope]() { doUndefine( req, key, scope ); } );
    return req;
}


void LocalSession::doUndefine( RequestId req, PredicateKey key, ModuleId scope )
{
    /*
     * Engine item E3. Every clause of the key goes, whichever module it was
     * defined in: the engine resolves a goal by name and arity, not by
     * module, so leaving another module's clauses behind would leave the
     * predicate answering exactly as before -- an undefine that did
     * nothing.
     */
    vault::unify::World* pWorld = m_rt.getWorld().get();
    const size_t retired = pWorld->undefinePredicate( key.name, (int) key.arity );

    Defined defined;
    defined.req = req;
    defined.module = scope;
    if( retired > 0 ) {
        defined.removed.push_back( key );
    }
    emit( defined );

    if( retired > 0 ) {
        std::vector<vault::unify::CatalogueEntry> after;
        pWorld->copyCatalogue( after );
        WorldChanged changed;
        changed.generation = pWorld->currentGeneration();
        changed.predicateCount = (std::uint32_t) after.size();
        for( size_t i = 0; i < after.size(); ++i ) {
            changed.clauseCount += after[i].clauseCount;
        }
        emit( changed );
    }
}


RequestId LocalSession::listing( ListingFilter filter )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, filter]() { doListing( req, filter ); } );
    return req;
}


void LocalSession::doListing( RequestId req, ListingFilter filter )
{
    std::vector<vault::unify::CatalogueEntry> entries;
    m_rt.getWorld()->copyCatalogue( entries );

    std::vector<CatalogueEntry> matched;
    for( size_t i = 0; i < entries.size(); ++i ) {
        const vault::unify::CatalogueEntry& e = entries[i];

        const bool isBuiltin = e.kind == vault::unify::ClauseOrigin::BUILTIN;
        const bool isSynth = e.kind == vault::unify::ClauseOrigin::SYNTHESIZED;
        if( isBuiltin && !filter.includeBuiltins ) { continue; }
        if( isSynth && !filter.includeSynthesized ) { continue; }

        if( filter.module && *filter.module != (ModuleId) e.key.module ) {
            continue;
        }
        if( filter.arity && *filter.arity != (std::uint32_t) e.key.arity ) {
            continue;
        }
        if( !filter.namePrefix.empty()
            && e.key.name.compare( 0, filter.namePrefix.size(),
                                   filter.namePrefix ) != 0 ) {
            continue;
        }
        matched.push_back( toCatalogueEntry( e ) );
    }

    Listing listing;
    listing.req = req;

    const size_t offset = filter.offset;
    const size_t limit = filter.limit ? filter.limit : matched.size();
    for( size_t i = offset; i < matched.size() && listing.entries.size() < limit;
         ++i ) {
        listing.entries.push_back( matched[i] );
    }
    listing.more = ( offset + listing.entries.size() ) < matched.size();

    emit( listing );
}


RequestId LocalSession::source( PredicateKey key )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, key]() { doSource( req, key ); } );
    return req;
}


void LocalSession::doSource( RequestId req, PredicateKey key )
{
    vault::unify::PredicateKey engineKey;
    engineKey.name = key.name;
    engineKey.arity = (int) key.arity;
    engineKey.module = (vault::unify::ModuleId) key.module;

    vault::unify::CatalogueEntry entry;
    if( !m_rt.getWorld()->findCatalogueEntry( engineKey, entry ) ) {
        emit( Failed{ req, "no such predicate", false } );
        return;
    }

    /*
     * Engine item E5: each parsed clause keeps the text it was parsed from
     * (ClauseOrigin::sourceText), so this is the definition as the user
     * wrote it -- comments, layout and `foreach` loops included -- and it
     * parses back, which is what lets a browser edit and redefine it.
     *
     * Only LIVE clauses: a retired one is not part of the definition any
     * more. Desugared clauses are skipped, because the rule that used the
     * loop already shows it. A clause with no text of its own (one a
     * running program asserted) falls back to Clause::toString(), the
     * engine's debug form -- the only rendering there is for it until
     * engine item E6 prints facts canonically.
     */
    std::string strText;
    std::vector<ClauseSpan> spans;
    std::uint32_t textLine = 0;
    vault::unify::ExecutionState* pRoot = m_rt.getWorld()->getRootState();
    vault::unify::ExecutionState::ClauseIterator it = pRoot->clauseIterator();
    for( ; it.isValid(); it.next() ) {
        const vault::unify::Clause* pClause = it.getClause();
        if( !pClause || !pClause->leftHandTerm() ) { continue; }
        if( pClause->leftHandTerm()->getName().value() != key.name ) { continue; }
        if( (std::uint32_t) pClause->leftHandTerm()->getArity() != key.arity ) {
            continue;
        }
        const vault::unify::ClauseOrigin& origin = pClause->getOrigin();
        if( origin.kind == vault::unify::ClauseOrigin::SYNTHESIZED ) { continue; }
        const std::string strClause = origin.sourceText.empty() ? pClause->toString()
                                                                : origin.sourceText;

        /*
         * Lens G6.2: where this clause's text was written, so a goal a
         * halted query reports by file and line can be found in it. Only
         * for a clause with text of its own -- a debug form was written
         * nowhere -- and named as the trace names it, by the file it was
         * parsed from (`<session>` for one typed at a prompt).
         */
        ClauseSpan span;
        span.textLine = textLine;
        if( !origin.sourceText.empty() && origin.line > 0 ) {
            const std::uint32_t before = linesBeforeHead( origin.sourceText );
            if( (std::uint64_t) before < origin.line ) {
                span.file = origin.uriFile;
                span.line = (std::uint32_t) origin.line - before;
            }
        }
        spans.push_back( span );

        strText += strClause;
        strText += "\n";
        textLine += 1 + (std::uint32_t) std::count( strClause.begin(),
                                                    strClause.end(), '\n' );
    }

    SourceText text;
    text.req = req;
    text.key = key;
    text.text = strText;
    text.origin = toCatalogueEntry( entry ).origin;
    text.clauses = spans;
    emit( text );
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

QueryId LocalSession::solve( std::string goalText, QueryOptions options )
{
    QueryId qid;
    {
        Guard g( m_mutex );
        qid = m_nextQuery++;
        QueryState state;
        state.goalText = goalText;
        state.options = options;
        m_queries[ qid ] = state;
    }
    post( [this, qid]() { doSolve( qid ); } );
    return qid;
}


void LocalSession::doSolve( QueryId qid )
{
    std::string strGoal;
    bool attach = false;
    {
        Guard g( m_mutex );
        std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
        if( it == m_queries.end() ) {
            return;
        }
        strGoal = it->second.goalText;
        ++m_pendingJobs;
        m_running.push_back( qid );

        /*
         * Lens gate G6: the debugger is attached when the query starts or
         * never, since a job's hook is set before it is queued. Asked for,
         * or a breakpoint is set that the query might reach. Attached and
         * not tracing, a query pays for a frame at every step but reports
         * nothing unless it halts.
         */
        QueryState& q = it->second;
        const bool tracing = q.options.trace || m_traceByDefault;
        attach = tracing || !m_breakpoints.empty();
        if( attach ) {
            q.debug.attached = true;
            q.debug.tracing = tracing;
            q.debug.credit = q.options.initialTraceDemand;
        }
    }

    const std::string strSegment = wrapGoal( strGoal );

    /*
     * Engine item E11: every query's job tells its solutions as it finds
     * them, and stops when more are found than were asked for, until a
     * demand. Set, like the debugger, before the job is queued.
     */
    m_rt.setQueryPreparer( [this, qid, attach]( vault::unify::SolveJob& job ) {
        {
            /* E8: kept so that cancel can reach the job while it runs. */
            Guard g( m_mutex );
            std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
            if( it != m_queries.end() ) {
                it->second.stop = job.stopFlag();
            }
        }
        job.setSolutionHook( boost::shared_ptr<vault::unify::SolutionHook>(
            new QueryDemand( this, qid ) ) );
        if( attach ) {
            job.setTraceHook( boost::shared_ptr<vault::unify::TraceHook>(
                new QueryHook( this, qid ) ) );
        }
        job.onPaused( [this, qid]( boost::shared_ptr<vault::unify::Job> spJob ) {
            onJobPaused( qid, spJob );
        } );
    } );

    m_pParsingGoal = &strGoal;
    const int errorCount = m_rt.parseExecuteSegment(
        strSegment.begin(), strSegment.end(),
        [this, qid]( boost::shared_ptr<vault::unify::Job> spJob ) {
            onJobFinished( qid, spJob );
        },
        m_pDefineFileDebugInfo, vault::unify::ClauseOrigin::TRANSCRIPT );

    m_pParsingGoal = nullptr;

    m_rt.setQueryPreparer( boost::function<void (vault::unify::SolveJob&)>() );

    if( 0 != errorCount ) {
        // The goal did not parse, so no job was ever queued and no callback
        // will arrive; unwind the bookkeeping and report a terminal status.
        // The Diagnostic itself has already been emitted by the sink.
        {
            Guard g( m_mutex );
            std::deque<QueryId>::iterator itRunning =
                std::find( m_running.begin(), m_running.end(), qid );
            if( itRunning != m_running.end() ) {
                m_running.erase( itRunning );
            }
            if( m_pendingJobs > 0 ) { --m_pendingJobs; }
            std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
            if( it != m_queries.end() ) {
                it->second.finished = true;
                it->second.terminal = true;
                it->second.errorCount = (std::uint32_t) errorCount;
            }
            m_cond.notify_all();
        }

        QueryStatus status;
        status.state = QueryStatus::State::Failed;
        status.produced = 0;
        status.retained = false;
        status.detail = "the goal did not parse";
        emitForQuery( qid, status );
    }
}


void LocalSession::pump( QueryId qid )
{
    std::vector<Bindings> toEmit;
    QueryStatus status;
    bool emitStatus = false;
    bool resume = false;
    std::uint64_t firstIndex = 0;
    ValueBudget budget;

    {
        Guard g( m_mutex );
        std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
        if( it == m_queries.end() ) {
            return;
        }
        QueryState& q = it->second;
        if( q.terminal ) {
            return;
        }
        if( !q.finished && !q.waitingDemand ) {
            // The job is running. It sends what is owed as it finds it
            // (onSolution()), and its end pumps again.
            return;
        }

        const std::uint64_t owed = q.owed();
        const std::uint64_t available = q.solutions.size() - q.delivered;
        const std::uint64_t take = owed > q.delivered
            ? std::min<std::uint64_t>( owed - q.delivered, available ) : 0;
        firstIndex = q.delivered;
        budget = q.options.budget;
        for( std::uint64_t i = 0; i < take; ++i ) {
            toEmit.push_back( q.solutions[ (size_t)( q.delivered + i ) ] );
        }
        q.delivered += take;

        status.produced = q.delivered;
        if( q.delivered < q.solutions.size() ) {
            // More found than asked for: say so, and wait to be asked.
            status.state = QueryStatus::State::Running;
            emitStatus = true;
        } else if( q.finished ) {
            q.terminal = true;
            q.retained = q.options.retain;
            status.state = q.errorCount > 0
                ? QueryStatus::State::Failed
                : QueryStatus::State::Exhausted;
            if( q.errorCount > 0 ) {
                status.detail = "the goal reported errors while solving";
            }
            emitStatus = true;
        } else {
            // E11: everything found is sent. The job goes on to find the
            // next -- or that there is none -- and says which.
            q.waitingDemand = false;
            resume = true;
        }
        status.retained = q.retained;
    }

    /*
     * THE BUDGET DECISION (engine item E7.3), recorded here because this is
     * the line that spends it.
     *
     * applyBudget() has always run on every emitted binding, but until E7.3
     * only its maxStringBytes rule could fire: a Str leaf has no children,
     * so childCount() returned 0 and maxDepth/maxNodes were dead letters
     * (vault-unify-session-value.cpp). Bindings are trees now, so
     * QueryOptions::budget's defaults -- maxDepth 8, maxNodes 512,
     * maxStringBytes 4096 (include/vault-unify-session.hpp) -- start biting
     * real values for the first time.
     *
     * They are KEPT as they are, and deliberately, for four reasons:
     *
     *  1. The budget bounds what crosses the BOUNDARY, not what fits a
     *     transcript line. Those are different jobs and the second one is
     *     the renderer's: deciding to show `point( 1, ... )` rather than
     *     `point( ... )` needs the whole term in hand. A core that pre-cut
     *     to a line's worth would take that choice away permanently, and
     *     over a socket it would take it away irrecoverably.
     *  2. 8 and 512 sit well above anything the front end legitimately
     *     shows today -- lens's transcript values are atoms and one- or
     *     two-level compounds -- so this change is behaviour-neutral for
     *     existing callers. The limits earn their keep only against a
     *     runaway term, a findall array of ten thousand elements say, which
     *     is exactly the case a ceiling is for.
     *  3. Truncation here is RECOVERABLE. QueryState::solutions keeps the
     *     untruncated value, and inspect() re-serves any node under a
     *     budget the caller picks (doInspect() below). A tighter core
     *     default would push every ordinary value through that round trip;
     *     a looser one would buy nothing, since nothing reaches it.
     *  4. Neither lens/src/app/session-bridge.cpp nor lens/src/app/spec.cpp
     *     sets a budget, so both get these numbers. That is the intended
     *     outcome, not an oversight: a front end should have to think about
     *     a budget only when it knows something this layer does not.
     *
     * The number to revisit is maxDepth, and the trigger is a concrete
     * program whose values are legitimately deeper than 8 -- a recursive
     * list encoding would be one. Raise it then, with that program as the
     * evidence; do not raise it on the suspicion that 8 sounds small.
     */
    for( size_t i = 0; i < toEmit.size(); ++i ) {
        Solution solution;
        solution.index = firstIndex + i;
        for( size_t b = 0; b < toEmit[i].size(); ++b ) {
            solution.bindings.push_back( std::make_pair(
                toEmit[i][b].first,
                applyBudget( toEmit[i][b].second, budget ) ) );
        }
        emitForQuery( qid, solution );
    }

    if( emitStatus ) {
        emitForQuery( qid, status );
    }
    if( resume ) {
        resumeQuery( qid );
    }
}


bool LocalSession::onSolution( QueryId qid, vault::unify::SolveJob& job,
                               std::size_t index )
{
    /*
     * Engine item E11, on the engine worker, as the job finds solution
     * `index`. Copied out of the arena first, outside the lock; then, under
     * it, sent if it is owed, or kept and the job stopped if it is not.
     * A demand that arrives meanwhile is seen there, under the same lock
     * doDemand() takes, so it is never missed and never spent twice. A
     * query cancelled or released is stopped, and onJobPaused() drops it.
     */
    std::vector<Bindings> found;
    copySolutions( job, index, found );
    if( found.empty() ) {
        return false;
    }

    Guard g( m_mutex );
    std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
    if( it == m_queries.end() || it->second.cancelled ) {
        return true;
    }
    QueryState& q = it->second;
    q.solutions.push_back( found.front() );

    if( q.delivered < q.owed() ) {
        Solution solution;
        solution.index = q.delivered;
        for( size_t b = 0; b < found.front().size(); ++b ) {
            solution.bindings.push_back( std::make_pair(
                found.front()[b].first,
                applyBudget( found.front()[b].second, q.options.budget ) ) );
        }
        ++q.delivered;
        emitForQueryLocked( qid, solution );
        return false;
    }

    q.waitingDemand = true;
    QueryStatus status;
    status.state = QueryStatus::State::Running;
    status.produced = q.delivered;
    status.retained = q.retained;
    emitForQueryLocked( qid, status );
    return true;
}


RequestId LocalSession::demand( QueryId query, Stream stream, std::uint32_t n )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, query, stream, n]() { doDemand( req, query, stream, n ); } );
    return req;
}


void LocalSession::doDemand( RequestId req, QueryId qid, Stream stream,
                             std::uint32_t n )
{
    bool known = false;
    {
        Guard g( m_mutex );
        known = m_queries.find( qid ) != m_queries.end();
    }
    if( !known ) {
        emit( Failed{ req, "no such query", false } );
        return;
    }

    if( Stream::Trace == stream ) {
        /*
         * Gate G6.4: trace credit. A query that spent its credit stopped
         * before the step it could not report, and kept that step; it is
         * sent now, and the query goes on.
         */
        bool resume = false;
        {
            Guard g( m_mutex );
            QueryState& q = m_queries[ qid ];
            if( !q.debug.attached ) {
                g.unlock();
                emit( Failed{ req, "the query was not started traced: "
                                   "ask for it with QueryOptions::trace", false } );
                return;
            }
            if( q.terminal || 0 == n ) {
                return;
            }
            q.debug.credit += n;
            if( q.debug.waitingCredit ) {
                q.debug.waitingCredit = false;
                if( q.debug.haveStash ) {
                    q.debug.haveStash = false;
                    --q.debug.credit;
                    TraceEvent step = q.debug.stop;
                    step.stack.clear();
                    emitForQueryLocked( qid, step );
                }
                resume = true;
            }
        }
        if( resume ) {
            resumeQuery( qid );
        }
        return;
    }

    {
        Guard g( m_mutex );
        m_queries[ qid ].demanded += n;
    }
    pump( qid );   // which says nothing of a query that has ended
}


RequestId LocalSession::cancel( QueryId query )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, query]() { doCancel( req, query ); } );
    return req;
}


void LocalSession::doCancel( RequestId req, QueryId qid )
{
    QueryStatus status;
    bool found = false;
    // A job stopped, freed once the lock is let go.
    boost::shared_ptr<vault::unify::Job> stopped;

    {
        Guard g( m_mutex );
        std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
        if( it != m_queries.end() ) {
            found = true;
            QueryState& q = it->second;
            status.produced = q.delivered;
            if( q.terminal ) {
                // Already finished. Cancel still answers with a terminal
                // status -- that is what lets a front end detach
                // unconditionally instead of racing the engine -- so it
                // restates the outcome rather than inventing an Aborted.
                status.state = QueryStatus::State::Exhausted;
            } else {
                status.state = QueryStatus::State::Aborted;
                q.terminal = true;
                q.cancelled = true;
                // Solutions are kept as they come (E11), so what a query
                // sent can be inspected, finished or not.
                q.retained = q.options.retain;
                // Stopped, it is dropped here; running, it stops at its
                // next step (E8), and onJobPaused() drops it.
                q.stopJob();
                stopped.swap( q.pausedJob );
                q.debug.halted = false;
                q.debug.waitingCredit = false;
                q.debug.haveStash = false;
            }
            status.retained = q.retained;
        }
    }

    if( !found ) {
        emit( Failed{ req, "no such query", false } );
        return;
    }

    // Engine item E8: real. A job stopped -- in the debugger, or for want
    // of a demand -- is dropped here; a running one stops at its next step
    // (SolveJob::requestStop()), whether or not it ever finds a solution,
    // and onJobPaused() drops it. Before E8 a goal finding nothing ran on
    // until the process exited, and this said "detached" in as many words.
    // A query that had already ended is restated as it ended, not stopped.
    if( status.state == QueryStatus::State::Aborted ) {
        status.detail = "stopped";
    }
    emitForQuery( qid, status );
}


RequestId LocalSession::release( QueryId query )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, query]() { doRelease( req, query ); } );
    return req;
}


void LocalSession::doRelease( RequestId, QueryId qid )
{
    // A job stopped, freed once the lock is let go.
    boost::shared_ptr<vault::unify::Job> stopped;

    Guard g( m_mutex );
    std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
    if( it != m_queries.end() ) {
        QueryState& q = it->second;
        q.retained = false;
        q.released = true;
        q.solutions.clear();
        /*
         * Engine item E11: a query released before it ended is one nobody
         * will ask more of -- the front end has said it is done with it --
         * and with real demand that is most queries that had more to give.
         * It ends here, quietly: no status, since its user has stopped
         * listening. A job stopped for demand or in the debugger is freed;
         * a running one stops at its next solution or step.
         */
        if( !q.terminal ) {
            q.terminal = true;
            q.cancelled = true;
            q.stopJob();   // E8: a running one at its next step
            q.debug.halted = false;
            q.debug.waitingCredit = false;
            q.debug.haveStash = false;
            stopped.swap( q.pausedJob );
        }
    }
    // `g` goes before `stopped`, which was declared first.
}


RequestId LocalSession::inspect( QueryId query, std::uint64_t solutionIndex,
                                 ValuePath path, ValueBudget budget )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, query, solutionIndex, path, budget]() {
        doInspect( req, query, solutionIndex, path, budget );
    } );
    return req;
}


void LocalSession::doInspect( RequestId req, QueryId qid, std::uint64_t index,
                              ValuePath path, ValueBudget budget )
{
    Bindings bindings;
    bool available = false;
    bool haveSolution = false;

    {
        Guard g( m_mutex );
        std::map<QueryId, QueryState>::const_iterator it = m_queries.find( qid );
        available = ( it != m_queries.end() ) && !it->second.released;
        if( available && index < it->second.solutions.size() ) {
            bindings = it->second.solutions[ (size_t) index ];
            haveSolution = true;
        }
    }

    if( !available ) {
        emit( Failed{ req, "query released", false } );
        return;
    }
    if( !haveSolution ) {
        emit( Failed{ req, "no such solution", false } );
        return;
    }
    if( path.empty() ) {
        emit( Failed{ req, "path must name a binding", false } );
        return;
    }
    if( path.front() >= bindings.size() ) {
        emit( Failed{ req, "no such binding", false } );
        return;
    }

    const ValuePath rest( path.begin() + 1, path.end() );
    const std::optional<Value> node =
        valueAtPath( bindings[ path.front() ].second, rest );
    if( !node ) {
        emit( Failed{ req, "path leaves the value", false } );
        return;
    }

    /*
     * The value read out of QueryState above is the UNTRUNCATED one -- only
     * the copy pump() emitted was cut -- so this is where a front end gets
     * back what a tight query budget took, under whatever budget it asks
     * for now. See the budget decision in pump().
     */
    Expanded expanded;
    expanded.req = req;
    expanded.path = path;
    expanded.value = applyBudget( *node, budget );

    /*
     * Through emitForQuery, not emit: an expansion is a node of qid's
     * solution, so it is query-attributable and EventHeader says the header
     * then names the query. A front end holding more than one query's values
     * has no other way to know which tree the answer belongs to.
     */
    emitForQuery( qid, expanded );
}

// ---------------------------------------------------------------------------
// Image -- save (gate G4); load and insert still to come
// ---------------------------------------------------------------------------

RequestId LocalSession::save( std::string path, SaveOptions options )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, path, options]() { doSave( req, path, options ); } );
    return req;
}


namespace {

std::string utcNow()
{
    const std::time_t now = std::time( NULL );
    std::tm tm;
#if defined( _WIN32 )
    gmtime_s( &tm, &now );
#else
    gmtime_r( &now, &tm );
#endif
    char buf[32];
    std::strftime( buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm );
    return buf;
}

} // namespace


void LocalSession::doSave( RequestId req, std::string path, SaveOptions options )
{
    /*
     * On the session thread, so no define is half-parsed: every text in the
     * log is closed. A query may still be asserting on the worker; the
     * snapshot is taken in one critical section with the generation, so
     * such an assert is wholly in this image or wholly out of it.
     */
    std::vector<vault::unify::ChangeEntry> log;
    std::vector<vault::unify::SnapshotClause> clauses;
    uint64_t generation = 0;
    if( options.compact ) {
        m_rt.getWorld()->snapshotChangeLog( log, generation, clauses );
    } else {
        m_rt.getWorld()->snapshotChangeLog( log, generation );
    }

    const Capabilities caps = describe();
    vault::unify::ImageMeta meta;
    meta.engine = caps.coreName + " " + caps.coreVersion;
    meta.created = utcNow();
    meta.startupGoal = options.startupGoal;

    std::string text, why;
    vault::unify::ImageStats stats;
    const bool rendered = options.compact
        ? vault::unify::renderCompactImage( log, generation, clauses, meta,
                                            kSessionFileUri, text, why, &stats )
        : vault::unify::renderImage( log, generation, meta, text, why, &stats );
    if( !rendered ) {
        emit( Failed{ req, "cannot save: " + why, false } );
        return;
    }
    if( !vault::unify::writeFileReplacing( path, text, why ) ) {
        emit( Failed{ req, "cannot save: " + why, false } );
        return;
    }

    Saved saved;
    saved.req = req;
    saved.path = path;
    saved.generation = generation;
    saved.modules = stats.modules;
    saved.changes = stats.changes;
    saved.bytes = text.size();
    saved.compacted = options.compact;

    /*
     * The image holds the world as of `generation`, so that is clean now,
     * and the journal is the image's from here on. Anything a query did
     * while this was written is newer, and the sync below journals it at
     * once -- in the new place, before the old one goes, so there is no
     * moment when neither holds it.
     */
    m_startupGoal = options.startupGoal;
    m_journal.cleanStartup = m_startupGoal;
    m_journal.cleanGeneration = generation;
    m_journal.recovered = false;
    if( !m_journal.path.empty() ) {
        const std::string previous = m_journal.onDisk ? m_journal.path : std::string();
        saved.journalSetAside = claimJournal( journalPathFor( path ) );
        syncJournal();
        if( !previous.empty() && previous != m_journal.path ) {
            std::remove( previous.c_str() );
        }
        saved.journal = m_journal.path;
    }
    emit( saved );
}


RequestId LocalSession::load( std::string path )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, path]() { beginLoad( req, path ); } );
    return req;
}


void LocalSession::beginLoad( RequestId req, std::string path )
{
    /*
     * A synchronisation point. A query already queued or running finishes
     * first: on the old world it would change a world nobody can see any
     * more. So requests are held -- the session thread goes on delivering
     * events, the running query's output among them -- behind a barrier
     * job, which the engine reaches only once every job before it has
     * finished, and which puts the load itself at the head of the queue.
     */
    {
        Guard g( m_mutex );
        m_holding = true;
    }
    submitBarrier( [this, req, path]( boost::shared_ptr<vault::unify::Job> ) {
        Guard g( m_mutex );
        m_holding = false;
        m_requests.push_front( [this, req, path]() { doLoad( req, path ); } );
        m_cond.notify_all();
    } );
}


void LocalSession::doLoad( RequestId req, std::string path )
{
    std::string bytes;
    {
        std::ifstream in( path.c_str(), std::ios::binary );
        if( !in ) {
            emit( Failed{ req, "cannot load " + path + ": it cannot be opened", false } );
            return;
        }
        std::ostringstream buf;
        buf << in.rdbuf();
        bytes = buf.str();
    }

    // All of it read before anything is touched: an image this core cannot
    // read, a later version first of all, changes nothing (G4.11).
    std::string why;
    vault::unify::Image image;
    if( !vault::unify::readImage( bytes, image, why ) ) {
        emit( Failed{ req, "cannot load " + path + ": " + why, false } );
        return;
    }

    {
        Guard g( m_mutex );
        m_currentRequest = req;
    }
    vault::unify::ReplayReport report;
    const bool replayed = vault::unify::replayImage( m_rt, image, report, why );
    {
        Guard g( m_mutex );
        m_currentRequest = kNoRequest;
    }
    if( !replayed ) {
        emit( Failed{ req, "cannot load " + path + ": " + why, false } );
        return;
    }
    abandonStoppedQueries( "the world it ran in was replaced by load" );

    // What this session parsed with belonged to the old world, and went
    // with it.
    m_pDefineFileDebugInfo = new vault::unify::FileDebugInfo( kSessionFileUri );
    m_rt.getWorld()->adoptFileDebugInfo( m_pDefineFileDebugInfo );
    m_moduleFileInfos.clear();

    /*
     * The old world is gone, and its journal with it: the front end asked
     * before loading over what it held (G4.12). The new world is the
     * image's, so nothing is journaled until it changes.
     */
    m_startupGoal = image.meta.startupGoal;
    m_journal.cleanStartup = m_startupGoal;
    m_journal.cleanGeneration = m_rt.getWorld()->currentGeneration();
    m_journal.recovered = false;
    std::string journalSetAside;
    if( !m_journal.path.empty() ) {
        if( m_journal.onDisk ) {
            std::remove( m_journal.path.c_str() );
            m_journal.onDisk = false;
        }
        journalSetAside = claimJournal( journalPathFor( path ) );
        syncJournal();
    }

    for( size_t i = 0; i < report.warnings.size(); ++i ) {
        Diagnostic d;
        d.req = req;
        d.sev = Severity::Warning;
        d.file = path;
        d.message = report.warnings[i];
        emit( d );
    }

    Loaded loaded;
    loaded.req = req;
    loaded.path = path;
    loaded.generation = m_rt.getWorld()->currentGeneration();
    loaded.modules = report.modules;
    loaded.changes = report.changes;
    loaded.errors = report.errors;
    loaded.startupGoal = image.meta.startupGoal;
    loaded.journal = m_journal.path;
    loaded.journalSetAside = journalSetAside;
    if( !loaded.startupGoal.empty() ) {
        // As if typed at the prompt, with the demand lens gives a typed
        // query; the front end asks for more as it would there.
        Guard g( m_mutex );
        loaded.startup = m_nextQuery++;
        QueryState state;
        state.goalText = loaded.startupGoal;
        state.options.initialDemand = 20;
        m_queries[ loaded.startup ] = state;
    }
    emit( loaded );

    std::vector<vault::unify::CatalogueEntry> after;
    m_rt.getWorld()->copyCatalogue( after );
    WorldChanged changed;
    changed.generation = m_rt.getWorld()->currentGeneration();
    changed.predicateCount = (std::uint32_t) after.size();
    for( size_t i = 0; i < after.size(); ++i ) {
        changed.clauseCount += after[i].clauseCount;
    }
    emit( changed );

    if( kNoQuery != loaded.startup ) {
        doSolve( loaded.startup );
    }
}


// ---------------------------------------------------------------------------
// The journal -- IMAGE-FORMAT.md section 8, gate G4.13
// ---------------------------------------------------------------------------

namespace {

/** Whether a file is at `path` and holds anything. */
bool nonEmptyFile( const std::string& path, std::uint64_t* pBytes = NULL )
{
    boost::system::error_code ec;
    const boost::uintmax_t size = boost::filesystem::file_size( path, ec );
    if( ec ) {
        return false;
    }
    if( pBytes ) { *pBytes = (std::uint64_t) size; }
    return size > 0;
}

std::string modifiedUtc( const std::string& path )
{
    boost::system::error_code ec;
    const std::time_t t = boost::filesystem::last_write_time( path, ec );
    if( ec ) {
        return std::string();
    }
    std::tm tm;
#if defined( _WIN32 )
    gmtime_s( &tm, &t );
#else
    gmtime_r( &t, &tm );
#endif
    char buf[32];
    std::strftime( buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm );
    return buf;
}

bool readWhole( const std::string& path, std::string& out )
{
    std::ifstream in( path.c_str(), std::ios::binary );
    if( !in ) {
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    out = buf.str();
    return true;
}

/** `<path>.declined`, replacing an older one (rename replaces, on Windows
 *  too); "" when it could not be moved. */
std::string setAside( const std::string& path )
{
    const std::string aside = path + ".declined";
    boost::system::error_code ec;
    boost::filesystem::rename( path, aside, ec );
    return ec ? std::string() : aside;
}

} // namespace


RequestId LocalSession::startup( std::string goal )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, goal]() { doStartup( req, goal ); } );
    return req;
}


void LocalSession::doStartup( RequestId req, std::string goal )
{
    m_startupGoal = goal;
    syncJournal();
    emit( StartupSet{ req, goal } );
}


RequestId LocalSession::history( HistoryFilter filter )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, filter]() { doHistory( req, filter ); } );
    return req;
}


namespace {

/**
 * Whether the file at `path` is `text` now. Its size answers most of the
 * time without reading it. Only a regular file is opened: a FIFO would hold
 * the session thread until somebody wrote to it.
 */
ModuleFile::State compareFile( const std::string& path, const std::string& text )
{
    boost::system::error_code ec;
    if( !boost::filesystem::is_regular_file( path, ec ) || ec ) {
        return ModuleFile::State::Missing;
    }
    const boost::uintmax_t size = boost::filesystem::file_size( path, ec );
    if( ec ) {
        return ModuleFile::State::Missing;
    }
    if( size != text.size() ) {
        return ModuleFile::State::Differs;
    }
    std::ifstream in( path.c_str(), std::ios::binary );
    if( !in ) {
        return ModuleFile::State::Missing;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    return buf.str() == text ? ModuleFile::State::Same : ModuleFile::State::Differs;
}


/**
 * Each file of `texts` once, compared with what the world last read of it.
 *
 * Not every module text is a file's: undoing a redefinition sends one
 * predicate back under its file's name. The log says which are whole
 * (ChangeEntry::wholeFile), except for a file re-inserted before the world
 * was saved and loaded, which an image records as it does an undo. So a
 * text not known to be whole counts if it is the file's first -- there is
 * nothing it could be a part of -- or if it is just what the file holds.
 */
std::vector<ModuleFile> moduleFiles( const std::vector<vault::unify::ChangeEntry>& texts )
{
    std::vector<ModuleFile> files;
    std::map<std::string, std::vector<size_t> > textsOf;
    for( size_t i = 0; i < texts.size(); ++i ) {
        std::vector<size_t>& mine = textsOf[ texts[i].uri ];
        if( mine.empty() ) {
            ModuleFile file;
            file.file = texts[i].uri;
            files.push_back( file );
        }
        mine.push_back( i );
    }
    for( size_t f = 0; f < files.size(); ++f ) {
        const std::vector<size_t>& mine = textsOf[ files[f].file ];
        for( size_t n = mine.size(); n-- > 0; ) {
            const vault::unify::ChangeEntry& e = texts[ mine[n] ];
            files[f].state = compareFile( files[f].file, e.text ? *e.text : std::string() );
            if( e.wholeFile || files[f].state != ModuleFile::State::Differs ) {
                break;
            }
        }
    }
    return files;
}


/** The first line of `text` that is neither blank nor a comment, or else the
 *  first that is not blank; cut to what a list shows, between characters. */
std::string tellingLine( const std::string& text )
{
    const size_t kMost = 200;
    std::string first;
    size_t at = 0;
    while( at < text.size() ) {
        const size_t end = std::min( text.find( '\n', at ), text.size() );
        const size_t from = text.find_first_not_of( " \t\r", at );
        if( from != std::string::npos && from < end ) {
            size_t to = std::min( end, from + kMost );
            while( to < end && to > from && ( text[to] & 0xC0 ) == 0x80 ) { --to; }
            while( to > from && ( text[to - 1] == '\r' || text[to - 1] == ' ' ) ) { --to; }
            const std::string line = text.substr( from, to - from );
            const std::string start = line.substr( 0, 2 );
            if( start != "//" && start != "/*" && line[0] != '*' ) {
                return line;
            }
            if( first.empty() ) { first = line; }
        }
        at = end + 1;
    }
    return first;
}

} // namespace


void LocalSession::doHistory( RequestId req, HistoryFilter filter )
{
    // Held, so the clauses the entries point at outlive this.
    const vault::unify::WorldPtr spWorld = m_rt.getWorld();
    std::vector<std::pair<uint32_t, vault::unify::ChangeEntry> > newest;
    std::vector<vault::unify::ChangeEntry> texts;
    size_t total = 0;
    uint64_t generation = 0;
    spWorld->copyHistory( filter.offset, filter.limit, newest, texts, total, generation );

    // A line's worth of each fact: this is a list to read, not to inspect.
    ValueBudget budget;
    budget.maxDepth = 6;
    budget.maxNodes = 40;
    budget.maxStringBytes = 200;

    History history;
    history.req = req;
    history.generation = generation;
    history.total = (std::uint32_t) total;
    history.files = moduleFiles( texts );
    for( size_t i = 0; i < newest.size(); ++i ) {
        const vault::unify::ChangeEntry& e = newest[i].second;
        Change c;
        c.id = newest[i].first;
        c.generation = e.generation;
        switch( e.kind ) {
        case vault::unify::ChangeEntry::TEXT:
            c.kind = Change::Kind::Text;
            c.origin.kind = e.moduleText ? Origin::Kind::Module : Origin::Kind::Transcript;
            if( e.moduleText ) { c.origin.file = e.uri; }
            c.policy = e.policy == vault::unify::ChangeEntry::REPLACE_PREDICATES
                ? OverwritePolicy::ReplacePredicates : OverwritePolicy::Append;
            if( e.text ) {
                const size_t lead = e.text->find_first_not_of( '\n' );
                c.origin.line = lead == std::string::npos ? 1 : (std::uint32_t) lead + 1;
                c.text = tellingLine( *e.text );
            }
            c.clauses = e.clauses;
            c.errors = e.errors;
            break;
        case vault::unify::ChangeEntry::ASSERT:
        case vault::unify::ChangeEntry::RETRACT: {
            c.kind = e.kind == vault::unify::ChangeEntry::ASSERT ? Change::Kind::Assert
                                                                 : Change::Kind::Retract;
            const vault::unify::ConsTerm* pHead = e.pClause->leftHandTerm();
            c.key.name = pHead->getName().value();
            c.key.arity = (std::uint32_t) pHead->getArity();
            c.fact = applyBudget( toSessionValue( pHead ), budget );
            break;
        }
        case vault::unify::ChangeEntry::UNDEFINE:
            c.kind = Change::Kind::Undefine;
            c.key.name = e.name;
            c.key.arity = (std::uint32_t) e.arity;
            c.clauses = e.retired;
            break;
        }
        history.changes.push_back( c );
    }
    emit( history );
}


RequestId LocalSession::journal( std::string path, FoundJournal found )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    if( found == FoundJournal::Recover ) {
        /* It replaces the world: a synchronisation point, as `load` is. */
        post( [this, req, path]() {
            {
                Guard g( m_mutex );
                m_holding = true;
            }
            submitBarrier( [this, req, path]( boost::shared_ptr<vault::unify::Job> ) {
                Guard g( m_mutex );
                m_holding = false;
                m_requests.push_front( [this, req, path]() { doRecover( req, path ); } );
                m_cond.notify_all();
            } );
        } );
    } else {
        post( [this, req, path, found]() { doJournal( req, path, found ); } );
    }
    return req;
}


std::string LocalSession::claimJournal( const std::string& next )
{
    std::string aside;
    const bool ours = m_journal.onDisk && next == m_journal.path;
    if( !ours ) {
        if( nonEmptyFile( next ) ) {
            aside = setAside( next );
        }
        m_journal.onDisk = false;
        m_journal.written.clear();
    }
    m_journal.path = next;
    return aside;
}


void LocalSession::doJournal( RequestId req, std::string path, FoundJournal found )
{
    if( path.empty() ) {
        /* Stopped; the file, if any, is left as it is. */
        m_journal.path.clear();
        m_journal.onDisk = false;
        m_journal.written.clear();
        emit( Journaling{ req, std::string(), std::string() } );
        return;
    }

    const bool ours = m_journal.onDisk && path == m_journal.path;
    std::uint64_t bytes = 0;
    if( !ours && nonEmptyFile( path, &bytes ) && found == FoundJournal::Ask ) {
        /*
         * A session that ended without saving. Nothing is touched -- not
         * the file, not this session's own journal -- until the front end
         * has asked its user. Reading it here lets the question say what
         * a recovery would bring back.
         */
        JournalFound f;
        f.req = req;
        f.path = path;
        f.bytes = bytes;
        f.modified = modifiedUtc( path );
        std::string text;
        vault::unify::Image image;
        if( !readWhole( path, text ) ) {
            f.why = "it cannot be opened";
        } else if( vault::unify::readJournal( text, image, f.droppedBytes, f.why ) ) {
            f.readable = true;
            f.modules = (std::uint32_t) image.modules.size();
            f.changes = (std::uint32_t) image.changes.size();
        }
        emit( f );
        return;
    }

    const std::string previous = m_journal.onDisk ? m_journal.path : std::string();
    const std::string aside = claimJournal( path );
    m_journal.failure.clear();
    syncJournal();
    if( !previous.empty() && previous != m_journal.path ) {
        std::remove( previous.c_str() );
    }
    emit( Journaling{ req, path, aside } );
}


void LocalSession::doRecover( RequestId req, std::string path )
{
    std::string bytes;
    if( !readWhole( path, bytes ) || bytes.empty() ) {
        emit( Failed{ req, "cannot recover " + path + ": there is no journal there", false } );
        return;
    }
    std::string why;
    std::uint64_t dropped = 0;
    vault::unify::Image image;
    if( !vault::unify::readJournal( bytes, image, dropped, why ) ) {
        emit( Failed{ req, "cannot recover " + path + ": " + why, false } );
        return;
    }

    {
        Guard g( m_mutex );
        m_currentRequest = req;
    }
    vault::unify::ReplayReport report;
    const bool replayed = vault::unify::replayImage( m_rt, image, report, why );
    {
        Guard g( m_mutex );
        m_currentRequest = kNoRequest;
    }
    if( !replayed ) {
        emit( Failed{ req, "cannot recover " + path + ": " + why, false } );
        return;
    }
    abandonStoppedQueries( "the world it ran in was replaced by a recovered journal" );

    m_pDefineFileDebugInfo = new vault::unify::FileDebugInfo( kSessionFileUri );
    m_rt.getWorld()->adoptFileDebugInfo( m_pDefineFileDebugInfo );
    m_moduleFileInfos.clear();

    /*
     * The journal is this session's now, and the world it holds is saved
     * nowhere else: it stays until a save, and is rewritten whole at the
     * first change, from the world rather than from the file.
     */
    const std::string previous = m_journal.onDisk ? m_journal.path : std::string();
    m_startupGoal = image.meta.startupGoal;
    m_journal.cleanStartup = m_startupGoal;
    m_journal.syncedStartup = m_startupGoal;
    m_journal.path = path;
    m_journal.onDisk = true;
    m_journal.written.clear();
    m_journal.recovered = true;
    m_journal.cleanGeneration = m_rt.getWorld()->currentGeneration();
    m_journal.syncedGeneration = m_journal.cleanGeneration;
    m_journal.failure.clear();
    if( !previous.empty() && previous != path ) {
        std::remove( previous.c_str() );
    }

    for( size_t i = 0; i < report.warnings.size(); ++i ) {
        Diagnostic d;
        d.req = req;
        d.sev = Severity::Warning;
        d.file = path;
        d.message = report.warnings[i];
        emit( d );
    }

    Loaded loaded;
    loaded.req = req;
    loaded.generation = m_rt.getWorld()->currentGeneration();
    loaded.modules = report.modules;
    loaded.changes = report.changes;
    loaded.errors = report.errors;
    loaded.startupGoal = image.meta.startupGoal;
    loaded.recovered = true;
    loaded.droppedBytes = dropped;
    loaded.journal = path;
    emit( loaded );

    std::vector<vault::unify::CatalogueEntry> after;
    m_rt.getWorld()->copyCatalogue( after );
    WorldChanged changed;
    changed.generation = m_rt.getWorld()->currentGeneration();
    changed.predicateCount = (std::uint32_t) after.size();
    for( size_t i = 0; i < after.size(); ++i ) {
        changed.clauseCount += after[i].clauseCount;
    }
    emit( changed );
}


void LocalSession::syncJournalBefore( const Event& event )
{
    if( m_journal.path.empty() ) {
        return;
    }
    if( event.header.worldGeneration <= m_journal.syncedGeneration ) {
        /* Every move of the journal syncs at once; only a change can be owed. */
        return;
    }
    /*
     * The promise is that no event reaches the front end before the
     * journal holds the world as of that event -- so a user who saw a
     * change happen will find it after a crash. A query asserting ten
     * thousand facts sends ten thousand solutions, though, and syncing
     * before each would render the world ten thousand times. Those two
     * kinds wait for the timer or the next event of any other kind, which
     * the query's own end always is.
     */
    if( std::get_if<Solution>( &event.body ) || std::get_if<Output>( &event.body ) ) {
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if( now - m_journal.lastSync < std::chrono::milliseconds( 250 ) ) {
            return;
        }
    }
    syncJournal();
}


void LocalSession::syncJournal()
{
    JournalState& j = m_journal;
    if( j.path.empty() ) {
        return;
    }
    j.lastSync = std::chrono::steady_clock::now();
    vault::unify::World* pWorld = m_rt.getWorld().get();

    if( !j.recovered && pWorld->currentGeneration() <= j.cleanGeneration
        && m_startupGoal == j.cleanStartup ) {
        /* As saved or loaded: nothing to recover, so no journal. */
        if( j.onDisk ) {
            std::remove( j.path.c_str() );
            j.onDisk = false;
        }
        j.written.clear();
        j.syncedGeneration = pWorld->currentGeneration();
        j.syncedStartup = m_startupGoal;
        return;
    }

    std::vector<vault::unify::ChangeEntry> log;
    uint64_t generation = 0;
    pWorld->snapshotChangeLog( log, generation );
    if( j.onDisk && generation <= j.syncedGeneration
        && m_startupGoal == j.syncedStartup ) {
        return;
    }

    const Capabilities caps = describe();
    vault::unify::ImageMeta meta;
    meta.engine = caps.coreName + " " + caps.coreVersion;
    meta.startupGoal = m_startupGoal;

    std::string why;
    const std::string end( vault::unify::kImageEnd );
    auto render = [&]( Gen header, const std::string& created, std::string& out ) {
        meta.created = created;
        if( !vault::unify::renderImage( log, header, meta, out, why ) ) {
            return false;
        }
        if( out.size() >= end.size() ) {
            out.erase( out.size() - end.size() );
        }
        return true;
    };

    /*
     * Rendered whole each time and compared with what was written: when
     * the new text only adds to the old -- the common case, a change after
     * changes -- the addition is appended; otherwise (a module added before
     * the first change, an import's other spelling, the first write) it is
     * written whole, by rename. Either way what is on disk is the world as
     * an image, which is why recovering it is a `load`.
     */
    std::string text;
    bool ok = false;
    if( j.onDisk && !j.written.empty()
        && render( j.headerGeneration, j.created, text )
        && text.compare( 0, j.written.size(), j.written ) == 0 ) {
        ok = text.size() == j.written.size()
          || vault::unify::appendFileDurably( j.path, text.substr( j.written.size() ), why );
    }
    if( !ok ) {
        const std::string created = utcNow();
        if( render( generation, created, text )
            && vault::unify::writeFileReplacing( j.path, text, why ) ) {
            j.headerGeneration = generation;
            j.created = created;
            ok = true;
        }
    }

    if( !ok ) {
        /* A text still being parsed renders nothing; the next sync will. */
        if( why != "a text is still being parsed" && why != j.failure ) {
            j.failure = why;
            Diagnostic d;
            d.sev = Severity::Warning;
            d.file = j.path;
            d.message = "the journal cannot be written: " + why;
            emit( d );
        }
        return;
    }
    j.failure.clear();
    j.written = text;
    j.onDisk = true;
    j.syncedGeneration = generation;
    j.syncedStartup = m_startupGoal;
}


RequestId LocalSession::insert( std::string path, OverwritePolicy policy )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, path, policy]() { doInsert( req, path, policy ); } );
    return req;
}


namespace {

/** Line `n` (1-based) of `text`, for a Diagnostic's source line. */
std::string lineOf( const std::string& text, int n )
{
    std::string::size_type from = 0;
    for( int i = 1; i < n && from != std::string::npos; ++i ) {
        from = text.find( '\n', from );
        if( from != std::string::npos ) { ++from; }
    }
    if( from == std::string::npos || from >= text.size() ) {
        return std::string();
    }
    const std::string::size_type to = text.find( '\n', from );
    return text.substr( from, to == std::string::npos ? std::string::npos : to - from );
}

} // namespace


void LocalSession::doInsert( RequestId req, std::string path, OverwritePolicy policy )
{
    /*
     * IMAGE-FORMAT.md section 5.1, gates G4.6-G4.8: all or nothing. The file
     * -- and every file it imports -- is parsed STAGED (engine item E12):
     * nothing reaches the world until the whole of it has parsed cleanly,
     * and then all of it does, at one generation, so a query running
     * meanwhile sees the old definitions or the new, never both or neither.
     * A text with an error, a query (whose effects could not be taken back
     * with it), or under Fail a predicate that already exists, inserts
     * nothing: Diagnostics say why, and Defined says nothing was added.
     */
    std::string text;
    {
        std::ifstream in( path.c_str(), std::ios::binary );
        if( !in ) {
            emit( Failed{ req, "cannot insert " + path + ": it cannot be opened", false } );
            return;
        }
        std::ostringstream buf;
        buf << in.rdbuf();
        text = buf.str();
    }

    vault::unify::WorldPtr spWorld = m_rt.getWorld();
    const uint64_t generationBefore = spWorld->currentGeneration();
    std::vector<vault::unify::CatalogueEntry> before;
    spWorld->copyCatalogue( before );

    const bool replacing = OverwritePolicy::ReplacePredicates == policy;
    boost::shared_ptr<const std::string> spText( new std::string( text ) );

    vault::unify::Staging staging( spWorld.get() );
    {
        Guard g( m_mutex );
        m_currentRequest = req;
    }
    spWorld->beginStaging( staging );
    vault::unify::FileDebugInfo* pInfo = new vault::unify::FileDebugInfo( path );
    spWorld->adoptFileDebugInfo( pInfo );
    const uint32_t textId = spWorld->beginText(
        true, path, spText,
        replacing ? vault::unify::ChangeEntry::REPLACE_PREDICATES
                  : vault::unify::ChangeEntry::APPEND, std::string(), true );
    std::uint32_t errors = (std::uint32_t) m_rt.parseExecuteSegment(
        spText->begin(), spText->end(),
        []( boost::shared_ptr<vault::unify::Job> ) {},
        pInfo, vault::unify::ClauseOrigin::MODULE );
    spWorld->endText( textId, errors );
    spWorld->endStaging();
    {
        Guard g( m_mutex );
        m_currentRequest = kNoRequest;
    }

    for( size_t i = 0; i < staging.queries.size(); ++i ) {
        const vault::unify::Staging::Query& query = staging.queries[i];
        Diagnostic d;
        d.req = req;
        d.sev = Severity::Error;
        d.file = query.file;
        d.line = (std::uint32_t) query.line;
        d.message = "insert does not run a query, and nothing was inserted: what a "
                    "query does cannot be taken back if the insert is. "
                    "`define` runs a text's queries.";
        if( query.file == path ) {
            d.sourceLine = lineOf( text, query.line );
        }
        emit( d );
        ++errors;
    }

    std::set<std::pair<std::string, int> > replacedKeys;
    if( 0 == errors ) {
        std::set<std::pair<std::string, int> > conflicts;
        if( !spWorld->commitStaging( staging, replacing, OverwritePolicy::Fail == policy,
                                     replacedKeys, conflicts ) ) {
            for( std::set<std::pair<std::string, int> >::const_iterator it = conflicts.begin();
                 it != conflicts.end(); ++it ) {
                Diagnostic d;
                d.req = req;
                d.sev = Severity::Error;
                d.file = path;
                d.message = it->first + "/" + std::to_string( it->second )
                          + " is already defined, and the Fail policy inserts nothing then";
                emit( d );
                ++errors;
            }
        }
    }
    if( 0 != errors ) {
        spWorld->discardStaging( staging );
    }

    reportDefinition( req, kNoModule, before, replacedKeys, errors, 0, generationBefore );
}


RequestId LocalSession::debug( DebugCommand command )
{
    RequestId req;
    {
        Guard g( m_mutex );
        req = m_nextRequest++;
    }
    emit( Started{ req } );
    post( [this, req, command]() { doDebug( req, command ); } );
    return req;
}

// ---------------------------------------------------------------------------
// The debugger -- lens gate G6
// ---------------------------------------------------------------------------

namespace {

TraceEvent::Kind toTraceKind( vault::unify::TracePort::Kind kind )
{
    switch( kind ) {
    case vault::unify::TracePort::CALL: return TraceEvent::Kind::Call;
    case vault::unify::TracePort::EXIT: return TraceEvent::Kind::Exit;
    case vault::unify::TracePort::REDO: return TraceEvent::Kind::Redo;
    case vault::unify::TracePort::FAIL: return TraceEvent::Kind::Fail;
    }
    return TraceEvent::Kind::Call;
}


Value frameGoal( const vault::unify::TraceFrame& frame, const ValueBudget& budget )
{
    if( !frame.goal ) {
        return Value();
    }
    return applyBudget( toSessionValue( frame.goal.get() ), budget );
}

} // namespace


bool LocalSession::onTracePort( QueryId qid, vault::unify::SolveJob& job,
                                const vault::unify::TracePort& port )
{
    /*
     * In two goes under the lock, with the step made into an event between
     * them, outside it. The first decides what this step is -- a halt, a
     * step to report, one to wait at for credit, or nothing to say -- and
     * the second, having made the event, commits to it. Nothing the session
     * thread does in between can see the query as stopped, because it is
     * marked stopped only in the second; the second looks again at what may
     * have changed meanwhile: a cancel, a demand, a SetTrace.
     */
    enum { RunOn, Report, Halt, Wait } what = RunOn;
    bool breakpoint = false;
    ValueBudget budget;
    {
        Guard g( m_mutex );
        std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
        if( it == m_queries.end() || it->second.cancelled ) {
            return true;    // stop; onJobPaused() drops the job
        }
        DebugState& d = it->second.debug;
        breakpoint = vault::unify::TracePort::CALL == port.kind
            && 0 != m_breakpoints.count( std::make_pair(
                   port.name, (std::uint32_t) port.arity ) );
        if( breakpoint || DebugState::Into == d.stepping
            || ( DebugState::Over == d.stepping && port.depth <= d.stepDepth ) ) {
            d.stepping = DebugState::Run;
            what = Halt;
        } else if( d.tracing ) {
            what = d.credit > 0 ? Report : Wait;
            if( Report == what ) {
                --d.credit;
            }
        }
        budget = it->second.options.budget;
    }
    if( RunOn == what ) {
        return false;
    }

    TraceEvent event;
    event.kind = breakpoint ? TraceEvent::Kind::BreakpointHit
                            : toTraceKind( port.kind );
    event.depth = port.depth;
    event.key.name = port.name;
    event.key.arity = (std::uint32_t) port.arity;
    event.goal = frameGoal( port, budget );
    if( Report != what ) {
        std::vector<vault::unify::TraceFrame> frames;
        job.traceStack( frames );
        for( size_t i = 0; i < frames.size(); ++i ) {
            StackFrame frame;
            frame.key.name = frames[i].name;
            frame.key.arity = (std::uint32_t) frames[i].arity;
            frame.depth = frames[i].depth;
            frame.file = frames[i].file;
            frame.line = frames[i].line;
            frame.goal = frameGoal( frames[i], budget );
            event.stack.push_back( frame );
        }
    }

    Guard g( m_mutex );
    std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
    if( it == m_queries.end() || it->second.cancelled ) {
        return true;
    }
    DebugState& d = it->second.debug;
    switch( what ) {
    case Halt:
        event.halted = true;
        d.halted = true;
        d.stepDepth = port.depth;
        d.stop = event;
        emitForQueryLocked( qid, event );
        return true;
    case Report:
        emitForQueryLocked( qid, event );
        return false;
    case Wait:
        if( !d.tracing ) {
            return false;   // SetTrace turned it off meanwhile
        }
        if( d.credit > 0 ) {
            // A demand came meanwhile.
            --d.credit;
            event.stack.clear();
            emitForQueryLocked( qid, event );
            return false;
        }
        d.waitingCredit = true;
        d.haveStash = true;
        d.stop = event;
        return true;
    case RunOn:
        break;
    }
    return false;
}


void LocalSession::onJobPaused( QueryId qid, boost::shared_ptr<vault::unify::Job> spJob )
{
    bool resume = false;
    {
        Guard g( m_mutex );

        // Off the engine's queue, so no longer what output is attributed to,
        // and nothing waitUntilQuiet() should wait for.
        std::deque<QueryId>::iterator itRunning =
            std::find( m_running.begin(), m_running.end(), qid );
        if( itRunning != m_running.end() ) {
            m_running.erase( itRunning );
        }
        if( m_pendingJobs > 0 ) {
            --m_pendingJobs;
        }
        m_cond.notify_all();

        std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
        if( it == m_queries.end() || it->second.cancelled ) {
            // Cancelled, or the session closed: the job ends here. The
            // engine drops its last reference when this returns.
            return;
        }
        QueryState& q = it->second;
        q.pausedJob = spJob;
        if( q.resumeWanted ) {
            q.resumeWanted = false;
            resume = true;
        }
    }
    if( resume ) {
        // On the session thread, which is the only one that queues work:
        // m_running stays in the engine's order.
        post( [this, qid]() { resumeQuery( qid ); } );
    }
}


void LocalSession::resumeQuery( QueryId qid )
{
    boost::shared_ptr<vault::unify::Job> spJob;
    {
        Guard g( m_mutex );
        std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
        if( it == m_queries.end() || it->second.cancelled ) {
            return;
        }
        QueryState& q = it->second;
        if( !q.pausedJob ) {
            // Still stopping: onJobPaused() will see this and go on.
            q.resumeWanted = true;
            return;
        }
        spJob.swap( q.pausedJob );
        ++m_pendingJobs;
        m_running.push_back( qid );
    }
    m_rt.getEngine()->resumeJob( spJob );
}


void LocalSession::abandonStoppedQueries( const std::string& why )
{
    /*
     * The maintainer's rule for `load`, 2026-12-03: a load waits for the
     * queries that are running, but a query stopped in the debugger is
     * waiting for its user, who cannot step it while the load holds every
     * request -- so waiting would never end. A query stopped for want of
     * a demand (E11) is the same: the demand cannot arrive either. It is ended instead, as the
     * load's reason for being a synchronisation point says it must be:
     * whatever it did next would land in a world nobody can see.
     */
    std::vector<std::pair<QueryId, QueryStatus> > ended;
    std::vector<boost::shared_ptr<vault::unify::Job> > stopped;
    {
        Guard g( m_mutex );
        for( std::map<QueryId, QueryState>::iterator it = m_queries.begin();
             it != m_queries.end(); ++it ) {
            QueryState& q = it->second;
            if( !q.pausedJob || q.terminal ) {
                continue;
            }
            stopped.push_back( q.pausedJob );
            q.pausedJob.reset();
            q.debug.halted = false;
            q.debug.waitingCredit = false;
            q.debug.haveStash = false;
            q.terminal = true;
            q.cancelled = true;

            QueryStatus status;
            status.state = QueryStatus::State::Aborted;
            status.produced = q.delivered;
            status.retained = false;
            status.detail = why;
            ended.push_back( std::make_pair( it->first, status ) );
        }
    }
    for( size_t i = 0; i < ended.size(); ++i ) {
        emitForQuery( ended[i].first, ended[i].second );
    }
}


void LocalSession::doDebug( RequestId req, DebugCommand command )
{
    std::string failure;
    bool resume = false;
    QueryId qid = kNoQuery;
    {
        Guard g( m_mutex );

        if( const SetTrace* set = std::get_if<SetTrace>( &command ) ) {
            if( kNoQuery == set->query ) {
                m_traceByDefault = set->on;
            } else {
                std::map<QueryId, QueryState>::iterator it = m_queries.find( set->query );
                if( it == m_queries.end() ) {
                    failure = "no such query";
                } else if( !it->second.debug.attached ) {
                    failure = "the query was started without the debugger, and it "
                              "cannot be attached to a running query: start it traced";
                } else {
                    DebugState& d = it->second.debug;
                    d.tracing = set->on;
                    if( !set->on && d.waitingCredit ) {
                        // Nothing to wait for now: the step it kept goes
                        // unreported, like every other from here.
                        d.waitingCredit = false;
                        d.haveStash = false;
                        qid = set->query;
                        resume = true;
                    }
                }
            }
        } else if( const AddBreakpoint* add = std::get_if<AddBreakpoint>( &command ) ) {
            if( add->key.name.empty() ) {
                failure = "a breakpoint needs a predicate name";
            } else {
                m_breakpoints.insert( std::make_pair( add->key.name, add->key.arity ) );
            }
        } else if( const RemoveBreakpoint* remove = std::get_if<RemoveBreakpoint>( &command ) ) {
            if( 0 == m_breakpoints.erase( std::make_pair( remove->key.name,
                                                          remove->key.arity ) ) ) {
                failure = "there is no breakpoint on " + remove->key.name + "/"
                          + std::to_string( remove->key.arity );
            }
        } else if( const StackAt* at = std::get_if<StackAt>( &command ) ) {
            std::map<QueryId, QueryState>::iterator it = m_queries.find( at->query );
            if( it == m_queries.end() ) {
                failure = "no such query";
            } else if( !it->second.debug.halted && !it->second.debug.waitingCredit ) {
                failure = "the query is not stopped";
            } else {
                TraceEvent event = it->second.debug.stop;
                event.halted = it->second.debug.halted;
                emitForQueryLocked( at->query, event );
            }
        } else {
            // Step, StepOver, Continue: from a halt.
            DebugState::Stepping stepping = DebugState::Run;
            if( const Step* step = std::get_if<Step>( &command ) ) {
                qid = step->query;
                stepping = DebugState::Into;
            } else if( const StepOver* over = std::get_if<StepOver>( &command ) ) {
                qid = over->query;
                stepping = DebugState::Over;
            } else if( const Continue* cont = std::get_if<Continue>( &command ) ) {
                qid = cont->query;
            }
            std::map<QueryId, QueryState>::iterator it = m_queries.find( qid );
            if( it == m_queries.end() ) {
                failure = "no such query";
            } else if( !it->second.debug.halted ) {
                failure = "the query is not halted";
            } else {
                DebugState& d = it->second.debug;
                d.halted = false;
                d.stepping = stepping;
                // d.stepDepth is the halt's, which is what StepOver wants.
                resume = true;
            }
        }
    }

    if( !failure.empty() ) {
        emit( Failed{ req, failure, false } );
    }
    if( resume ) {
        resumeQuery( qid );
    }
}

} // namespace session
} // namespace unify
} // namespace vault
