#
# Session-boundary tests -- gate G0 of plans/todo/lens/ACCEPTANCE.md.
#
# Three things are built here, and they are deliberately three rather than
# one, because they fail for different reasons and a single target would
# hide which:
#
#   unify-session-isolation   G0.1 -- does the boundary header stand alone?
#   unify-session-hygiene     G0.2 -- does it name an engine type? (a script)
#   unify-session-contract    G0.3-G0.11 -- does an implementation obey it?
#

# ---------------------------------------------------------------------------
# G0.1 -- compile isolation.
#
# The boundary header is COPIED into a directory of its own and the isolation
# translation unit is compiled with that directory as its ONLY include path.
# Compiling against include/ instead would prove nothing: vault-unify.hpp
# lives there too, so `#include "vault-unify.hpp"` from inside the boundary
# header would resolve happily and the gate would pass while the abstraction
# leaked. Staging it is what makes the check mean what it says.
# ---------------------------------------------------------------------------

set(UNIFY_SESSION_ISOLATION_DIR "${CMAKE_CURRENT_BINARY_DIR}/isolation-include")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/../../include/vault-unify-session.hpp"
    "${UNIFY_SESSION_ISOLATION_DIR}/vault-unify-session.hpp"
    COPYONLY
)

add_executable(unify-session-isolation
    "${CMAKE_CURRENT_SOURCE_DIR}/isolation-tu.cpp"
)
set_target_properties(unify-session-isolation PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
# No target_link_libraries: it must not need the engine to build or to link.
target_include_directories(unify-session-isolation PRIVATE
    "${UNIFY_SESSION_ISOLATION_DIR}"
)
if(NOT MSVC)
    target_compile_options(unify-session-isolation PRIVATE -Wall -Wextra)
endif()

add_test(NAME unify-session-isolation COMMAND unify-session-isolation)

# ---------------------------------------------------------------------------
# G0.2 -- header hygiene.
# ---------------------------------------------------------------------------

find_program(BASH_PROGRAM bash)
if(BASH_PROGRAM)
    add_test(
        NAME unify-session-hygiene
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/check-header-hygiene.sh"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../include/vault-unify-session.hpp"
    )
else()
    message(WARNING "bash not found; skipping the G0.2 session-header hygiene test.")
endif()

# ---------------------------------------------------------------------------
# G0.3-G0.11 -- the contract suite.
#
# One suite, run against every Session implementation. Adding an
# implementation means adding a registration call in contract-main.cpp and
# nothing else; if a suite case needs to know which implementation it is
# running against, that case is testing the implementation rather than the
# contract and belongs somewhere else.
# ---------------------------------------------------------------------------

add_executable(unify-session-contract
    "${CMAKE_CURRENT_SOURCE_DIR}/contract-main.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/contract-suite.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/fake-session.cpp"
)
set_target_properties(unify-session-contract PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-session-contract PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    # LocalSession lives in the engine, not in the boundary: the contract
    # suite is the only thing outside src/ that includes it.
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-session-contract PRIVATE vault-unify-core vault-unify-remote)
if(NOT MSVC)
    target_compile_options(unify-session-contract PRIVATE -Wall -Wextra)
endif()

add_test(NAME unify-session-contract COMMAND unify-session-contract)
set_tests_properties(unify-session-contract PROPERTIES TIMEOUT 120)

# ---------------------------------------------------------------------------
# G7 -- the remote session's wire format, on its own: every message round
# trips field for field, and every malformed payload is refused.
# ---------------------------------------------------------------------------

add_executable(unify-remote-codec
    "${CMAKE_CURRENT_SOURCE_DIR}/remote-codec-test.cpp"
)
set_target_properties(unify-remote-codec PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-remote-codec PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# The remote library alone: the codec needs no engine, and this proves it.
target_link_libraries(unify-remote-codec PRIVATE vault-unify-remote)
if(NOT MSVC)
    target_compile_options(unify-remote-codec PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-remote-codec COMMAND unify-remote-codec)

# ...and a real core behind a SessionServer: what the contract leaves open --
# replay or expiry, the handshake, ids the proxy never gave.
add_executable(unify-remote-session
    "${CMAKE_CURRENT_SOURCE_DIR}/remote-session-test.cpp"
)
set_target_properties(unify-remote-session PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-remote-session PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-remote-session PRIVATE vault-unify-core vault-unify-remote)
if(NOT MSVC)
    target_compile_options(unify-remote-session PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-remote-session COMMAND unify-remote-session)
set_tests_properties(unify-remote-session PROPERTIES TIMEOUT 120)

# ---------------------------------------------------------------------------
# G3.7 -- growth under redefinition: a benchmark, deliberately NOT a test.
#
# The bounds are agreed (ACCEPTANCE.md G3.7) but not enforced: the current
# engine fails them by design, and the maintainer chose not to optimise an
# engine that may be redesigned. It is built so it cannot rot, and run by
# hand: `unify-growth-bench [--quick] [--enforce]`. It speaks only Session,
# so it measures a redesigned core unchanged.
# ---------------------------------------------------------------------------

add_executable(unify-growth-bench
    "${CMAKE_CURRENT_SOURCE_DIR}/growth-bench.cpp"
)
set_target_properties(unify-growth-bench PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-growth-bench PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-growth-bench PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-growth-bench PRIVATE -Wall -Wextra)
endif()
