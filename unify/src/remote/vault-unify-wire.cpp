/**
 * @file vault-unify-wire.cpp
 *
 * The codec of vault-unify-wire.hpp. Every type is written by one `put`
 * and read by one `get`, field for field in declaration order, so the two
 * can be read side by side; the codec test round-trips each one.
 */

#include "vault-unify-wire.hpp"

#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace vault {
namespace unify {
namespace remote {

namespace {

/** What a malformed payload throws, inside this file only. */
struct WireError : std::runtime_error {
    explicit WireError( const std::string& what ) : std::runtime_error( what ) {}
};

// ---------------------------------------------------------------------------
// Primitives
// ---------------------------------------------------------------------------

class Writer {
public:
    std::string bytes;

    void u8( std::uint8_t v ) { bytes.push_back( static_cast<char>( v ) ); }

    void uv( std::uint64_t v )
    {
        while ( v >= 0x80 ) {
            u8( static_cast<std::uint8_t>( v | 0x80 ) );
            v >>= 7;
        }
        u8( static_cast<std::uint8_t>( v ) );
    }

    void sv( std::int64_t v )
    {
        // Zigzag: small magnitudes, either sign, stay short.
        uv( ( static_cast<std::uint64_t>( v ) << 1 )
            ^ static_cast<std::uint64_t>( v >> 63 ) );
    }

    void f64( double v )
    {
        std::uint64_t bits;
        static_assert( sizeof( bits ) == sizeof( v ), "double is not 64 bits" );
        std::memcpy( &bits, &v, sizeof( bits ) );
        for ( int i = 0; i < 8; ++i ) {
            u8( static_cast<std::uint8_t>( bits >> ( 8 * i ) ) );
        }
    }

    void b( bool v ) { u8( v ? 1 : 0 ); }

    void s( const std::string& v )
    {
        uv( v.size() );
        bytes.append( v );
    }
};

class Reader {
public:
    Reader( const std::string& payload )
        : m_p( reinterpret_cast<const unsigned char*>( payload.data() ) ),
          m_end( m_p + payload.size() ) {}

    bool atEnd() const { return m_p == m_end; }
    std::size_t left() const { return static_cast<std::size_t>( m_end - m_p ); }

    std::uint8_t u8()
    {
        if ( m_p == m_end ) {
            throw WireError( "the message ends in the middle of a field" );
        }
        return *m_p++;
    }

    std::uint64_t uv()
    {
        std::uint64_t v = 0;
        for ( int shift = 0; shift < 64; shift += 7 ) {
            const std::uint8_t byte = u8();
            if ( shift == 63 && byte > 1 ) {
                throw WireError( "an integer is larger than 64 bits" );
            }
            v |= static_cast<std::uint64_t>( byte & 0x7f ) << shift;
            if ( !( byte & 0x80 ) ) {
                return v;
            }
        }
        throw WireError( "an integer is larger than 64 bits" );
    }

    std::uint32_t u32()
    {
        const std::uint64_t v = uv();
        if ( v > 0xffffffffull ) {
            throw WireError( "a 32-bit field holds a larger number" );
        }
        return static_cast<std::uint32_t>( v );
    }

    std::int64_t sv()
    {
        const std::uint64_t z = uv();
        return static_cast<std::int64_t>( z >> 1 ) ^ -static_cast<std::int64_t>( z & 1 );
    }

    double f64()
    {
        std::uint64_t bits = 0;
        for ( int i = 0; i < 8; ++i ) {
            bits |= static_cast<std::uint64_t>( u8() ) << ( 8 * i );
        }
        double v;
        std::memcpy( &v, &bits, sizeof( v ) );
        return v;
    }

    bool b()
    {
        const std::uint8_t v = u8();
        if ( v > 1 ) {
            throw WireError( "a bool is neither 0 nor 1" );
        }
        return v == 1;
    }

    std::string s()
    {
        const std::uint64_t n = uv();
        if ( n > left() ) {
            throw WireError( "a string is longer than the message" );
        }
        std::string v( reinterpret_cast<const char*>( m_p ), static_cast<std::size_t>( n ) );
        m_p += n;
        return v;
    }

    /**
     * A count of things still to read. Every element takes at least one
     * byte, so a count larger than what is left is a lie -- and refusing it
     * here is what keeps a hostile count from being a huge allocation.
     */
    std::size_t count()
    {
        const std::uint64_t n = uv();
        if ( n > left() ) {
            throw WireError( "a count is larger than the message could hold" );
        }
        return static_cast<std::size_t>( n );
    }

