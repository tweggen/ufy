/**
 * @file vault-unify-image-load.cpp
 *
 * Reading an image, and loading it -- plans/todo/lens/IMAGE-FORMAT.md
 * sections 4, 6 and 7, gate G4. See vault-unify-image.hpp.
 *
 * Two halves, kept apart so the first can refuse an image before the
 * second touches anything: readImage() takes the whole text into an Image
 * or says why it cannot, and replayImage() builds a world from an Image.
 */

#include "vault-unify-image.hpp"
#include "vault-unify-clause-standard.hpp"
#include "vault-unify-debug.hpp"

#include <boost/filesystem/path.hpp>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>

namespace vault {
namespace unify {

namespace {

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

/** One word of a header line: bare, or a quoted string with its escapes undone. */
struct Token {
    Token() : quoted( false ) {}
    std::string value;
    bool        quoted;
    std::string rest;   //!< what followed a closing quote up to the space: `/2`
};

int hexValue( char c )
{
    if( c >= '0' && c <= '9' ) { return c - '0'; }
    if( c >= 'a' && c <= 'f' ) { return c - 'a' + 10; }
    if( c >= 'A' && c <= 'F' ) { return c - 'A' + 10; }
    return -1;
}

bool tokenize( const std::string& line, std::vector<Token>& out, std::string& why )
{
    out.clear();
    size_t i = 0;
    while( i < line.size() ) {
        if( line[i] == ' ' ) {
            ++i;
            continue;
        }
        Token t;
        if( line[i] == '"' ) {
            t.quoted = true;
            ++i;
            bool closed = false;
            while( i < line.size() ) {
                const char c = line[i++];
                if( c == '"' ) {
                    closed = true;
                    break;
                }
                if( c != '\\' ) {
                    t.value += c;
                    continue;
                }
                if( i >= line.size() ) {
                    break;
                }
                const char e = line[i++];
                if( e == '"' || e == '\\' ) {
                    t.value += e;
                } else if( e == 'x' && i + 1 < line.size()
                           && hexValue( line[i] ) >= 0 && hexValue( line[i + 1] ) >= 0 ) {
                    t.value += (char) ( hexValue( line[i] ) * 16 + hexValue( line[i + 1] ) );
                    i += 2;
                } else {
                    why = std::string( "a quoted string has an unknown escape `\\" ) + e + "`";
                    return false;
                }
            }
            if( !closed ) {
                why = "a quoted string is not closed";
                return false;
            }
            while( i < line.size() && line[i] != ' ' ) {
                t.rest += line[i++];
            }
        } else {
            while( i < line.size() && line[i] != ' ' ) {
                t.value += line[i++];
            }
        }
        out.push_back( t );
    }
    return true;
}

bool number( const Token& t, uint64_t& out )
{
    if( t.quoted || t.value.empty() || t.value.size() > 19 ) {
        return false;
    }
    out = 0;
    for( size_t i = 0; i < t.value.size(); ++i ) {
        if( t.value[i] < '0' || t.value[i] > '9' ) {
            return false;
        }
        out = out * 10 + (uint64_t) ( t.value[i] - '0' );
    }
    return true;
}

bool number32( const Token& t, uint32_t& out )
{
    uint64_t v = 0;
    if( !number( t, v ) || v > 0xffffffffu ) {
        return false;
    }
    out = (uint32_t) v;
    return true;
}

/** `name/arity`, the name bare or quoted. */
bool keys( const Token& t, std::string& name, int& arity )
{
    std::string suffix;
    if( t.quoted ) {
        name = t.value;
        suffix = t.rest;
        if( suffix.empty() || suffix[0] != '/' ) {
            return false;
        }
        suffix = suffix.substr( 1 );
    } else {
        const std::string::size_type slash = t.value.rfind( '/' );
        if( slash == std::string::npos || slash == 0 ) {
            return false;
        }
        name = t.value.substr( 0, slash );
        suffix = t.value.substr( slash + 1 );
    }
    Token n;
    n.value = suffix;
    uint32_t a = 0;
    if( !number32( n, a ) || a > 1000000 ) {
        return false;
    }
    arity = (int) a;
    return true;
}

class Reader {
public:
    Reader( const std::string& bytes ) : m_bytes( bytes ), m_pos( 0 ), m_line( 0 ) {}

    bool read( Image& image, std::string& why );

private:
    bool atEnd() const { return m_pos >= m_bytes.size(); }

    /** The next line, without its newline. False at the end. */
    bool nextLine( std::string& line )
    {
        if( atEnd() ) {
            return false;
        }
        const std::string::size_type nl = m_bytes.find( '\n', m_pos );
        const size_t end = nl == std::string::npos ? m_bytes.size() : nl;
        line = m_bytes.substr( m_pos, end - m_pos );
        m_pos = nl == std::string::npos ? m_bytes.size() : nl + 1;
        ++m_line;
        return true;
    }

