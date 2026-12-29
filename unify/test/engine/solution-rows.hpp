#if !defined( _UNIFY_TEST_SOLUTION_ROWS_HPP )
#define _UNIFY_TEST_SOLUTION_ROWS_HPP

/**
 * @file solution-rows.hpp
 *
 * A job's solutions as text, for suites that only compare answers: one map
 * per solution, `$x` -> the term as it prints. Unbound variables have no
 * row, as at unify-run's prompt.
 */

#include <vault-unify.hpp>
#include <vault-unify-solvejob.hpp>

#include <map>
#include <string>
#include <vector>

typedef std::map<std::string,std::string> SolutionRow;

inline std::vector<SolutionRow> solutionRows(
    const vault::unify::SolveJob::GroundedSolutions& solutions )
{
    std::vector<SolutionRow> rows;
    for( const auto& bindings : solutions ) {
        SolutionRow row;
        for( const auto& b : bindings ) {
            if( !dynamic_cast<const vault::unify::VarTerm*>( b.second ) ) {
                row[ b.first ] = b.second->toContextString( NULL, NULL );
            }
        }
        rows.push_back( row );
    }
    return rows;
}

#endif // _UNIFY_TEST_SOLUTION_ROWS_HPP