    /** An enumerator, checked against how many the enum has. */
    template <typename E>
    E e( std::uint64_t enumerators, const char* what )
    {
        const std::uint64_t v = uv();
        if ( v >= enumerators ) {
            throw WireError( std::string( "an unknown " ) + what );
        }
        return static_cast<E>( v );
    }

private:
    const unsigned char* m_p;
    const unsigned char* m_end;
};

template <typename E>
void putEnum( Writer& w, E v ) { w.uv( static_cast<std::uint64_t>( v ) ); }

/**
 * Read `n` elements into `v`, growing it as they are read rather than all
 * at once. Reader::count() keeps `n` below the bytes left, but an element
 * in memory is far larger than its smallest encoding, so sizing the vector
 * from a count alone would let a lying count ask for gigabytes; this way
 * the memory used is what was actually decoded.
 */
template <typename T, typename Get>
void readInto( Reader& r, std::vector<T>& v, Get getOne )
{
    const std::size_t n = r.count();
    v.clear();
    v.reserve( n < 64 ? n : 64 );
    for ( std::size_t i = 0; i < n; ++i ) {
        v.emplace_back();
        getOne( r, v.back() );
    }
}

// ---------------------------------------------------------------------------
// The value model
// ---------------------------------------------------------------------------

void putValue( Writer& w, const us::Value& v, std::uint32_t depth )
{
    // Cut at the wire's depth limit as a budget would: the node stays, its
    // children go, and it says so.
    const bool cut = depth >= kMaxValueDepth
                     && ( !v.args.empty() || !v.pairs.empty() );
    putEnum( w, v.kind );
    w.s( v.name );
    w.sv( v.i );
    w.f64( v.f );
    w.b( v.truncated || cut );
    if ( cut ) {
        w.uv( 0 );
        w.uv( 0 );
        return;
    }
    w.uv( v.args.size() );
    for ( const us::Value& a : v.args ) {
        putValue( w, a, depth + 1 );
    }
    w.uv( v.pairs.size() );
    for ( const auto& p : v.pairs ) {
        w.s( p.first );
        putValue( w, p.second, depth + 1 );
    }
}

void getValue( Reader& r, us::Value& v, std::uint32_t depth )
{
    if ( depth > kMaxValueDepth ) {
        throw WireError( "a value is nested deeper than the wire allows" );
    }
    v.kind = r.e<us::Value::Kind>( 8, "value kind" );
    v.name = r.s();
    v.i = r.sv();
    v.f = r.f64();
    v.truncated = r.b();
    readInto( r, v.args, [ depth ]( Reader& rr, us::Value& a ) {
        getValue( rr, a, depth + 1 );
    } );
    readInto( r, v.pairs, [ depth ]( Reader& rr, std::pair<std::string, us::Value>& p ) {
        p.first = rr.s();
        getValue( rr, p.second, depth + 1 );
    } );
}

void put( Writer& w, const us::Value& v ) { putValue( w, v, 0 ); }
void get( Reader& r, us::Value& v ) { getValue( r, v, 0 ); }

void put( Writer& w, const us::ValueBudget& v )
{
    w.uv( v.maxDepth );
    w.uv( v.maxNodes );
    w.uv( v.maxStringBytes );
}
void get( Reader& r, us::ValueBudget& v )
{
    v.maxDepth = r.u32();
    v.maxNodes = r.u32();
    v.maxStringBytes = r.u32();
}

void put( Writer& w, const us::ValuePath& v )
{
    w.uv( v.size() );
    for ( std::uint32_t i : v ) { w.uv( i ); }
}
void get( Reader& r, us::ValuePath& v )
{
    readInto( r, v, []( Reader& rr, std::uint32_t& i ) { i = rr.u32(); } );
}

// ---------------------------------------------------------------------------
// Program and query vocabulary
// ---------------------------------------------------------------------------

void put( Writer& w, const us::PredicateKey& v )
{
    w.s( v.name );
    w.uv( v.arity );
    w.uv( v.module );
}
void get( Reader& r, us::PredicateKey& v )
{
    v.name = r.s();
    v.arity = r.u32();
    v.module = r.uv();
}

void put( Writer& w, const us::Origin& v )
{
    putEnum( w, v.kind );
    w.uv( v.module );
    w.s( v.file );
    w.uv( v.line );
    w.uv( v.column );
    w.uv( v.endLine );
}
void get( Reader& r, us::Origin& v )
{
    v.kind = r.e<us::Origin::Kind>( 5, "origin kind" );
    v.module = r.uv();
    v.file = r.s();
    v.line = r.u32();
    v.column = r.u32();
    v.endLine = r.u32();
}

void put( Writer& w, const us::ListingFilter& v )
{
    w.b( v.module.has_value() );
    if ( v.module ) { w.uv( *v.module ); }
    w.s( v.namePrefix );
    w.b( v.arity.has_value() );
    if ( v.arity ) { w.uv( *v.arity ); }
    w.b( v.includeBuiltins );
    w.b( v.includeSynthesized );
    w.uv( v.limit );
    w.uv( v.offset );
}
void get( Reader& r, us::ListingFilter& v )
{
    v.module.reset();
    if ( r.b() ) { v.module = r.uv(); }
    v.namePrefix = r.s();
    v.arity.reset();
    if ( r.b() ) { v.arity = r.u32(); }
    v.includeBuiltins = r.b();
    v.includeSynthesized = r.b();
    v.limit = r.u32();
    v.offset = r.u32();
}

void put( Writer& w, const us::CatalogueEntry& v )
{
    put( w, v.key );
    put( w, v.origin );
    w.uv( v.clauseCount );
    w.uv( v.generation );
}
void get( Reader& r, us::CatalogueEntry& v )
{
    get( r, v.key );
    get( r, v.origin );
    v.clauseCount = r.u32();
    v.generation = r.uv();
}

void put( Writer& w, const us::QueryOptions& v )
{
    w.uv( v.initialDemand );
    w.uv( v.initialTraceDemand );
    put( w, v.budget );
    w.b( v.trace );
    w.b( v.retain );
}
void get( Reader& r, us::QueryOptions& v )
{
    v.initialDemand = r.u32();
    v.initialTraceDemand = r.u32();
    get( r, v.budget );
    v.trace = r.b();
    v.retain = r.b();
}

void put( Writer& w, const us::SaveOptions& v )
{
    w.s( v.startupGoal );
    w.b( v.compact );
}
void get( Reader& r, us::SaveOptions& v )
{
    v.startupGoal = r.s();
    v.compact = r.b();
}

void put( Writer& w, const us::StackFrame& v )
{
    put( w, v.key );
    w.uv( v.depth );
    w.s( v.file );
    w.uv( v.line );
    put( w, v.goal );
}
void get( Reader& r, us::StackFrame& v )
{
    get( r, v.key );
    v.depth = r.u32();
    v.file = r.s();
    v.line = r.u32();
    get( r, v.goal );
}

void put( Writer& w, const us::ClauseSpan& v )
{
    w.uv( v.textLine );
    w.s( v.file );
    w.uv( v.line );
}
void get( Reader& r, us::ClauseSpan& v )
{
    v.textLine = r.u32();
    v.file = r.s();
    v.line = r.u32();
}

template <typename T>
void putVec( Writer& w, const std::vector<T>& v )
{
    w.uv( v.size() );
    for ( const T& x : v ) { put( w, x ); }
}
template <typename T>
void getVec( Reader& r, std::vector<T>& v )
{
    readInto( r, v, []( Reader& rr, T& x ) { get( rr, x ); } );
}

void putU32Vec( Writer& w, const std::vector<std::uint32_t>& v )
{
    w.uv( v.size() );
    for ( std::uint32_t x : v ) { w.uv( x ); }
}
void getU32Vec( Reader& r, std::vector<std::uint32_t>& v )
{
    readInto( r, v, []( Reader& rr, std::uint32_t& x ) { x = rr.u32(); } );
}

// -- the debug command --------------------------------------------------------

void put( Writer& w, const us::DebugCommand& v )
{
    w.uv( v.index() );
    std::visit( [ &w ]( const auto& c ) {
        using T = std::decay_t<decltype( c )>;
        if constexpr ( std::is_same_v<T, us::SetTrace> ) {
            w.uv( c.query );
            w.b( c.on );
        } else if constexpr ( std::is_same_v<T, us::AddBreakpoint>
                              || std::is_same_v<T, us::RemoveBreakpoint> ) {
            put( w, c.key );
        } else {
            // Step, StepOver, Continue, StackAt: a query, nothing else.
            w.uv( c.query );
        }
    }, v );
}
void get( Reader& r, us::DebugCommand& v )
{
    switch ( r.uv() ) {
    case 0: { us::SetTrace c; c.query = r.uv(); c.on = r.b(); v = c; break; }
    case 1: { us::AddBreakpoint c; get( r, c.key ); v = c; break; }
    case 2: { us::RemoveBreakpoint c; get( r, c.key ); v = c; break; }
    case 3: { us::Step c; c.query = r.uv(); v = c; break; }
    case 4: { us::StepOver c; c.query = r.uv(); v = c; break; }
    case 5: { us::Continue c; c.query = r.uv(); v = c; break; }
    case 6: { us::StackAt c; c.query = r.uv(); v = c; break; }
    default: throw WireError( "an unknown debug command" );
    }
    static_assert( std::variant_size_v<us::DebugCommand> == 7,
                   "a debug command was added: give it a case above" );
}

// ---------------------------------------------------------------------------
// Capabilities
// ---------------------------------------------------------------------------

void put( Writer& w, const us::Capabilities& v )
{
    w.s( v.coreName );
    w.s( v.coreVersion );
    w.s( v.location );
    w.b( v.debug );
    w.b( v.structuredSolutions );
    w.b( v.realDemand );
    w.b( v.realCancel );
    w.b( v.images );
    w.b( v.journal );
    w.b( v.compact );
    w.b( v.retention );
    w.b( v.history );
    w.uv( v.defaultListingPageSize );
    w.uv( v.resumeBufferEvents );
    putVec( w, v.builtins );
    w.uv( v.retainedQueries );
    w.uv( v.liveRequests );
}
void get( Reader& r, us::Capabilities& v )
{
    v.coreName = r.s();
    v.coreVersion = r.s();
    v.location = r.s();
    v.debug = r.b();
    v.structuredSolutions = r.b();
    v.realDemand = r.b();
    v.realCancel = r.b();
    v.images = r.b();
    v.journal = r.b();
    v.compact = r.b();
    v.retention = r.b();
    v.history = r.b();
    v.defaultListingPageSize = r.u32();
    v.resumeBufferEvents = r.u32();
    getVec( r, v.builtins );
    v.retainedQueries = r.uv();
    v.liveRequests = r.uv();
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

void put( Writer& w, const us::Started& v ) { w.uv( v.req ); }
void get( Reader& r, us::Started& v ) { v.req = r.uv(); }

void put( Writer& w, const us::Failed& v ) { w.uv( v.req ); w.s( v.reason ); w.b( v.fatal ); }
void get( Reader& r, us::Failed& v ) { v.req = r.uv(); v.reason = r.s(); v.fatal = r.b(); }

void put( Writer& w, const us::Defined& v )
{
    w.uv( v.req );
    w.uv( v.module );
    putVec( w, v.added );
    putVec( w, v.replaced );
    putU32Vec( w, v.replacedClauses );
    putVec( w, v.removed );
    w.uv( v.errorCount );
    w.uv( v.queriesRun );
}
void get( Reader& r, us::Defined& v )
{
    v.req = r.uv();
    v.module = r.uv();
    getVec( r, v.added );
    getVec( r, v.replaced );
    getU32Vec( r, v.replacedClauses );
    getVec( r, v.removed );
    v.errorCount = r.u32();
    v.queriesRun = r.u32();
}

void put( Writer& w, const us::Listing& v ) { w.uv( v.req ); putVec( w, v.entries ); w.b( v.more ); }
void get( Reader& r, us::Listing& v ) { v.req = r.uv(); getVec( r, v.entries ); v.more = r.b(); }

void put( Writer& w, const us::SourceText& v )
{
    w.uv( v.req );
    put( w, v.key );
    w.s( v.text );
    put( w, v.origin );
    putVec( w, v.clauses );
}
void get( Reader& r, us::SourceText& v )
{
    v.req = r.uv();
    get( r, v.key );
    v.text = r.s();
    get( r, v.origin );
    getVec( r, v.clauses );
}

void put( Writer& w, const us::Solution& v )
{
    w.uv( v.index );
    w.uv( v.bindings.size() );
    for ( const auto& b : v.bindings ) {
        w.s( b.first );
        put( w, b.second );
    }
}
void get( Reader& r, us::Solution& v )
{
    v.index = r.uv();
    readInto( r, v.bindings, []( Reader& rr, std::pair<std::string, us::Value>& b ) {
        b.first = rr.s();
        get( rr, b.second );
    } );
}

void put( Writer& w, const us::QueryStatus& v )
{
    putEnum( w, v.state );
    w.uv( v.produced );
    w.b( v.retained );
    w.s( v.detail );
}
void get( Reader& r, us::QueryStatus& v )
{
    v.state = r.e<us::QueryStatus::State>( 6, "query state" );
    v.produced = r.uv();
    v.retained = r.b();
    v.detail = r.s();
}

void put( Writer& w, const us::Expanded& v ) { w.uv( v.req ); put( w, v.path ); put( w, v.value ); }
void get( Reader& r, us::Expanded& v ) { v.req = r.uv(); get( r, v.path ); get( r, v.value ); }

void put( Writer& w, const us::TraceEvent& v )
{
    putEnum( w, v.kind );
    w.uv( v.depth );
    put( w, v.key );
    put( w, v.goal );
    putVec( w, v.stack );
    w.b( v.halted );
}
void get( Reader& r, us::TraceEvent& v )
{
    v.kind = r.e<us::TraceEvent::Kind>( 5, "trace port" );
    v.depth = r.u32();
    get( r, v.key );
    get( r, v.goal );
    getVec( r, v.stack );
    v.halted = r.b();
}

void put( Writer& w, const us::Output& v ) { w.s( v.stream ); w.s( v.text ); w.uv( v.droppedBytes ); }
void get( Reader& r, us::Output& v ) { v.stream = r.s(); v.text = r.s(); v.droppedBytes = r.uv(); }

void put( Writer& w, const us::Diagnostic& v )
{
    w.b( v.req.has_value() );
    if ( v.req ) { w.uv( *v.req ); }
    putEnum( w, v.sev );
    w.s( v.file );
    w.uv( v.line );
    w.uv( v.column );
    w.s( v.message );
    w.s( v.sourceLine );
}
void get( Reader& r, us::Diagnostic& v )
{
    v.req.reset();
    if ( r.b() ) { v.req = r.uv(); }
    v.sev = r.e<us::Severity>( 3, "severity" );
    v.file = r.s();
    v.line = r.u32();
    v.column = r.u32();
    v.message = r.s();
    v.sourceLine = r.s();
}

void put( Writer& w, const us::WorldChanged& v )
{
    w.uv( v.generation );
    w.uv( v.clauseCount );
    w.uv( v.predicateCount );
}
void get( Reader& r, us::WorldChanged& v )
{
    v.generation = r.uv();
    v.clauseCount = r.u32();
    v.predicateCount = r.u32();
}

void put( Writer& w, const us::Saved& v )
{
    w.uv( v.req );
    w.s( v.path );
    w.uv( v.generation );
    w.uv( v.modules );
    w.uv( v.changes );
    w.uv( v.bytes );
    w.s( v.journal );
    w.s( v.journalSetAside );
    w.b( v.compacted );
}
void get( Reader& r, us::Saved& v )
{
    v.req = r.uv();
    v.path = r.s();
    v.generation = r.uv();
    v.modules = r.u32();
    v.changes = r.u32();
    v.bytes = r.uv();
    v.journal = r.s();
    v.journalSetAside = r.s();
    v.compacted = r.b();
}

void put( Writer& w, const us::Loaded& v )
{
    w.uv( v.req );
    w.s( v.path );
    w.uv( v.generation );
    w.uv( v.modules );
    w.uv( v.changes );
    w.uv( v.errors );
    w.s( v.startupGoal );
    w.uv( v.startup );
    w.b( v.recovered );
    w.uv( v.droppedBytes );
    w.s( v.journal );
    w.s( v.journalSetAside );
}
void get( Reader& r, us::Loaded& v )
{
    v.req = r.uv();
    v.path = r.s();
    v.generation = r.uv();
    v.modules = r.u32();
    v.changes = r.u32();
    v.errors = r.u32();
    v.startupGoal = r.s();
    v.startup = r.uv();
    v.recovered = r.b();
    v.droppedBytes = r.uv();
    v.journal = r.s();
    v.journalSetAside = r.s();
}

void put( Writer& w, const us::Journaling& v ) { w.uv( v.req ); w.s( v.path ); w.s( v.setAside ); }
void get( Reader& r, us::Journaling& v ) { v.req = r.uv(); v.path = r.s(); v.setAside = r.s(); }

void put( Writer& w, const us::JournalFound& v )
{
    w.uv( v.req );
    w.s( v.path );
    w.uv( v.bytes );
    w.s( v.modified );
    w.b( v.readable );
    w.s( v.why );
    w.uv( v.modules );
    w.uv( v.changes );
    w.uv( v.droppedBytes );
}
void get( Reader& r, us::JournalFound& v )
{
    v.req = r.uv();
    v.path = r.s();
    v.bytes = r.uv();
    v.modified = r.s();
    v.readable = r.b();
    v.why = r.s();
    v.modules = r.u32();
    v.changes = r.u32();
    v.droppedBytes = r.uv();
}

void put( Writer& w, const us::ModuleFile& v ) { w.s( v.file ); putEnum( w, v.state ); }
void get( Reader& r, us::ModuleFile& v )
{
    v.file = r.s();
    v.state = r.e<us::ModuleFile::State>( 3, "module file state" );
}

void put( Writer& w, const us::Change& v )
{
    putEnum( w, v.kind );
    w.uv( v.id );
    w.uv( v.generation );
    put( w, v.origin );
    putEnum( w, v.policy );
    w.s( v.text );
    w.uv( v.errors );
    put( w, v.key );
    put( w, v.fact );
    w.uv( v.clauses );
}
void get( Reader& r, us::Change& v )
{
    v.kind = r.e<us::Change::Kind>( 4, "change kind" );
    v.id = r.u32();
    v.generation = r.uv();
    get( r, v.origin );
    v.policy = r.e<us::OverwritePolicy>( 3, "overwrite policy" );
    v.text = r.s();
    v.errors = r.u32();
    get( r, v.key );
    get( r, v.fact );
    v.clauses = r.u32();
}

void put( Writer& w, const us::History& v )
{
    w.uv( v.req );
    w.uv( v.generation );
    putVec( w, v.files );
    putVec( w, v.changes );
    w.uv( v.total );
}
void get( Reader& r, us::History& v )
{
    v.req = r.uv();
    v.generation = r.uv();
    getVec( r, v.files );
    getVec( r, v.changes );
    v.total = r.u32();
}

void put( Writer& w, const us::StartupSet& v ) { w.uv( v.req ); w.s( v.goal ); }
void get( Reader& r, us::StartupSet& v ) { v.req = r.uv(); v.goal = r.s(); }

void put( Writer& w, const us::Event& v )
{
    w.uv( v.header.seq );
    w.uv( v.header.worldGeneration );
    w.b( v.header.query.has_value() );
    if ( v.header.query ) { w.uv( *v.header.query ); }
    w.uv( v.header.querySeq );
    w.uv( v.body.index() );
    std::visit( [ &w ]( const auto& body ) { put( w, body ); }, v.body );
}

/** Read alternative `I` of the event body, if it is the one `index` names. */
template <std::size_t I>
void getBodyAt( Reader& r, std::uint64_t index, us::EventBody& body )
{
    if constexpr ( I < std::variant_size_v<us::EventBody> ) {
        if ( index == I ) {
            std::variant_alternative_t<I, us::EventBody> alt;
            get( r, alt );
            body = std::move( alt );
            return;
        }
        getBodyAt<I + 1>( r, index, body );
    } else {
        throw WireError( "an unknown event" );
    }
}

void get( Reader& r, us::Event& v )
{
    v.header.seq = r.uv();
    v.header.worldGeneration = r.uv();
    v.header.query.reset();
    if ( r.b() ) { v.header.query = r.uv(); }
    v.header.querySeq = r.uv();
    getBodyAt<0>( r, r.uv(), v.body );
}

// ---------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------

void put( Writer& w, const Define& v ) { w.s( v.text ); put( w, v.origin ); putEnum( w, v.policy ); }
void get( Reader& r, Define& v )
{
    v.text = r.s();
    get( r, v.origin );
    v.policy = r.e<us::OverwritePolicy>( 3, "overwrite policy" );
}

void put( Writer& w, const Undefine& v ) { put( w, v.key ); w.uv( v.scope ); }
void get( Reader& r, Undefine& v ) { get( r, v.key ); v.scope = r.uv(); }

void put( Writer& w, const ListingQ& v ) { put( w, v.filter ); }
void get( Reader& r, ListingQ& v ) { get( r, v.filter ); }

void put( Writer& w, const Source& v ) { put( w, v.key ); }
void get( Reader& r, Source& v ) { get( r, v.key ); }

void put( Writer& w, const Solve& v ) { w.s( v.goalText ); put( w, v.options ); }
void get( Reader& r, Solve& v ) { v.goalText = r.s(); get( r, v.options ); }

void put( Writer& w, const Demand& v ) { w.uv( v.query ); putEnum( w, v.stream ); w.uv( v.n ); }
void get( Reader& r, Demand& v )
{
    v.query = r.uv();
    v.stream = r.e<us::Stream>( 2, "stream" );
    v.n = r.u32();
}

void put( Writer& w, const Cancel& v ) { w.uv( v.query ); }
void get( Reader& r, Cancel& v ) { v.query = r.uv(); }

void put( Writer& w, const Release& v ) { w.uv( v.query ); }
void get( Reader& r, Release& v ) { v.query = r.uv(); }

void put( Writer& w, const Inspect& v )
{
    w.uv( v.query );
    w.uv( v.solutionIndex );
    put( w, v.path );
    put( w, v.budget );
}
void get( Reader& r, Inspect& v )
{
    v.query = r.uv();
    v.solutionIndex = r.uv();
    get( r, v.path );
    get( r, v.budget );
}

void put( Writer& w, const Save& v ) { w.s( v.path ); put( w, v.options ); }
void get( Reader& r, Save& v ) { v.path = r.s(); get( r, v.options ); }

void put( Writer& w, const Load& v ) { w.s( v.path ); }
void get( Reader& r, Load& v ) { v.path = r.s(); }

void put( Writer& w, const Insert& v ) { w.s( v.path ); putEnum( w, v.policy ); }
void get( Reader& r, Insert& v )
{
    v.path = r.s();
    v.policy = r.e<us::OverwritePolicy>( 3, "overwrite policy" );
}

void put( Writer& w, const Journal& v ) { w.s( v.path ); putEnum( w, v.found ); }
void get( Reader& r, Journal& v )
{
    v.path = r.s();
    v.found = r.e<us::FoundJournal>( 3, "found-journal choice" );
}

void put( Writer& w, const Debug& v ) { put( w, v.command ); }
void get( Reader& r, Debug& v ) { get( r, v.command ); }

void put( Writer& w, const HistoryQ& v ) { w.uv( v.filter.offset ); w.uv( v.filter.limit ); }
void get( Reader& r, HistoryQ& v ) { v.filter.offset = r.u32(); v.filter.limit = r.u32(); }

void put( Writer& w, const Startup& v ) { w.s( v.goal ); }
void get( Reader& r, Startup& v ) { v.goal = r.s(); }

template <std::size_t I>
void getRequestAt( Reader& r, std::uint64_t index, RequestBody& body )
{
    if constexpr ( I < std::variant_size_v<RequestBody> ) {
        if ( index == I ) {
            std::variant_alternative_t<I, RequestBody> alt;
            get( r, alt );
            body = std::move( alt );
            return;
        }
        getRequestAt<I + 1>( r, index, body );
    } else {
        throw WireError( "an unknown request" );
    }
}

// ---------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------

// Tags: one byte, and the two directions never share one, so a message sent
// the wrong way round is an error rather than a misreading.
enum Tag : std::uint8_t {
    TagHello = 1,
    TagRequest = 2,
    TagSubscribe = 3,
    TagSync = 4,
    TagClose = 5,
    TagWelcome = 101,
    TagRefused = 102,
    TagEvent = 103,
    TagSettled = 104,
    TagSubscribed = 105,
    TagAck = 106
};

template <typename Message, typename Fill>
bool decodeWith( const std::string& payload, Message& out, std::string& error, Fill fill )
{
    try {
        Reader r( payload );
        fill( r, out );
        if ( !r.atEnd() ) {
            throw WireError( "the message has bytes after its end" );
        }
        return true;
    } catch ( const WireError& e ) {
        error = e.what();
        return false;
    }
}

} // namespace

std::string encode( const ClientMessage& message )
{
    Writer w;
    std::visit( [ &w ]( const auto& m ) {
        using T = std::decay_t<decltype( m )>;
        if constexpr ( std::is_same_v<T, Hello> ) {
            w.u8( TagHello );
            w.s( m.magic );
            w.uv( m.version );
            w.s( m.token );
            w.uv( m.session );
            w.uv( m.client );
        } else if constexpr ( std::is_same_v<T, Request> ) {
            w.u8( TagRequest );
            w.uv( m.cseq );
            w.uv( m.id );
            w.uv( m.body.index() );
            std::visit( [ &w ]( const auto& b ) { put( w, b ); }, m.body );
        } else if constexpr ( std::is_same_v<T, Subscribe> ) {
            w.u8( TagSubscribe );
            w.uv( m.token );
            w.uv( m.resumeFrom );
            w.b( m.resume );
        } else if constexpr ( std::is_same_v<T, Sync> ) {
            w.u8( TagSync );
            w.uv( m.token );
            w.b( m.quiet );
        } else {
            static_assert( std::is_same_v<T, Close>, "a client message without a case" );
            w.u8( TagClose );
            w.uv( m.cseq );
        }
    }, message );
    return w.bytes;
}

std::string encode( const ServerMessage& message )
{
    Writer w;
    std::visit( [ &w ]( const auto& m ) {
        using T = std::decay_t<decltype( m )>;
        if constexpr ( std::is_same_v<T, Welcome> ) {
            w.u8( TagWelcome );
            w.uv( m.version );
            w.uv( m.session );
            w.b( m.resumed );
            w.uv( m.received );
            w.uv( m.seq );
            put( w, m.caps );
        } else if constexpr ( std::is_same_v<T, Refused> ) {
            w.u8( TagRefused );
            w.s( m.reason );
        } else if constexpr ( std::is_same_v<T, us::Event> ) {
            w.u8( TagEvent );
            put( w, m );
        } else if constexpr ( std::is_same_v<T, Settled> ) {
            w.u8( TagSettled );
            w.uv( m.token );
            w.uv( m.seq );
            put( w, m.caps );
        } else if constexpr ( std::is_same_v<T, Subscribed> ) {
            w.u8( TagSubscribed );
            w.uv( m.token );
            w.uv( m.from );
        } else {
            static_assert( std::is_same_v<T, Ack>, "a server message without a case" );
            w.u8( TagAck );
            w.uv( m.cseq );
        }
    }, message );
    return w.bytes;
}

bool decode( const std::string& payload, ClientMessage& out, std::string& error )
{
    return decodeWith( payload, out, error, []( Reader& r, ClientMessage& m ) {
        switch ( r.u8() ) {
        case TagHello: {
            Hello h;
            h.magic = r.s();
            h.version = r.u32();
            h.token = r.s();
            h.session = r.uv();
            h.client = r.uv();
            m = h;
            break;
        }
        case TagRequest: {
            Request q;
            q.cseq = r.uv();
            q.id = r.uv();
            getRequestAt<0>( r, r.uv(), q.body );
            m = std::move( q );
            break;
        }
        case TagSubscribe: {
            Subscribe s;
            s.token = r.uv();
            s.resumeFrom = r.uv();
            s.resume = r.b();
            m = s;
            break;
        }
        case TagSync: {
            Sync s;
            s.token = r.uv();
            s.quiet = r.b();
            m = s;
            break;
        }
        case TagClose: {
            Close c;
            c.cseq = r.uv();
            m = c;
            break;
        }
        default:
            throw WireError( "not a message a client sends" );
        }
    } );
}

bool decode( const std::string& payload, ServerMessage& out, std::string& error )
{
    return decodeWith( payload, out, error, []( Reader& r, ServerMessage& m ) {
        switch ( r.u8() ) {
        case TagWelcome: {
            Welcome wl;
            wl.version = r.u32();
            wl.session = r.uv();
            wl.resumed = r.b();
            wl.received = r.uv();
            wl.seq = r.uv();
            get( r, wl.caps );
            m = std::move( wl );
            break;
        }
        case TagRefused: {
            Refused f;
            f.reason = r.s();
            m = f;
            break;
        }
        case TagEvent: {
            us::Event e;
            get( r, e );
            m = std::move( e );
            break;
        }
        case TagSettled: {
            Settled s;
            s.token = r.uv();
            s.seq = r.uv();
            get( r, s.caps );
            m = std::move( s );
            break;
        }
        case TagSubscribed: {
            Subscribed s;
            s.token = r.uv();
            s.from = r.uv();
            m = s;
            break;
        }
        case TagAck: {
            Ack a;
            a.cseq = r.uv();
            m = a;
            break;
        }
        default:
            throw WireError( "not a message a server sends" );
        }
    } );
}

} // namespace remote
} // namespace unify
} // namespace vault
