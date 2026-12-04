/**
 * @file debugger.cpp
 */

#include "debugger.hpp"
#include "transcript.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace lens {

namespace {

/** Indentation by depth stops here, so a deep recursion stays readable. */
constexpr std::uint32_t kMaxIndent = 16;

const char* const kCurrent = "\xe2\x96\xb6 ";   // U+25B6, the halt
const char* const kBullet  = "\xe2\x97\x8f ";   // U+25CF, a breakpoint

std::string stateLine( const DebugState& d )
{
    std::ostringstream os;
    os << "query " << d.query << " \xc2\xb7 ";
    if( d.halted ) {
        os << "halted at " << traceKindName( d.stop.kind ) << " "
           << renderValue( d.stop.goal );
    } else if( d.finished ) {
        os << "ended" << ( d.ended.empty() ? std::string() : ": " + d.ended );
    } else if( d.waitingAnswers ) {
        os << "waiting for its answers to be asked for";
    } else if( traceWaiting( d ) ) {
        os << "waiting to be read";
    } else {
        os << ( d.traced ? "tracing" : "running" );
    }
    return os.str();
}

} // namespace


std::string traceKindName( us::TraceEvent::Kind kind )
{
    switch( kind ) {
    case us::TraceEvent::Kind::Call:          return "call";
    case us::TraceEvent::Kind::Exit:          return "exit";
    case us::TraceEvent::Kind::Redo:          return "redo";
    case us::TraceEvent::Kind::Fail:          return "fail";
    case us::TraceEvent::Kind::BreakpointHit: return "break";
    }
    return "?";
}


std::string predicateName( const us::PredicateKey& key )
{
    std::ostringstream os;
    os << key.name << "/" << key.arity;
    return os.str();
}


bool parsePredicateName( const std::string& text, us::PredicateKey& out_key )
{
    const std::string::size_type first = text.find_first_not_of( " \t" );
    const std::string::size_type last = text.find_last_not_of( " \t" );
    if( first == std::string::npos ) {
        return false;
    }
    const std::string trimmed = text.substr( first, last - first + 1 );
    const std::string::size_type slash = trimmed.rfind( '/' );
    if( slash == std::string::npos || slash == 0 || slash + 1 >= trimmed.size() ) {
        return false;
    }
    const std::string name = trimmed.substr( 0, slash );
    const std::string arity = trimmed.substr( slash + 1 );
    if( arity.find_first_not_of( "0123456789" ) != std::string::npos
        || arity.size() > 4 ) {
        return false;
    }
    if( name.find_first_of( " \t()/" ) != std::string::npos ) {
        return false;
    }
    out_key = us::PredicateKey();
    out_key.name = name;
    out_key.arity = (std::uint32_t) std::atoi( arity.c_str() );
    return true;
}


std::vector<TraceRow> traceRows( const DebugState& d )
{
    std::vector<TraceRow> rows;
    const auto add = [ &rows ]( TraceRow::Kind kind, const std::string& text,
                                int index ) {
        TraceRow row;
        row.kind = kind;
        row.text = text;
        row.index = index;
        rows.push_back( row );
    };

    if( d.query != us::kNoQuery ) {
        add( TraceRow::Kind::Note, stateLine( d ), -1 );
    }

    if( d.halted && !d.stop.stack.empty() ) {
        add( TraceRow::Kind::Heading, "Stack", -1 );
        for( std::size_t i = 0; i < d.stop.stack.size(); ++i ) {
            const us::StackFrame& f = d.stop.stack[i];
            std::ostringstream os;
            os << ( i == 0 ? kCurrent : "  " ) << f.depth << " "
               << renderValue( f.goal );
            if( !f.file.empty() && f.line > 0 ) {
                os << "  " << f.file << ":" << f.line;
            }
            add( TraceRow::Kind::Frame, os.str(), (int) i );
        }
    }

    if( !d.breakpoints.empty() ) {
        add( TraceRow::Kind::Heading, "Breakpoints", -1 );
        for( std::size_t i = 0; i < d.breakpoints.size(); ++i ) {
            add( TraceRow::Kind::Breakpoint,
                 kBullet + predicateName( d.breakpoints[i] ), (int) i );
        }
    }

    if( d.query != us::kNoQuery && ( d.traced || !d.steps.empty() ) ) {
        add( TraceRow::Kind::Heading, "Trace", -1 );
        if( d.dropped > 0 ) {
            std::ostringstream os;
            os << "\xe2\x80\xa6 " << d.dropped
               << ( d.dropped == 1 ? " earlier step" : " earlier steps" )
               << " not kept";
            add( TraceRow::Kind::Note, os.str(), -1 );
        }
        for( std::size_t i = 0; i < d.steps.size(); ++i ) {
            const us::TraceEvent& e = d.steps[i];
            const bool current = d.halted && i + 1 == d.steps.size();
            std::string text = current ? kCurrent : "  ";
            text += std::string( std::min( e.depth, kMaxIndent ), ' ' );
            text += traceKindName( e.kind ) + " " + renderValue( e.goal );
            add( TraceRow::Kind::Step, text, (int) i );
        }

        const std::uint64_t total = d.dropped + d.steps.size();
        std::ostringstream os;
        os << "-- " << total << ( total == 1 ? " step" : " steps" );
        if( traceWaiting( d ) ) {
            os << " \xc2\xb7 Down past the end for more";
        } else if( d.waitingAnswers ) {
            os << " \xc2\xb7 M-x query.more for its next answers";
        } else if( d.halted ) {
            os << " \xc2\xb7 halted";
        } else if( !d.finished ) {
            os << " \xc2\xb7 running";
        }
        add( TraceRow::Kind::Note, os.str(), -1 );
    }
    return rows;
}


int locateSourceLine( const std::vector<us::ClauseSpan>& spans,
                      const std::vector<std::string>& lines,
                      const std::string& file, std::uint32_t line,
                      const std::string& goalName )
{
    int first = -1;
    for( std::size_t i = 0; i < spans.size(); ++i ) {
        const us::ClauseSpan& s = spans[i];
        if( s.line == 0 || s.file != file || line < s.line ) {
            continue;
        }
        const std::uint32_t end = i + 1 < spans.size()
                                      ? spans[i + 1].textLine
                                      : (std::uint32_t) lines.size();
        if( end <= s.textLine ) {
            continue;
        }
        const std::uint32_t at = s.textLine + ( line - s.line );
        if( at >= end || at >= lines.size() ) {
            continue;
        }
        if( first < 0 ) {
            first = (int) at;
        }
        if( !goalName.empty()
            && lines[at].find( goalName ) != std::string::npos ) {
            return (int) at;
        }
    }
    return first;
}

} // namespace lens
