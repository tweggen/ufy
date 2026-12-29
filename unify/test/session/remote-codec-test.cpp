/**
 * @file remote-codec-test.cpp
 *
 * The wire format of a remote session (lens gate G7): every message, every
 * request and every event survives the trip field for field, and every way
 * a payload can be wrong is refused, never misread.
 *
 * "Field for field" is checked by a description of each type written HERE,
 * independently of the codec -- every field, by name. Comparing bytes
 * re-encoded would not do: a field the codec forgot on both sides would
 * round-trip perfectly and arrive as its default.
 */

#include "test-harness.hpp"

#include "vault-unify-wire.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <sstream>

namespace {

using namespace unify_test;
namespace ur = vault::unify::remote;
namespace us = vault::unify::session;

// ---------------------------------------------------------------------------
// Descriptions: every field of every type, by name
// ---------------------------------------------------------------------------

std::string d( const us::Value& v )
{
    std::ostringstream o;
    o << "V{" << int( v.kind ) << ",'" << v.name << "'," << v.i << ","
      << v.f << "," << v.truncated << ",[";
    for ( const auto& a : v.args ) { o << d( a ) << ";"; }
    o << "],{";
    for ( const auto& p : v.pairs ) { o << p.first << ":" << d( p.second ) << ";"; }
    o << "}}";
    return o.str();
}
std::string d( const us::PredicateKey& k )
{
    return "K{" + k.name + "/" + std::to_string( k.arity ) + "@" + std::to_string( k.module ) + "}";
}
std::string d( const us::Origin& v )
{
    std::ostringstream o;
    o << "O{" << int( v.kind ) << "," << v.module << "," << v.file << ","
      << v.line << "," << v.column << "," << v.endLine << "}";
    return o.str();
}
std::string d( const us::ValueBudget& v )
{
    std::ostringstream o;
    o << "B{" << v.maxDepth << "," << v.maxNodes << "," << v.maxStringBytes << "}";
    return o.str();
}
std::string d( const us::ValuePath& v )
{
    std::ostringstream o;
    o << "P[";
    for ( auto i : v ) { o << i << ","; }
    o << "]";
    return o.str();
}
std::string d( const us::StackFrame& v )
{
    std::ostringstream o;
    o << "F{" << d( v.key ) << "," << v.depth << "," << v.file << "," << v.line << ","
      << d( v.goal ) << "}";
    return o.str();
}
std::string d( const us::ClauseSpan& v )
{
    std::ostringstream o;
    o << "S{" << v.textLine << "," << v.file << "," << v.line << "}";
    return o.str();
}
std::string d( const us::CatalogueEntry& v )
{
    std::ostringstream o;
    o << "C{" << d( v.key ) << "," << d( v.origin ) << "," << v.clauseCount << ","
      << v.generation << "}";
    return o.str();
}
std::string d( const us::ModuleFile& v );
std::string d( const us::Change& v );
template <typename T>
std::string dv( const std::vector<T>& v )
{
    std::string s = "[";
    for ( const auto& x : v ) { s += d( x ) + ";"; }
    return s + "]";
}
std::string dn( const std::vector<std::uint32_t>& v )
{
    std::string s = "[";
    for ( auto x : v ) { s += std::to_string( x ) + ";"; }
    return s + "]";
}

std::string d( const us::Capabilities& v )
{
    std::ostringstream o;
    o << "Caps{" << v.coreName << "," << v.coreVersion << "," << v.location << ","
      << v.debug << v.structuredSolutions << v.realDemand << v.realCancel
      << v.images << v.journal << v.compact << v.retention << v.history << ","
      << v.defaultListingPageSize << "," << v.resumeBufferEvents << ","
      << dv( v.builtins ) << "," << v.retainedQueries << "," << v.liveRequests << "}";
    return o.str();
}

std::string d( const us::Started& v ) { return "Started{" + std::to_string( v.req ) + "}"; }
std::string d( const us::Failed& v )
{
    return "Failed{" + std::to_string( v.req ) + "," + v.reason + "," + std::to_string( v.fatal ) + "}";
}
std::string d( const us::Defined& v )
{
    std::ostringstream o;
    o << "Defined{" << v.req << "," << v.module << "," << dv( v.added ) << ","
      << dv( v.replaced ) << "," << dn( v.replacedClauses ) << "," << dv( v.removed )
      << "," << v.errorCount << "," << v.queriesRun << "}";
    return o.str();
}
std::string d( const us::Listing& v )
{
    return "Listing{" + std::to_string( v.req ) + "," + dv( v.entries ) + "," + std::to_string( v.more ) + "}";
}
std::string d( const us::SourceText& v )
{
    return "SourceText{" + std::to_string( v.req ) + "," + d( v.key ) + "," + v.text + ","
           + d( v.origin ) + "," + dv( v.clauses ) + "}";
}
std::string d( const us::Solution& v )
{
    std::string s = "Solution{" + std::to_string( v.index ) + ",";
    for ( const auto& b : v.bindings ) { s += b.first + "=" + d( b.second ) + ";"; }
    return s + "}";
}
std::string d( const us::QueryStatus& v )
{
    std::ostringstream o;
    o << "Status{" << int( v.state ) << "," << v.produced << "," << v.retained << "," << v.detail << "}";
    return o.str();
}
std::string d( const us::Expanded& v )
{
    return "Expanded{" + std::to_string( v.req ) + "," + d( v.path ) + "," + d( v.value ) + "}";
}
std::string d( const us::TraceEvent& v )
{
    std::ostringstream o;
    o << "Trace{" << int( v.kind ) << "," << v.depth << "," << d( v.key ) << ","
      << d( v.goal ) << "," << dv( v.stack ) << "," << v.halted << "}";
    return o.str();
}
std::string d( const us::Output& v )
{
    return "Output{" + v.stream + "," + v.text + "," + std::to_string( v.droppedBytes ) + "}";
}
std::string d( const us::Diagnostic& v )
{
    std::ostringstream o;
    o << "Diag{" << ( v.req ? std::to_string( *v.req ) : "none" ) << "," << int( v.sev ) << ","
      << v.file << "," << v.line << "," << v.column << "," << v.message << "," << v.sourceLine << "}";
    return o.str();
}
std::string d( const us::WorldChanged& v )
{
    std::ostringstream o;
    o << "World{" << v.generation << "," << v.clauseCount << "," << v.predicateCount << "}";
    return o.str();
}
std::string d( const us::Saved& v )
{
    std::ostringstream o;
    o << "Saved{" << v.req << "," << v.path << "," << v.generation << "," << v.modules << ","
      << v.changes << "," << v.bytes << "," << v.journal << "," << v.journalSetAside << ","
      << v.compacted << "}";
    return o.str();
}
std::string d( const us::Loaded& v )
{
    std::ostringstream o;
    o << "Loaded{" << v.req << "," << v.path << "," << v.generation << "," << v.modules << ","
      << v.changes << "," << v.errors << "," << v.startupGoal << "," << v.startup << ","
      << v.recovered << "," << v.droppedBytes << "," << v.journal << "," << v.journalSetAside << "}";
    return o.str();
}
std::string d( const us::Journaling& v )
{
    return "Journaling{" + std::to_string( v.req ) + "," + v.path + "," + v.setAside + "}";
}
std::string d( const us::JournalFound& v )
{
    std::ostringstream o;
    o << "Found{" << v.req << "," << v.path << "," << v.bytes << "," << v.modified << ","
      << v.readable << "," << v.why << "," << v.modules << "," << v.changes << ","
      << v.droppedBytes << "}";
    return o.str();
}
std::string d( const us::ModuleFile& v )
{
    return "File{" + v.file + "," + std::to_string( int( v.state ) ) + "}";
}
std::string d( const us::Change& v )
{
    std::ostringstream o;
    o << "Change{" << int( v.kind ) << "," << v.id << "," << v.generation << "," << d( v.origin )
      << "," << int( v.policy ) << "," << v.text << "," << v.errors << "," << d( v.key ) << ","
      << d( v.fact ) << "," << v.clauses << "}";
    return o.str();
}
std::string d( const us::History& v )
{
    std::ostringstream o;
    o << "History{" << v.req << "," << v.generation << "," << dv( v.files ) << ","
      << dv( v.changes ) << "," << v.total << "}";
    return o.str();
}
std::string d( const us::StartupSet& v )
{
    return "StartupSet{" + std::to_string( v.req ) + "," + v.goal + "}";
}
std::string d( const us::Event& e )
{
    std::ostringstream o;
    o << "Event{" << e.header.seq << "," << e.header.worldGeneration << ","
      << ( e.header.query ? std::to_string( *e.header.query ) : "none" ) << ","
      << e.header.querySeq << "," << e.body.index() << ":";
    std::visit( [ &o ]( const auto& b ) { o << d( b ); }, e.body );
    o << "}";
    return o.str();
}

std::string d( const us::ListingFilter& v )
{
    std::ostringstream o;
    o << "Filter{" << ( v.module ? std::to_string( *v.module ) : "any" ) << "," << v.namePrefix << ","
      << ( v.arity ? std::to_string( *v.arity ) : "any" ) << "," << v.includeBuiltins
      << v.includeSynthesized << "," << v.limit << "," << v.offset << "}";
    return o.str();
}
std::string d( const us::QueryOptions& v )
{
    std::ostringstream o;
    o << "Opt{" << v.initialDemand << "," << v.initialTraceDemand << "," << d( v.budget ) << ","
      << v.trace << v.retain << "}";
    return o.str();
}
std::string d( const us::DebugCommand& c )
{
    std::ostringstream o;
    o << "Debug" << c.index() << "{";
    std::visit( [ &o ]( const auto& x ) {
        using T = std::decay_t<decltype( x )>;
        if constexpr ( std::is_same_v<T, us::SetTrace> ) {
            o << x.query << "," << x.on;
        } else if constexpr ( std::is_same_v<T, us::AddBreakpoint>
                              || std::is_same_v<T, us::RemoveBreakpoint> ) {
            o << d( x.key );
        } else {
            o << x.query;
        }
    }, c );
    o << "}";
    return o.str();
}
std::string d( const ur::RequestBody& b )
{
    std::ostringstream o;
    o << "Req" << b.index() << "{";
    std::visit( [ &o ]( const auto& r ) {
        using T = std::decay_t<decltype( r )>;
        if constexpr ( std::is_same_v<T, ur::Define> ) {
            o << r.text << "," << d( r.origin ) << "," << int( r.policy );
        } else if constexpr ( std::is_same_v<T, ur::Undefine> ) {
            o << d( r.key ) << "," << r.scope;
        } else if constexpr ( std::is_same_v<T, ur::ListingQ> ) {
            o << d( r.filter );
        } else if constexpr ( std::is_same_v<T, ur::Source> ) {
            o << d( r.key );
        } else if constexpr ( std::is_same_v<T, ur::Solve> ) {
            o << r.goalText << "," << d( r.options );
        } else if constexpr ( std::is_same_v<T, ur::Demand> ) {
            o << r.query << "," << int( r.stream ) << "," << r.n;
        } else if constexpr ( std::is_same_v<T, ur::Cancel> || std::is_same_v<T, ur::Release> ) {
            o << r.query;
        } else if constexpr ( std::is_same_v<T, ur::Inspect> ) {
            o << r.query << "," << r.solutionIndex << "," << d( r.path ) << "," << d( r.budget );
        } else if constexpr ( std::is_same_v<T, ur::Save> ) {
            o << r.path << "," << r.options.startupGoal << "," << r.options.compact;
        } else if constexpr ( std::is_same_v<T, ur::Load> ) {
            o << r.path;
        } else if constexpr ( std::is_same_v<T, ur::Insert> ) {
            o << r.path << "," << int( r.policy );
        } else if constexpr ( std::is_same_v<T, ur::Journal> ) {
            o << r.path << "," << int( r.found );
        } else if constexpr ( std::is_same_v<T, ur::HistoryQ> ) {
            o << r.filter.offset << "," << r.filter.limit;
        } else if constexpr ( std::is_same_v<T, ur::Startup> ) {
            o << r.goal;
        } else {
            o << d( r.command );
        }
    }, b );
    o << "}";
    return o.str();
}

std::string d( const ur::ClientMessage& m )
{
    std::ostringstream o;
    o << "C" << m.index() << ":";
    std::visit( [ &o ]( const auto& x ) {
        using T = std::decay_t<decltype( x )>;
        if constexpr ( std::is_same_v<T, ur::Hello> ) {
            o << x.magic << "," << x.version << "," << x.token << "," << x.session << "," << x.client;
        } else if constexpr ( std::is_same_v<T, ur::Request> ) {
            o << x.cseq << "," << x.id << "," << d( x.body );
        } else if constexpr ( std::is_same_v<T, ur::Subscribe> ) {
            o << x.token << "," << x.resumeFrom << "," << x.resume;
        } else if constexpr ( std::is_same_v<T, ur::Sync> ) {
            o << x.token << "," << x.quiet;
        } else {
            o << x.cseq;
        }
    }, m );
    return o.str();
}

std::string d( const ur::ServerMessage& m )
{
    std::ostringstream o;
    o << "S" << m.index() << ":";
    std::visit( [ &o ]( const auto& x ) {
        using T = std::decay_t<decltype( x )>;
        if constexpr ( std::is_same_v<T, ur::Welcome> ) {
            o << x.version << "," << x.session << "," << x.resumed << "," << x.received << "," << x.seq << "," << d( x.caps );
        } else if constexpr ( std::is_same_v<T, ur::Refused> ) {
            o << x.reason;
        } else if constexpr ( std::is_same_v<T, us::Event> ) {
            o << d( x );
        } else if constexpr ( std::is_same_v<T, ur::Settled> ) {
            o << x.token << "," << x.seq << "," << d( x.caps );
        } else if constexpr ( std::is_same_v<T, ur::Subscribed> ) {
            o << x.token << "," << x.from;
        } else {
            o << x.cseq;
        }
    }, m );
    return o.str();
}

// ---------------------------------------------------------------------------
// Specimens: no field left at its default
// ---------------------------------------------------------------------------

us::Value leaf( us::Value::Kind kind, const std::string& name )
{
    us::Value v;
    v.kind = kind;
    v.name = name;
    return v;
}

us::Value specimenValue()
{
    us::Value root = leaf( us::Value::Kind::Cons, "point" );
    us::Value i = leaf( us::Value::Kind::Int, "" );
    i.i = -1234567890123ll;
    us::Value f = leaf( us::Value::Kind::Float, "" );
    f.f = -0.15625;
    us::Value arr = leaf( us::Value::Kind::Array, "" );
    static const char withNul[] = "a \"string\"\n\0 nul";
    arr.args.push_back( leaf( us::Value::Kind::Str, std::string( withNul, sizeof( withNul ) - 1 ) ) );
    arr.args.push_back( leaf( us::Value::Kind::Var, "$open" ) );
    us::Value map = leaf( us::Value::Kind::Map, "" );
    map.pairs.push_back( { "k1", leaf( us::Value::Kind::Atom, "red" ) } );
    map.pairs.push_back( { "", i } );
    map.truncated = true;
    root.args = { i, f, arr, map };
    return root;
}

us::PredicateKey key( const std::string& n, std::uint32_t arity, us::ModuleId m )
{
    us::PredicateKey k;
    k.name = n;
    k.arity = arity;
    k.module = m;
    return k;
}

us::Origin specimenOrigin()
{
    us::Origin o;
    o.kind = us::Origin::Kind::Synthesized;
    o.module = 7;
    o.file = "dir with space/f.ufy";
    o.line = 3;
    o.column = 4;
    o.endLine = 9;
    return o;
}

us::StackFrame specimenFrame()
{
    us::StackFrame f;
    f.key = key( "walk", 2, 3 );
    f.depth = 4;
    f.file = "w.ufy";
    f.line = 12;
    f.goal = specimenValue();
    return f;
}

us::Capabilities specimenCaps()
{
    us::Capabilities c;
    c.coreName = "core";
    c.coreVersion = "9";
    c.location = "remote:box";
    c.debug = true;
    c.structuredSolutions = true;
    c.realDemand = true;
    c.realCancel = true;
    c.images = true;
    c.journal = true;
    c.compact = true;
    c.retention = true;
    c.history = true;
    c.defaultListingPageSize = 77;
    c.resumeBufferEvents = 88;
    c.builtins = { key( "print", 1, 0 ), key( "emit", 2, 1 ) };
    c.retainedQueries = 5;
    c.liveRequests = 6;
    return c;
}

/** One event per body kind, each with every field set. */
std::vector<us::Event> specimenEvents()
{
    std::vector<us::EventBody> bodies;
    bodies.push_back( us::Started{ 11 } );
    bodies.push_back( us::Failed{ 12, "resume point expired", true } );
    {
        us::Defined x;
        x.req = 13; x.module = 2;
        x.added = { key( "a", 1, 2 ) };
        x.replaced = { key( "b", 2, 2 ), key( "c", 0, 2 ) };
        x.replacedClauses = { 4, 5 };
        x.removed = { key( "d", 3, 2 ) };
        x.errorCount = 6; x.queriesRun = 7;
        bodies.push_back( x );
    }
    {
        us::Listing x;
        x.req = 14;
        us::CatalogueEntry e;
        e.key = key( "e", 1, 3 ); e.origin = specimenOrigin(); e.clauseCount = 8; e.generation = 9;
        x.entries = { e, e };
        x.more = true;
        bodies.push_back( x );
    }
    {
        us::SourceText x;
        x.req = 15; x.key = key( "f", 2, 1 ); x.text = "f( 1, 2 );\n"; x.origin = specimenOrigin();
        x.clauses = { us::ClauseSpan{ 0, "f.ufy", 10 }, us::ClauseSpan{ 1, "g.ufy", 0 } };
        bodies.push_back( x );
    }
    {
        us::Solution x;
        x.index = 16;
        x.bindings = { { "$p", specimenValue() }, { "$q", leaf( us::Value::Kind::Atom, "x" ) } };
        bodies.push_back( x );
    }
    {
        us::QueryStatus x;
        x.state = us::QueryStatus::State::Blocked; x.produced = 17; x.retained = true; x.detail = "stopped";
        bodies.push_back( x );
    }
    {
        us::Expanded x;
        x.req = 18; x.path = { 0, 3, 1 }; x.value = specimenValue();
        bodies.push_back( x );
    }
    {
        us::TraceEvent x;
        x.kind = us::TraceEvent::Kind::BreakpointHit; x.depth = 19; x.key = key( "t", 1, 1 );
        x.goal = specimenValue(); x.stack = { specimenFrame(), specimenFrame() }; x.halted = true;
        bodies.push_back( x );
    }
    bodies.push_back( us::Output{ "stderr", "print: hi\n", 20 } );
    {
        us::Diagnostic x;
        x.req = 21; x.sev = us::Severity::Warning; x.file = "<transcript>"; x.line = 2; x.column = 3;
        x.message = "unknown predicate"; x.sourceLine = "q( $x )";
        bodies.push_back( x );
        x.req.reset();
        bodies.push_back( x );
    }
    bodies.push_back( us::WorldChanged{ 22, 23, 24 } );
    {
        us::Saved x;
        x.req = 25; x.path = "/tmp/w.ufyimg"; x.generation = 26; x.modules = 27; x.changes = 28;
        x.bytes = 29; x.journal = "/tmp/w.ufyjournal"; x.journalSetAside = "/tmp/w.ufyjournal.declined";
        x.compacted = true;
        bodies.push_back( x );
    }
    {
        us::Loaded x;
        x.req = 30; x.path = "w.ufyimg"; x.generation = 31; x.modules = 32; x.changes = 33; x.errors = 34;
        x.startupGoal = "main"; x.startup = 35; x.recovered = true; x.droppedBytes = 36;
        x.journal = "j"; x.journalSetAside = "k";
        bodies.push_back( x );
    }
    bodies.push_back( us::Journaling{ 37, "p", "q" } );
    {
        us::JournalFound x;
        x.req = 38; x.path = "p"; x.bytes = 39; x.modified = "2026-12-04T10:00:00Z"; x.readable = true;
        x.why = "why"; x.modules = 40; x.changes = 41; x.droppedBytes = 42;
        bodies.push_back( x );
    }
    {
        us::History x;
        x.req = 43; x.generation = 44; x.total = 45;
        x.files.push_back( us::ModuleFile{ "a.ufy", us::ModuleFile::State::Differs } );
        x.files.push_back( us::ModuleFile{ "b.ufy", us::ModuleFile::State::Missing } );
        us::Change text;
        text.id = 46; text.generation = 47; text.origin = specimenOrigin();
        text.policy = us::OverwritePolicy::ReplacePredicates;
        text.text = "colour( red );"; text.errors = 48; text.clauses = 49;
        x.changes.push_back( text );
        us::Change retract;
        retract.kind = us::Change::Kind::Retract;
        retract.id = 50; retract.key = key( "r", 1, 2 );
        retract.fact.kind = us::Value::Kind::Int; retract.fact.i = -51;
        x.changes.push_back( retract );
        bodies.push_back( x );
    }
    bodies.push_back( us::StartupSet{ 52, "main" } );

    std::vector<us::Event> events;
    us::Seq seq = 100;
    for ( auto& b : bodies ) {
        us::Event e;
        e.header.seq = ++seq;
        e.header.worldGeneration = 5000 + seq;
        if ( seq % 2 ) {
            e.header.query = ur::kServerIdBit | seq;
            e.header.querySeq = seq * 3;
        }
        e.body = b;
        events.push_back( e );
    }
    return events;
}

std::vector<ur::RequestBody> specimenRequests()
{
    us::ListingFilter filter;
    filter.module = 4; filter.namePrefix = "pre"; filter.arity = 2;
    filter.includeBuiltins = true; filter.includeSynthesized = true; filter.limit = 50; filter.offset = 10;

    us::QueryOptions opt;
    opt.initialDemand = 20; opt.initialTraceDemand = 50;
    opt.budget = us::ValueBudget{ 3, 44, 55 };
    opt.trace = true; opt.retain = false;

    us::SaveOptions save;
    save.startupGoal = "main";
    save.compact = true;

    return {
        ur::Define{ "colour( red );\n", specimenOrigin(), us::OverwritePolicy::Fail },
        ur::Undefine{ key( "u", 1, 3 ), 3 },
        ur::ListingQ{ filter },
        ur::Source{ key( "s", 2, 1 ) },
        ur::Solve{ "nat( $n );", opt },
        ur::Demand{ 61, us::Stream::Trace, 62 },
        ur::Cancel{ 63 },
        ur::Release{ 64 },
        ur::Inspect{ 65, 66, { 1, 2 }, us::ValueBudget{ 7, 8, 9 } },
        ur::Save{ "w.ufyimg", save },
        ur::Load{ "w.ufyimg" },
        ur::Insert{ "x.ufy", us::OverwritePolicy::ReplacePredicates },
        ur::Journal{ "w.ufyjournal", us::FoundJournal::SetAside },
        ur::Debug{ us::SetTrace{ 70, true } },
        ur::Debug{ us::AddBreakpoint{ key( "b", 1, 0 ) } },
        ur::Debug{ us::RemoveBreakpoint{ key( "b", 1, 0 ) } },
        ur::Debug{ us::Step{ 71 } },
        ur::Debug{ us::StepOver{ 72 } },
        ur::Debug{ us::Continue{ 73 } },
        ur::Debug{ us::StackAt{ 74 } },
        ur::HistoryQ{ us::HistoryFilter{ 75, 76 } },
        ur::Startup{ "main" } };
}

std::vector<ur::ClientMessage> specimenClientMessages()
{
    std::vector<ur::ClientMessage> all;
    ur::Hello h;
    h.token = "s3cret"; h.session = 0xdeadbeefcafef00dull; h.version = 9; h.client = 0x1234567;
    all.push_back( h );
    std::uint64_t id = 1;
    for ( auto& b : specimenRequests() ) {
        all.push_back( ur::Request{ 300 + id, ++id, b } );
    }
    all.push_back( ur::Request{ 399, ur::kServerIdBit - 1, ur::Cancel{ ~std::uint64_t( 0 ) } } );
    all.push_back( ur::Subscribe{ 81, 82, true } );
    all.push_back( ur::Sync{ 83, true } );
    all.push_back( ur::Close{ 84 } );
    return all;
}

std::vector<ur::ServerMessage> specimenServerMessages()
{
    std::vector<ur::ServerMessage> all;
    ur::Welcome w;
    w.version = 3; w.session = 91; w.resumed = true; w.received = 90; w.seq = 89; w.caps = specimenCaps();
    all.push_back( w );
    all.push_back( ur::Refused{ "the token is wrong" } );
    for ( auto& e : specimenEvents() ) {
        all.push_back( e );
    }
    all.push_back( ur::Settled{ 92, 96, specimenCaps() } );
    all.push_back( ur::Subscribed{ 93, 94 } );
    all.push_back( ur::Ack{ 95 } );
    return all;
}

template <typename Message>
Message roundTrip( const Message& m )
{
    const std::string bytes = ur::encode( m );
    Message back;
    std::string error;
    if ( !ur::decode( bytes, back, error ) ) {
        UT_FAIL( "a message did not decode: " << error << "\n  " << d( m ) );
    }
    return back;
}

template <typename Message>
bool refused( const std::string& bytes, std::string& error )
{
    Message m;
    return !ur::decode( bytes, m, error );
}

} // namespace

