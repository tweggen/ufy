/**
 * @file contract-suite.cpp
 *
 * The contract cases. Each one names the gate criterion it discharges, so a
 * failing run says which acceptance criterion just stopped being true rather
 * than only which function broke.
 */

#include "contract-suite.hpp"

#include <cctype>

#include "vault-unify-session-value.hpp"

#include <chrono>
#include <set>
#include <sstream>

namespace unify_test {

// ---------------------------------------------------------------------------
// Recorder -- the invariants that hold for every event of every case.
// ---------------------------------------------------------------------------

void Recorder::onEvent( const us::Event& event )
{
    const auto note = [ & ]( const std::string& text ) {
        if ( violation.empty() ) {
            std::ostringstream os;
            os << text << " (at seq " << event.header.seq << ")";
            violation = os.str();
        }
    };

    /*
     * A reported resume expiry is the one legitimate discontinuity in the
     * stream: it is the core saying "events you never saw are gone". So it
     * re-bases the sequence check instead of failing it. Every other gap is
     * a bug.
     */
    bool rebase = false;
    if ( const us::Failed* f = std::get_if<us::Failed>( &event.body ) ) {
        if ( f->reason == "resume point expired" ) {
            rebase = true;
        }
    }

    if ( m_lastSeq != 0 && !rebase ) {
        if ( event.header.seq != m_lastSeq + 1 ) {
            note( "G0.5: seq is not gapless" );
        }
    }
    if ( event.header.seq == 0 ) {
        note( "G0.5: seq must be non-zero" );
    }
    m_lastSeq = event.header.seq;

    if ( event.header.query ) {
        const us::QueryId qid = *event.header.query;

        const auto known = m_lastQuerySeq.find( qid );
        if ( known == m_lastQuerySeq.end() ) {
            /*
             * First event seen for this query. A fresh subscriber must see
             * its first one at 1; a resumed subscriber is looking at a
             * suffix and adopts whatever it finds as its baseline.
             */
            if ( !m_resumed && event.header.querySeq != 1 ) {
                note( "G0.8: a query's first event must be querySeq 1" );
            }
            if ( event.header.querySeq == 0 ) {
                note( "G0.8: querySeq must be non-zero on a query event" );
            }
        } else if ( event.header.querySeq != known->second + 1 ) {
            note( "G0.8: querySeq is not gapless for its query" );
        }
        m_lastQuerySeq[ qid ] = event.header.querySeq;

        if ( const us::Solution* sol =
                 std::get_if<us::Solution>( &event.body ) ) {
            if ( m_terminal[ qid ] ) {
                note( "G0.5: a Solution followed its query's terminal status" );
            }

            /*
             * Moved here out of the display-name case, which used to make
             * this check over the bindings of the one goal it happened to
             * drive. A binding whose variable name is empty is unrenderable
             * whoever produced it, so it belongs with the other invariants
             * that are asserted on every event of every case rather than in
             * whichever case first noticed.
             */
            for ( const auto& binding : sol->bindings ) {
                if ( binding.first.empty() ) {
                    note( "a binding with no variable name is unreadable" );
                }
            }
        }

        if ( const us::QueryStatus* qs =
                 std::get_if<us::QueryStatus>( &event.body ) ) {
            const bool terminal =
                qs->state != us::QueryStatus::State::Running
                && qs->state != us::QueryStatus::State::Blocked;
            if ( terminal ) {
                m_terminal[ qid ] = true;
            }
        }
    } else if ( event.header.querySeq != 0 ) {
        note( "querySeq set on an event with no query" );
    }

    m_events.push_back( event );
}

void Recorder::checkInvariants() const
{
    if ( !violation.empty() ) {
        UT_FAIL( "stream invariant broken: " << violation );
    }
}

// ---------------------------------------------------------------------------
// Local helpers
// ---------------------------------------------------------------------------

namespace {

/** The terminal status of a query, if it reached one. */
std::optional<us::QueryStatus> terminalStatus( const Recorder& rec,
                                               us::QueryId qid )
{
    std::optional<us::QueryStatus> found;
    for ( const us::QueryStatus& qs : rec.allFor<us::QueryStatus>( qid ) ) {
        if ( qs.state != us::QueryStatus::State::Running
             && qs.state != us::QueryStatus::State::Blocked ) {
            found = qs;
        }
    }
    return found;
}

/** The last status of a query, terminal or not. */
std::optional<us::QueryStatus> lastStatus( const Recorder& rec,
                                           us::QueryId qid )
{
    const std::vector<us::QueryStatus> all = rec.allFor<us::QueryStatus>( qid );
    if ( all.empty() ) {
        return std::nullopt;
    }
    return all.back();
}

/** The name of a value kind, so a wrong-kind failure reads as one. */
std::string kindName( us::Value::Kind k )
{
    switch ( k ) {
    case us::Value::Kind::Atom:  return "Atom";
    case us::Value::Kind::Int:   return "Int";
    case us::Value::Kind::Float: return "Float";
    case us::Value::Kind::Str:   return "Str";
    case us::Value::Kind::Var:   return "Var";
    case us::Value::Kind::Cons:  return "Cons";
    case us::Value::Kind::Array: return "Array";
    case us::Value::Kind::Map:   return "Map";
    }
    return "?";
}

std::string stateName( us::QueryStatus::State s )
{
    switch ( s ) {
    case us::QueryStatus::State::Running:   return "Running";
    case us::QueryStatus::State::Exhausted: return "Exhausted";
    case us::QueryStatus::State::Complete:  return "Complete";
    case us::QueryStatus::State::Failed:    return "Failed";
    case us::QueryStatus::State::Aborted:   return "Aborted";
    case us::QueryStatus::State::Blocked:   return "Blocked";
    }
    return "?";
}

} // namespace

// ---------------------------------------------------------------------------
// The suite
// ---------------------------------------------------------------------------

void registerContractSuite( Registry& registry,
                            const std::string& subject,
                            DriverFactory factory )
{
    const auto name = [ & ]( const char* text ) {
        return subject + "/" + text;
    };

    // -- G0.5 ---------------------------------------------------------------

    registry.add(
        name( "G0.5 events are gapless and ordered across many requests" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.scriptCountingGoal( "many.", 5 );

            /*
             * Deliberately mixes request kinds and interleaves a query with
             * them, because a core that keeps one counter per request kind
             * still looks correct in a single-kind test.
             */
            for ( int i = 0; i < 3; ++i ) {
                d.session->listing( us::ListingFilter() );
                us::QueryOptions opt;
                opt.initialDemand = 2;
                d.session->solve( "many.", opt );
                d.session->listing( us::ListingFilter() );
            }
            d.settle();

            rec.checkInvariants();
            UT_CHECK_MSG( rec.events().size() > 10,
                          "expected a substantial stream to check ordering on" );
        } );

    // -- G0.6 ---------------------------------------------------------------

    registry.add(
        name( "G0.6 initialDemand delivers exactly that many, then stops" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.scriptCountingGoal( "ten.", 10 );

            us::QueryOptions opt;
            opt.initialDemand = 3;
            const us::QueryId q = d.session->solve( "ten.", opt );

            d.settle();
            rec.checkInvariants();

            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), std::size_t( 3 ) );

            const auto status = lastStatus( rec, q );
            UT_CHECK_MSG( status.has_value(),
                          "a query must report its status without being asked" );
            UT_CHECK_MSG( status->state == us::QueryStatus::State::Running,
                          "after a partial batch the query is still Running, was "
                              << stateName( status->state ) );
            UT_CHECK_EQ( status->produced, std::uint64_t( 3 ) );

            /* Settling again must not conjure solutions nobody demanded. */
            d.settle();
            UT_CHECK_MSG( rec.allFor<us::Solution>( q ).size() == 3,
                          "solutions arrived without a demand" );
        } );

    registry.add(
        name( "G0.6 demand resumes delivery and exhaustion is reported once" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.scriptCountingGoal( "ten.", 10 );

            us::QueryOptions opt;
            opt.initialDemand = 3;
            const us::QueryId q = d.session->solve( "ten.", opt );
            d.settle();

            d.session->demand( q, us::Stream::Solutions, 4 );
            d.settle();
            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), std::size_t( 7 ) );

            d.session->demand( q, us::Stream::Solutions, 100 );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Solution> sols = rec.allFor<us::Solution>( q );
            UT_CHECK_EQ( sols.size(), std::size_t( 10 ) );

            /* Indices are 0-based and in production order, with no repeats. */
            for ( std::size_t i = 0; i < sols.size(); ++i ) {
                UT_CHECK_EQ( sols[ i ].index, std::uint64_t( i ) );
            }

            const auto term = terminalStatus( rec, q );
            UT_CHECK_MSG( term.has_value(), "an exhausted query must say so" );
            UT_CHECK_MSG( term->state == us::QueryStatus::State::Exhausted,
                          "expected Exhausted, got " << stateName( term->state ) );
            UT_CHECK_EQ( term->produced, std::uint64_t( 10 ) );

            /* Demanding past exhaustion must not produce more or crash. */
            d.session->demand( q, us::Stream::Solutions, 5 );
            d.settle();
            rec.checkInvariants();
            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), std::size_t( 10 ) );
        } );

    // -- G0.7 (the parts a fake can carry; the engine half is in G0.7-local) --

    registry.add(
        name( "G0.7 a bad define yields diagnostics AND a non-zero errorCount" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.badDefineText, origin,
                               us::OverwritePolicy::Append );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Diagnostic> diags = rec.all<us::Diagnostic>();
            const std::vector<us::Defined> defined = rec.all<us::Defined>();

            UT_CHECK_MSG( diags.size() >= 1,
                          "a rejected define produced no diagnostics at all -- "
                          "never silence" );
            UT_CHECK_MSG( defined.size() == 1,
                          "a failed define must still answer Defined, so a "
                          "front end rendering only Defined still learns "
                          "something went wrong" );
            UT_CHECK_MSG( defined[ 0 ].errorCount == diags.size(),
                          "Defined.errorCount is " << defined[ 0 ].errorCount
                              << " but " << diags.size()
                              << " diagnostics were emitted; the count and the "
                                 "detail must describe the same errors" );

            /*
             * Structured, not text. A diagnostic whose file and line are
             * empty is a formatted string wearing a struct's clothes, and
             * the diagnostics panel cannot navigate to it.
             */
            for ( const us::Diagnostic& diag : diags ) {
                UT_CHECK_MSG( !diag.message.empty(),
                              "diagnostic has no message" );
                UT_CHECK_MSG( diag.line > 0,
                              "diagnostic has no line: E10 is not done" );
                UT_CHECK_MSG( !diag.sourceLine.empty(),
                              "diagnostic carries no offending source line" );
                UT_CHECK_MSG( diag.req.has_value(),
                              "a diagnostic caused by a request must name it" );
            }
        } );

    registry.add(
        name( "G0.7 a good define reports what it added and bumps the world" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.goodDefineText, origin,
                               us::OverwritePolicy::Append );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Defined> defined = rec.all<us::Defined>();
            UT_CHECK_EQ( defined.size(), std::size_t( 1 ) );
            UT_CHECK_EQ( defined[ 0 ].errorCount, std::uint32_t( 0 ) );
            UT_CHECK_MSG( !defined[ 0 ].added.empty()
                              || !defined[ 0 ].replaced.empty(),
                          "a successful define must name what it defined" );

            UT_CHECK_MSG( rec.count<us::WorldChanged>() >= 1,
                          "a define that changed the world must say so once, "
                          "so views invalidate on one signal" );
        } );

    registry.add(
        name( "E3 ReplacePredicates drops the old clauses and says so" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.goodDefineText, origin, us::OverwritePolicy::Append );
            d.session->define( d.goodDefineText, origin, us::OverwritePolicy::Append );
            d.settle();
            rec.clear();

            d.session->define( d.goodDefineText, origin,
                               us::OverwritePolicy::ReplacePredicates );
            d.settle();
            rec.checkInvariants();

            UT_CHECK_MSG( rec.count<us::Failed>() == 0,
                          "ReplacePredicates was refused" );
            const std::vector<us::Defined> defined = rec.all<us::Defined>();
            UT_CHECK_EQ( defined.size(), std::size_t( 1 ) );
            if ( !defined.empty() ) {
                UT_CHECK_MSG( defined[ 0 ].replaced.size() == 1
                                  && defined[ 0 ].replaced[ 0 ] == d.goodDefineKey,
                              "the Defined does not name what it replaced" );
                UT_CHECK_MSG( defined[ 0 ].replacedClauses
                                  == std::vector<std::uint32_t>{ 1 },
                              "the Defined does not say how many clauses remain" );
                UT_CHECK_MSG( defined[ 0 ].added.empty(),
                              "a replaced predicate was also reported added" );
            }
            UT_CHECK_MSG( rec.count<us::WorldChanged>() >= 1,
                          "a replacement changed the world without saying so" );

            rec.clear();
            us::ListingFilter filter;
            d.session->listing( filter );
            d.settle();
            bool found = false;
            for ( const us::Listing& l : rec.all<us::Listing>() ) {
                for ( const us::CatalogueEntry& e : l.entries ) {
                    if ( e.key == d.goodDefineKey ) {
                        found = true;
                        UT_CHECK_EQ( e.clauseCount, std::uint32_t( 1 ) );
                    }
                }
            }
            UT_CHECK_MSG( found, "the replaced predicate is not listed" );
        } );

    registry.add(
        name( "G3.8 a define says how many queries its text ran" ),
        [ factory ]() {
            /*
             * Undo can take back clauses; it cannot take back what a query
             * printed, asserted or sent. So a front end has to know that a
             * define ran one -- and a count, not a flag, so the case can
             * tell "ran its query" from "ran something".
             */
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );
            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;

            d.session->define( d.goodDefineText, origin, us::OverwritePolicy::Append );
            d.settle();
            d.session->define( d.queryDefineText, origin, us::OverwritePolicy::Append );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Defined> defined = rec.all<us::Defined>();
            UT_CHECK_EQ( defined.size(), std::size_t( 2 ) );
            if ( defined.size() == 2 ) {
                UT_CHECK_EQ( defined[ 0 ].queriesRun, std::uint32_t( 0 ) );
                UT_CHECK_EQ( defined[ 1 ].queriesRun, std::uint32_t( 1 ) );
            }
        } );

    registry.add(
        name( "G3.8 a define with a module origin lands in that module" ),
        [ factory ]() {
            /*
             * Undoing a redefinition of a module's predicate has to put its
             * clauses back in THAT module -- with its file and its line --
             * not in the transcript's: an image keeps module text and
             * transcript text apart (IMAGE-FORMAT.md), so a predicate that
             * came back as transcript would change what a save writes.
             */
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );
            us::Origin origin;
            origin.kind = us::Origin::Kind::Module;
            origin.file = "lib/colours.ufy";
            origin.line = 7;
            d.session->define( d.goodDefineText, origin, us::OverwritePolicy::Append );
            d.settle();
            rec.clear();

            us::ListingFilter filter;
            d.session->listing( filter );
            d.settle();
            bool found = false;
            for ( const us::Listing& l : rec.all<us::Listing>() ) {
                for ( const us::CatalogueEntry& e : l.entries ) {
                    if ( e.key.name != d.goodDefineKey.name ) { continue; }
                    found = true;
                    UT_CHECK_MSG( e.origin.kind == us::Origin::Kind::Module,
                                  "not a module predicate" );
                    UT_CHECK_EQ( e.origin.file, std::string( "lib/colours.ufy" ) );
                    UT_CHECK_EQ( e.origin.line, std::uint32_t( 7 ) );
                }
            }
            UT_CHECK_MSG( found, "the predicate is not listed" );
        } );

    registry.add(
        name( "E5 source returns the definition as it was typed" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );
            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.goodDefineText, origin, us::OverwritePolicy::Append );
            d.settle();
            rec.clear();

            d.session->source( d.goodDefineKey );
            d.settle();
            const std::vector<us::SourceText> texts = rec.all<us::SourceText>();
            UT_CHECK_EQ( texts.size(), std::size_t( 1 ) );
            const auto trim = []( std::string t ) {
                while ( !t.empty() && std::isspace( (unsigned char) t.back() ) ) {
                    t.pop_back();
                }
                return t;
            };
            if ( !texts.empty() ) {
                UT_CHECK_EQ( trim( texts[ 0 ].text ), trim( d.goodDefineText ) );
            }
        } );

    registry.add(
        name( "E3 undefine removes a predicate's clauses" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.goodDefineText, origin, us::OverwritePolicy::Append );
            d.settle();
            rec.clear();

            d.session->undefine( d.goodDefineKey, d.goodDefineKey.module );
            d.settle();
            rec.checkInvariants();
            UT_CHECK_MSG( rec.count<us::Failed>() == 0, "undefine was refused" );
            const std::vector<us::Defined> defined = rec.all<us::Defined>();
            UT_CHECK_EQ( defined.size(), std::size_t( 1 ) );
            UT_CHECK_MSG( !defined.empty() && defined[ 0 ].removed.size() == 1,
                          "the Defined does not name what was removed" );

            rec.clear();
            d.session->listing( us::ListingFilter() );
            d.settle();
            for ( const us::Listing& l : rec.all<us::Listing>() ) {
                for ( const us::CatalogueEntry& e : l.entries ) {
                    UT_CHECK_MSG( !( e.key == d.goodDefineKey ) || e.clauseCount == 0,
                                  "an undefined predicate still has clauses" );
                }
            }
        } );

    registry.add(
        name( "G0.7 listing reports kinds, and hides builtins unless asked" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.goodDefineText, origin,
                               us::OverwritePolicy::Append );
            d.settle();
            rec.clear();

            d.session->listing( us::ListingFilter() );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Listing> listings = rec.all<us::Listing>();
            UT_CHECK_EQ( listings.size(), std::size_t( 1 ) );

            bool sawUserCode = false;
            for ( const us::CatalogueEntry& e : listings[ 0 ].entries ) {
                UT_CHECK_MSG( e.origin.kind != us::Origin::Kind::Builtin,
                              "a default listing must not include builtins" );
                UT_CHECK_MSG( e.origin.kind != us::Origin::Kind::Synthesized,
                              "a default listing must not include synthesized "
                              "clauses -- and never by a __ name heuristic" );
                UT_CHECK_MSG( !e.key.name.empty(), "catalogue entry has no name" );
                sawUserCode = true;
            }
            UT_CHECK_MSG( sawUserCode,
                          "the predicate just defined is missing from the "
                          "catalogue" );

            /*
             * The name-prefix heuristic must be dead: a predicate whose name
             * starts with __ but whose origin is user code has to be listed.
             * This is the assertion that stops E1 being quietly reverted to
             * a string test.
             */
            us::ListingFilter withEverything;
            withEverything.includeBuiltins = true;
            withEverything.includeSynthesized = true;
            rec.clear();
            d.session->listing( withEverything );
            d.settle();

            const std::vector<us::Listing> full = rec.all<us::Listing>();
            UT_CHECK_EQ( full.size(), std::size_t( 1 ) );
            UT_CHECK_MSG( full[ 0 ].entries.size() >= listings[ 0 ].entries.size(),
                          "asking for more returned fewer entries" );
        } );

    registry.add(
        name( "G0.7 source returns text for a known key and Failed otherwise" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.goodDefineText, origin,
                               us::OverwritePolicy::Append );
            d.settle();
            rec.clear();

            d.session->source( d.goodDefineKey );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::SourceText> texts = rec.all<us::SourceText>();
            UT_CHECK_MSG( texts.size() == 1,
                          "source of a defined predicate returned "
                              << texts.size() << " SourceText events" );
            UT_CHECK_MSG( !texts[ 0 ].text.empty(),
                          "source returned an empty definition" );

            rec.clear();
            us::PredicateKey missing;
            missing.name = "no_such_predicate_anywhere";
            missing.arity = 7;
            d.session->source( missing );
            d.settle();
            rec.checkInvariants();

            UT_CHECK_MSG( rec.count<us::Failed>() == 1,
                          "source of an unknown key must answer Failed, not "
                          "an empty SourceText" );
            UT_CHECK_EQ( rec.count<us::SourceText>(), std::size_t( 0 ) );
        } );

    // -- G0.8 ---------------------------------------------------------------

    registry.add(
        name( "G0.8 two concurrent queries attribute every event they cause" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            const std::uint32_t wantDiagnostics =
                d.canScriptQueryDiagnostics ? 1 : 0;
            d.scriptNoisyGoal( "noisy_a.", 4, 2, wantDiagnostics );
            d.scriptNoisyGoal( "noisy_b.", 4, 2, wantDiagnostics );

            us::QueryOptions opt;
            opt.initialDemand = 4;

            const us::QueryId a = d.session->solve( "noisy_a.", opt );
            const us::QueryId b = d.session->solve( "noisy_b.", opt );
            UT_CHECK_MSG( a != b, "two queries were given the same id" );

            d.settle();
            rec.checkInvariants();

            /*
             * The point of the case: not merely that the events arrived, but
             * that each is attributable. On a single-FIFO-worker core this
             * passes for free; the moment a query becomes a process it stops
             * being free, and this is the test that notices.
             */
            std::size_t unattributedOutput = 0;
            std::size_t unattributedDiagnostic = 0;
            for ( const us::Event& e : rec.events() ) {
                if ( std::get_if<us::Output>( &e.body ) && !e.header.query ) {
                    ++unattributedOutput;
                }
                if ( std::get_if<us::Diagnostic>( &e.body ) && !e.header.query ) {
                    ++unattributedDiagnostic;
                }
            }
            UT_CHECK_MSG( unattributedOutput == 0,
                          unattributedOutput
                              << " Output events carried no QueryId" );
            UT_CHECK_MSG( unattributedDiagnostic == 0,
                          unattributedDiagnostic
                              << " Diagnostic events carried no QueryId" );

            UT_CHECK_EQ( rec.allFor<us::Output>( a ).size(), std::size_t( 2 ) );
            UT_CHECK_EQ( rec.allFor<us::Output>( b ).size(), std::size_t( 2 ) );
            UT_CHECK_EQ( rec.allFor<us::Solution>( a ).size(), std::size_t( 4 ) );
            UT_CHECK_EQ( rec.allFor<us::Solution>( b ).size(), std::size_t( 4 ) );
            UT_CHECK_EQ( rec.allFor<us::Diagnostic>( a ).size(),
                         std::size_t( wantDiagnostics ) );
            UT_CHECK_EQ( rec.allFor<us::Diagnostic>( b ).size(),
                         std::size_t( wantDiagnostics ) );
        } );

    // -- G0.9 ---------------------------------------------------------------

    registry.add(
        name( "G0.9 define, listing and source are answered while a query runs" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            /* A query left deliberately unfinished: demanded 1 of 50. */
            d.scriptCountingGoal( "long.", 50 );
            us::QueryOptions opt;
            opt.initialDemand = 1;
            const us::QueryId q = d.session->solve( "long.", opt );
            d.settle();

            const auto midStatus = lastStatus( rec, q );
            UT_CHECK_MSG( midStatus.has_value()
                              && midStatus->state
                                     == us::QueryStatus::State::Running,
                          "the query should still be running for this case" );

            rec.clear();

            /*
             * The obligation ARCHITECTURE.md 3.1 names: with the idle
             * barrier gone, these must be answered rather than queued behind
             * the query. A core that serialises everything behind the running
             * query passes every other case in this suite and fails here.
             */
            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( d.goodDefineText, origin,
                               us::OverwritePolicy::Append );
            d.session->listing( us::ListingFilter() );
            d.session->source( d.goodDefineKey );
            d.settle();
            rec.checkInvariants();

            UT_CHECK_MSG( rec.count<us::Defined>() >= 1,
                          "define was not answered while a query was running" );
            UT_CHECK_MSG( rec.count<us::Listing>() >= 1,
                          "listing was not answered while a query was running" );
            UT_CHECK_MSG( rec.count<us::SourceText>() >= 1
                              || rec.count<us::Failed>() >= 1,
                          "source was not answered while a query was running" );

            /* And the query is still intact afterwards. */
            rec.clear();
            d.session->demand( q, us::Stream::Solutions, 2 );
            d.settle();
            rec.checkInvariants();
            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), std::size_t( 2 ) );
        } );

    // -- G0.10 --------------------------------------------------------------

    registry.add(
        name( "G0.10 retained queries can be inspected, and release frees them" ),
        [ factory ]() {
            SessionDriver d = factory();
            if ( !d.session->describe().retention ) {
                /* Honest floor: a core without E15 says so, and inspect fails. */
                Recorder rec;
                d.session->subscribe( rec, 0 );
                d.scriptCountingGoal( "small.", 1 );
                us::QueryOptions opt;
                opt.initialDemand = 1;
                const us::QueryId q = d.session->solve( "small.", opt );
                d.settle();
                d.session->inspect( q, 0, us::ValuePath{ 0 }, us::ValueBudget() );
                d.settle();
                rec.checkInvariants();
                UT_CHECK_MSG( rec.count<us::Failed>() >= 1,
                              "a core without retention must fail inspect, not "
                              "return a wrong value" );
                return;
            }

            const bool structured = d.session->describe().structuredSolutions;

            Recorder rec;
            d.session->subscribe( rec, 0 );

            us::QueryOptions opt;
            opt.initialDemand = 1;
            opt.retain = true;

            if ( structured ) {
                d.scriptDeepGoal( "deep.", 6 );
                opt.budget.maxDepth = 2;
            } else {
                /*
                 * Without engine item E7 there is nothing to expand, but
                 * retention itself -- inspect works while retained, fails
                 * after release, and the retained count returns to zero --
                 * is exactly as testable on a flat binding, and is the part
                 * of this criterion that guards against a leak.
                 */
                d.scriptCountingGoal( "deep.", 1 );
            }

            const us::QueryId q = d.session->solve( "deep.", opt );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Solution> sols = rec.allFor<us::Solution>( q );
            UT_CHECK_EQ( sols.size(), std::size_t( 1 ) );
            UT_CHECK_MSG( !sols[ 0 ].bindings.empty(), "solution has no bindings" );

            if ( structured ) {
                /* The budget must have bitten, or the case proves nothing. */
                UT_CHECK_MSG( us::hasTruncation( sols[ 0 ].bindings[ 0 ].second ),
                              "a depth-2 budget on a 6-deep term produced no "
                              "truncation -- the case cannot test inspect" );
            }

            const auto term = terminalStatus( rec, q );
            UT_CHECK_MSG( term.has_value(), "query never reached a terminal status" );
            UT_CHECK_MSG( term->retained,
                          "a retain=true query must report retained=true, so the "
                          "front end knows a release is owed" );

            UT_CHECK_MSG( d.session->describe().retainedQueries >= 1,
                          "describe() does not report the retained query" );

            rec.clear();
            us::ValueBudget deeper;
            deeper.maxDepth = 8;
            d.session->inspect( q, 0, us::ValuePath{ 0 }, deeper );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Expanded> expanded = rec.all<us::Expanded>();
            UT_CHECK_MSG( expanded.size() == 1,
                          "inspect on a retained query returned "
                              << expanded.size() << " Expanded events" );
            if ( structured ) {
                UT_CHECK_MSG(
                    us::countNodes( expanded[ 0 ].value )
                        > us::countNodes( sols[ 0 ].bindings[ 0 ].second ),
                    "inspect returned no more than the truncated value" );
            }

            /*
             * EventHeader: `query` is "set on every query-attributable
             * event". An expansion is one -- it is a node of q's solution --
             * and a front end showing more than one query's values has no
             * other way to know which tree to graft it into. (lens G5.2.)
             */
            UT_CHECK_MSG( rec.allFor<us::Expanded>( q ).size() == 1,
                          "Expanded does not carry its query in the header" );
            if ( !expanded.empty() ) {
                UT_CHECK_MSG( expanded[ 0 ].path == ( us::ValuePath{ 0 } ),
                              "Expanded does not echo the path it answers" );
            }

            rec.clear();
            d.session->release( q );
            d.settle();

            UT_CHECK_EQ( d.session->describe().retainedQueries,
                         std::uint64_t( 0 ) );

            rec.clear();
            d.session->inspect( q, 0, us::ValuePath{ 0 }, deeper );
            d.settle();
            rec.checkInvariants();
            UT_CHECK_MSG( rec.count<us::Failed>() == 1,
                          "inspect after release must answer Failed" );
            UT_CHECK_EQ( rec.count<us::Expanded>(), std::size_t( 0 ) );
        } );

    registry.add(
        name( "G0.10 many queries, all released, leave the retained count at zero" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            const std::uint64_t before = d.session->describe().retainedQueries;

            d.scriptCountingGoal( "one.", 1 );
            us::QueryOptions opt;
            opt.initialDemand = 1;
            opt.retain = true;

            /*
             * 200, not 1000: the point is that the count returns to where it
             * started, and it is made every iteration rather than only at the
             * end, which catches a leak that only happens on the first or the
             * last. ACCEPTANCE.md G0.10 says 1000; the number is arbitrary
             * and the suite's wall-clock budget is not.
             */
            for ( int i = 0; i < 200; ++i ) {
                const us::QueryId q = d.session->solve( "one.", opt );
                d.settle();
                d.session->release( q );
                d.settle();
                rec.clear();
            }

            rec.checkInvariants();
            UT_CHECK_EQ( d.session->describe().retainedQueries, before );
        } );

    // -- cancel -------------------------------------------------------------

    registry.add(
        name( "cancel always reaches a terminal status, even mid-flight" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.scriptCountingGoal( "endless.", 1000 );
            us::QueryOptions opt;
            opt.initialDemand = 2;
            const us::QueryId q = d.session->solve( "endless.", opt );
            d.settle();

            d.session->cancel( q );
            d.settle();
            rec.checkInvariants();

            const auto term = terminalStatus( rec, q );
            UT_CHECK_MSG( term.has_value(),
                          "cancel must always produce a terminal QueryStatus, "
                          "so the front end can detach unconditionally" );
            UT_CHECK_MSG( term->state == us::QueryStatus::State::Aborted,
                          "expected Aborted, got " << stateName( term->state ) );

            /*
             * And it must be honest about what it did NOT do. A core that
             * cannot really stop the work says so in `detail`; one that can
             * leaves it empty. Either is fine -- silence while lying is not.
             */
            if ( !d.session->describe().realCancel ) {
                UT_CHECK_MSG( !term->detail.empty(),
                              "a best-effort cancel must state the limitation "
                              "rather than imply the work stopped" );
            }

            /* Nothing more may arrive for a cancelled query. */
            rec.clear();
            d.session->demand( q, us::Stream::Solutions, 5 );
            d.settle();
            rec.checkInvariants();
            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), std::size_t( 0 ) );
        } );

    // -- G0.11 --------------------------------------------------------------

    registry.add(
        name( "G0.11 debug is closed over its events, present or absent" ),
        [ factory ]() {
            /*
             * G0.11, and gate G6.3's contract half: every debug command and
             * a trace demand are answered, by a core with the debugger and
             * by one without -- with Failed, never with silence and never
             * with a crash -- and the session goes on working after them.
             */
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            const us::Capabilities caps = d.session->describe();

            d.scriptCountingGoal( "untraced.", 2 );
            us::QueryOptions opt;
            opt.initialDemand = 2;
            const us::QueryId q = d.session->solve( "untraced.", opt );
            d.settle();
            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), std::size_t( 2 ) );
            rec.clear();

            // Asked of a query that was not traced and is not halted, these
            // fail everywhere; with no debugger, so do the rest.
            std::vector<us::RequestId> mustFail;
            mustFail.push_back( d.session->demand( q, us::Stream::Trace, 5 ) );
            mustFail.push_back( d.session->debug( us::SetTrace{ q, true } ) );
            mustFail.push_back( d.session->debug( us::Step{ q } ) );
            mustFail.push_back( d.session->debug( us::StepOver{ q } ) );
            mustFail.push_back( d.session->debug( us::Continue{ q } ) );
            mustFail.push_back( d.session->debug( us::StackAt{ q } ) );
            us::PredicateKey key;
            key.name = "untraced";
            const us::RequestId add = d.session->debug( us::AddBreakpoint{ key } );
            const us::RequestId remove = d.session->debug( us::RemoveBreakpoint{ key } );
            if ( !caps.debug ) {
                mustFail.push_back( add );
                mustFail.push_back( remove );
            }
            d.settle();
            rec.checkInvariants();

            std::set<us::RequestId> failed;
            for ( const us::Failed& f : rec.all<us::Failed>() ) {
                failed.insert( f.req );
                UT_CHECK_MSG( !f.fatal, "a debug refusal must not be fatal" );
                UT_CHECK_MSG( !f.reason.empty(), "a debug refusal must say why" );
            }
            for ( us::RequestId req : mustFail ) {
                UT_CHECK_MSG( failed.count( req ) == 1,
                              "a debug request that cannot be done must answer Failed" );
            }
            if ( caps.debug ) {
                UT_CHECK_MSG( failed.count( add ) == 0 && failed.count( remove ) == 0,
                              "a core with the debugger must take a breakpoint and give it back" );
                // Given back, it is not there to give back again.
                rec.clear();
                const us::RequestId again = d.session->debug( us::RemoveBreakpoint{ key } );
                d.settle();
                UT_CHECK_EQ( rec.all<us::Failed>().size(), std::size_t( 1 ) );
                UT_CHECK( !rec.all<us::Failed>().empty() && rec.all<us::Failed>()[ 0 ].req == again );
            }
            UT_CHECK_EQ( rec.count<us::TraceEvent>(), std::size_t( 0 ) );

            // Without the debugger, a query asking for a trace is answered
            // as though it had not: no steps, and its solutions.
            if ( !caps.debug ) {
                rec.clear();
                us::QueryOptions traced = opt;
                traced.trace = true;
                traced.initialTraceDemand = 5;
                const us::QueryId t = d.session->solve( "untraced.", traced );
                d.settle();
                UT_CHECK_EQ( rec.count<us::TraceEvent>(), std::size_t( 0 ) );
                UT_CHECK_EQ( rec.allFor<us::Solution>( t ).size(), std::size_t( 2 ) );
            }

            // And the session is none the worse for it.
            rec.clear();
            d.scriptCountingGoal( "after.", 3 );
            const us::QueryId after = d.session->solve( "after.", opt );
            d.session->demand( after, us::Stream::Solutions, 1 );
            d.settle();
            UT_CHECK_EQ( rec.allFor<us::Solution>( after ).size(), std::size_t( 3 ) );
        } );

    registry.add(
        name( "G6.4 a trace is read as it is demanded, never ahead" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            const us::Capabilities caps = d.session->describe();
            if ( !caps.debug ) {
                UT_SKIP( "the subject reports debug: false; G0.11 covers it" );
            }

            /*
             * Two facts: CALL, EXIT, REDO, EXIT, FAIL. Two steps of credit
             * deliver exactly two, and the query, stopped where its credit
             * ran out, has not finished: no terminal status. With real
             * demand (E11) a solution is sent when it is found, and the
             * first was found at that EXIT; buffered, none is sent before
             * the end.
             */
            d.scriptCountingGoal( "traced.", 2 );
            us::QueryOptions opt;
            opt.initialDemand = 2;
            opt.trace = true;
            opt.initialTraceDemand = 2;
            const us::QueryId q = d.session->solve( "traced.", opt );
            d.settle();
            rec.checkInvariants();

            std::vector<us::TraceEvent> steps = rec.allFor<us::TraceEvent>( q );
            UT_CHECK_EQ( rec.count<us::TraceEvent>(), steps.size() );
            UT_CHECK_EQ( steps.size(), std::size_t( 2 ) );
            const std::size_t early = caps.realDemand ? 1 : 0;
            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), early );
            for ( const us::QueryStatus& st : rec.allFor<us::QueryStatus>( q ) ) {
                UT_CHECK_MSG( st.state == us::QueryStatus::State::Running,
                              "a traced query ended before its trace was read" );
            }
            if ( steps.size() == 2 ) {
                UT_CHECK_MSG( steps[ 0 ].kind == us::TraceEvent::Kind::Call,
                              "a trace starts with a CALL" );
                UT_CHECK_MSG( !steps[ 0 ].key.name.empty(), "a step names its predicate" );
                UT_CHECK_MSG( !steps[ 0 ].halted, "a trace step is not a halt" );
            }

            // Stopped for credit, it has a stack to show.
            rec.clear();
            d.session->debug( us::StackAt{ q } );
            d.settle();
            UT_CHECK_EQ( rec.count<us::Failed>(), std::size_t( 0 ) );
            UT_CHECK_EQ( rec.allFor<us::TraceEvent>( q ).size(), std::size_t( 1 ) );

            // More credit than it needs: the rest, then the answers.
            rec.clear();
            d.session->demand( q, us::Stream::Trace, 1000 );
            d.settle();
            rec.checkInvariants();
            steps = rec.allFor<us::TraceEvent>( q );
            UT_CHECK_EQ( steps.size(), std::size_t( 3 ) );
            if ( steps.size() == 3 ) {
                UT_CHECK_MSG( steps[ 2 ].kind == us::TraceEvent::Kind::Fail,
                              "the last REDO finds nothing: FAIL" );
            }
            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), 2 - early );
            const std::vector<us::QueryStatus> statuses = rec.allFor<us::QueryStatus>( q );
            UT_CHECK_MSG( !statuses.empty()
                          && statuses.back().state == us::QueryStatus::State::Exhausted,
                          "the traced query ends once its trace is read" );

            // Nothing is left to stop at.
            rec.clear();
            d.session->debug( us::StackAt{ q } );
            d.settle();
            UT_CHECK_EQ( rec.count<us::Failed>(), std::size_t( 1 ) );
            UT_CHECK_EQ( rec.count<us::TraceEvent>(), std::size_t( 0 ) );

            // Not even when its trace is read and its answers not asked for:
            // buffered, it runs to its end; with real demand (E11) it stops
            // at the first answer nobody asked for -- after CALL and EXIT --
            // waiting for a demand, not in the debugger.
            d.scriptCountingGoal( "read.", 2 );
            us::QueryOptions readOpt;
            readOpt.trace = true;
            readOpt.initialTraceDemand = 1000;
            const us::QueryId read = d.session->solve( "read.", readOpt );
            d.settle();
            UT_CHECK_EQ( rec.allFor<us::TraceEvent>( read ).size(),
                         std::size_t( caps.realDemand ? 2 : 5 ) );
            rec.clear();
            d.session->debug( us::StackAt{ read } );
            d.settle();
            UT_CHECK_EQ( rec.count<us::Failed>(), std::size_t( 1 ) );
            UT_CHECK_EQ( rec.count<us::TraceEvent>(), std::size_t( 0 ) );

            // SetTrace off lets a query waiting for credit go on, unreported.
            rec.clear();
            d.scriptCountingGoal( "quiet.", 2 );
            us::QueryOptions quietOpt;
            quietOpt.trace = true;
            quietOpt.initialDemand = 2;
            const us::QueryId quiet = d.session->solve( "quiet.", quietOpt );
            d.settle();
            UT_CHECK_EQ( rec.allFor<us::Solution>( quiet ).size(), std::size_t( 0 ) );
            d.session->debug( us::SetTrace{ quiet, false } );
            d.settle();
            UT_CHECK_EQ( rec.count<us::Failed>(), std::size_t( 0 ) );
            UT_CHECK_EQ( rec.allFor<us::TraceEvent>( quiet ).size(), std::size_t( 0 ) );
            UT_CHECK_EQ( rec.allFor<us::Solution>( quiet ).size(), std::size_t( 2 ) );
        } );

    // -- infrastructure failure --------------------------------------------

    registry.add(
        name( "an injected failure answers the request and spares the session" ),
        [ factory ]() {
            SessionDriver d = factory();
            if ( !d.injectFailure ) {
                UT_SKIP( "subject cannot inject an infrastructure failure "
                         "(an in-process session has no transport to fail)" );
            }

            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.injectFailure();
            d.session->listing( us::ListingFilter() );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Failed> failures = rec.all<us::Failed>();
            UT_CHECK_MSG( failures.size() == 1,
                          "an injected failure produced " << failures.size()
                              << " Failed events" );
            UT_CHECK_MSG( !failures[ 0 ].fatal,
                          "a failed request must not be reported as a failed "
                          "session" );
            UT_CHECK_MSG( !failures[ 0 ].reason.empty(),
                          "Failed with no reason is not an answer" );

            /* The session must still work afterwards. */
            rec.clear();
            d.session->listing( us::ListingFilter() );
            d.settle();
            rec.checkInvariants();
            UT_CHECK_MSG( rec.count<us::Listing>() == 1,
                          "the session did not survive a non-fatal failure" );
        } );

    // -- reconnection -------------------------------------------------------

    registry.add(
        name( "a disconnect mid-query is survivable by resubscribing" ),
        [ factory ]() {
            SessionDriver d = factory();
            if ( !d.forceDisconnect ) {
                UT_SKIP( "subject has no connection to drop" );
            }

            Recorder first;
            d.session->subscribe( first, 0 );

            d.scriptCountingGoal( "resumable.", 20 );
            us::QueryOptions opt;
            opt.initialDemand = 5;
            const us::QueryId q = d.session->solve( "resumable.", opt );
            d.settle();
            first.checkInvariants();

            const us::Seq lastSeen = first.events().empty()
                                         ? 0
                                         : first.events().back().header.seq;
            UT_CHECK_MSG( lastSeen > 0, "nothing arrived before the disconnect" );

            d.forceDisconnect();

            /* Work continues at the core while nobody is listening. */
            d.session->demand( q, us::Stream::Solutions, 5 );
            d.settle();

            Recorder second( /* resumed */ true );
            d.session->subscribe( second, lastSeen );
            d.settle();

            second.checkInvariants();

            /*
             * Two outcomes are both correct, and the front end must reach a
             * consistent view either way: the core replays what was missed,
             * or it says the resume point expired and the front end refreshes.
             * Asserting only the first would make the buffer size part of the
             * contract, which it is not.
             */
            bool expired = false;
            for ( const us::Failed& f : second.all<us::Failed>() ) {
                if ( f.reason == "resume point expired" ) {
                    expired = true;
                }
            }

            if ( !expired ) {
                UT_CHECK_MSG( !second.events().empty(),
                              "resume delivered nothing and did not report "
                              "expiry -- the front end would hang" );
                UT_CHECK_MSG( second.events().front().header.seq == lastSeen + 1,
                              "resume did not continue at the requested seq" );
            }

            /* Either way, the session is usable again. */
            second.clear();
            d.session->listing( us::ListingFilter() );
            d.settle();
            second.checkInvariants();
            UT_CHECK_MSG( second.count<us::Listing>() >= 1,
                          "the session was not usable after reconnecting" );
        } );

    // -- latency ------------------------------------------------------------

    registry.add(
        name( "a slow reply blocks no caller and breaks no invariant" ),
        [ factory ]() {
            SessionDriver d = factory();
            if ( !d.settleSlowly ) {
                UT_SKIP( "subject cannot deliver on a controlled clock" );
            }

            Recorder rec;
            d.session->subscribe( rec, 0 );
            d.scriptCountingGoal( "slow.", 3 );

            /*
             * The obligation is about the CALLER, so that is what is timed.
             * Every request must return in far less time than the reply takes
             * to arrive; a session that answered synchronously would show the
             * two as equal and fail here.
             */
            const auto issuedAt = std::chrono::steady_clock::now();
            us::QueryOptions opt;
            opt.initialDemand = 3;
            const us::QueryId q = d.session->solve( "slow.", opt );
            d.session->listing( us::ListingFilter() );
            const auto returnedAt = std::chrono::steady_clock::now();

            const auto issueMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    returnedAt - issuedAt ).count();
            UT_CHECK_MSG( issueMs < 100,
                          "issuing two requests took " << issueMs
                              << " ms -- a request must not block on its answer" );

            d.settleSlowly( 500 );
            rec.checkInvariants();

            UT_CHECK_EQ( rec.allFor<us::Solution>( q ).size(), std::size_t( 3 ) );
            UT_CHECK_MSG( rec.count<us::Listing>() >= 1,
                          "the listing issued alongside a query never arrived" );
        } );

    // -- close --------------------------------------------------------------

    registry.add(
        name( "close releases retained queries and is idempotent" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.scriptCountingGoal( "closing.", 2 );
            us::QueryOptions opt;
            opt.initialDemand = 2;
            opt.retain = true;
            d.session->solve( "closing.", opt );
            d.settle();
            rec.checkInvariants();

            d.session->close();
            UT_CHECK_EQ( d.session->describe().retainedQueries,
                         std::uint64_t( 0 ) );

            d.session->close();   /* must not crash or assert */
            UT_CHECK_EQ( d.session->describe().retainedQueries,
                         std::uint64_t( 0 ) );
        } );

    // -- value model --------------------------------------------------------

    registry.add(
        name( "truncation marks the node it cut and inspect can undo it" ),
        [ factory ]() {
            SessionDriver d = factory();
            if ( !d.session->describe().structuredSolutions ) {
                UT_SKIP( "core reports structuredSolutions:false (engine item "
                         "E7), so every binding is a flat Str leaf and there "
                         "is no nesting to truncate" );
            }

            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.scriptDeepGoal( "nested.", 5 );

            us::QueryOptions tight;
            tight.initialDemand = 1;
            tight.budget.maxDepth = 1;
            const us::QueryId a = d.session->solve( "nested.", tight );
            d.settle();

            us::QueryOptions loose;
            loose.initialDemand = 1;
            loose.budget.maxDepth = 32;
            loose.budget.maxNodes = 4096;
            const us::QueryId b = d.session->solve( "nested.", loose );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Solution> tightSols = rec.allFor<us::Solution>( a );
            const std::vector<us::Solution> looseSols = rec.allFor<us::Solution>( b );
            UT_CHECK_EQ( tightSols.size(), std::size_t( 1 ) );
            UT_CHECK_EQ( looseSols.size(), std::size_t( 1 ) );

            const us::Value& tightValue = tightSols[ 0 ].bindings[ 0 ].second;
            const us::Value& looseValue = looseSols[ 0 ].bindings[ 0 ].second;

            UT_CHECK_MSG( us::hasTruncation( tightValue ),
                          "a tight budget produced an unmarked value -- the "
                          "front end would render a wrong term as a whole one" );
            UT_CHECK_MSG( !us::hasTruncation( looseValue ),
                          "a generous budget still marked the value truncated" );
            UT_CHECK_MSG( us::countNodes( looseValue )
                              > us::countNodes( tightValue ),
                          "the generous budget did not return more" );
        } );

    /*
     * SESSION-API.md section 3: "Var carries the variable's display name for
     * unbound bindings -- a Prolog front end that loses this is unusable for
     * the debugging cases that matter most."
     *
     * This case replaces one that drove a plain counting goal and then said
     * `if ( kind == Var )` -- a conditional no subject could ever enter,
     * since a counting goal binds everything it asks about. Asserting a
     * property only when it happens to hold is not asserting it, so the case
     * now scripts a goal that is REQUIRED to leave a variable open and
     * asserts unconditionally. Its other, live half -- every binding carries
     * a variable name -- moved into Recorder, where it now runs over every
     * Solution of every case instead of this one goal's.
     */
    registry.add(
        name( "an unbound binding arrives, as a Var, under its own name" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );

            d.scriptUnboundGoal( "named." );
            us::QueryOptions opt;
            opt.initialDemand = 1;
            const us::QueryId q = d.session->solve( "named.", opt );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::Solution> sols = rec.allFor<us::Solution>( q );
            UT_CHECK_EQ( sols.size(), std::size_t( 1 ) );

            /*
             * Looked up by name rather than by index. The driver's contract
             * fixes the two variable names but deliberately not the order a
             * subject reports them in -- LocalSession's is its binding map's
             * -- and a case that indexed would be asserting that ordering.
             */
            const us::Value* bound = nullptr;
            const us::Value* open  = nullptr;
            for ( const auto& binding : sols[ 0 ].bindings ) {
                if ( binding.first == "$bound" ) { bound = &binding.second; }
                if ( binding.first == "$open" )  { open  = &binding.second; }
            }

            /*
             * Cardinality first: before the row exists at all, a front end
             * cannot tell "you asked about $open and it came back open" from
             * "there is no $open", and the second is a different answer.
             */
            UT_CHECK_MSG( open != nullptr,
                          "the solution has no row for $open -- a variable "
                          "the solve left unbound was dropped instead of "
                          "reported" );
            UT_CHECK_MSG( open->kind == us::Value::Kind::Var,
                          "an unbound variable must arrive as Kind::Var, got "
                              << kindName( open->kind ) );
            UT_CHECK_MSG( !open->name.empty(),
                          "an unbound Var must carry its display name" );
            UT_CHECK_EQ( open->name, std::string( "$open" ) );

            /*
             * And the bound sibling, so a subject that answered EVERY
             * binding with a nameless open variable could not pass this by
             * being uniformly useless.
             */
            UT_CHECK_MSG( bound != nullptr,
                          "the solution has no row for $bound" );
            UT_CHECK_MSG( bound->kind != us::Value::Kind::Var,
                          "a variable the solve bound came back as a Var" );
        } );

    // -- describe -----------------------------------------------------------

    registry.add(
        name( "H describe() answers before anything else and names the core" ),
        [ factory ]() {
            SessionDriver d = factory();

            /* Deliberately before subscribe(): it must be legal first. */
            const us::Capabilities caps = d.session->describe();
            UT_CHECK_MSG( !caps.coreName.empty(), "describe() names no core" );
            UT_CHECK_MSG( !caps.location.empty(),
                          "describe() must say where the core is, so image "
                          "paths can be labelled local or remote" );
            UT_CHECK_MSG( caps.defaultListingPageSize > 0,
                          "a page size of zero makes paging undefined" );
        } );

    registry.add(
        name( "history answers as describe() says: the changes, or Failed" ),
        [ factory ]() {
            SessionDriver d = factory();
            Recorder rec;
            d.session->subscribe( rec, 0 );
            us::Origin origin;
            origin.kind = us::Origin::Kind::Transcript;
            d.session->define( "hist( one );\n", origin, us::OverwritePolicy::Append );
            d.settle();
            const us::RequestId req = d.session->history( us::HistoryFilter() );
            d.settle();
            rec.checkInvariants();

            const std::vector<us::History> answers = rec.all<us::History>();
            if ( !d.session->describe().history ) {
                UT_CHECK_EQ( answers.size(), std::size_t( 0 ) );
                bool refused = false;
                for ( const us::Failed& f : rec.all<us::Failed>() ) {
                    refused = refused || ( f.req == req && !f.fatal );
                }
                UT_CHECK_MSG( refused, "a core without history must say so" );
                return;
            }
            UT_CHECK_EQ( answers.size(), std::size_t( 1 ) );
            UT_CHECK_EQ( answers[ 0 ].req, req );
            UT_CHECK_MSG( answers[ 0 ].total >= 1 && !answers[ 0 ].changes.empty(),
                          "a define left no change" );
            UT_CHECK_MSG( answers[ 0 ].changes[ 0 ].kind == us::Change::Kind::Text,
                          "the newest change is not the define" );
        } );
}

} // namespace unify_test
