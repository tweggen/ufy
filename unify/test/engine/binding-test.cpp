/**
 * @file binding-test.cpp
 *
 * The binding machinery on its own (ROADMAP Phase 1): UnifyContext's two maps,
 * genericUnifyVarWithKnown() and VarTerm::unifyVarTerm(), without a program.
 *
 * A variable is an AssignmentId -- a VarTerm in the scope of the UnifyContext
 * that activated it -- mapped to an InstanceId, which may have a value. Two
 * variables made equal share the InstanceId. Every write goes to the newest
 * context of a search path and every read walks from there to the root, which
 * is what makes backtracking free: drop the context and the binding is gone.
 *
 * The last group asks a real query instead, because the defect it pins --
 * two groups of equal variables joined before either has a value -- gave a
 * wrong answer and not only a wrong map.
 */

#include <vault-unify.hpp>
#include <vault-unify-debug.hpp>

#include <string>
#include <vector>

#include "../session/test-harness.hpp"
#include "../../tools/unify-tool-support.hpp"

namespace {

using namespace unify_test;
using namespace vault::unify;

/** A context with no goal of its own: bindings are all this file is about. */
struct Context : UnifyContext {
    explicit Context( UnifyContext* pParent = NULL )
        : UnifyContext( pParent, GoalPartCursor(), ExecutionState::ClauseIterator() ) {}
};

UnifyResult equate( UnifyContext& top, UnifyContext* pScopeA, const VarTerm& a,
                    UnifyContext* pScopeB, const VarTerm& b )
{
    return b.unifyVarTerm( NULL, &top, pScopeA, pScopeB, &a );
}

UnifyResult give( UnifyContext& top, UnifyContext* pScope, const VarTerm& var,
                  const AbstractTerm& value )
{
    return UnifyContext::genericUnifyVarWithKnown( NULL, &top, pScope, &var, NULL, &value );
}

/** The value of `var` as seen from `top`; "-" when it has none. */
std::string valueOf( const UnifyContext& top, const UnifyContext* pScope, const VarTerm& var )
{
    InstanceId iid = 0;
    boost::shared_ptr<SingleVarInstance> spInstance;
    top.findVarBinding( AssignmentId( pScope ? pScope->getUnifyContextId() : 0,
                                      var.getBinding() ), iid );
    if( iid ) { top.findVarInstance( iid, spInstance ); }
    return spInstance ? spInstance->getTerm()->toString() : std::string( "-" );
}

/** What a program prints, as the lines its `print`s wrote. */
struct Printed : OutputSink {
    std::string text;
    void onOutput( const std::string&, const std::string& strText ) override { text += strText; }
};

std::string run( const std::string& program )
{
    Printed printed;
    {
        RuntimeContext rt;
        rt.setupDone();
        rt.getEngine()->setOutputSink( &printed );
        FileDebugInfo* pInfo = new FileDebugInfo( "<binding-test>" );
        rt.getWorld()->adoptFileDebugInfo( pInfo );
        rt.parseExecuteSegment( program.begin(), program.end(),
                                []( boost::shared_ptr<Job> ) {}, pInfo );
        unifytool::waitForEngineIdle( rt );
    }
    return printed.text;
}

} // namespace

