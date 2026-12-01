/**
 * @file vault-unify-image.cpp
 *
 * See the header for the format. This file decides, for each change-log
 * entry, what it becomes in the image; then writes it.
 */

#include "vault-unify-image.hpp"
#include "vault-unify-term-print.hpp"

#include <boost/filesystem.hpp>

#include <cerrno>
#include <map>
#include <cstdio>
#include <cstring>

#if defined( _WIN32 )
#include <io.h>
#else
#include <unistd.h>
#endif

namespace vault {
namespace unify {

// ---------------------------------------------------------------------------
// SHA-256, FIPS 180-4
// ---------------------------------------------------------------------------

namespace {

const uint32_t kSha256K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

inline uint32_t rotr( uint32_t x, int n ) { return ( x >> n ) | ( x << ( 32 - n ) ); }

void sha256Block( uint32_t h[8], const unsigned char* p )
{
    uint32_t w[64];
    for( int i = 0; i < 16; ++i ) {
        w[i] = ( (uint32_t) p[4 * i] << 24 ) | ( (uint32_t) p[4 * i + 1] << 16 )
             | ( (uint32_t) p[4 * i + 2] << 8 ) | (uint32_t) p[4 * i + 3];
    }
    for( int i = 16; i < 64; ++i ) {
        const uint32_t s0 = rotr( w[i - 15], 7 ) ^ rotr( w[i - 15], 18 ) ^ ( w[i - 15] >> 3 );
        const uint32_t s1 = rotr( w[i - 2], 17 ) ^ rotr( w[i - 2], 19 ) ^ ( w[i - 2] >> 10 );
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], k = h[7];
    for( int i = 0; i < 64; ++i ) {
        const uint32_t S1 = rotr( e, 6 ) ^ rotr( e, 11 ) ^ rotr( e, 25 );
        const uint32_t ch = ( e & f ) ^ ( ~e & g );
        const uint32_t t1 = k + S1 + ch + kSha256K[i] + w[i];
        const uint32_t S0 = rotr( a, 2 ) ^ rotr( a, 13 ) ^ rotr( a, 22 );
        const uint32_t maj = ( a & b ) ^ ( a & c ) ^ ( b & c );
        const uint32_t t2 = S0 + maj;
        k = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

} // namespace


std::string sha256Hex( const std::string& bytes )
{
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    const unsigned char* p = (const unsigned char*) bytes.data();
    const uint64_t n = bytes.size();
    uint64_t i = 0;
    for( ; i + 64 <= n; i += 64 ) {
        sha256Block( h, p + i );
    }
    unsigned char tail[128];
    const size_t rest = (size_t) ( n - i );
    std::memcpy( tail, p + i, rest );
    tail[rest] = 0x80;
    const size_t padded = rest + 1 + 8 <= 64 ? 64 : 128;
    std::memset( tail + rest + 1, 0, padded - rest - 1 );
    const uint64_t bits = n * 8;
    for( int j = 0; j < 8; ++j ) {
        tail[padded - 1 - j] = (unsigned char) ( bits >> ( 8 * j ) );
    }
    sha256Block( h, tail );
    if( padded == 128 ) {
        sha256Block( h, tail + 64 );
    }
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    for( int j = 0; j < 8; ++j ) {
        for( int s = 28; s >= 0; s -= 4 ) {
            out += kHex[ ( h[j] >> s ) & 0xf ];
        }
    }
    return out;
}


// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

namespace {

std::string quoted( const std::string& s )
{
    static const char kHex[] = "0123456789abcdef";
    std::string out = "\"";
    for( size_t i = 0; i < s.size(); ++i ) {
        const unsigned char c = (unsigned char) s[i];
        if( c == '"' || c == '\\' ) {
            out += '\\';
            out += (char) c;
        } else if( c < 0x20 || c == 0x7f ) {
            out += "\\x";
            out += kHex[ c >> 4 ];
            out += kHex[ c & 0xf ];
        } else {
            out += (char) c;
        }
    }
    return out + "\"";
}

bool identifier( const std::string& s )
{
    if( s.empty() ) {
        return false;
    }
    for( size_t i = 0; i < s.size(); ++i ) {
        const char c = s[i];
        const bool letter = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || c == '_';
        const bool digit = c >= '0' && c <= '9';
        if( !letter && !( digit && i > 0 ) ) {
            return false;
        }
    }
    return true;
}

std::string keyOf( const std::string& name, int arity )
{
    return ( identifier( name ) ? name : quoted( name ) ) + "/" + std::to_string( arity );
}

std::string keyOf( const Clause* pClause )
{
    const ConsTerm* pHead = pClause ? pClause->leftHandTerm() : NULL;
    if( !pHead ) {
        return "?/0";
    }
    return keyOf( pHead->getName().value(), pHead->getArity() );
}

uint32_t countLines( const std::string& body )
{
    uint32_t n = 0;
    for( size_t i = 0; i < body.size(); ++i ) {
        if( body[i] == '\n' ) { ++n; }
    }
    if( !body.empty() && body[ body.size() - 1 ] != '\n' ) {
        ++n;
    }
    return n;
}

/** A body, framed: its bytes, then a newline if it lacks one. */
void appendBody( std::string& out, const std::string& body )
{
    out += body;
    if( !body.empty() && body[ body.size() - 1 ] != '\n' ) {
        out += '\n';
    }
}

/** The magic, the `@meta` lines and the `@startup`. */
void writeHead( std::string& out, const ImageMeta& meta, uint64_t generation )
{
    out += "#!ufy-image 1\n";
    if( !meta.engine.empty() ) {
        out += "@meta engine " + quoted( meta.engine ) + "\n";
    }
    if( !meta.created.empty() ) {
        out += "@meta created " + quoted( meta.created ) + "\n";
    }
    out += "@meta generation " + std::to_string( generation ) + "\n";
    if( !meta.startupGoal.empty() ) {
        out += "@startup " + meta.startupGoal + "\n";
    }
}

/** What an entry becomes in the image. */
enum Role { DROPPED, MODULE_BLOCK, CHANGE };

} // namespace


namespace {

/** renderImage(), saying also which module each entry became (0: none). */
bool renderLog( const std::vector<ChangeEntry>& log, uint64_t generation,
                const ImageMeta& meta, std::string& out, std::string& why,
                ImageStats* pStats, std::vector<uint32_t>* pModuleOf )
{
    out.clear();
    why.clear();
    const size_t n = log.size();

    if( meta.startupGoal.find_first_of( "\r\n" ) != std::string::npos ) {
        why = "the startup goal must be one line";
        return false;
    }

    /*
     * A text that appended nothing and imported nothing changed nothing --
     * a line that was only a query, or only a comment -- and is left out.
     * An imported text is kept whatever it held: it made the file imported,
     * and a load that left it out would read the file again at the next
     * `import`, or fail to find it at the one replayed. Imports come after
     * the text that read them, so one pass from the end settles it.
     */
    std::vector<bool> keep( n + 1, true );
    {
        std::vector<bool> nonEmpty( n + 1, false );
        for( size_t id = n; id >= 1; --id ) {
            const ChangeEntry& e = log[id - 1];
            if( e.kind != ChangeEntry::TEXT ) {
                continue;
            }
            if( e.open ) {
                why = "a text is still being parsed";
                return false;
            }
            if( e.clauses > 0 || e.duringEntry ) {
                nonEmpty[id] = true;
            }
            keep[id] = nonEmpty[id];
            if( nonEmpty[id] && e.duringEntry ) {
                nonEmpty[ e.duringEntry ] = true;
            }
        }
    }

    /*
     * Where each kept entry happened, after leaving texts out: an entry made
     * during a text that was left out happened where that text happened.
     */
    std::vector<uint32_t> during( n + 1, 0 ), after( n + 1, 0 );
    for( size_t id = 1; id <= n; ++id ) {
        uint32_t d = log[id - 1].duringEntry;
        uint32_t a = log[id - 1].duringAfter;
        while( d && !keep[d] ) {
            a = log[d - 1].duringAfter;
            d = log[d - 1].duringEntry;
        }
        during[id] = d;
        after[id] = a;
    }

    /*
     * Roles. The modules are the module texts the world was built from
     * before anything else changed it, plus every text an import read;
     * everything else is a change, in order. A change made DURING one of
     * those modules -- a query the module launched, asserting while the
     * parser went on -- does not end that run: it is anchored inside it.
     */
    std::vector<Role> role( n + 1, DROPPED );
    std::vector<uint32_t> number( n + 1, 0 );
    uint32_t modules = 0, changes = 0;
    bool prefix = true;
    for( size_t id = 1; id <= n; ++id ) {
        const ChangeEntry& e = log[id - 1];
        if( !keep[id] ) {
            continue;
        }
        if( e.kind == ChangeEntry::TEXT && during[id] ) {
            role[id] = MODULE_BLOCK;           // an import
        } else if( e.kind == ChangeEntry::TEXT && prefix && e.moduleText
                   && e.policy == ChangeEntry::APPEND ) {
            role[id] = MODULE_BLOCK;
        } else {
            role[id] = CHANGE;
            if( !during[id] ) {
                prefix = false;
            }
        }
        number[id] = role[id] == MODULE_BLOCK ? ++modules : ++changes;
    }

    std::vector<std::vector<uint32_t> > imports( n + 1 );
    for( size_t id = 1; id <= n; ++id ) {
        if( log[id - 1].kind == ChangeEntry::TEXT && role[id] == MODULE_BLOCK
            && during[id] ) {
            imports[ during[id] ].push_back( number[id] );
        }
    }

    /*
     * Where a change and an import happened at the same point of a text --
     * the same clause count -- the clauses say nothing of which came
     * first, and it matters when the file defines what the change asserts.
     * So such a change names the first import after it there: `before
     * module N`. One pass from the end, keeping the latest import seen at
     * each point.
     */
    std::vector<uint32_t> beforeModule( n + 1, 0 );
    {
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> nextImport;
        for( size_t id = n; id >= 1; --id ) {
            if( role[id] == DROPPED || !during[id] ) {
                continue;
            }
            const std::pair<uint32_t, uint32_t> at( during[id], after[id] );
            if( log[id - 1].kind == ChangeEntry::TEXT ) {
                nextImport[ at ] = number[id];
            } else {
                std::map<std::pair<uint32_t, uint32_t>, uint32_t>::const_iterator it
                    = nextImport.find( at );
                if( it != nextImport.end() ) {
                    beforeModule[id] = it->second;
                }
            }
        }
    }

    // `module 3` or `change 7`: how an entry is named from elsewhere.
    struct Ref {
        static std::string of( Role r, uint32_t num ) {
            return std::string( r == MODULE_BLOCK ? "module " : "change " )
                + std::to_string( num );
        }
    };

    writeHead( out, meta, generation );

    std::string modulesText, changesText;
    for( size_t id = 1; id <= n; ++id ) {
        const ChangeEntry& e = log[id - 1];
        if( role[id] == DROPPED ) {
            continue;
        }
        std::string& dst = role[id] == MODULE_BLOCK ? modulesText : changesText;
        std::string anchor;
        if( during[id] && e.kind != ChangeEntry::TEXT ) {
            anchor = " during " + Ref::of( role[ during[id] ], number[ during[id] ] )
                   + " after " + std::to_string( after[id] );
            if( beforeModule[id] ) {
                anchor += " before module " + std::to_string( beforeModule[id] );
            }
        }

        if( e.kind == ChangeEntry::TEXT ) {
            const std::string& text = e.text ? *e.text : std::string();
            size_t lead = 0;
            while( lead < text.size() && text[lead] == '\n' ) { ++lead; }
            const std::string body = text.substr( lead );
            std::string header = role[id] == MODULE_BLOCK
                ? "@module " + std::to_string( number[id] )
                : "@change " + std::to_string( number[id] )
                      + " gen " + std::to_string( e.generation ) + " define";
            header += " origin " + quoted( e.uri );
            if( role[id] == CHANGE ) {
                header += std::string( " kind " ) + ( e.moduleText ? "module" : "transcript" );
                header += std::string( " policy " )
                    + ( e.policy == ChangeEntry::REPLACE_PREDICATES
                            ? "replace-predicates" : "append" );
            }
            header += " line " + std::to_string( lead + 1 )
                    + " bytes " + std::to_string( body.size() )
                    + " lines " + std::to_string( countLines( body ) );
            if( role[id] == MODULE_BLOCK ) {
                header += " digest " + quoted( "sha256:" + sha256Hex( body ) );
            }
            if( e.errors ) {
                header += " errors " + std::to_string( e.errors );
            }
            if( during[id] ) {
                header += " imported-by "
                        + Ref::of( role[ during[id] ], number[ during[id] ] );
            }
            for( size_t a = 0; a < e.aliases.size(); ++a ) {
                header += " alias " + quoted( e.aliases[a] );
            }
            if( !imports[id].empty() ) {
                header += " imports";
                for( size_t m = 0; m < imports[id].size(); ++m ) {
                    header += " " + std::to_string( imports[id][m] );
                }
            }
            dst += header + "\n";
            appendBody( dst, body );
            dst += role[id] == MODULE_BLOCK ? "@end-module\n" : "@end-change\n";
            continue;
        }

        const std::string head = "@change " + std::to_string( number[id] )
                               + " gen " + std::to_string( e.generation );
        if( e.kind == ChangeEntry::ASSERT ) {
            std::string fact, whyNot;
            if( !printGroundFact( e.pClause->leftHandTerm(), fact, whyNot ) ) {
                why = "the fact asserted at generation "
                    + std::to_string( e.generation ) + ", "
                    + e.pClause->leftHandTerm()->toString()
                    + ", cannot be written: " + whyNot;
                return false;
            }
            dst += head + " assert keys " + keyOf( e.pClause ) + anchor + "\n";
            dst += fact + "\n";
            dst += "@end-change\n";
        } else if( e.kind == ChangeEntry::RETRACT ) {
            /* The target was logged before this entry, so t < id; 0, for
             * a clause no entry appended, is never kept. */
            const uint32_t t = e.targetEntry;
            if( role[t] == DROPPED ) {
                why = "the clause retracted at generation "
                    + std::to_string( e.generation ) + ", "
                    + e.pClause->toString()
                    + ", was not appended by any recorded text or assert";
                return false;
            }
            std::string from = Ref::of( role[t], number[t] );
            if( log[t - 1].kind == ChangeEntry::TEXT ) {
                from += " clause " + std::to_string( e.targetOrdinal );
            }
            dst += head + " retract keys " + keyOf( e.pClause )
                 + " from " + from + anchor + "\n";
            /* Only for a reader, and unframed: a line of it that began
             * with `@` -- inside a block comment, a string -- could read
             * as the terminator, so such a source is printed instead. A
             * clause's own first line never begins with one. */
            const std::string& source = e.pClause->getOrigin().sourceText;
            std::string fact, whyNot;
            if( !source.empty() && source.find( "\n@" ) == std::string::npos ) {
                appendBody( dst, source );
            } else if( printGroundFact( e.pClause->leftHandTerm(), fact, whyNot ) ) {
                dst += fact + "\n";
            }
            dst += "@end-change\n";
        } else {
            dst += head + " undefine keys " + keyOf( e.name, e.arity ) + anchor + "\n";
            dst += "@end-change\n";
        }
    }

    if( !modulesText.empty() ) {
        out += "\n" + modulesText;
    }
    out += "\n@changes\n" + changesText + kImageEnd;

    if( pStats ) {
        pStats->modules = modules;
        pStats->changes = changes;
    }
    if( pModuleOf ) {
        pModuleOf->assign( n + 1, 0 );
        for( size_t id = 1; id <= n; ++id ) {
            if( role[id] == MODULE_BLOCK ) {
                ( *pModuleOf )[id] = number[id];
            }
        }
    }
    return true;
}

} // namespace


bool renderImage( const std::vector<ChangeEntry>& log, uint64_t generation,
                  const ImageMeta& meta, std::string& out,
                  std::string& why, ImageStats* pStats )
{
    return renderLog( log, generation, meta, out, why, pStats, NULL );
}


// ---------------------------------------------------------------------------
// Compaction -- `save --compact`, gate G4.14
// ---------------------------------------------------------------------------

namespace {

typedef std::pair<std::string, int> PredKey;

/** A clause a module's text holds: where, and what becomes of it. */
struct Span {
    enum Action { KEEP, DELETE, REPLACE };
    Span() : begin( 0 ), end( 0 ), action( DELETE ) {}
    PredKey     key;
    size_t      begin;
    size_t      end;
    Action      action;
    std::string before;        //!< KEEP: written in front of it, ending in a newline
    std::string after;         //!< KEEP: written after it, starting with one
    std::string replacement;   //!< REPLACE
};

/** A predicate as the snapshot has it. */
struct Predicate {
    std::vector<const Clause*> live;        //!< in trial order
    const Clause*              firstInModule;
    Predicate() : firstInModule( NULL ) {}
};

/**
 * What a clause is written as: its own text, or an asserted fact printed.
 * An asserted clause has its ASSERT entry in the log, which renderLog()
 * has printed already -- a fact that does not print never gets this far.
 */
std::string clauseText( const Clause* pClause )
{
    const ClauseOrigin& origin = pClause->getOrigin();
    if( origin.kind != ClauseOrigin::ASSERTED ) {
        return origin.sourceText;
    }
    std::string fact, whyNot;
    printGroundFact( pClause->leftHandTerm(), fact, whyNot );
    return fact;
}

bool blank( char c )
{
    return c == ' ' || c == '\t' || c == '\r';
}

/** Whether nothing but blank space follows `at` on its line. */
bool restOfLineBlank( const std::string& text, size_t at )
{
    for( ; at < text.size() && text[at] != '\n'; ++at ) {
        if( !blank( text[at] ) ) {
            return false;
        }
    }
    return true;
}

/**
 * Where the code of the clause at [begin, end) starts: past the comments
 * its text begins with, which the parser gave it because they stood in
 * front of it (see the runtime context's clauseTextEnd()).
 */
size_t codeStart( const std::string& text, size_t begin, size_t end )
{
    size_t i = begin;
    while( i < end ) {
        if( blank( text[i] ) || text[i] == '\n' ) {
            ++i;
        } else if( text.compare( i, 2, "//" ) == 0 ) {
            while( i < end && text[i] != '\n' ) {
                ++i;
            }
        } else if( text.compare( i, 2, "/*" ) == 0 ) {
            const size_t close = text.find( "*/", i + 2 );
            i = close == std::string::npos ? end : close + 2;
        } else {
            break;
        }
    }
    return i;
}

std::string joined( const std::vector<std::string>& texts )
{
    std::string out;
    for( size_t i = 0; i < texts.size(); ++i ) {
        out += ( i ? "\n" : "" ) + texts[i];
    }
    return out;
}

/**
 * A module's text with what its spans say done to it. Whatever is not a
 * clause -- imports, queries, comments between, blank lines -- is kept as
 * it was. A clause deleted takes its line with it when it had the line to
 * itself, and otherwise the blank space between it and its neighbour on
 * the line. It takes the comments in front of it too -- they were about
 * it -- unless the next clause the text keeps is of the same predicate:
 * then they introduced the definition, which is still there. Text
 * written where something else follows on the line ends the line, since
 * the text may end in a `//` comment.
 */
std::string edited( const std::string& text, const std::vector<Span>& spans )
{
    std::string out;
    size_t pos = 0;
    for( size_t i = 0; i < spans.size(); ++i ) {
        const Span& s = spans[i];
        size_t begin = s.begin;
        if( s.action == Span::DELETE ) {
            size_t next = i + 1;
            while( next < spans.size() && spans[next].key == s.key
                   && spans[next].action == Span::DELETE ) {
                ++next;
            }
            if( next < spans.size() && spans[next].key == s.key ) {
                begin = codeStart( text, s.begin, s.end );
            }
        }
        out.append( text, pos, begin - pos );
        pos = s.end;
        if( s.action == Span::KEEP ) {
            out += s.before;
            out.append( text, s.begin, s.end - s.begin );
            out += s.after;
            if( !s.after.empty() && !restOfLineBlank( text, s.end ) ) {
                out += '\n';
            }
        } else if( s.action == Span::REPLACE ) {
            out += s.replacement;
            if( !restOfLineBlank( text, s.end ) ) {
                out += '\n';
            }
        } else {
            size_t k = out.size();
            while( k > 0 && blank( out[k - 1] ) ) {
                --k;
            }
            size_t j = s.end;
            while( j < text.size() && blank( text[j] ) ) {
                ++j;
            }
            const bool lineStart = k == 0 || out[k - 1] == '\n';
            const bool lineEnd = j == text.size() || text[j] == '\n';
            if( lineStart && lineEnd ) {
                out.resize( k );
                pos = j < text.size() ? j + 1 : j;
            } else if( lineStart ) {
                pos = j;
            } else {
                out.resize( k );
            }
        }
    }
    out.append( text, pos, std::string::npos );
    return out;
}

} // namespace


bool renderCompactImage( const std::vector<ChangeEntry>& log, uint64_t generation,
                         const std::vector<SnapshotClause>& clauses,
                         const ImageMeta& meta, const std::string& sessionOrigin,
                         std::string& out, std::string& why, ImageStats* pStats )
{
    out.clear();
    why.clear();

    /*
     * The image as `save` writes it, read back: its modules, numbered as
     * there, are what compaction edits. Everything renderImage() refuses,
     * this refuses too.
     */
    std::string full;
    std::vector<uint32_t> moduleOf;
    if( !renderLog( log, generation, meta, full, why, NULL, &moduleOf ) ) {
        return false;
    }
    Image image;
    if( !readImage( full, image, why ) ) {
        return false;
    }
    const size_t moduleCount = image.modules.size();

    /*
     * Every clause, by predicate, in trial order; and each module's own
     * clauses in the order its text has them, which is the order it
     * appended them. Builtins and desugarings are not the user's text: a
     * desugaring is made again from the clause it came from.
     */
    std::map<PredKey, Predicate> predicates;
    std::vector<PredKey> order;   // by first live clause
    std::vector<std::vector<const Clause*> > ofModule( moduleCount + 1 );
    for( size_t i = 0; i < clauses.size(); ++i ) {
        const Clause* pClause = clauses[i].pClause;
        const ClauseOrigin& origin = pClause->getOrigin();
        if( origin.isInternal() ) {
            continue;
        }
        const ConsTerm* pHead = pClause->leftHandTerm();
        const PredKey key( pHead->getName().value(), pHead->getArity() );
        Predicate& p = predicates[key];
        const uint32_t m = moduleOf[ origin.changeEntry ];
        if( m ) {
            ofModule[m].push_back( pClause );
            if( !p.firstInModule ) {
                p.firstInModule = pClause;
            }
        }
        if( clauses[i].live ) {
            if( p.live.empty() ) {
                order.push_back( key );
            }
            p.live.push_back( pClause );
        }
    }

    /* Where each of them is: its text, looked for from where the last one ended. */
    std::vector<std::vector<Span> > spans( moduleCount + 1 );
    std::map<const Clause*, std::pair<uint32_t, size_t> > where;
    for( uint32_t m = 1; m <= moduleCount; ++m ) {
        const std::string text = image.modules[m - 1].text();
        size_t cursor = 0;
        for( size_t i = 0; i < ofModule[m].size(); ++i ) {
            const std::string& source = ofModule[m][i]->getOrigin().sourceText;
            const size_t at = text.find( source, cursor );
            if( at == std::string::npos ) {
                why = "the text of " + ofModule[m][i]->toString() + " is not where module "
                    + std::to_string( m ) + ", " + quoted( image.modules[m - 1].origin )
                    + ", has it";
                return false;
            }
            const ConsTerm* pHead = ofModule[m][i]->leftHandTerm();
            Span s;
            s.key = PredKey( pHead->getName().value(), pHead->getArity() );
            s.begin = at;
            s.end = at + source.size();
            where[ ofModule[m][i] ] = std::make_pair( m, spans[m].size() );
            spans[m].push_back( s );
            cursor = s.end;
        }
    }

    /*
     * Each predicate the world has, in one place, in trial order. Its home
     * is the module that wrote its first live clause a module wrote: those
     * of its clauses stay where they are, and the others are written
     * between them as trial order has them. Failing that, the place of
     * the first clause a module ever wrote for it -- a predicate redefined
     * goes where it was. Failing that, a `define` after the modules, one
     * for each origin; it replaces the predicates it defines, which no
     * module has, so a load and a save give this image back. A
     * clause a module wrote that is not kept is deleted, which is what
     * becomes of every clause no predicate below claims.
     */
    std::vector<std::pair<std::string, bool> > groupOf;
    std::vector<std::vector<std::string> > groupText;
    for( size_t k = 0; k < order.size(); ++k ) {
        const Predicate& p = predicates[ order[k] ];
        std::vector<std::string> texts( p.live.size() );
        uint32_t home = 0;
        for( size_t i = 0; i < p.live.size(); ++i ) {
            texts[i] = clauseText( p.live[i] );
            std::map<const Clause*, std::pair<uint32_t, size_t> >::const_iterator w
                = where.find( p.live[i] );
            if( !home && w != where.end() ) {
                home = w->second.first;
            }
        }

        if( home ) {
            Span* pLast = NULL;
            std::vector<std::string> run;
            for( size_t i = 0; i < p.live.size(); ++i ) {
                std::map<const Clause*, std::pair<uint32_t, size_t> >::const_iterator w
                    = where.find( p.live[i] );
                if( w == where.end() || w->second.first != home ) {
                    run.push_back( texts[i] );
                    continue;
                }
                Span& s = spans[home][ w->second.second ];
                s.action = Span::KEEP;
                if( !run.empty() ) {
                    if( pLast ) {
                        pLast->after += "\n" + joined( run );
                    } else {
                        s.before = joined( run ) + "\n";
                    }
                    run.clear();
                }
                pLast = &s;
            }
            if( !run.empty() ) {
                pLast->after += "\n" + joined( run );
            }
        } else if( p.firstInModule ) {
            const std::pair<uint32_t, size_t> w = where[ p.firstInModule ];
            Span& s = spans[ w.first ][ w.second ];
            s.action = Span::REPLACE;
            s.replacement = joined( texts );
        } else {
            const ClauseOrigin& origin = p.live.front()->getOrigin();
            const ChangeEntry& e = log[ origin.changeEntry - 1 ];
            const std::pair<std::string, bool> group
                = e.kind == ChangeEntry::TEXT ? std::make_pair( e.uri, e.moduleText )
                                              : std::make_pair( sessionOrigin, false );
            size_t g = 0;
            while( g < groupOf.size() && groupOf[g] != group ) {
                ++g;
            }
            if( g == groupOf.size() ) {
                groupOf.push_back( group );
                groupText.push_back( std::vector<std::string>() );
            }
            groupText[g].insert( groupText[g].end(), texts.begin(), texts.end() );
        }
    }

    /*
     * The modules, edited. One the log's folding left with no clause, that
     * imports nothing and that nothing imports, is left out, as `save`
     * leaves out a text that appended nothing. A module a `define` had
     * imported is imported by nothing now: the define is gone, its clauses
     * gone where their predicates went.
     */
    std::vector<bool> importer( moduleCount + 1, false );
    for( uint32_t m = 1; m <= moduleCount; ++m ) {
        const ImageRef& by = image.modules[m - 1].importedBy;
        if( by.kind == ImageRef::MODULE ) {
            importer[ by.number ] = true;
        }
    }
    std::vector<uint32_t> renumbered( moduleCount + 1, 0 );
    std::vector<ImageText> modules;
    for( uint32_t m = 1; m <= moduleCount; ++m ) {
        ImageText t = image.modules[m - 1];
        if( t.importedBy.kind == ImageRef::CHANGE ) {
            t.importedBy = ImageRef();
        }
        bool holds = false;
        for( size_t i = 0; i < spans[m].size(); ++i ) {
            holds = holds || spans[m][i].action != Span::DELETE;
        }
        if( !holds && !importer[m] && t.importedBy.kind == ImageRef::NONE ) {
            continue;
        }
        const std::string text = edited( t.text(), spans[m] );
        size_t lead = 0;
        while( lead < text.size() && text[lead] == '\n' ) {
            ++lead;
        }
        t.line = (uint32_t) lead + 1;
        t.body = text.substr( lead );
        if( t.importedBy.kind == ImageRef::MODULE ) {
            t.importedBy.number = renumbered[ t.importedBy.number ];
        }
        modules.push_back( t );
        renumbered[m] = (uint32_t) modules.size();
    }

    writeHead( out, meta, generation );
    if( !modules.empty() ) {
        out += "\n";
    }
    for( size_t i = 0; i < modules.size(); ++i ) {
        const ImageText& t = modules[i];
        out += "@module " + std::to_string( i + 1 ) + " origin " + quoted( t.origin )
             + " line " + std::to_string( t.line )
             + " bytes " + std::to_string( t.body.size() )
             + " lines " + std::to_string( countLines( t.body ) )
             + " digest " + quoted( "sha256:" + sha256Hex( t.body ) );
        if( t.errors ) {
            out += " errors " + std::to_string( t.errors );
        }
        if( t.importedBy.kind == ImageRef::MODULE ) {
            out += " imported-by module " + std::to_string( t.importedBy.number );
        }
        for( size_t a = 0; a < t.aliases.size(); ++a ) {
            out += " alias " + quoted( t.aliases[a] );
        }
        std::string imports;
        for( size_t j = i + 1; j < modules.size(); ++j ) {
            if( modules[j].importedBy.kind == ImageRef::MODULE
                && modules[j].importedBy.number == i + 1 ) {
                imports += " " + std::to_string( j + 1 );
            }
        }
        if( !imports.empty() ) {
            out += " imports" + imports;
        }
        out += "\n";
        appendBody( out, t.body );
        out += "@end-module\n";
    }

    out += "\n@changes\n";
    for( size_t g = 0; g < groupOf.size(); ++g ) {
        const std::string body = joined( groupText[g] ) + "\n";
        out += "@change " + std::to_string( g + 1 ) + " gen " + std::to_string( generation )
             + " define origin " + quoted( groupOf[g].first )
             + " kind " + ( groupOf[g].second ? "module" : "transcript" )
             + " policy replace-predicates line 1 bytes " + std::to_string( body.size() )
             + " lines " + std::to_string( countLines( body ) ) + "\n";
        out += body + "@end-change\n";
    }
    out += kImageEnd;

    if( pStats ) {
        pStats->modules = (uint32_t) modules.size();
        pStats->changes = (uint32_t) groupOf.size();
    }
    return true;
}


// ---------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------

bool writeFileReplacing( const std::string& path, const std::string& content,
                         std::string& why,
                         const boost::function<bool ()>& beforeRename )
{
    why.clear();
    const std::string temporary = path + ".saving";

    FILE* f = std::fopen( temporary.c_str(), "wb" );
    if( !f ) {
        why = "cannot create " + temporary + ": " + std::strerror( errno );
        return false;
    }
    bool ok = std::fwrite( content.data(), 1, content.size(), f ) == content.size();
    ok = ok && std::fflush( f ) == 0;
#if defined( _WIN32 )
    ok = ok && _commit( _fileno( f ) ) == 0;
#else
    ok = ok && fsync( fileno( f ) ) == 0;
#endif
    const int errWrite = errno;
    ok = ( std::fclose( f ) == 0 ) && ok;
    if( !ok ) {
        why = "cannot write " + temporary + ": " + std::strerror( errWrite );
        std::remove( temporary.c_str() );
        return false;
    }

    if( beforeRename && !beforeRename() ) {
        why = "interrupted before the rename";
        return false;
    }

    boost::system::error_code ec;
    boost::filesystem::rename( temporary, path, ec );
    if( ec ) {
        why = "cannot replace " + path + ": " + ec.message();
        std::remove( temporary.c_str() );
        return false;
    }
    return true;
}


bool appendFileDurably( const std::string& path, const std::string& content,
                        std::string& why )
{
    why.clear();
    FILE* f = std::fopen( path.c_str(), "ab" );
    if( !f ) {
        why = "cannot open " + path + ": " + std::strerror( errno );
        return false;
    }
    bool ok = std::fwrite( content.data(), 1, content.size(), f ) == content.size();
    ok = ok && std::fflush( f ) == 0;
#if defined( _WIN32 )
    ok = ok && _commit( _fileno( f ) ) == 0;
#else
    ok = ok && fsync( fileno( f ) ) == 0;
#endif
    const int errWrite = errno;
    ok = ( std::fclose( f ) == 0 ) && ok;
    if( !ok ) {
        why = "cannot write " + path + ": " + std::strerror( errWrite );
        return false;
    }
    return true;
}

} // namespace unify
} // namespace vault
