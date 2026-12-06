# The test runner -- gate G9's module (test-runner.cpp says what it is).
#
# Everything it needs is here: its source, its own golden screens (G9.4,
# recorded by the standard harness), and a check that it runs lens's real
# corpus and finds it passing. lens/CMakeLists.txt names this directory in
# one line, and that line is the whole of what adding it cost (G9.1).

lens_module(lens-module-test-runner
    "${CMAKE_CURRENT_SOURCE_DIR}/test-runner.cpp"
)

# G9.2 and H for this module: what it obtains from lens. Linked by name
# rather than with lens_use_shell(), which is defined after the modules --
# the shell, the nine panels, and this.
add_executable(lens-test-runner-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/test-runner-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../app/local-requests.cpp"
)
target_link_libraries(lens-test-runner-test PRIVATE
    lens-shell lens-panels lens-module-test-runner)
if(NOT MSVC)
    target_compile_options(lens-test-runner-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-test-runner
         COMMAND lens-test-runner-test "${CMAKE_CURRENT_BINARY_DIR}/fixture")
set_tests_properties(lens-test-runner PROPERTIES TIMEOUT 120)

if(BASH_PROGRAM)
    # A corpus of its own, assembled in the build tree: one screen that
    # passes -- its golden copied from lens's own, so it cannot drift --,
    # one whose golden is stale, one whose files are missing, and one that
    # needs an engine. The golden screens below show the panel over it.
    set(FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/fixture")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/test/fixture-index.txt"
                   "${FIXTURE_DIR}/CMakeLists.txt" COPYONLY)
    configure_file("${LENS_SCREEN_DIR}/empty.keys"
                   "${FIXTURE_DIR}/test/screens/empty.keys" COPYONLY)
    configure_file("${LENS_GOLDEN_DIR}/browse-80x24.expected"
                   "${FIXTURE_DIR}/test/golden/browse-80x24.expected" COPYONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/test/fixture-stale.expected"
                   "${FIXTURE_DIR}/test/golden/stale.expected" COPYONLY)

    # The key scripts name a corpus by its absolute path, which only the
    # build knows -- so they are configured into the build tree.
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/test/run-fixture.keys.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/run-fixture.keys" @ONLY)

    foreach(GEOMETRY 80x24 120x40)
        add_test(
            NAME "lens-screen-tests-${GEOMETRY}"
            COMMAND "${BASH_PROGRAM}" "${LENS_SCREEN_RUNNER}"
                    "$<TARGET_FILE:unify-lens>"
                    "${GEOMETRY}"
                    "browse"
                    "${CMAKE_CURRENT_BINARY_DIR}/run-fixture.keys"
                    "${CMAKE_CURRENT_SOURCE_DIR}/golden/tests-${GEOMETRY}.expected"
        )
        set_tests_properties("lens-screen-tests-${GEOMETRY}" PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 60
        )
    endforeach()

    # And lens's real corpus, run in process: every screen that needs no
    # engine must pass -- which is also the proof that the replay is the
    # harness's, since ctest runs the same screens the harness's way.
    get_filename_component(LENS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/test/run-corpus.keys.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/run-corpus.keys" @ONLY)
    add_test(
        NAME lens-test-runner-corpus
        COMMAND "${BASH_PROGRAM}" "${CMAKE_CURRENT_SOURCE_DIR}/test/check-corpus.sh"
                "$<TARGET_FILE:unify-lens>"
                "${CMAKE_CURRENT_BINARY_DIR}/run-corpus.keys"
    )
    set_tests_properties(lens-test-runner-corpus PROPERTIES TIMEOUT 120)
endif()
