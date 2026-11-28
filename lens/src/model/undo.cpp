/**
 * @file undo.cpp
 *
 * World undo's small pure helpers -- see undo.hpp. The folds that keep the
 * stack live in model.cpp beside the events they read.
 */

#include "undo.hpp"

namespace lens {

void markAllNotUndoable( WorldUndoState& undo, const std::string& reason )
{
    for( UndoEntry& entry : undo.entries ) {
        if( entry.undoable ) {
            entry.undoable = false;
            entry.reason = reason;
        }
    }
}


bool samePredicate( const us::PredicateKey& a, const us::PredicateKey& b )
{
    return a.name == b.name && a.arity == b.arity;
}

} // namespace lens