int main()
{
    Registry registry;

    registry.add( "every client message survives the trip, field for field", []() {
        const auto all = specimenClientMessages();
        UT_CHECK_EQ( all.size(), std::size_t( 27 ) );
        for ( const auto& m : all ) {
            UT_CHECK_EQ( d( roundTrip( m ) ), d( m ) );
        }
    } );

    registry.add( "every server message survives the trip, field for field", []() {
        const auto all = specimenServerMessages();
        // Welcome, Refused, Settled, Subscribed, Ack, and one event per
        // body -- Diagnostic twice, with and without its request.
        UT_CHECK_EQ( all.size(), std::size_t( 5 + std::variant_size_v<us::EventBody> + 1 ) );
        for ( const auto& m : all ) {
            UT_CHECK_EQ( d( roundTrip( m ) ), d( m ) );
        }
    } );

    registry.add( "every request kind and every event kind has a specimen", []() {
        std::vector<bool> requests( std::variant_size_v<ur::RequestBody>, false );
        for ( const auto& b : specimenRequests() ) { requests[ b.index() ] = true; }
        for ( std::size_t i = 0; i < requests.size(); ++i ) {
            UT_CHECK_MSG( requests[ i ], "request kind " << i << " has no specimen" );
        }
        std::vector<bool> events( std::variant_size_v<us::EventBody>, false );
        for ( const auto& e : specimenEvents() ) { events[ e.body.index() ] = true; }
        for ( std::size_t i = 0; i < events.size(); ++i ) {
            UT_CHECK_MSG( events[ i ], "event kind " << i << " has no specimen" );
        }
        std::vector<bool> commands( std::variant_size_v<us::DebugCommand>, false );
        for ( const auto& b : specimenRequests() ) {
            if ( const auto* dbg = std::get_if<ur::Debug>( &b ) ) {
                commands[ dbg->command.index() ] = true;
            }
        }
        for ( std::size_t i = 0; i < commands.size(); ++i ) {
            UT_CHECK_MSG( commands[ i ], "debug command " << i << " has no specimen" );
        }
    } );

    registry.add( "integers keep their extremes, doubles their bits", []() {
        us::Event e;
        e.header.seq = ~std::uint64_t( 0 );
        e.header.worldGeneration = 0;
        e.header.query = std::uint64_t( 1 ) << 63;
        us::Solution s;
        s.index = 0x8000000000000001ull;
        for ( std::int64_t i : { std::int64_t( 0 ), std::int64_t( -1 ), std::int64_t( 1 ),
                                 std::numeric_limits<std::int64_t>::min(),
                                 std::numeric_limits<std::int64_t>::max() } ) {
            us::Value v = leaf( us::Value::Kind::Int, "" );
            v.i = i;
            s.bindings.push_back( { "$i", v } );
        }
        for ( double f : { 0.0, -0.0, 1e308, -4.9e-324,
                           std::numeric_limits<double>::infinity() } ) {
            us::Value v = leaf( us::Value::Kind::Float, "" );
            v.f = f;
            s.bindings.push_back( { "$f", v } );
        }
        e.body = s;
        const us::Event back = std::get<us::Event>( roundTrip( ur::ServerMessage( e ) ) );
        UT_CHECK_EQ( back.header.seq, ~std::uint64_t( 0 ) );
        const auto& b = std::get<us::Solution>( back.body ).bindings;
        UT_CHECK_EQ( b[ 3 ].second.i, std::numeric_limits<std::int64_t>::min() );
        UT_CHECK_EQ( b[ 4 ].second.i, std::numeric_limits<std::int64_t>::max() );
        UT_CHECK( std::signbit( b[ 6 ].second.f ) );
        UT_CHECK_EQ( b[ 8 ].second.f, -4.9e-324 );
        UT_CHECK( std::isinf( b[ 9 ].second.f ) );
    } );

    registry.add( "a value deeper than the wire allows is cut there and says so", []() {
        us::Value v = leaf( us::Value::Kind::Atom, "bottom" );
        for ( std::uint32_t i = 0; i < ur::kMaxValueDepth + 50; ++i ) {
            us::Value n = leaf( us::Value::Kind::Cons, "n" );
            n.args.push_back( std::move( v ) );
            v = std::move( n );
        }
        us::Event e;
        us::Expanded x;
        x.value = v;
        e.body = x;
        const us::Event back = std::get<us::Event>( roundTrip( ur::ServerMessage( e ) ) );
        const us::Value* p = &std::get<us::Expanded>( back.body ).value;
        std::uint32_t depth = 0;
        while ( !p->args.empty() ) {
            UT_CHECK_MSG( !p->truncated, "cut too early, at depth " << depth );
            p = &p->args[ 0 ];
            ++depth;
        }
        UT_CHECK_EQ( depth, ur::kMaxValueDepth );
        UT_CHECK( p->truncated );
        UT_CHECK_EQ( p->name, std::string( "n" ) );
    } );

    registry.add( "a payload that is not one message is refused, with a reason", []() {
        const std::string good = ur::encode( ur::ClientMessage( ur::Sync{ 1, true } ) );
        std::string error;

        UT_CHECK( refused<ur::ClientMessage>( "", error ) );
        UT_CHECK( !error.empty() );
        UT_CHECK( refused<ur::ClientMessage>( good + "x", error ) );
        UT_CHECK_EQ( error, std::string( "the message has bytes after its end" ) );
        UT_CHECK( refused<ur::ClientMessage>( good.substr( 0, good.size() - 1 ), error ) );
        UT_CHECK_EQ( error, std::string( "the message ends in the middle of a field" ) );

        // A message sent the wrong way round.
        UT_CHECK( refused<ur::ServerMessage>( good, error ) );
        UT_CHECK_EQ( error, std::string( "not a message a server sends" ) );
        const std::string welcome = ur::encode( ur::ServerMessage( ur::Welcome() ) );
        UT_CHECK( refused<ur::ClientMessage>( welcome, error ) );
        UT_CHECK_EQ( error, std::string( "not a message a client sends" ) );

        // A bool that is neither.
        std::string badBool = good;
        badBool.back() = 2;
        UT_CHECK( refused<ur::ClientMessage>( badBool, error ) );
        UT_CHECK_EQ( error, std::string( "a bool is neither 0 nor 1" ) );

        // An integer of eleven bytes.
        std::string tooLong( 1, char( 4 ) );
        tooLong.append( 10, char( 0xff ) );
        tooLong.push_back( 1 );
        UT_CHECK( refused<ur::ClientMessage>( tooLong, error ) );
        UT_CHECK_EQ( error, std::string( "an integer is larger than 64 bits" ) );
    } );

    registry.add( "tags and enumerators out of range are refused", []() {
        std::string error;
        // Request kind 16 does not exist (0..15).
        std::string unknownRequest;
        unknownRequest.push_back( 2 );   // Request
        unknownRequest.push_back( 1 );   // cseq
        unknownRequest.push_back( 1 );   // id
        unknownRequest.push_back( 16 );  // kind
        UT_CHECK( refused<ur::ClientMessage>( unknownRequest, error ) );
        UT_CHECK_EQ( error, std::string( "an unknown request" ) );

        // A Demand whose stream is 2.
        ur::Request r{ 1, 1, ur::Demand{ 5, us::Stream::Trace, 1 } };
        std::string demand = ur::encode( ur::ClientMessage( r ) );
        demand[ demand.size() - 2 ] = 2;
        UT_CHECK( refused<ur::ClientMessage>( demand, error ) );
        UT_CHECK_EQ( error, std::string( "an unknown stream" ) );

        // An event whose kind is past the last.
        us::Event e;
        e.body = us::Started{ 1 };
        std::string event = ur::encode( ur::ServerMessage( e ) );
        event[ event.size() - 2 ] = char( std::variant_size_v<us::EventBody> );
        UT_CHECK( refused<ur::ServerMessage>( event, error ) );
        UT_CHECK_EQ( error, std::string( "an unknown event" ) );

        // A debug command past the last.
        std::string dbg = ur::encode( ur::ClientMessage( ur::Request{ 1, 1, ur::Debug{ us::Step{ 2 } } } ) );
        dbg[ dbg.size() - 2 ] = 7;
        UT_CHECK( refused<ur::ClientMessage>( dbg, error ) );
        UT_CHECK_EQ( error, std::string( "an unknown debug command" ) );
    } );

    registry.add( "a lying count costs what was sent, not what it claims", []() {
        // A Solution claiming 2^40 bindings in a payload of a dozen bytes.
        std::string bytes;
        bytes.push_back( char( 103 ) );   // Event
        for ( int i = 0; i < 3; ++i ) { bytes.push_back( 0 ); }   // seq, gen, no query
        bytes.push_back( 0 );             // querySeq
        bytes.push_back( 5 );             // Solution
        bytes.push_back( 0 );             // index
        std::uint64_t n = std::uint64_t( 1 ) << 40;
        while ( n >= 0x80 ) { bytes.push_back( char( n | 0x80 ) ); n >>= 7; }
        bytes.push_back( char( n ) );
        std::string error;
        UT_CHECK( refused<ur::ServerMessage>( bytes, error ) );
        UT_CHECK_EQ( error, std::string( "a count is larger than the message could hold" ) );

        // And one whose count fits the bytes but whose elements do not.
        std::string fits = bytes.substr( 0, 7 );
        fits.push_back( 100 );
        fits.append( 100, '\0' );
        UT_CHECK( refused<ur::ServerMessage>( fits, error ) );
    } );

    registry.add( "a value nested past the limit is refused on the way in", []() {
        // Built by hand, since the encoder would cut it: Cons with one arg,
        // kMaxValueDepth + 2 deep.
        std::string bytes;
        bytes.push_back( char( 103 ) );
        for ( int i = 0; i < 4; ++i ) { bytes.push_back( 0 ); }
        bytes.push_back( 7 );   // Expanded
        bytes.push_back( 0 );   // req
        bytes.push_back( 0 );   // path
        const std::uint32_t levels = ur::kMaxValueDepth + 2;
        for ( std::uint32_t i = 0; i < levels; ++i ) {
            bytes.push_back( 5 );   // Cons
            bytes.push_back( 0 );   // name
            bytes.push_back( 0 );   // i
            bytes.append( 8, '\0' );   // f
            bytes.push_back( 0 );   // truncated
            bytes.push_back( 1 );   // one arg
        }
        std::string error;
        UT_CHECK( refused<ur::ServerMessage>( bytes, error ) );
        UT_CHECK_EQ( error, std::string( "a value is nested deeper than the wire allows" ) );
    } );

    registry.add( "damaged messages are refused or read, never a crash", []() {
        // Every specimen, every byte changed, cut short at every length:
        // decode must answer. Under ASan this is the test that a hostile
        // peer cannot reach past a buffer.
        std::mt19937 rng( 20261204 );
        std::size_t cuts = 0;
        std::size_t cutsRefused = 0;
        std::size_t tried = 0;
        auto damage = [ & ]( const std::string& good, auto tag ) {
            using Message = decltype( tag );
            for ( std::size_t cut = 0; cut < good.size(); ++cut ) {
                std::string e;
                Message m;
                cutsRefused += !ur::decode( good.substr( 0, cut ), m, e );
                ++cuts;
                ++tried;
            }
            // Four different bytes at every position.
            for ( std::size_t i = 0; i < 4 * good.size(); ++i ) {
                std::string bad = good;
                bad[ i % good.size() ] = static_cast<char>( rng() );
                std::string e;
                Message m;
                ur::decode( bad, m, e );
                ++tried;
            }
        };
        for ( const auto& m : specimenClientMessages() ) {
            damage( ur::encode( m ), ur::ClientMessage() );
        }
        for ( const auto& m : specimenServerMessages() ) {
            damage( ur::encode( m ), ur::ServerMessage() );
        }
        UT_CHECK_MSG( tried > 5000, "only " << tried << " damaged messages tried" );
        // Every field is required, so no message is a prefix of another:
        // every cut is refused, not only most.
        UT_CHECK_EQ( cutsRefused, cuts );
    } );

    return registry.run( "remote session wire format (G7)" ) == 0 ? 0 : 1;
}
