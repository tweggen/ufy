#
# Engine-item tests -- the engine work plans/todo/lens gate G0 depends on.
#
# Separate from test/session/ on purpose. The session contract suite asserts
# these properties THROUGH the boundary, which is where they matter to a
# front end; these assert them AT the engine, which is where they are
# implemented. When both fail, the pair says whether the engine broke or the
# adapter did -- and that is worth two targets.
#
# Unlike the golden tests these are ordinary C++ executables, so they need
# no shell and are not skippable.
#

add_executable(unify-engine-provenance
    "${CMAKE_CURRENT_SOURCE_DIR}/provenance-catalogue-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/unify-tool-support.cpp"
)
set_target_properties(unify-engine-provenance PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-provenance PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools"
)
target_link_libraries(unify-engine-provenance PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-provenance PRIVATE -Wall -Wextra)
endif()

add_test(NAME unify-engine-provenance COMMAND unify-engine-provenance)
set_tests_properties(unify-engine-provenance PROPERTIES TIMEOUT 120)

# ---------------------------------------------------------------------------
# Engine item E7 -- structured solution values.
# plans/todo/lens/E7-STRUCTURED-VALUES.md.
#
# Two targets rather than one, because the item has two halves that fail
# for different reasons: the resolution of variables nested inside a bound
# term (E7.0/E7.2, which needs a real query and a real UnifyContext), and
# the term-to-Value conversion itself (E7.1, which is a pure function of a
# term and needs no engine at all). When both go red, the pair says which.
# ---------------------------------------------------------------------------

# With them, two that need the same: the binding machinery on its own, the
# engine's end with its listeners and its unknown-predicate warning, and the
# session's `history` (the files against the disk, and the newest changes).
foreach(UNIFY_E7_TEST nested-binding term-value binding lifecycle history)
    add_executable("unify-engine-${UNIFY_E7_TEST}"
        "${CMAKE_CURRENT_SOURCE_DIR}/${UNIFY_E7_TEST}-test.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/unify-tool-support.cpp"
    )
    set_target_properties("unify-engine-${UNIFY_E7_TEST}" PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
    )
    target_include_directories("unify-engine-${UNIFY_E7_TEST}" PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../tools"
    )
    target_link_libraries("unify-engine-${UNIFY_E7_TEST}" PRIVATE vault-unify-core)
    if(NOT MSVC)
        target_compile_options("unify-engine-${UNIFY_E7_TEST}" PRIVATE -Wall -Wextra)
    endif()

    add_test(NAME "unify-engine-${UNIFY_E7_TEST}"
             COMMAND "unify-engine-${UNIFY_E7_TEST}")
    set_tests_properties("unify-engine-${UNIFY_E7_TEST}" PROPERTIES TIMEOUT 120)
endforeach()

# ---------------------------------------------------------------------------
# Engine item E3 -- predicate-scoped retract, which ReplacePredicates and
# `undefine` are built on (lens gate G3.3).
# ---------------------------------------------------------------------------

add_executable(unify-engine-retire-predicate
    "${CMAKE_CURRENT_SOURCE_DIR}/retire-predicate-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/unify-tool-support.cpp"
)
set_target_properties(unify-engine-retire-predicate PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-retire-predicate PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools"
)
target_link_libraries(unify-engine-retire-predicate PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-retire-predicate PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-retire-predicate COMMAND unify-engine-retire-predicate)
set_tests_properties(unify-engine-retire-predicate PROPERTIES TIMEOUT 120)

# Engine item E5 -- source retention, which the browser's edit-and-redefine
# (lens gate G3.3) and the image writer both need.
add_executable(unify-engine-source-retention
    "${CMAKE_CURRENT_SOURCE_DIR}/source-retention-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/unify-tool-support.cpp"
)
set_target_properties(unify-engine-source-retention PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-source-retention PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools"
)
target_link_libraries(unify-engine-source-retention PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-source-retention PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-source-retention COMMAND unify-engine-source-retention)
set_tests_properties(unify-engine-source-retention PROPERTIES TIMEOUT 120)

# Engine item E6 -- canonical printing of ground terms, which an image needs
# for the facts a program asserted (lens gate G4). With the two parser
# defects it could not live with: a negative literal losing its sign, and
# `[]` not parsing.
add_executable(unify-engine-term-print
    "${CMAKE_CURRENT_SOURCE_DIR}/term-print-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/unify-tool-support.cpp"
)
set_target_properties(unify-engine-term-print PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-term-print PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools"
)
target_link_libraries(unify-engine-term-print PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-term-print PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-term-print COMMAND unify-engine-term-print)
set_tests_properties(unify-engine-term-print PROPERTIES TIMEOUT 120)

# Lens gate G4, step 2: the world's ordered change log, and `save` writing it
# as an image (plans/todo/lens/IMAGE-FORMAT.md). Through a real LocalSession,
# because the log's claim is that it sees what the engine's worker does.
add_executable(unify-engine-image-save
    "${CMAKE_CURRENT_SOURCE_DIR}/image-save-test.cpp"
)
set_target_properties(unify-engine-image-save PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-image-save PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-image-save PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-image-save PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-image-save COMMAND unify-engine-image-save)
set_tests_properties(unify-engine-image-save PROPERTIES TIMEOUT 300)

# Engine item E9 -- world reset: a fresh World on the same Engine and worker
# thread, so `load` does not leak a thread per load (lens gate G4.12).
add_executable(unify-engine-world-reset
    "${CMAKE_CURRENT_SOURCE_DIR}/world-reset-test.cpp"
)
set_target_properties(unify-engine-world-reset PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-world-reset PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-world-reset PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-world-reset PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-world-reset COMMAND unify-engine-world-reset)
set_tests_properties(unify-engine-world-reset PROPERTIES TIMEOUT 300)

