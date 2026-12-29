/**
 * @file vault-unify-change-log.cpp
 *
 * See the header. Every function here runs under World::clauseDbMutex().
 */

#include <vault-unify-change-log.hpp>

namespace vault {
namespace unify {

void ChangeLog::anchor( ChangeEntry& e )
{
    if( !m_open.empty() ) {
        e.duringEntry = m_open.back();
        e.duringAfter = entry( m_open.back() ).clauses;
    }
}


uint32_t ChangeLog::openText( bool moduleText, const std::string& uri,
                              const boost::shared_ptr<const std::string>& text,
                              ChangeEntry::Policy policy, uint64_t generation,
                              const std::string& canonicalKey, bool wholeFile )
{
    ChangeEntry e;
    e.kind = ChangeEntry::TEXT;
    e.generation = generation;
    e.moduleText = moduleText;
    e.uri = uri;
    e.text = text;
    e.policy = policy;
    e.open = true;
    e.wholeFile = wholeFile;
    anchor( e );
    m_entries.push_back( e );
    const uint32_t id = (uint32_t) m_entries.size();
    m_open.push_back( id );
    if( !canonicalKey.empty() ) {
        m_canonical[ canonicalKey ] = id;
    }
    return id;
}


void ChangeLog::closeText( uint32_t id, uint32_t errors )
{
    if( m_open.empty() || m_open.back() != id ) {
        return;   // a caller bug; the log stays as it was rather than lie
    }
    m_open.pop_back();
    ChangeEntry& e = entry( id );
    e.errors = errors;
    e.open = false;
}


void ChangeLog::noteAppend( const Clause* pClause, bool asserted,
                            uint64_t generation,
                            uint32_t& out_entry, uint32_t& out_ordinal )
{
    out_entry = 0;
    out_ordinal = 0;
    if( asserted ) {
        ChangeEntry e;
        e.kind = ChangeEntry::ASSERT;
        e.generation = generation;
        e.pClause = pClause;
        anchor( e );
        m_entries.push_back( e );
        out_entry = (uint32_t) m_entries.size();
        return;
    }
    if( m_open.empty() ) {
        return;
    }
    ChangeEntry& text = entry( m_open.back() );
    out_entry = m_open.back();
    out_ordinal = ++text.clauses;
}


void ChangeLog::noteRetract( const Clause* pClause, uint32_t targetEntry,
                             uint32_t targetOrdinal, uint64_t generation )
{
    ChangeEntry e;
    e.kind = ChangeEntry::RETRACT;
    e.generation = generation;
    e.pClause = pClause;
    e.targetEntry = targetEntry;
    e.targetOrdinal = targetOrdinal;
    anchor( e );
    m_entries.push_back( e );
}


void ChangeLog::noteUndefine( const std::string& name, int arity,
                              uint32_t retired, uint64_t generation )
{
    ChangeEntry e;
    e.kind = ChangeEntry::UNDEFINE;
    e.generation = generation;
    e.name = name;
    e.arity = arity;
    e.retired = retired;
    anchor( e );
    m_entries.push_back( e );
}


void ChangeLog::position( uint32_t& out_entry, uint32_t& out_clauses ) const
{
    out_entry = 0;
    out_clauses = 0;
    if( !m_open.empty() ) {
        out_entry = m_open.back();
        out_clauses = m_entries[ out_entry - 1 ].clauses;
    }
}


void ChangeLog::noteImportAlias( const std::string& canonicalKey,
                                 const std::string& resolvedPath )
{
    std::map<std::string, uint32_t>::const_iterator it
        = m_canonical.find( canonicalKey );
    if( it == m_canonical.end() ) {
        return;   // the first import of it never read a text (it failed)
    }
    ChangeEntry& e = entry( it->second );
    if( resolvedPath == e.uri ) {
        return;
    }
    for( size_t i = 0; i < e.aliases.size(); ++i ) {
        if( e.aliases[i] == resolvedPath ) {
            return;
        }
    }
    e.aliases.push_back( resolvedPath );
}

} // namespace unify
} // namespace vault
