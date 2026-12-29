/**
 * @file vault-unification.cpp
 *
 * @author Timo Weggen
 *
 * Implementation of unification engine.
 */

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
 
#include <boost/shared_ptr.hpp>

#include <list>

#include <vault-unification.hpp>

namespace vault {
namespace unify {
    
std::atomic<InstanceId> UnifyContext::m_iidLast( 1 );


void SingleVarInstance::setValue(
    UnifyContext* pUCTerm,
    const AbstractTerm* pTerm )
{
    m_pUCTerm = pUCTerm;
    m_pTerm = pTerm;
}

    
SingleVarInstance::SingleVarInstance( 
    UnifyContext* pUCTerm,
    const AbstractTerm* pTerm )
        : m_uidClosedIn( 0 )
        , m_pUCTerm( pUCTerm )
        , m_pTerm( pTerm )
{
    // nothing.
}


int UnifyContext::bindVarInstance(
    InstanceId iid,
    boost::shared_ptr<SingleVarInstance> spInstance )
{
    m_mapVarInstances[iid] = spInstance;
    return 0;
}


int UnifyContext::findVarInstance(
    InstanceId iid,
    boost::shared_ptr<SingleVarInstance>& out_spInstance ) const
{
    boost::shared_ptr<SingleVarInstance> spInstance;
    
    // First find the binding.
    const UnifyContext* uc = this;
    while( uc ) {
        // Binding declared locally?
        // VAULT_UNIFY_DI( UNIFY, "UC %lld: Asked to find a binding for InstanceId %lld.\n",
        //     (long long) m_uidUnifyContext,
        //     (long long) iid );

        std::map<InstanceId,
                boost::shared_ptr<SingleVarInstance> >::const_iterator it =
            uc->m_mapVarInstances.find( iid );
        if( it==uc->m_mapVarInstances.end() ) {
            // VAULT_UNIFY_DI( UNIFY, "UC %lld: Not found, considering parent 0x%08x.\n",
            //     (long long) uc->m_uidUnifyContext, (unsigned) uc->m_pParentUnifyContext );
            // Not declared locally. Look for variable in parent.
            uc = uc->m_pParentUnifyContext;
            continue;
        }
        // We have a binding.
        spInstance = it->second;
        break;
    }
    if( spInstance ) {
        // Already instanciated?
        out_spInstance = spInstance;
        return 1;
    } else {
        out_spInstance.reset();
        return 0;
    }
    // Never reached
}


InstanceId UnifyContext::standingInstance( InstanceId iid ) const
{
    for( const UnifyContext* uc = this; uc && uc->m_anyJoined; ) {
        std::map<InstanceId,InstanceId>::const_iterator it = uc->m_mapJoined.find( iid );
        if( it == uc->m_mapJoined.end() ) {
            uc = uc->m_pParentUnifyContext;
        } else {
            // What it was joined to may have been joined since, further down.
            iid = it->second;
            uc = this;
        }
    }
    return iid;
}


int UnifyContext::bindVarBinding(
    AssignmentId aid,
    InstanceId& out_iid,
    InstanceId iidUser )
{
    if( 0==iidUser ) {
        iidUser = ++m_iidLast;
    }
    out_iid = iidUser;
    m_mapVarMappings[aid] = iidUser;    
    return 0;
}


int UnifyContext::findVarBinding(
    AssignmentId aid,
    InstanceId& out_iid,
    UnifyContextId uidOldest ) const
{
    InstanceId iidRes = 0;
    
    // First find the binding.
    const UnifyContext* uc = this;
    if( uc ) {
        VAULT_UNIFY_DI( UNIFY, "UC %lld: Asked to find a binding for varterm %lld::VT%lld \"%s\"\n",
            (long long) m_uidUnifyContext,
            (long long) aid.getUnifyContextId(),
            (long long) aid.getVarTermId(),
            uc->toString().c_str() );
    }
    while( uc && uc->m_uidUnifyContext >= uidOldest ) {
        // Binding declared locally?
        std::map<AssignmentId,InstanceId>::const_iterator it =
            uc->m_mapVarMappings.find( aid );
        if( it==uc->m_mapVarMappings.end() ) {
            // VAULT_UNIFY_DI( UNIFY, "UC %lld: Not found, considering parent 0x%08x.\n",
            //    (long long) uc->m_uidUnifyContext, (unsigned) uc->m_pParentUnifyContext );
            // Not declared locally. Look for variable in parent.
            uc = uc->m_pParentUnifyContext;
            continue;
        }
        // We have a binding.
        iidRes = it->second;
        break;
    }
    if( iidRes ) {
        // Already instanciated?
        VAULT_UNIFY_DI( UNIFY, "UC %lld: Found.\n", (long long) m_uidUnifyContext );
        out_iid = m_anyJoined ? standingInstance( iidRes ) : iidRes;
        return 1;
    } else {
        VAULT_UNIFY_DI( UNIFY, "UC %lld: Not found.\n", (long long) m_uidUnifyContext );
        out_iid= 0;
        return 0;
    }
    // Never reached
}


boost::shared_ptr<SingleVarInstance> UnifyContext::createVarInstance(
        UnifyContext* pUCTerm,
        const AbstractTerm* pTerm )
{
    boost::shared_ptr<SingleVarInstance> spInstance(
        new SingleVarInstance( pUCTerm, pTerm ) );
    if( pUCTerm ) {
        pUCTerm->m_hasValuesInScope = true;
    }
    return spInstance;
}


bool UnifyContext::occursIn(
    const AssignmentId& aid,
    InstanceId iid,
    const UnifyContext* pUCVar,
    const AbstractTerm* pTerm,
    const UnifyContext* pUCTerm ) const
{
    /*
     * The first use of a variable in a clause's head, which is most of what
     * is ever bound: nothing can lead to it yet. Without this, walking a
     * list would look through the rest of it at every step.
     */
    if( !iid && pUCVar && pUCVar != pUCTerm && !pUCVar->m_hasValuesInScope ) {
        return false;
    }

    /*
     * Not recursive, since a list is as deep as it is long. A value is
     * looked through once, however many variables share it, and one without
     * an open variable not even that the next time.
     */
    struct Step {
        const AbstractTerm* pTerm;          // NULL: done with pValue
        const UnifyContext* pUC;
        const SingleVarInstance* pValue;
    };
    struct Value {
        const SingleVarInstance* pValue;
        bool isClosed;
    };
    std::vector<Step> todo;
    std::vector<Value> inside;              // the values being looked through
    std::set<const SingleVarInstance*> seen;
    inside.push_back( Value{ NULL, true } );
    todo.push_back( Step{ pTerm, pUCTerm, NULL } );
    while( !todo.empty() ) {
        const Step here = todo.back();
        todo.pop_back();

        if( !here.pTerm ) {
            const bool isClosed = inside.back().isClosed;
            inside.pop_back();
            if( isClosed ) {
                here.pValue->m_uidClosedIn = m_uidUnifyContext;
            } else {
                inside.back().isClosed = false;
            }
            continue;
        }

        if( const VarTerm* pVar = dynamic_cast<const VarTerm*>( here.pTerm ) ) {
            AssignmentId aidHere(
                here.pUC ? here.pUC->getUnifyContextId() : 0, pVar->getBinding() );
            InstanceId iidHere = 0;
            (void) findVarBinding( aidHere, iidHere, aidHere.getUnifyContextId() );
            if( iidHere ? iidHere == iid : aidHere == aid ) {
                return true;
            }
            boost::shared_ptr<SingleVarInstance> spInstance;
            if( iidHere ) {
                (void) findVarInstance( iidHere, spInstance );
            }
            const SingleVarInstance* pValue = spInstance.get();
            if( pValue && pValue->getTerm() ) {
                if( pValue->m_uidClosedIn && isBelow( pValue->m_uidClosedIn ) ) {
                    continue;
                }
                if( seen.insert( pValue ).second ) {
                    inside.push_back( Value{ pValue, true } );
                    todo.push_back( Step{ NULL, NULL, pValue } );
                    todo.push_back( Step{ pValue->getTerm(), pValue->getUnifyContext(), NULL } );
                    continue;
                }
            }
            // No value, or one seen before and not closed.
            inside.back().isClosed = false;
            continue;
        }

        std::unique_ptr<AbstractTermIterator> pIt( here.pTerm->abstractTermIterator() );
        for( ; pIt && pIt->isValid(); pIt->next() ) {
            if( const AbstractTerm* pChild =
                    dynamic_cast<const AbstractTerm*>( pIt->getTermTraversable() ) ) {
                todo.push_back( Step{ pChild, here.pUC, NULL } );
            }
        }
    }
    return false;
}


bool UnifyContext::isBelow( UnifyContextId uid ) const
{
    // A context's id is higher than its parent's.
    const UnifyContext* uc = this;
    while( uc && uc->m_uidUnifyContext > uid ) {
        uc = uc->m_pParentUnifyContext;
    }
    return uc && uc->m_uidUnifyContext == uid;
}


void UnifyContext::unificationDone(
    UnifyResult unificationResult,
    const Goal* pGoal )
{
    static const char* strUnifyResult[] = { "UnifyError", "UnifyNot", "UnifyLast", "UnifyNotLast" };

    if( unificationResult ) {
        VAULT_UNIFY_DI( UNIFY, "UC %lld: Unification done for %s, result %s, new goal %s.\n",
            (long long) getUnifyContextId(),
            strUnifyResult[((int)unificationResult)+1],
            m_csTermToUnify.getAbstractTerm()->toString().c_str(),
            pGoal?pGoal->toString().c_str():"(nil)" );
    } else {
        // VAULT_UNIFY_DI( UNIFY, "Unification NOT done for %s..\n",
        //    m_csTermToUnify.getAbstractTerm()->toString().c_str() );
    }
    m_isUnificationDone = true;
    m_unificationResult = unificationResult;
    m_pGoal = pGoal; 
}


/**
 * Unify a scoped variable with another (non-scoped) term.
 * pUCVarScope may or may not be this.
 */
UnifyResult UnifyContext::genericUnifyVarWithKnown(
    Engine* pEngine,
    UnifyContext* pUCStackTop,
    UnifyContext* pUCVarScope,
    const VarTerm* pVarTerm,
    UnifyContext* pUCOther,
    const AbstractTerm* pOtherTerm )
{
    VAULT_UNIFY_DI( UNIFY, "Called with ucStackTop==%lld, ucVarScope==%lld, "
        "pVarTerm=%s, ucOther==%lld, pOtherTerm=%s \n", 
        pUCStackTop?pUCStackTop->getUnifyContextId():0ll,
        pUCVarScope?pUCVarScope->getUnifyContextId():0ll,
        pVarTerm?pVarTerm->toString().c_str():"(no term)",
        pUCOther?pUCOther->getUnifyContextId():0ll,
        pOtherTerm?pOtherTerm->toString().c_str():"(no term)"
        );
    
    VAULT_UNIFY_DI( UNIFY, "VarTerm %lld::%lld into %s: Unify with with %s.\n", 
        (long long) pUCVarScope?pUCVarScope->getUnifyContextId():0ll,
        (long long) pVarTerm->getBinding(),
        pUCStackTop->toString().c_str(), 
        pOtherTerm->toString().c_str() );

    /*
     * Is there already a binding for pUCVarScope::pVarTerm in this?
     */
    
    /* 
     * Create the id object for the variable instance in question.
     * The variable instance is associated with the unify context
     * that instanciated the goal part it was created in.
     */
    UnifyContextId uidScope;
    if( pUCVarScope ) {
        uidScope = pUCVarScope->getUnifyContextId();
    } else {
        uidScope = 0;
    }
    AssignmentId aid( uidScope, pVarTerm->getBinding() );
    InstanceId iid = 0;
    boost::shared_ptr<SingleVarInstance> spInstance;
    (void) pUCStackTop->findVarBinding( aid, iid );
    if( iid ) {
        (void) pUCStackTop->findVarInstance( iid, spInstance );
    }

    if( !iid ) {
        /*
         * If do not have any binding yet, create one binding.
         */
        if( pUCStackTop->occursIn( aid, iid, pUCVarScope, pOtherTerm, pUCOther ) ) {
            return UnifyNot;
        }
        spInstance = createVarInstance( pUCOther, pOtherTerm );
        pUCStackTop->bindVarBinding( aid, iid );
        pUCStackTop->bindVarInstance( iid, spInstance );
        // This unifies.
        return UnifyLast;
    } else /* !iid */ {
        /* 
         * I have an instance id. Look, if I already have some content.
         */
        if( spInstance ) {
            // I unify with the other term, if my content unifies.
            return spInstance->getTerm()->unifyTerm(
                pEngine,
                pUCStackTop,
                pUCOther, spInstance->getUnifyContext(), pOtherTerm );            
        } else {
            /*
             * I do not carry content yet. Bind my content to the variable.
             */
            if( pUCStackTop->occursIn( aid, iid, pUCVarScope, pOtherTerm, pUCOther ) ) {
                return UnifyNot;
            }
            spInstance = createVarInstance( pUCOther, pOtherTerm );
            pUCStackTop->bindVarInstance( iid, spInstance );
            // This also unifies.
            return UnifyLast;
        }
    }
    // Never reached.
}


std::string UnifyContext::toString() const
{
    char s[50];
    snprintf( s, 50, "{ id=%lld ", (long long) m_uidUnifyContext );
    std::string strMappings( s );
    bool isFirst = false;
    
    {
        // First find the binding.
            // Binding declared locally?
        std::map<AssignmentId,InstanceId>::const_iterator it =
            m_mapVarMappings.begin();
        std::map<AssignmentId,InstanceId>::const_iterator itEnd =
            m_mapVarMappings.end();
    
        for( ; it != itEnd; ++it ) {
            if( !isFirst ) {
                strMappings += ", ";
            } else {
                isFirst = false;
            }
            AssignmentId aid = it->first;
            InstanceId iid = it->second;
            snprintf( s, 50, "%lld::VT%lld" /* ",%lld" */ "= %lld "
                , (long long) aid.getUnifyContextId()
                , (long long) aid.getVarTermId()
                , (long long) iid
                );
            strMappings += s;
            boost::shared_ptr<SingleVarInstance> spInstance;
            (void) findVarInstance( iid, spInstance );
            if( spInstance ) {
                const UnifyContext* pUC = spInstance->getUnifyContext();
                if( pUC ) {
                    snprintf( s, 50, "%lld::", (long long) pUC->getUnifyContextId() );
                    strMappings += s;
                }
                const AbstractTerm* pTerm = spInstance->getTerm();
                if( pTerm ) {
                    strMappings += pTerm->toString().c_str();
                }
            } else {
                // Not instantiated yet.
            }
        }
    }
    {
        // First find the binding.
            // Binding declared locally?
        std::map<InstanceId,boost::shared_ptr<SingleVarInstance> >::const_iterator it =
            m_mapVarInstances.begin();
        std::map<InstanceId,boost::shared_ptr<SingleVarInstance> >::const_iterator itEnd =
            m_mapVarInstances.end();
    
        for( ; it != itEnd; ++it ) {
            if( !isFirst ) {
                strMappings += ", ";
            } else {
                isFirst = false;
            }
            InstanceId iid = it->first;
            boost::shared_ptr<SingleVarInstance> spInstance = it->second;
            const UnifyContext* pUC = spInstance->getUnifyContext();
            snprintf( s, 50, "%lld: " /* ",%lld" */ "= %lld::\"%s\""
                , (long long) iid
                , (long long) (pUC?pUC->getUnifyContextId():0ll)
                , spInstance->getTerm()->toString().c_str()
                );
            strMappings += s;            
        }
    }
    if( m_pParentUnifyContext ) {
        if( !isFirst ) {
            strMappings += ", ";
        } else {
            isFirst = false;
        }
        strMappings += m_pParentUnifyContext->toString(); 
    }
    strMappings += " }";
    return strMappings;
}


UnifyResult UnifyContext::unifyTerms(
        Engine* pEngine,
        const AbstractTerm* pMyTerm,
        UnifyContext* pUCOther,
        UnifyContext* pUCMine,
        const AbstractTerm* pOther 
        )
{
    UnifyResult res;

#if VAULT_UNIFY_USE_VIRTUAL_DEREF
    const AbstractTerm* pDerefMyTerm = pMyTerm->deref();
    const AbstractTerm* pDerefOther = pOther->deref();
#else
    const AbstractTerm* pDerefMyTerm = pMyTerm;
    const AbstractTerm* pDerefOther = pOther;
#endif

    // TXWTODO: Simplify both sides.
    res = pDerefMyTerm->unifyTerm( pEngine, this, pUCOther, pUCMine, pDerefOther );
    return res;
}


/**
 * Return the result of the actual unification.
 *
 * A unification is successful, if it unified and is not negated.
 * If it is negated, at least one clause must have matched the sequence
 * in order to return a positive result.
 */
UnifyResult UnifyContext::getUnificationResult() const
{
    if( !m_isNegated || UnifyError==m_unificationResult ) {
        return m_unificationResult;
    } else {
        if( Unifies( m_unificationResult ) ) {
            return UnifyNot;
        } else {
            if( m_foundClause ) {
                return UnifyLast;
            } else {
                return UnifyNot;
            }
        }
    }
}


UnifyContext::UnifyContext(
        UnifyContext* parentUnifyContext,
        const GoalPartCursor& csTerm,
        const ExecutionState::ClauseIterator& itClause )
    : m_pParentUnifyContext( parentUnifyContext )
    , m_csTermToUnify( csTerm )
    , m_anyJoined( parentUnifyContext && parentUnifyContext->m_anyJoined )
    , m_hasValuesInScope( false )
    , m_pGoal( NULL )
    , m_itClause( itClause )
    , m_isUnificationDone( false )
    , m_unificationResult( UnifyError )
    , m_isNegated( false )
    , m_foundClause( false )
{
    // Engine item E14. C++11 guarantees the INITIALISATION of a
    // function-local static is thread-safe; it says nothing about the
    // increment, which is what this actually does on every call.
    static std::atomic<UnifyContextId> uidNextUnifyContext( 1 );
    m_uidUnifyContext = ++uidNextUnifyContext;
}


/**
 * See adoptTerm()'s comment (include/vault-unify.hpp).
 *
 * ROADMAP Phase 2 ("findall"): adopted terms are no longer always a single
 * leaf 0-arity ConsTerm (ArithEvalBuiltinClause's original use case,
 * vault-unify-clause-builtin-arith.cpp) -- SolveJob::performSlice()'s
 * __builtin_findall handling (vault-unify-solvejob.cpp) adopts a whole
 * ArrayTerm subtree of freshly resolveTermGrounded()-cloned elements. Every
 * adopted term is collected via collectTermTree() into ONE de-duplicated
 * set (exactly the pattern World::~World()/~SolveJob() use for their own
 * term trees -- see the ownership note above collectTermTree()'s
 * declaration, include/vault-unify.hpp) before anything is deleted, so this
 * remains correct and leak-free whether an adopted term is a single leaf
 * (the set then holds just that one pointer, identical to the old plain
 * `delete`) or a whole freshly-cloned tree (nothing adopted here is ever
 * shared with any pre-existing clause/query term tree, so there is no risk
 * of colliding with those trees' own de-duplicated sweeps).
 */
UnifyContext::~UnifyContext()
{
    std::set<const AbstractTerm*> visited;
    std::vector<AbstractTerm*>::const_iterator it, itEnd = m_lsAdoptedTerms.end();
    for( it = m_lsAdoptedTerms.begin(); it != itEnd; ++it ) {
        collectTermTree( *it, visited );
    }
    std::set<const AbstractTerm*>::const_iterator itV, itVEnd = visited.end();
    for( itV = visited.begin(); itV != itVEnd; ++itV ) {
        delete *itV;
    }
}


};
};