# Lens gate G4, step 4 -- `load`: an image read whole or refused, replayed
# into a fresh World on the same engine, imports read from the image and
# never from the disk (engine item E13).
add_executable(unify-engine-image-load
    "${CMAKE_CURRENT_SOURCE_DIR}/image-load-test.cpp"
)
set_target_properties(unify-engine-image-load PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-image-load PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-image-load PRIVATE vault-unify-core)
# G4.1 and G4.12 load the showcase program's image.
target_compile_definitions(unify-engine-image-load PRIVATE
    UNIFY_MEDIAPLAYER="${CMAKE_CURRENT_SOURCE_DIR}/../../mediaplayer.ufy")
if(NOT MSVC)
    target_compile_options(unify-engine-image-load PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-image-load COMMAND unify-engine-image-load)
set_tests_properties(unify-engine-image-load PROPERTIES TIMEOUT 300)

# Lens gate G4, step 5 -- `insert` on engine item E12's staged parse: all
# or nothing, a query refused, and atomic against running queries.
add_executable(unify-engine-insert
    "${CMAKE_CURRENT_SOURCE_DIR}/insert-test.cpp"
)
set_target_properties(unify-engine-insert PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-insert PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-insert PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-insert PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-insert COMMAND unify-engine-insert)
set_tests_properties(unify-engine-insert PROPERTIES TIMEOUT 300)

# Lens gate G4, step 7 -- the journal (IMAGE-FORMAT.md section 8): kept as
# the world changes, recovered after a session that ended without saving.
add_executable(unify-engine-journal
    "${CMAKE_CURRENT_SOURCE_DIR}/journal-test.cpp"
)
set_target_properties(unify-engine-journal PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-journal PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-journal PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-journal PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-journal COMMAND unify-engine-journal)
set_tests_properties(unify-engine-journal PROPERTIES TIMEOUT 300)

# Lens gate G4, step 7 -- compaction (G4.14): `save --compact` folds the
# change log into the module text, and the world loads the same.
add_executable(unify-engine-compact
    "${CMAKE_CURRENT_SOURCE_DIR}/compact-test.cpp"
)
set_target_properties(unify-engine-compact PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-compact PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-compact PRIVATE vault-unify-core)
target_compile_definitions(unify-engine-compact PRIVATE
    UNIFY_MEDIAPLAYER="${CMAKE_CURRENT_SOURCE_DIR}/../../mediaplayer.ufy")
if(NOT MSVC)
    target_compile_options(unify-engine-compact PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-compact COMMAND unify-engine-compact)
set_tests_properties(unify-engine-compact PROPERTIES TIMEOUT 300)

# Lens gate G6, step 1 -- the engine's half of a debugger: a query's trace
# ports, a pause that stops only that query, and its goal stack.
add_executable(unify-engine-trace
    "${CMAKE_CURRENT_SOURCE_DIR}/trace-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/unify-tool-support.cpp"
)
set_target_properties(unify-engine-trace PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-trace PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tools"
)
target_link_libraries(unify-engine-trace PRIVATE vault-unify-core)
target_compile_definitions(unify-engine-trace PRIVATE
    UNIFY_MEDIAPLAYER="${CMAKE_CURRENT_SOURCE_DIR}/../../mediaplayer.ufy")
if(NOT MSVC)
    target_compile_options(unify-engine-trace PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-trace COMMAND unify-engine-trace)
set_tests_properties(unify-engine-trace PROPERTIES TIMEOUT 300)

# Lens gate G6, step 2 -- the session's `debug` verb over a real core:
# breakpoints, the goal stack, stepping, trace credit, and `load` with a
# query stopped in the debugger.
add_executable(unify-engine-session-debug
    "${CMAKE_CURRENT_SOURCE_DIR}/session-debug-test.cpp"
)
set_target_properties(unify-engine-session-debug PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-session-debug PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-session-debug PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-session-debug PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-session-debug COMMAND unify-engine-session-debug)
set_tests_properties(unify-engine-session-debug PROPERTIES TIMEOUT 300)

# Engine item E11 -- real demand over a real core: an endless generator
# answered as asked, the engine one answer ahead at most, and a query
# waiting to be asked ended by cancel, release, load or close.
add_executable(unify-engine-session-demand
    "${CMAKE_CURRENT_SOURCE_DIR}/session-demand-test.cpp"
)
set_target_properties(unify-engine-session-demand PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
target_include_directories(unify-engine-session-demand PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)
target_link_libraries(unify-engine-session-demand PRIVATE vault-unify-core)
if(NOT MSVC)
    target_compile_options(unify-engine-session-demand PRIVATE -Wall -Wextra)
endif()
add_test(NAME unify-engine-session-demand COMMAND unify-engine-session-demand)
set_tests_properties(unify-engine-session-demand PROPERTIES TIMEOUT 300)

# include/vault/vault.hpp's io service. The header is POSIX only.
if(NOT MSVC)
    add_executable(unify-engine-io-service
        "${CMAKE_CURRENT_SOURCE_DIR}/io-service-test.cpp"
    )
    set_target_properties(unify-engine-io-service PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
    )
    target_include_directories(unify-engine-io-service PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../include"
    )
    target_compile_definitions(unify-engine-io-service PRIVATE
        VAULT_NO_PPLX
        BOOST_THREAD_VERSION=4
        BOOST_BIND_GLOBAL_PLACEHOLDERS
    )
    target_link_libraries(unify-engine-io-service PRIVATE vault-unify-core)
    target_compile_options(unify-engine-io-service PRIVATE -Wall -Wextra)
    add_test(NAME unify-engine-io-service COMMAND unify-engine-io-service)
    set_tests_properties(unify-engine-io-service PROPERTIES TIMEOUT 60)
endif()