int main()
{
    Registry registry;

    registry.add( "a variable has no value until it is given one, then keeps it", []() {
        Context top;
        VarTerm x;
        ConsTerm red( "red" ), green( "green" );
        UT_CHECK_EQ( valueOf( top, NULL, x ), std::string( "-" ) );
        UT_CHECK_EQ( give( top, NULL, x, red ), UnifyLast );
        UT_CHECK_EQ( valueOf( top, NULL, x ), std::string( "red" ) );
        UT_CHECK_EQ( give( top, NULL, x, red ), UnifyLast );
        UT_CHECK_EQ( give( top, NULL, x, green ), UnifyNot );
        UT_CHECK_EQ( valueOf( top, NULL, x ), std::string( "red" ) );
    } );

    registry.add( "the same VarTerm in two scopes is two variables", []() {
        Context caller;
        Context callee( &caller );
        VarTerm x;
        ConsTerm red( "red" ), green( "green" );
        UT_CHECK_EQ( give( callee, &caller, x, red ), UnifyLast );
        UT_CHECK_EQ( valueOf( callee, &callee, x ), std::string( "-" ) );
        UT_CHECK_EQ( give( callee, &callee, x, green ), UnifyLast );
        UT_CHECK_EQ( valueOf( callee, &caller, x ), std::string( "red" ) );

        /* Made equal across the scopes, as a recursive call's argument is. */
        Context again;
        Context deeper( &again );
        UT_CHECK_EQ( equate( deeper, &again, x, &deeper, x ), UnifyLast );
        UT_CHECK_EQ( give( deeper, &deeper, x, red ), UnifyLast );
        UT_CHECK_EQ( valueOf( deeper, &again, x ), std::string( "red" ) );
    } );

    registry.add( "a binding is seen from below and gone with its context", []() {
        Context root;
        VarTerm x, y;
        ConsTerm red( "red" );
        UT_CHECK_EQ( equate( root, NULL, x, NULL, y ), UnifyLast );
        {
            Context first( &root );
            Context below( &first );
            UT_CHECK_EQ( give( first, NULL, x, red ), UnifyLast );
            UT_CHECK_EQ( valueOf( below, NULL, y ), std::string( "red" ) );
            /* A sibling branch, as after backtracking: nothing of it. */
            Context second( &root );
            UT_CHECK_EQ( valueOf( second, NULL, x ), std::string( "-" ) );
            UT_CHECK_EQ( valueOf( second, NULL, y ), std::string( "-" ) );
        }
        UT_CHECK_EQ( valueOf( root, NULL, x ), std::string( "-" ) );
    } );

    registry.add( "a chain of equal variables: a value given anywhere is everywhere", []() {
        ConsTerm red( "red" ), green( "green" );
        for ( std::size_t at = 0; at < 4; ++at ) {
            Context top;
            VarTerm v[4];
            for ( int i = 0; i < 3; ++i ) {
                UT_CHECK_EQ( equate( top, NULL, v[i], NULL, v[i + 1] ), UnifyLast );
            }
            UT_CHECK_EQ( give( top, NULL, v[at], red ), UnifyLast );
            for ( const VarTerm& var : v ) {
                UT_CHECK_EQ( valueOf( top, NULL, var ), std::string( "red" ) );
                UT_CHECK_EQ( give( top, NULL, var, green ), UnifyNot );
            }
        }
    } );

    registry.add( "two groups joined before either has a value are one group", []() {
        ConsTerm red( "red" ), green( "green" );
        /* {0,1,2} and {3,4,5}, joined at every pair of members either way
         * round; then a value given to each member in turn. */
        for ( int join = 0; join < 18; ++join ) {
            for ( int at = 0; at < 6; ++at ) {
                Context top;
                VarTerm v[6];
                for ( int i : { 0, 1, 3, 4 } ) {
                    UT_CHECK_EQ( equate( top, NULL, v[i], NULL, v[i + 1] ), UnifyLast );
                }
                const int left = join % 3, right = 3 + ( join / 3 ) % 3;
                Context later( &top );      /* the join is made further down */
                UT_CHECK_EQ( join < 9 ? equate( later, NULL, v[left], NULL, v[right] )
                                      : equate( later, NULL, v[right], NULL, v[left] ), UnifyLast );
                Context last( &later );
                UT_CHECK_EQ( give( last, NULL, v[at], red ), UnifyLast );
                for ( const VarTerm& var : v ) {
                    UT_CHECK_EQ( valueOf( last, NULL, var ), std::string( "red" ) );
                    UT_CHECK_EQ( give( last, NULL, var, green ), UnifyNot );
                }
                /* Before the join they are two groups still. */
                Context other( &top );
                UT_CHECK_EQ( give( other, NULL, v[0], red ), UnifyLast );
                UT_CHECK_EQ( valueOf( other, NULL, v[2] ), std::string( "red" ) );
                UT_CHECK_EQ( valueOf( other, NULL, v[3] ), std::string( "-" ) );
            }
        }
    } );

    registry.add( "joined groups joined again, and a group with a value to one without", []() {
        ConsTerm red( "red" ), green( "green" );
        Context top;
        VarTerm v[8];
        for ( int i = 0; i < 8; i += 2 ) { equate( top, NULL, v[i], NULL, v[i + 1] ); }
        UT_CHECK_EQ( equate( top, NULL, v[1], NULL, v[2] ), UnifyLast );
        UT_CHECK_EQ( equate( top, NULL, v[5], NULL, v[6] ), UnifyLast );
        UT_CHECK_EQ( equate( top, NULL, v[7], NULL, v[0] ), UnifyLast );
        UT_CHECK_EQ( equate( top, NULL, v[3], NULL, v[4] ), UnifyLast );   /* already */
        UT_CHECK_EQ( give( top, NULL, v[3], red ), UnifyLast );
        for ( const VarTerm& var : v ) { UT_CHECK_EQ( valueOf( top, NULL, var ), std::string( "red" ) ); }

        VarTerm w[4];
        equate( top, NULL, w[0], NULL, w[1] );
        equate( top, NULL, w[2], NULL, w[3] );
        UT_CHECK_EQ( equate( top, NULL, w[1], NULL, w[2] ), UnifyLast );
        UT_CHECK_EQ( equate( top, NULL, w[3], NULL, v[0] ), UnifyLast );
        for ( const VarTerm& var : w ) { UT_CHECK_EQ( valueOf( top, NULL, var ), std::string( "red" ) ); }

        VarTerm g;
        give( top, NULL, g, green );
        UT_CHECK_EQ( equate( top, NULL, g, NULL, w[0] ), UnifyNot );
    } );

    registry.add( "a query over joined groups answers right", []() {
        UT_CHECK_EQ( run( "query { $a = $b; $c = $d; $b = $c; $d = 1; print( $a, $b, $c, $d ); }" ),
                     std::string( "print: 1,1,1,1\n" ) );
        /* One variable cannot be both. */
        UT_CHECK_EQ( run( "query { $a = $b; $c = $d; $a = $c; $b = 1; $d = 2; print( wrong ); }" ),
                     std::string() );
        /* Through clause heads, and undone by backtracking. */
        UT_CHECK_EQ( run( "same( $x, $x );\n"
                          "maybe( $x, $y ) { same( $x, $y ); }\n"
                          "maybe( $x, $y );\n"
                          "query { same( $a, $b ); same( $c, $d ); maybe( $a, $c );\n"
                          "        $b = 1; $d = 2; print( $a, $c ); }" ),
                     std::string( "print: 1,2\n" ) );
    } );

    registry.add( "one clause's term in two activations is two terms", []() {
        const std::string make = "cons( $x, f( $x ) );\narray( $x, [ $x ] );\nmap( $x, { k: $x } );\n";
        for ( const std::string kind : { "cons", "array", "map" } ) {
            const std::string two = make + "query { " + kind + "( $a, $p ); " + kind + "( $b, $q ); ";
            /* Different values, bound before and after; the same; none. */
            UT_CHECK_EQ( run( make + "query { " + kind + "( 1, $p ); " + kind + "( 2, $q ); $p = $q; print( wrong ); }" ),
                         std::string() );
            UT_CHECK_EQ( run( two + "$p = $q; $a = 1; $b = 2; print( wrong ); }" ), std::string() );
            UT_CHECK_EQ( run( two + "$a = 1; $b = 1; $p = $q; print( yes ); }" ), std::string( "print: yes\n" ) );
            UT_CHECK_EQ( run( two + "$p = $q; $a = 1; print( $b ); }" ), std::string( "print: 1\n" ) );
        }
        /* The very same term is still equal to itself. */
        UT_CHECK_EQ( run( make + "query { cons( $a, $p ); $q = $p; $p = $q; print( yes ); }" ),
                     std::string( "print: yes\n" ) );
    } );

    registry.add( "a variable does not unify with a term it is in", []() {
        const std::string yes = "print: yes\n", no;
        /* As written, through an equal variable, and through other values. */
        UT_CHECK_EQ( run( "query { $x = f( $x ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { f( $x ) = $x; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = [ 1, $x ]; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = { k: $x }; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = f( g( a, $x ) ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = $y; $x = f( $y ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $y = f( $x ); $x = $y; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $y = f( $x ); $y = $x; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = $z; $y = f( $x ); $z = $y; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = $z; $y = f( $x ); $y = $z; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = $u; $y = $v; $x = f( $y ); $y = $x; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = $u; $y = $v; $x = f( $y ); $x = $y; print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $x = f( $y ); $y = g( $x ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( "query { $a = $b; $c = $d; $a = $c; $b = f( $d ); print( yes ); }" ), no );

        /* Through a clause's head, whichever argument comes first. */
        const std::string heads = "same( $x, $x );\nin( f( $x ), $x );\nout( $x, f( $x ) );\n"
                                  "far( $x, $y ) { $z = f( $x ); $y = $z; }\n";
        UT_CHECK_EQ( run( heads + "query { same( $y, f( $y ) ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( heads + "query { same( f( $y ), $y ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( heads + "query { in( $y, $y ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( heads + "query { out( $y, $y ); print( yes ); }" ), no );
        UT_CHECK_EQ( run( heads + "query { far( $y, $y ); print( yes ); }" ), no );

        /* It fails like any other mismatch. */
        UT_CHECK_EQ( run( "p( $x ) { $x = f( $x ); }\np( b );\nquery { p( $y ); print( $y ); }" ),
                     std::string( "print: b\n" ) );
        UT_CHECK_EQ( run( "query { ! $x = f( $x ); print( yes ); }" ), yes );

        /* $y has no open variable while $x is a, and has one again after. */
        UT_CHECK_EQ( run( "try( $x, $y ) { $x = a; $q = g( $y ); $p = g( $q, $y ); print( $p ); 1 = 2; }\n"
                          "try( $x, $y ) { $x = g( $y ); print( wrong ); }\n"
                          "try( $x, $y ) { print( last ); }\n"
                          "query { $y = f( $x ); try( $x, $y ); }" ),
                     std::string( "print: g(g(f(a)),f(a))\nprint: last\n" ) );

        /* What only looks like it. */
        UT_CHECK_EQ( run( "query { $x = $x; print( yes ); }" ), yes );
        UT_CHECK_EQ( run( "query { $x = $y; $y = $x; print( yes ); }" ), yes );
        UT_CHECK_EQ( run( "query { $x = a; $x = $x; $y = f( $x, $x ); print( yes ); }" ), yes );
        UT_CHECK_EQ( run( heads + "query { same( f( $y ), f( $y ) ); print( yes ); }" ), yes );
        /* The same clause inside itself: other variables, though written alike. */
        UT_CHECK_EQ( run( "wrap( $x, f( $x ) );\n"
                          "query { wrap( a, $p ); wrap( $p, $q ); wrap( $q, $r ); print( $r ); }" ),
                     std::string( "print: f(f(f(a)))\n" ) );
    } );

    registry.add( "looking for a variable in a term visits a shared part once", []() {
        /* Written out, $z has 2^40 leaves. */
        std::string program = "query { $v0 = $w; ";
        for ( int i = 1; i <= 40; ++i ) {
            const std::string p = "$v" + std::to_string( i - 1 );
            program += "$v" + std::to_string( i ) + " = f( " + p + ", " + p + " ); ";
        }
        UT_CHECK_EQ( run( program + "$z = $y; $z = $v40; print( yes ); }" ), std::string( "print: yes\n" ) );
        UT_CHECK_EQ( run( program + "$w = $v40; print( yes ); }" ), std::string() );
    } );

    return registry.run( "the binding machinery" );
}