    bool fail( const std::string& what )
    {
        m_why = "line " + std::to_string( m_line ) + ": " + what;
        return false;
    }

    bool header( const std::string& line, const char* directive,
                 std::vector<Token>& tokens );
    bool body( uint64_t bytes, const char* terminator, std::string& out );
    bool textFields( const std::vector<Token>& t, size_t from, bool isModule,
                     ImageText& text, uint64_t& bytes );
    bool anchor( const std::vector<Token>& t, size_t& i, ImageChange& c );
    bool module( const std::vector<Token>& t, Image& image );
    bool change( const std::vector<Token>& t, Image& image );
    bool check( const Image& image );

    const std::string& m_bytes;
    size_t      m_pos;
    size_t      m_line;
    std::string m_why;
};


bool Reader::header( const std::string& line, const char* directive,
                     std::vector<Token>& tokens )
{
    std::string why;
    if( !tokenize( line, tokens, why ) ) {
        return fail( std::string( directive ) + ": " + why );
    }
    return true;
}


bool Reader::body( uint64_t bytes, const char* terminator, std::string& out )
{
    if( bytes > m_bytes.size() - m_pos ) {
        return fail( "the text is said to be " + std::to_string( bytes )
                     + " bytes, and the image ends before that" );
    }
    out = m_bytes.substr( m_pos, (size_t) bytes );
    for( size_t i = 0; i < out.size(); ++i ) {
        if( out[i] == '\n' ) { ++m_line; }
    }
    m_pos += (size_t) bytes;
    if( !out.empty() && out[ out.size() - 1 ] != '\n' ) {
        if( atEnd() || m_bytes[m_pos] != '\n' ) {
            return fail( "the text is not followed by the end of its line" );
        }
        ++m_pos;
        ++m_line;
    }
    std::string line;
    if( !nextLine( line ) || line != terminator ) {
        return fail( std::string( "expected `" ) + terminator + "` after the text's "
                     + std::to_string( bytes ) + " bytes" );
    }
    return true;
}


/** origin, line, bytes, lines, digest, errors, imported-by, alias, imports. */
bool Reader::textFields( const std::vector<Token>& t, size_t i, bool isModule,
                         ImageText& text, uint64_t& bytes )
{
    bool haveOrigin = false, haveLine = false, haveBytes = false;
    std::string digest;
    while( i < t.size() ) {
        const std::string& k = t[i].value;
        if( t[i].quoted ) {
            return fail( "a quoted string where a field name belongs" );
        }
        if( k == "origin" && i + 1 < t.size() && t[i + 1].quoted ) {
            text.origin = t[i + 1].value;
            haveOrigin = true;
            i += 2;
        } else if( k == "line" && i + 1 < t.size() && number32( t[i + 1], text.line )
                   && text.line >= 1 ) {
            haveLine = true;
            i += 2;
        } else if( k == "bytes" && i + 1 < t.size() && number( t[i + 1], bytes ) ) {
            haveBytes = true;
            i += 2;
        } else if( k == "lines" && i + 1 < t.size() && !t[i + 1].quoted ) {
            i += 2;   // for a reader
        } else if( k == "errors" && i + 1 < t.size() && number32( t[i + 1], text.errors ) ) {
            i += 2;
        } else if( isModule && k == "digest" && i + 1 < t.size() && t[i + 1].quoted ) {
            digest = t[i + 1].value;
            i += 2;
        } else if( isModule && k == "imported-by" && i + 2 < t.size()
                   && ( t[i + 1].value == "module" || t[i + 1].value == "change" )
                   && number32( t[i + 2], text.importedBy.number )
                   && text.importedBy.number >= 1 ) {
            text.importedBy.kind = t[i + 1].value == "module" ? ImageRef::MODULE
                                                                : ImageRef::CHANGE;
            i += 3;
        } else if( isModule && k == "alias" && i + 1 < t.size() && t[i + 1].quoted ) {
            text.aliases.push_back( t[i + 1].value );
            i += 2;
        } else if( k == "imports" ) {
            // For a reader: the import graph as it was resolved.
            for( ++i; i < t.size(); ++i ) {
                uint32_t m = 0;
                if( !number32( t[i], m ) ) {
                    break;
                }
            }
        } else {
            return fail( "`" + k + "` is not a field of this block, or its value is wrong" );
        }
    }
    if( !haveOrigin || !haveLine || !haveBytes ) {
        return fail( "a text block needs `origin`, `line` and `bytes`" );
    }
    if( isModule && digest.empty() ) {
        return fail( "a `@module` needs its `digest`" );
    }
    if( !body( bytes, isModule ? "@end-module" : "@end-change", text.body ) ) {
        return false;
    }
    if( isModule && digest != "sha256:" + sha256Hex( text.body ) ) {
        return fail( "the text before this line does not match its digest" );
    }
    return true;
}


bool Reader::anchor( const std::vector<Token>& t, size_t& i, ImageChange& c )
{
    if( i >= t.size() || t[i].value != "during" || t[i].quoted ) {
        return true;
    }
    if( i + 4 >= t.size() || ( t[i + 1].value != "module" && t[i + 1].value != "change" )
        || !number32( t[i + 2], c.during.number ) || c.during.number < 1
        || t[i + 3].value != "after" || !number32( t[i + 4], c.after ) ) {
        return fail( "expected `during module|change N after K`" );
    }
    c.during.kind = t[i + 1].value == "module" ? ImageRef::MODULE : ImageRef::CHANGE;
    i += 5;
    if( i < t.size() && t[i].value == "before" ) {
        if( i + 2 >= t.size() || t[i + 1].value != "module"
            || !number32( t[i + 2], c.beforeModule ) || c.beforeModule < 1 ) {
            return fail( "expected `before module N`" );
        }
        i += 3;
    }
    return true;
}


bool Reader::module( const std::vector<Token>& t, Image& image )
{
    uint32_t n = 0;
    if( t.size() < 2 || !number32( t[1], n ) || n != image.modules.size() + 1 ) {
        return fail( "modules are numbered 1, 2, ... in order; expected `@module "
                     + std::to_string( image.modules.size() + 1 ) + "`" );
    }
    ImageText text;
    uint64_t bytes = 0;
    if( !textFields( t, 2, true, text, bytes ) ) {
        return false;
    }
    image.modules.push_back( text );
    return true;
}


bool Reader::change( const std::vector<Token>& t, Image& image )
{
    uint32_t n = 0;
    ImageChange c;
    if( t.size() < 5 || !number32( t[1], n ) || n != image.changes.size() + 1 ) {
        return fail( "changes are numbered 1, 2, ... in order; expected `@change "
                     + std::to_string( image.changes.size() + 1 ) + "`" );
    }
    if( t[2].value != "gen" || !number( t[3], c.generation ) ) {
        return fail( "expected `gen G` after the change's number" );
    }
    const std::string& verb = t[4].value;
    size_t i = 5;

    if( verb == "define" ) {
        c.kind = ImageChange::DEFINE;
        // kind and policy first, then the fields a module has too.
        std::vector<Token> rest;
        bool haveKind = false, havePolicy = false;
        for( size_t j = 5; j < t.size(); ++j ) {
            if( !t[j].quoted && t[j].value == "kind" && j + 1 < t.size() ) {
                if( t[j + 1].value != "module" && t[j + 1].value != "transcript" ) {
                    return fail( "`kind` is `module` or `transcript`" );
                }
                c.define.moduleText = t[j + 1].value == "module";
                haveKind = true;
                ++j;
            } else if( !t[j].quoted && t[j].value == "policy" && j + 1 < t.size() ) {
                if( t[j + 1].value == "append" ) {
                    c.define.policy = ChangeEntry::APPEND;
                } else if( t[j + 1].value == "replace-predicates" ) {
                    c.define.policy = ChangeEntry::REPLACE_PREDICATES;
                } else {
                    return fail( "`policy` is `append` or `replace-predicates`" );
                }
                havePolicy = true;
                ++j;
            } else {
                rest.push_back( t[j] );
            }
        }
        if( !haveKind || !havePolicy ) {
            return fail( "a define needs its `kind` and `policy`" );
        }
        uint64_t bytes = 0;
        if( !textFields( rest, 0, false, c.define, bytes ) ) {
            return false;
        }
        image.changes.push_back( c );
        return true;
    }

    if( verb != "assert" && verb != "retract" && verb != "undefine" ) {
        return fail( "`" + verb + "` is not a kind of change" );
    }
    if( i + 1 >= t.size() || t[i].value != "keys" || !keys( t[i + 1], c.name, c.arity ) ) {
        return fail( "expected `keys name/arity`" );
    }
    i += 2;

    if( verb == "retract" ) {
        c.kind = ImageChange::RETRACT;
        if( i + 2 >= t.size() || t[i].value != "from"
            || ( t[i + 1].value != "module" && t[i + 1].value != "change" )
            || !number32( t[i + 2], c.from.number ) || c.from.number < 1 ) {
            return fail( "expected `from module|change N`" );
        }
        c.from.kind = t[i + 1].value == "module" ? ImageRef::MODULE : ImageRef::CHANGE;
        i += 3;
        if( i < t.size() && t[i].value == "clause" ) {
            if( i + 1 >= t.size() || !number32( t[i + 1], c.fromClause ) || c.fromClause < 1 ) {
                return fail( "expected `clause K`" );
            }
            i += 2;
        }
    } else {
        c.kind = verb == "assert" ? ImageChange::ASSERT : ImageChange::UNDEFINE;
    }
    if( !anchor( t, i, c ) ) {
        return false;
    }
    if( i != t.size() ) {
        return fail( "`" + t[i].value + "` does not belong here" );
    }

    // The lines up to the terminator: the fact, or for a retract what the
    // clause read, for a reader. An undefine has none.
    std::string line, lines;
    for( ;; ) {
        if( !nextLine( line ) ) {
            return fail( "the change is not closed by `@end-change`" );
        }
        if( line == "@end-change" ) {
            break;
        }
        if( !line.empty() && line[0] == '@' ) {
            return fail( "expected `@end-change`" );
        }
        lines += line + "\n";
    }
    if( c.kind == ImageChange::ASSERT ) {
        if( lines.empty() ) {
            return fail( "an assert holds the fact it asserted" );
        }
        c.fact = lines;
    } else if( c.kind == ImageChange::UNDEFINE && !lines.empty() ) {
        return fail( "an undefine holds no text" );
    }
    image.changes.push_back( c );
    return true;
}


/** That every reference names something that exists, of the right kind. */
bool Reader::check( const Image& image )
{
    const size_t nm = image.modules.size();
    const size_t nc = image.changes.size();
    for( size_t i = 0; i < nm; ++i ) {
        const ImageRef& by = image.modules[i].importedBy;
        const std::string what = "module " + std::to_string( i + 1 );
        if( by.kind == ImageRef::MODULE && by.number > nm ) {
            m_why = what + " is imported by a module there is none of";
            return false;
        }
        if( by.kind == ImageRef::CHANGE
            && ( by.number > nc || image.changes[by.number - 1].kind != ImageChange::DEFINE ) ) {
            m_why = what + " is imported by a change that is not a define";
            return false;
        }
    }
    for( size_t i = 0; i < nc; ++i ) {
        const ImageChange& c = image.changes[i];
        const std::string what = "change " + std::to_string( i + 1 );
        if( c.during.kind == ImageRef::MODULE && c.during.number > nm ) {
            m_why = what + " is anchored in a module there is none of";
            return false;
        }
        if( c.during.kind == ImageRef::CHANGE
            && ( c.during.number > i || image.changes[c.during.number - 1].kind != ImageChange::DEFINE ) ) {
            m_why = what + " is anchored in a change that is not an earlier define";
            return false;
        }
        if( c.beforeModule
            && ( c.beforeModule > nm || image.modules[c.beforeModule - 1].importedBy != c.during ) ) {
            m_why = what + " comes before a module that is not imported where it happened";
            return false;
        }
        if( c.kind != ImageChange::RETRACT ) {
            continue;
        }
        if( c.from.kind == ImageRef::MODULE && ( c.from.number > nm || !c.fromClause ) ) {
            m_why = what + " retracts a clause of a module there is none of";
            return false;
        }
        if( c.from.kind == ImageRef::CHANGE ) {
            if( c.from.number > i ) {
                m_why = what + " retracts a clause no earlier change made";
                return false;
            }
            const ImageChange::Kind k = image.changes[c.from.number - 1].kind;
            if( !( ( k == ImageChange::DEFINE && c.fromClause )
                   || ( k == ImageChange::ASSERT && !c.fromClause ) ) ) {
                m_why = what + " retracts from a change that made no such clause";
                return false;
            }
        }
    }
    return true;
}


bool Reader::read( Image& image, std::string& why )
{
    image = Image();
    std::string line;
    if( !nextLine( line ) || line.compare( 0, 12, "#!ufy-image " ) != 0 ) {
        why = "not an image: line 1 is not `#!ufy-image 1`";
        return false;
    }
    if( line != "#!ufy-image 1" ) {
        why = "this image is format version " + line.substr( 12 )
            + ", and this core reads version 1 only";
        return false;
    }

    std::vector<Token> t;
    bool inChanges = false, closed = false, sawModuleOrChanges = false;
    while( nextLine( line ) ) {
        if( closed ) {
            if( !line.empty() ) {
                fail( "nothing may follow `@end-changes`" );
                why = m_why;
                return false;
            }
            continue;
        }
        if( line.empty() && !inChanges ) {
            continue;
        }
        if( inChanges ) {
            if( line == "@end-changes" ) {
                closed = true;
                continue;
            }
            if( line.compare( 0, 8, "@change " ) != 0 ) {
                fail( "expected `@change` or `@end-changes`" );
                why = m_why;
                return false;
            }
            if( !header( line, "@change", t ) || !change( t, image ) ) {
                why = m_why;
                return false;
            }
            continue;
        }
        if( line == "@changes" ) {
            inChanges = true;
            sawModuleOrChanges = true;
            continue;
        }
        if( line.compare( 0, 8, "@module " ) == 0 ) {
            sawModuleOrChanges = true;
            if( !header( line, "@module", t ) || !module( t, image ) ) {
                why = m_why;
                return false;
            }
            continue;
        }
        if( !sawModuleOrChanges && line.compare( 0, 9, "@startup " ) == 0 ) {
            image.meta.startupGoal = line.substr( 9 );
            continue;
        }
        if( !sawModuleOrChanges && line.compare( 0, 6, "@meta " ) == 0 ) {
            if( !header( line, "@meta", t ) ) {
                why = m_why;
                return false;
            }
            // For a reader, apart from the generation; an unknown key is
            // one a later writer added for its readers.
            if( t.size() == 3 && t[1].value == "generation" ) {
                if( !number( t[2], image.generation ) ) {
                    fail( "`@meta generation` is a number" );
                    why = m_why;
                    return false;
                }
            } else if( t.size() == 3 && t[1].value == "engine" ) {
                image.meta.engine = t[2].value;
            } else if( t.size() == 3 && t[1].value == "created" ) {
                image.meta.created = t[2].value;
            }
            continue;
        }
        fail( "`" + line.substr( 0, 40 ) + "` is not a directive of this format here" );
        why = m_why;
        return false;
    }
    if( !closed ) {
        why = "the image ends before `@end-changes`: it is incomplete";
        return false;
    }
    if( !check( image ) ) {
        why = m_why;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Replaying
// ---------------------------------------------------------------------------

std::string nameOf( const ImageRef& r )
{
    return std::string( r.kind == ImageRef::MODULE ? "module " : "change " )
        + std::to_string( r.number );
}

std::string keyOf( const std::string& name, int arity )
{
    return name + "/" + std::to_string( arity );
}

void noJob( boost::shared_ptr<Job> ) {}

/** How an import's spelling is compared: see RuntimeContext::processImport(). */
std::string spellingOf( const std::string& path )
{
    return boost::filesystem::path( path ).generic_string();
}

class Replayer : public ReplayHooks {
public:
    Replayer( RuntimeContext& rt, const Image& image, ReplayReport& report )
        : m_rt( rt ), m_image( image ), m_report( report ), m_next( 0 )
        , m_applying( false ), m_indexed( 0 )
        , m_moduleEntry( image.modules.size() + 1, 0 )
        , m_changeEntry( image.changes.size() + 1, 0 )
    {
    }

    bool run( std::string& why );

    virtual void beforeAppend();
    virtual int replayImport( const std::string& resolvedPath,
                              boost::function<void (boost::shared_ptr<Job>)> onFinished );

private:
    WorldPtr world() const { return m_rt.getWorld(); }
    bool failed() const { return !m_why.empty(); }
    void fail( const std::string& why ) { if( m_why.empty() ) { m_why = why; } }
    void warn( const std::string& what ) { m_report.warnings.push_back( what ); }

    const FileDebugInfo* fileInfo( const std::string& origin );
    int replayText( const ImageRef& ref, const ImageText& text, const std::string& key,
                    boost::function<void (boost::shared_ptr<Job>)> onFinished );
    void flush( const ImageRef& at, uint32_t clauses, uint32_t beforeModule );
    void apply( const ImageChange& c, uint32_t number );
    void applyAssert( const ImageChange& c, uint32_t number );
    void applyRetract( const ImageChange& c, uint32_t number );
    Clause* clauseMadeBy( uint32_t entry, uint32_t ordinal );
    ImageRef refOfEntry( uint32_t entry ) const;
    uint32_t& entryOf( const ImageRef& r )
    {
        return r.kind == ImageRef::MODULE ? m_moduleEntry[r.number] : m_changeEntry[r.number];
    }

    RuntimeContext& m_rt;
    const Image&    m_image;
    ReplayReport&   m_report;
    std::string     m_why;

    size_t m_next;       //!< index of the first change not yet applied
    bool   m_applying;   //!< inside apply(): its own appends are not points
    size_t m_indexed;    //!< how far into the clause store m_clauses reaches

    std::vector<uint32_t> m_moduleEntry;   //!< module N -> its entry in the new log
    std::vector<uint32_t> m_changeEntry;   //!< change N -> its entry in the new log
    std::map<uint32_t, ImageRef> m_refOf;  //!< and back
    std::map<std::pair<uint32_t, uint32_t>, Clause*> m_clauses;
    std::map<std::string, uint32_t> m_spellings;   //!< how imports name modules
    std::map<std::string, FileDebugInfo*> m_fileInfos;
};


const FileDebugInfo* Replayer::fileInfo( const std::string& origin )
{
    std::map<std::string, FileDebugInfo*>::const_iterator it = m_fileInfos.find( origin );
    if( it != m_fileInfos.end() ) {
        return it->second;
    }
    FileDebugInfo* pInfo = new FileDebugInfo( origin );
    world()->adoptFileDebugInfo( pInfo );
    m_fileInfos[ origin ] = pInfo;
    return pInfo;
}


ImageRef Replayer::refOfEntry( uint32_t entry ) const
{
    std::map<uint32_t, ImageRef>::const_iterator it = m_refOf.find( entry );
    return it == m_refOf.end() ? ImageRef() : it->second;
}


/**
 * Parse one text into the world as it was parsed when it was saved, under
 * its policy, applying what happened during it at its points. Returns its
 * parse errors, its imports' included, as the image counts them.
 */
int Replayer::replayText( const ImageRef& ref, const ImageText& text,
                          const std::string& key,
                          boost::function<void (boost::shared_ptr<Job>)> onFinished )
{
    const FileDebugInfo* pInfo = fileInfo( text.origin );
    boost::shared_ptr<const std::string> spText( new std::string( text.text() ) );
    const size_t boundary = world()->clauseStoreSize();
    const uint32_t id = world()->beginText( text.moduleText, text.origin, spText,
                                            text.policy, key,
                                            ref.kind == ImageRef::MODULE );
    entryOf( ref ) = id;
    m_refOf[ id ] = ref;

    const int errors = m_rt.parseExecuteSegment(
        spText->begin(), spText->end(), onFinished, pInfo,
        text.moduleText ? ClauseOrigin::MODULE : ClauseOrigin::TRANSCRIPT );

    // What happened after the text's last clause, before it closed.
    uint32_t entry = 0, clauses = 0;
    world()->changeLogPosition( entry, clauses );
    flush( ref, clauses, 0 );

    if( text.policy == ChangeEntry::REPLACE_PREDICATES ) {
        if( errors ) {
            world()->retireAppendedSince( boundary );
        } else {
            std::set<std::pair<std::string, int> > replaced;
            world()->replacePredicatesSince( boundary, replaced );
        }
    }
    world()->endText( id, (uint32_t) errors );

    if( (uint32_t) errors != text.errors ) {
        warn( nameOf( ref ) + " (" + text.origin + ") had " + std::to_string( text.errors )
              + " parse error(s) when it was saved, and " + std::to_string( errors )
              + " now; the world loaded may differ from the one saved" );
    }
    if( !failed() && m_next < m_image.changes.size()
        && m_image.changes[m_next].during == ref ) {
        const ImageChange& c = m_image.changes[m_next];
        fail( "change " + std::to_string( m_next + 1 ) + " happened after clause "
              + std::to_string( c.after ) + " of " + nameOf( ref ) + ", which has "
              + std::to_string( clauses ) + " clauses when replayed" );
    }
    return errors;
}


void Replayer::beforeAppend()
{
    if( m_applying || failed() ) {
        return;
    }
    uint32_t entry = 0, clauses = 0;
    world()->changeLogPosition( entry, clauses );
    if( entry ) {
        flush( refOfEntry( entry ), clauses, 0 );
    }
}


/**
 * Apply, in order, the changes that happened at this point of this text:
 * after its `clauses`-th clause. At an import, only those that came before
 * that import (`before module N`); the rest wait for the next clause or the
 * text's end. Changes are in the order they happened and texts nest, so
 * the next change not yet applied is the only one that can be due.
 */
void Replayer::flush( const ImageRef& at, uint32_t clauses, uint32_t beforeModule )
{
    while( !failed() && m_next < m_image.changes.size() ) {
        const ImageChange& c = m_image.changes[m_next];
        if( c.during != at || c.after != clauses ) {
            break;
        }
        if( beforeModule && c.beforeModule != beforeModule ) {
            break;
        }
        ++m_next;
        apply( c, (uint32_t) m_next );
    }
}


void Replayer::apply( const ImageChange& c, uint32_t number )
{
    m_applying = true;
    if( c.kind == ImageChange::ASSERT ) {
        applyAssert( c, number );
    } else if( c.kind == ImageChange::RETRACT ) {
        applyRetract( c, number );
    } else if( c.kind == ImageChange::UNDEFINE ) {
        if( world()->undefinePredicate( c.name, c.arity ) == 0 ) {
            warn( "change " + std::to_string( number ) + " undefines "
                  + keyOf( c.name, c.arity ) + ", which has no clauses when replayed" );
        }
    }
    m_applying = false;
}


void Replayer::applyAssert( const ImageChange& c, uint32_t number )
{
    const std::string what = "change " + std::to_string( number );
    const size_t storeBefore = world()->clauseStoreSize();

    // Parsed as asserted, every clause it appends is an ASSERT of its own;
    // one clause, then, is one entry -- and anything more (a second fact,
    // the clauses a desugaring makes) is not what an assert writes.
    const int errors = m_rt.parseExecuteSegment(
        c.fact.begin(), c.fact.end(), noJob, NULL, ClauseOrigin::ASSERTED );

    const size_t storeAfter = world()->clauseStoreSize();
    Clause* pClause = storeAfter > storeBefore
        ? world()->getRootState()->m_clauseStore.at( storeBefore ) : NULL;
    const StandardClause* pFact = dynamic_cast<const StandardClause*>( pClause );
    if( errors || storeAfter != storeBefore + 1 || !pFact || !pFact->isTerminal() ) {
        fail( what + " does not hold one fact" );
        return;
    }
    const ConsTerm* pHead = pClause->leftHandTerm();
    if( pHead->getName().value() != c.name || pHead->getArity() != c.arity ) {
        fail( what + " asserts " + keyOf( pHead->getName().value(), pHead->getArity() )
              + " under keys " + keyOf( c.name, c.arity ) );
        return;
    }
    m_changeEntry[number] = pClause->getOrigin().changeEntry;
}


/** The clause the new log's `entry` made as its `ordinal`-th (0: an assert's). */
Clause* Replayer::clauseMadeBy( uint32_t entry, uint32_t ordinal )
{
    ExecutionState* pRoot = world()->getRootState();
    const size_t n = pRoot->m_clauseStore.size();
    for( ; m_indexed < n; ++m_indexed ) {
        Clause* pClause = pRoot->m_clauseStore.at( m_indexed );
        if( pClause && pClause->getOrigin().changeEntry ) {
            m_clauses[ std::make_pair( pClause->getOrigin().changeEntry,
                                       pClause->getOrigin().changeOrdinal ) ] = pClause;
        }
    }
    std::map<std::pair<uint32_t, uint32_t>, Clause*>::const_iterator it
        = m_clauses.find( std::make_pair( entry, ordinal ) );
    return it == m_clauses.end() ? NULL : it->second;
}


void Replayer::applyRetract( const ImageChange& c, uint32_t number )
{
    const std::string what = "change " + std::to_string( number );
    const uint32_t entry = entryOf( c.from );
    if( !entry ) {
        fail( what + " retracts a clause of " + nameOf( c.from )
              + ", which has not been replayed by then" );
        return;
    }
    Clause* pClause = clauseMadeBy( entry, c.fromClause );
    if( !pClause ) {
        fail( what + " retracts clause " + std::to_string( c.fromClause ) + " of "
              + nameOf( c.from ) + ", which has no such clause when replayed" );
        return;
    }
    const ConsTerm* pHead = pClause->leftHandTerm();
    if( !pHead || pHead->getName().value() != c.name || pHead->getArity() != c.arity ) {
        fail( what + " retracts a clause of " + nameOf( c.from ) + " under keys "
              + keyOf( c.name, c.arity ) + ", and that clause is "
              + ( pHead ? keyOf( pHead->getName().value(), pHead->getArity() )
                        : std::string( "not a predicate's" ) ) + " when replayed" );
        return;
    }
    if( !world()->retractClause( pClause ) ) {
        fail( what + " retracts a clause of " + nameOf( c.from )
              + " that is already gone when replayed" );
    }
}


int Replayer::replayImport( const std::string& resolvedPath,
                            boost::function<void (boost::shared_ptr<Job>)> onFinished )
{
    if( failed() ) {
        return 0;
    }
    std::map<std::string, uint32_t>::const_iterator it
        = m_spellings.find( spellingOf( resolvedPath ) );
    if( it == m_spellings.end() ) {
        return -1;
    }
    const uint32_t number = it->second;
    const ImageText& text = m_image.modules[number - 1];
    // The key the new world's once-registry knows the file by: what it was
    // read as, which is all a world without the file can know.
    const std::string& key = text.origin;
    if( !world()->claimImport( key ) ) {
        world()->noteImportAlias( key, resolvedPath );
        return 0;
    }
    world()->noteImportSpelling( spellingOf( text.origin ), key );
    for( size_t a = 0; a < text.aliases.size(); ++a ) {
        world()->noteImportSpelling( spellingOf( text.aliases[a] ), key );
    }

    uint32_t entry = 0, clauses = 0;
    world()->changeLogPosition( entry, clauses );
    const ImageRef importer = refOfEntry( entry );
    if( importer != text.importedBy ) {
        warn( "module " + std::to_string( number ) + " (" + text.origin
              + ") was imported by " + nameOf( text.importedBy ) + " when it was saved, and by "
              + ( importer.kind == ImageRef::NONE ? std::string( "nothing" ) : nameOf( importer ) )
              + " now" );
    }
    flush( importer, clauses, number );

    return replayText( ImageRef( ImageRef::MODULE, number ), text, key, onFinished );
}


bool Replayer::run( std::string& why )
{
    for( size_t i = 0; i < m_image.modules.size(); ++i ) {
        const ImageText& m = m_image.modules[i];
        if( m.importedBy.kind == ImageRef::NONE ) {
            continue;
        }
        std::vector<std::string> spellings( 1, spellingOf( m.origin ) );
        for( size_t a = 0; a < m.aliases.size(); ++a ) {
            spellings.push_back( spellingOf( m.aliases[a] ) );
        }
        for( size_t s = 0; s < spellings.size(); ++s ) {
            std::map<std::string, uint32_t>::const_iterator it = m_spellings.find( spellings[s] );
            if( it != m_spellings.end() && it->second != i + 1 ) {
                why = "modules " + std::to_string( it->second ) + " and "
                    + std::to_string( i + 1 ) + " are both imported as \"" + spellings[s] + "\"";
                return false;
            }
            m_spellings[ spellings[s] ] = (uint32_t) ( i + 1 );
        }
    }

    world()->setReplayHooks( this );

    // The modules not imported by anything, in order; each import inside
    // them reads its module where it stands.
    for( size_t i = 0; i < m_image.modules.size() && !failed(); ++i ) {
        if( m_image.modules[i].importedBy.kind == ImageRef::NONE ) {
            m_report.errors += (uint32_t) replayText(
                ImageRef( ImageRef::MODULE, (uint32_t) ( i + 1 ) ),
                m_image.modules[i], std::string(), noJob );
        }
    }

    // Then the changes, in order. One anchored in a text was applied while
    // that text was replayed; one still waiting here never found its point.
    while( !failed() && m_next < m_image.changes.size() ) {
        const ImageChange& c = m_image.changes[m_next];
        const uint32_t number = (uint32_t) ++m_next;
        if( c.during.kind != ImageRef::NONE ) {
            fail( "change " + std::to_string( number ) + " happened after clause "
                  + std::to_string( c.after ) + " of " + nameOf( c.during )
                  + ", which the replay never reached" );
        } else if( c.kind == ImageChange::DEFINE ) {
            m_report.errors += (uint32_t) replayText(
                ImageRef( ImageRef::CHANGE, number ), c.define, std::string(), noJob );
        } else {
            apply( c, number );
        }
    }

    for( size_t i = 0; i < m_image.modules.size() && !failed(); ++i ) {
        if( !m_moduleEntry[i + 1] ) {
            fail( "module " + std::to_string( i + 1 ) + " is imported by "
                  + nameOf( m_image.modules[i].importedBy ) + ", which never imports it" );
        }
    }

    world()->setReplayHooks( NULL );
    if( failed() ) {
        why = m_why;
        return false;
    }
    m_report.modules = (uint32_t) m_image.modules.size();
    m_report.changes = (uint32_t) m_image.changes.size();
    return true;
}

} // namespace


bool readImage( const std::string& bytes, Image& out_image, std::string& out_why )
{
    Reader reader( bytes );
    return reader.read( out_image, out_why );
}


const char* const kImageEnd = "@end-changes\n";


bool readJournal( const std::string& bytes, Image& out_image,
                  uint64_t& out_droppedBytes, std::string& out_why )
{
    out_droppedBytes = 0;
    const std::string end( kImageEnd );
    const bool whole = bytes.size() >= end.size()
        && bytes.compare( bytes.size() - end.size(), end.size(), end ) == 0;
    if( readImage( whole ? bytes : bytes + end, out_image, out_why ) ) {
        return true;
    }

    /*
     * Cut short. A session appends whole blocks, so the cut is in the last
     * append: try the ends of blocks, latest first. A body is framed by its
     * byte count and may itself hold a line that reads like a block's end,
     * which is why each candidate is READ rather than trusted -- and why
     * the attempts are bounded: a journal damaged anywhere but its end is
     * not something this repairs.
     */
    const std::string firstWhy = out_why;
    static const char* const kEnds[] = { "\n@end-change\n", "\n@changes\n" };
    std::vector<size_t> cuts;
    for( const char* marker : kEnds ) {
        const std::string m( marker );
        for( size_t at = bytes.find( m ); at != std::string::npos;
             at = bytes.find( m, at + 1 ) ) {
            cuts.push_back( at + m.size() );
        }
    }
    std::sort( cuts.begin(), cuts.end() );
    int attempts = 0;
    for( size_t i = cuts.size(); i-- > 0 && attempts < 64; ++attempts ) {
        const size_t cut = cuts[i];
        if( cut >= bytes.size() ) {
            continue;
        }
        Image image;
        std::string why;
        if( readImage( bytes.substr( 0, cut ) + end, image, why ) ) {
            out_image = image;
            out_droppedBytes = bytes.size() - cut;
            out_why.clear();
            return true;
        }
    }
    out_why = firstWhy;
    return false;
}


bool replayImage( RuntimeContext& rt, const Image& image,
                  ReplayReport& out_report, std::string& out_why )
{
    out_report = ReplayReport();
    WorldPtr spNew( new World() );
    spNew->init();
    WorldPtr spOld = rt.installWorld( spNew );

    Replayer replayer( rt, image, out_report );
    if( !replayer.run( out_why ) ) {
        rt.installWorld( spOld );
        return false;
    }
    return true;
}

} // namespace unify
} // namespace vault
