#if !defined( _VAULT_UNIFY_LOCAL_SESSION_HPP )
#define _VAULT_UNIFY_LOCAL_SESSION_HPP

/**
 * @file vault-unify-local-session.hpp
 *
 * `Session` over an in-process engine -- plans/todo/lens ARCHITECTURE.md
 * section 2.1.
 *
 * This is the ONLY place in the tree that knows about `Clause`,
 * `UnifyContext`, `SolveJob` or `WorldPtr` on one side and the session
 * boundary on the other. Everything above it sees values.
 *
 * It could answer synchronously. It deliberately does not: requests are
 * posted to a session thread and every answer, diagnostic and solution
 * comes back on the same ordered event queue a socket would deliver. The
 * extra indirection is the price of the abstraction being real rather than
 * nominal, and it is what lets one contract suite run against this, against
 * FakeSession, and against a proxy.
 *
 * Three threads, one rule (ARCHITECTURE.md section 3):
 *
 *   caller thread   posts requests, never blocks, never touches engine state
 *   session thread  owns the RuntimeContext; executes requests; delivers events
 *   engine worker   Engine::executionLoop(), unchanged
 *
 * The rule is that the caller never blocks on the session. Note what is
 * NOT here as a consequence: no `waitForEngineIdle()`. That barrier is what
 * the current engine's thread-safety argument used to rest on, and dropping
 * it is what made engine items E14 and E16 prerequisites rather than
 * cleanups.
 */

#include "vault-unify-session.hpp"

#include <vault-unify.hpp>

#include <boost/thread/condition_variable.hpp>
#include <boost/thread/mutex.hpp>
#include <boost/thread/thread.hpp>

#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vault {
namespace unify {

class FileDebugInfo;
struct TracePort;

namespace session {

class LocalSession
    : public Session
{
public:
    LocalSession();
    virtual ~LocalSession();

    /**
     * Create the world, the engine and the worker thread, and start the
     * session thread. Must be called exactly once, before anything else.
     *
     * Separate from the constructor because it can fail and because
     * RuntimeContext::setupDone() has to run before any member of it is
     * touched -- RuntimeContext has no constructor at all and leaves its
     * members uninitialised until then.
     */
    int start();

    /**
     * Block until every request posted so far has been executed, every job
     * they started has finished, and every event has been delivered.
     *
     * A HARNESS hook, not part of the boundary: the contract suite needs to
     * be able to say "let the core do all the work it can, then look", and
     * "sleep and hope" is not a test. It is deliberately not used by
     * LocalSession itself for anything -- a session that waited for engine
     * idle would be the design ARCHITECTURE.md section 3.1 rejects.
     */
    void waitUntilQuiet();

    /**
     * How many jobs are held stopped: in the debugger (lens gate G6), or
     * waiting for a demand for solutions (engine item E11). A HARNESS
     * hook, like waitUntilQuiet(): it lets a test see that a query ended
     * while stopped -- cancelled, released, or by a load -- had its job
     * freed then, and not only when the session closes.
     */
    std::size_t stoppedJobs() const;

    // -- Session -----------------------------------------------------------

    virtual Capabilities describe() const;
    virtual void close();
    virtual void subscribe( EventSink& sink, Seq resumeFrom = 0 );

    virtual RequestId define( std::string text, Origin origin,
                              OverwritePolicy policy );
    virtual RequestId undefine( PredicateKey key, ModuleId scope );
    virtual RequestId listing( ListingFilter filter );
    virtual RequestId source( PredicateKey key );

    virtual QueryId   solve( std::string goalText, QueryOptions options );
    virtual RequestId demand( QueryId query, Stream stream, std::uint32_t n );
    virtual RequestId cancel( QueryId query );
    virtual RequestId release( QueryId query );
    virtual RequestId inspect( QueryId query, std::uint64_t solutionIndex,
                               ValuePath path, ValueBudget budget );

    virtual RequestId save  ( std::string path, SaveOptions options );
    virtual RequestId load  ( std::string path );
    virtual RequestId insert( std::string path, OverwritePolicy policy );
    virtual RequestId journal( std::string path, FoundJournal found );
    virtual RequestId startup( std::string goal );
    virtual RequestId history( HistoryFilter filter );

    virtual RequestId debug( DebugCommand command );

private:
    LocalSession( const LocalSession& );
    LocalSession& operator = ( const LocalSession& );

    /** One solution, already flattened out of the job's arena. */
    typedef std::vector<std::pair<std::string, Value>> Bindings;

    /**
     * Lens gate G6: a query with the debugger attached. Its job reports
     * each step to onTracePort() on the engine worker, which may stop it
     * there (Job::PAUSED): halted, at a breakpoint or after a step, until
     * Step, StepOver or Continue; or waiting, its trace credit spent,
     * until a demand. The stopped job is QueryState::pausedJob.
     */
    struct DebugState {
        enum Stepping { Run, Into, Over };

        bool          attached = false;   //!< the job has our TraceHook
        bool          tracing = false;    //!< report every step
        std::uint64_t credit = 0;         //!< steps that may still be reported

        bool          halted = false;     //!< waiting for Step/StepOver/Continue
        bool          waitingCredit = false; //!< waiting for demand( Trace )
        bool          haveStash = false;  //!< the step it stopped before, unsent
        Stepping      stepping = Run;
        std::uint32_t stepDepth = 0;      //!< StepOver halts no deeper than this

        /** The step it stopped at, with the goal stack: the halt reported,
         *  or the step a demand will send. What StackAt answers with. */
        TraceEvent    stop;
    };

    struct QueryState {
        QueryState() : delivered( 0 ), querySeq( 0 ), demanded( 0 )
                     , finished( false ), terminal( false )
                     , retained( false ), released( false )
                     , cancelled( false ), errorCount( 0 ) {}

        std::string  goalText;
        QueryOptions options;

        /**
         * Every solution the job produced, copied out of the arena, kept
         * for `inspect` until `release`.
         *
         * Engine item E11: each is copied here as the job finds it
         * (onSolution(), on the worker), and sent at once if it is owed.
         * One that is not owed stops the job right there, until a demand:
         * so the core is never more than one solution ahead of what was
         * asked for, and that one is what lets it say `Running` -- there
         * is more -- rather than make the front end ask to find out.
         */
        std::vector<Bindings> solutions;

        std::uint64_t delivered;     //!< how many have been emitted
        std::uint64_t querySeq;
        /** Solutions demanded since the start; owed() adds initialDemand. */
        std::uint64_t demanded;

        /** How many solutions may have been sent by now. */
        std::uint64_t owed() const { return options.initialDemand + demanded; }

        /**
         * The job while it is stopped, from Job::onPaused: in the
         * debugger (DebugState), or waiting for demand. A stopped job sits
         * here and on no engine queue, so it is neither in m_running nor
         * counted in m_pendingJobs.
         */
        boost::shared_ptr<vault::unify::Job> pausedJob;
        /** Go on as soon as the job arrives: it was told to before it had
         *  finished stopping. */
        bool resumeWanted = false;
        /** E11: stopped after a solution nobody has asked for yet. */
        bool waitingDemand = false;
        /**
         * Engine item E8: the job's stop flag (SolveJob::requestStop()),
         * the one handle on a job that is running -- it outlives the job.
         * Set when the job is made; raised by cancel, release and close.
         */
        std::shared_ptr<std::atomic<bool> > stop;

        /** Stop the job at its next step, if there is one running. */
        void stopJob()
        {
            if( stop ) {
                stop->store( true, std::memory_order_relaxed );
            }
        }

        bool finished;   //!< the job called back
        bool terminal;   //!< a terminal QueryStatus has been emitted
        bool retained;
        bool released;
        bool cancelled;

        std::uint32_t errorCount;
        std::string   failure;

        DebugState    debug;
    };

    // -- plumbing ----------------------------------------------------------

    void sessionLoop();
    void post( const std::function<void()>& work );
    void emit( const EventBody& body );
    void emitForQuery( QueryId query, const EventBody& body );
    /** emitForQuery() for a caller that holds m_mutex. */
    void emitForQueryLocked( QueryId query, const EventBody& body );

    /** Executed on the session thread. */
    void doDefine( RequestId req, std::string text, Origin origin,
                   OverwritePolicy policy );
    void doUndefine( RequestId req, PredicateKey key, ModuleId scope );
    void doListing( RequestId req, ListingFilter filter );
    void doSource( RequestId req, PredicateKey key );
    void doSolve( QueryId qid );
    void doDemand( RequestId req, QueryId qid, Stream stream, std::uint32_t n );
    void doCancel( RequestId req, QueryId qid );
    void doRelease( RequestId req, QueryId qid );
    void doInspect( RequestId req, QueryId qid, std::uint64_t index,
                    ValuePath path, ValueBudget budget );
    void doSave( RequestId req, std::string path, SaveOptions options );
    void doInsert( RequestId req, std::string path, OverwritePolicy policy );
    void beginLoad( RequestId req, std::string path );

    /**
     * Defined for a text applied to the world, from the catalogue before and
     * after it, then WorldChanged if the generation moved.
     */
    void reportDefinition( RequestId req, ModuleId module,
                           const std::vector<vault::unify::CatalogueEntry>& before,
                           const std::set<std::pair<std::string, int> >& replacedKeys,
                           std::uint32_t errorCount, std::uint32_t queriesRun,
                           std::uint64_t generationBefore );
    void doLoad( RequestId req, std::string path );

    // -- the journal (IMAGE-FORMAT.md section 8); session thread only ------

    struct JournalState {
        std::string path;             //!< "" when not journaling
        bool        onDisk = false;   //!< the file at `path` is this session's
        /** The world differs from every image whatever its generation: it was
         *  recovered from a journal, and has not been saved since. */
        bool        recovered = false;
        /** The world as of this generation is in an image, or is the world
         *  the session started with; past it, there must be a journal. */
        Gen         cleanGeneration = 0;
        /** The journal on disk holds the world as of this generation. */
        Gen         syncedGeneration = 0;
        /** The same two for the startup goal, which no generation counts. */
        std::string cleanStartup;
        std::string syncedStartup;
        /** What was written, so a change can be appended rather than the
         *  whole rewritten; empty when not known. */
        std::string written;
        /** The header `written` was rendered with: kept, so the next render
         *  starts with the same bytes when only changes were added. */
        Gen         headerGeneration = 0;
        std::string created;
        std::chrono::steady_clock::time_point lastSync;
        std::string failure;          //!< the last write that failed, said once
    };

    void doStartup( RequestId req, std::string goal );
    void doHistory( RequestId req, HistoryFilter filter );
    void doJournal( RequestId req, std::string path, FoundJournal found );
    void doRecover( RequestId req, std::string path );

    /**
     * Bring the journal up to date with the world: write it, append to it,
     * or remove it when the world is as saved. On the session thread.
     */
    void syncJournal();
    /** Before `event` goes to the front end: whether to sync first. */
    void syncJournalBefore( const Event& event );
    /**
     * Journal to `next` from now on. A journal this session did not write,
     * found there, is renamed aside first; its new name is returned.
     */
    std::string claimJournal( const std::string& next );

    JournalState m_journal;
    std::string  m_startupGoal;   //!< the image's, or `startup`'s since

    /** Queue a job that finishes once every job queued before it has. */
    void submitBarrier(
        const boost::function<void (boost::shared_ptr<vault::unify::Job>)>& onFinished );

    /**
     * Send the solutions owed and found but not sent, and the status that
     * follows; go on with a job that was waiting for them to be asked for.
     * Session thread.
     */
    void pump( QueryId qid );

    class QueryDemand;
    friend class QueryDemand;

    /** Engine worker, E11: the job found solution `index`. True stops it
     *  there, until a demand. */
    bool onSolution( QueryId qid, vault::unify::SolveJob& job,
                     std::size_t index );

    /**
     * The job's solutions from `first` on, copied out of its arena as
     * values: what is in them outlives the job.
     */
    void copySolutions( const vault::unify::SolveJob& job, std::size_t first,
                        std::vector<Bindings>& out_solutions ) const;

    /** Called on the ENGINE WORKER thread when a solve job finishes. */
    void onJobFinished( QueryId qid, boost::shared_ptr<Job> spJob );

    // -- the debugger (lens gate G6) ---------------------------------------

    class QueryHook;
    friend class QueryHook;

    void doDebug( RequestId req, DebugCommand command );

    /** Engine worker: a step of a query with the debugger attached. True
     *  stops the job there. */
    bool onTracePort( QueryId qid, vault::unify::SolveJob& job,
                      const vault::unify::TracePort& port );
    /** Engine worker: the job stopped by onTracePort() is handed over. */
    void onJobPaused( QueryId qid, boost::shared_ptr<vault::unify::Job> spJob );
    /** Session thread: give a stopped query's job back to the engine. */
    void resumeQuery( QueryId qid );
    /**
     * Session thread: end every stopped query, Aborted with `why` -- a
     * `load` replaced the world they ran in. Their jobs are freed.
     */
    void abandonStoppedQueries( const std::string& why );

    /** Breakpoints by name and arity; see AddBreakpoint. Under m_mutex. */
    std::set<std::pair<std::string, std::uint32_t> > m_breakpoints;
    /** SetTrace with no query: trace every query started from now on. */
    bool m_traceByDefault = false;

    /** Called on the engine worker thread by the sinks. */
    void onEngineOutput( const std::string& strStream, const std::string& strText );
    void onEngineDiagnostic( const vault::unify::Diagnostic& diagnostic );

    /** The query the engine is currently running, or kNoQuery. */
    QueryId currentQuery() const;

    CatalogueEntry toCatalogueEntry( const vault::unify::CatalogueEntry& e ) const;
    PredicateKey   toPredicateKey( const vault::unify::PredicateKey& k ) const;

    class Sinks;
    friend class Sinks;

    mutable boost::mutex m_mutex;
    boost::condition_variable m_cond;      //!< work available / quiet reached

    RuntimeContext m_rt;
    bool           m_started;
    bool           m_closed;
    bool           m_stopping;

    vault::unify::FileDebugInfo* m_pDefineFileDebugInfo;
    Sinks*                       m_pSinks;

    /**
     * One FileDebugInfo per module file a `define` has named (G3.8), owned
     * by the world like every other. Session thread only, so unlocked.
     */
    std::map<std::string, vault::unify::FileDebugInfo*> m_moduleFileInfos;
    const vault::unify::FileDebugInfo* moduleFileDebugInfo( const std::string& file );

    boost::thread    m_sessionThread;
    boost::thread::id m_sessionThreadId;

    /**
     * The request currently being executed on the session thread, or
     * kNoRequest. Used to attribute parse diagnostics; see
     * onEngineDiagnostic().
     */
    RequestId m_currentRequest;

    /** The goal being parsed, as `solve` was given it, or null. Session
     *  thread only: it turns a parse error's position from the wrapped
     *  segment's into the goal's (onEngineDiagnostic()). */
    const std::string* m_pParsingGoal = nullptr;

    std::deque<std::function<void()>> m_requests;
    std::deque<Event>                 m_events;

    EventSink* m_pSink;
    Seq        m_seq;

    RequestId m_nextRequest;
    QueryId   m_nextQuery;

    std::map<QueryId, QueryState> m_queries;

    /**
     * Queries submitted to the engine and not yet finished, in submission
     * order.
     *
     * The engine drains its job list strictly FIFO from a single worker, so
     * the front of this deque is the query whose job is running -- which is
     * how program output gets attributed. That inference is exactly as
     * sound as the single-FIFO-worker guarantee it rests on, which is why
     * the QueryId lives on the event header rather than being reconstructed
     * by the front end: when a query becomes a process, this deque is
     * replaced and nothing above the boundary changes.
     */
    std::deque<QueryId> m_running;

    /** Requests executed but whose engine work may still be outstanding. */
    std::uint64_t m_pendingJobs;
    bool          m_busy;   //!< the session thread is inside a request

    /**
     * True while an event is out at the sink.
     *
     * Distinct from the event queue being non-empty: the event is popped
     * before the callback runs, so "queue empty" is not "everything
     * delivered", and waitUntilQuiet() has to wait for the callback to
     * return or it hands the caller back control while still writing to it.
     */
    bool          m_delivering;

    /**
     * A `load` is waiting for the engine to finish what it was given
     * before it: no request runs until it has (see beginLoad()).
     */
    bool          m_holding;
};

} // namespace session
} // namespace unify
} // namespace vault

#endif // _VAULT_UNIFY_LOCAL_SESSION_HPP
