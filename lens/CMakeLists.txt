#
# CMake build for lens/ ("unify-lens", a text-mode operating environment for
# Unify -- plans/todo/lens/).
#
# Standalone, the same way unify/ is: there is no top-level CMakeLists in
# this repository, and each module builds on its own. lens depends on the
# engine, which it pulls in as a subdirectory rather than expecting an
# installed package, so one command builds everything.
#
# Targets:
#   lens-layout       static library: the tiling tree and geometry solver.
#                     PURE -- no engine, no terminal library, no I/O.
#   lens-layout-test  the G1.2/G1.3 model tests.
#
# The layering rule (ARCHITECTURE.md section 1) is one arrow:
#   app -> panels -> model,  app -> term
# with model/ and panels/ seeing neither FTXUI nor an engine header. It is
# enforced mechanically, not by convention -- see test/check-layering.sh,
# gates G1.5 and G1.6.
#

cmake_minimum_required(VERSION 3.16)

# ---------------------------------------------------------------------------
# Windows: Boost comes from vcpkg, whose toolchain file CMake does not look
# for by itself. If none was named, use the vcpkg that VCPKG_ROOT names --
# or, without it, the one in ../vcpkg beside this checkout -- so the same
# `cmake -S ... -B ...` line works on every platform. Must come before
# project(). (The same block is in unify/CMakeLists.txt.)
# ---------------------------------------------------------------------------
if(CMAKE_HOST_WIN32 AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if(DEFINED ENV{VCPKG_ROOT})
        file(TO_CMAKE_PATH "$ENV{VCPKG_ROOT}" _unify_vcpkg_root)
        set(_unify_vcpkg_from "VCPKG_ROOT")
    else()
        get_filename_component(_unify_vcpkg_root
            "${CMAKE_CURRENT_SOURCE_DIR}/../../vcpkg" ABSOLUTE)
        set(_unify_vcpkg_from "../vcpkg beside the checkout")
    endif()
    if(EXISTS "${_unify_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
        set(CMAKE_TOOLCHAIN_FILE "${_unify_vcpkg_root}/scripts/buildsystems/vcpkg.cmake"
            CACHE FILEPATH "vcpkg's toolchain file (${_unify_vcpkg_from})")
        message(STATUS "Using vcpkg from ${_unify_vcpkg_from}: ${_unify_vcpkg_root}")
    endif()
endif()

project(unify-lens CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# MSVC needs telling two things that GCC and Clang infer.
#
#   /utf-8   The sources are UTF-8 and so are their literals. MSVC otherwise
#            reads them in the system codepage, which turns a box-drawing
#            character constant into "error C2015: too many characters in
#            constant" and silently corrupts non-ASCII string literals that
#            do compile.
#
#   /bigobj  Boost.Spirit Qi grammars generate enormous numbers of template
#            instantiations, and the parser exceeds MSVC's default per-object
#            section limit (error C1128). Harmless everywhere else -- it only
#            raises a ceiling.
#
# Set directory-wide rather than per target, so tests and any target added
# later inherit them; a translation unit that needs one of these and does not
# get it fails in a way that names neither.
# ---------------------------------------------------------------------------
if(MSVC)
    add_compile_options(/utf-8 /bigobj)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# Same knob, same spelling as the engine's, so one flag configures both.
set(UNIFY_SANITIZE "" CACHE STRING "Sanitizer(s) to build with (e.g. 'address,undefined'); empty disables")
if(NOT MSVC AND UNIFY_SANITIZE)
    add_compile_options(-fsanitize=${UNIFY_SANITIZE} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${UNIFY_SANITIZE})
endif()

# The engine. Built as a subproject so `cmake -S lens` is the only command a
# newcomer needs; LENS_UNIFY_DIR exists so a packager can point elsewhere.
set(LENS_UNIFY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../unify"
    CACHE PATH "Path to the unify engine module")
if(NOT TARGET vault-unify-core)
    add_subdirectory("${LENS_UNIFY_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/unify")
endif()

enable_testing()

find_program(BASH_PROGRAM bash)

# ---------------------------------------------------------------------------
# layout/ -- the tiling tree and the solver.
#
# Deliberately its own library with no dependencies at all. It is the part of
# lens most worth testing and least worth coupling: a tiling solver that
# needed a terminal to be tested would not get tested.
# ---------------------------------------------------------------------------

add_library(lens-layout STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/layout/layout-tree.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/layout/solver.cpp"
)
target_include_directories(lens-layout PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(NOT MSVC)
    target_compile_options(lens-layout PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# modreg/ -- the command table, keymaps, and the help surfaces generated from
# them. Pure: it depends on neither the engine nor a terminal library, which
# is what lets the "H" criterion be tested without either.
# ---------------------------------------------------------------------------

add_library(lens-modreg STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/modreg/command.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/modreg/keymap.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/modreg/help.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/modreg/config.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/modreg/profile.cpp"
)
target_include_directories(lens-modreg PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(NOT MSVC)
    target_compile_options(lens-modreg PRIVATE -Wall -Wextra)
endif()

add_executable(lens-modreg-test "${CMAKE_CURRENT_SOURCE_DIR}/test/modreg-test.cpp")
target_link_libraries(lens-modreg-test PRIVATE lens-modreg)
if(NOT MSVC)
    target_compile_options(lens-modreg-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-modreg COMMAND lens-modreg-test)
set_tests_properties(lens-modreg PROPERTIES TIMEOUT 120)

# ---------------------------------------------------------------------------
# model/ -- the character grid. Pure: it is the value `view` produces and the
# only thing the terminal layer ever draws.
# ---------------------------------------------------------------------------

# The language reference, extracted at build time -- UI.md section 5.3's
# third source of help. One topic per builtin from SPEC.md section 9 and one
# per reserved word from LANGUAGE.md's reference table, so F1 on `findall`
# shows what the documents say rather than a copy that has fallen behind
# them. The extractor is strict on purpose: a document it can no longer read
# stops the build, rather than quietly emitting fewer topics.
add_executable(lens-help-extract "${CMAKE_CURRENT_SOURCE_DIR}/tools/help-extract.cpp")
if(NOT MSVC)
    target_compile_options(lens-help-extract PRIVATE -Wall -Wextra)
endif()
set(LENS_HELP_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(LENS_LANGUAGE_HELP "${LENS_HELP_GENERATED_DIR}/language-help.inc")
add_custom_command(
    OUTPUT "${LENS_LANGUAGE_HELP}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${LENS_HELP_GENERATED_DIR}"
    COMMAND lens-help-extract
            "${LENS_UNIFY_DIR}/SPEC.md"
            "${LENS_UNIFY_DIR}/LANGUAGE.md"
            "${LENS_LANGUAGE_HELP}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${LENS_LANGUAGE_HELP}"
    DEPENDS lens-help-extract
            "${LENS_UNIFY_DIR}/SPEC.md"
            "${LENS_UNIFY_DIR}/LANGUAGE.md"
    COMMENT "Extracting the language reference into lens's help"
    VERBATIM
)

add_library(lens-model STATIC
    "${LENS_LANGUAGE_HELP}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/catalogue.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/cell-grid.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/completion.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/help-content.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/image.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/results.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/rule-change.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/rule-text.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/debugger.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/undo.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/editor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/transcript.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/text-wrap.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/unicode.cpp"
)
target_link_libraries(lens-model PUBLIC lens-modreg)
# The session boundary only -- a header of pure standard C++ (gate G0.1), so
# this costs no link dependency and the model still needs no engine to be
# tested. That is the whole point of having drawn a boundary.
target_include_directories(lens-model PUBLIC
    "${LENS_UNIFY_DIR}/include"
)
target_include_directories(lens-model PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(lens-model PRIVATE "${LENS_HELP_GENERATED_DIR}")
if(NOT MSVC)
    target_compile_options(lens-model PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# The shell -- the model, the view, the stock layouts -- and the modules.
#
# One object library, linked into the app and into every test that wants
# lens as shipped. It was a list of the same four sources repeated in each
# of those, and with modules (src/model/module.hpp, gate G9) a list would
# have to be repeated a fifth time for every module: object files, because a
# module registers itself from a static object no other file names, and the
# linker drops an archive member nobody references.
# ---------------------------------------------------------------------------

add_library(lens-shell OBJECT
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/model.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/view.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/module.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/panel-kit.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/layouts.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/model/key-script.cpp"
)
target_link_libraries(lens-shell PUBLIC lens-model lens-modreg lens-layout)
if(NOT MSVC)
    target_compile_options(lens-shell PRIVATE -Wall -Wextra)
endif()

# lens_module(<target> <sources>...) -- what a module's CMakeLists.txt calls.
#
# Makes the module an object library over the model (and nothing else: the
# layering gate holds src/panels/ and src/modules/ to model/'s rules), and
# adds it to the list lens_use_shell() links. A module is then a directory
# with a CMakeLists.txt that calls this, and one add_subdirectory() line
# below -- the whole of what adding one costs (UI.md section 7.1).
function(lens_module target)
    add_library(${target} OBJECT ${ARGN})
    target_link_libraries(${target} PUBLIC lens-model lens-modreg lens-layout)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
    set_property(GLOBAL APPEND PROPERTY LENS_MODULE_TARGETS ${target})
endfunction()

# What a module's own golden screens use, as the shell's do (G9.4): the
# standard harness and where its goldens live. Set before the modules, so
# their CMakeLists.txt can name them.
set(LENS_SCREEN_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/test/run-screen-test.sh")
set(LENS_SCREEN_DIR    "${CMAKE_CURRENT_SOURCE_DIR}/test/screens")
set(LENS_GOLDEN_DIR    "${CMAKE_CURRENT_SOURCE_DIR}/test/golden")

# The modules, one line each. src/panels/ is the nine panels lens ships.
add_subdirectory(src/panels)
add_subdirectory(src/modules/test-runner)

get_property(LENS_MODULES GLOBAL PROPERTY LENS_MODULE_TARGETS)

# lens_use_shell(<target>) -- link the shell and every module into it.
function(lens_use_shell target)
    target_link_libraries(${target} PRIVATE lens-shell ${LENS_MODULES})
endfunction()

# The shell's own behaviour needs the model, the view and the layouts, so it
# links the same sources the app does rather than a library -- they are not
# worth a library of their own until a second consumer appears.
add_executable(lens-shell-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/shell-test.cpp"
)
lens_use_shell(lens-shell-test)
target_link_libraries(lens-shell-test PRIVATE lens-model lens-modreg lens-layout)
if(NOT MSVC)
    target_compile_options(lens-shell-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-shell COMMAND lens-shell-test)
set_tests_properties(lens-shell PROPERTIES TIMEOUT 120)

# Gate G5: the Solutions table, the Inspector and Diagnostics, asserted on
# the model with hand-built session events (test/inspect-test.cpp says why).
# G9: the module conformance test over every module linked in, and a probe
# module lens has never heard of, defined in the test itself.
add_executable(lens-module-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/module-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/local-requests.cpp"
)
lens_use_shell(lens-module-test)
if(NOT MSVC)
    target_compile_options(lens-module-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-module COMMAND lens-module-test)
set_tests_properties(lens-module PROPERTIES TIMEOUT 120)

add_executable(lens-inspect-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/inspect-test.cpp"
)
lens_use_shell(lens-inspect-test)
target_link_libraries(lens-inspect-test PRIVATE lens-model lens-modreg lens-layout)
if(NOT MSVC)
    target_compile_options(lens-inspect-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-inspect COMMAND lens-inspect-test)
set_tests_properties(lens-inspect PROPERTIES TIMEOUT 120)

# Gate G3: the Catalogue and the Source panel's definition view, on the model.
add_executable(lens-browser-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/browser-test.cpp"
)
lens_use_shell(lens-browser-test)
target_link_libraries(lens-browser-test PRIVATE lens-model lens-modreg lens-layout)
if(NOT MSVC)
    target_compile_options(lens-browser-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-browser COMMAND lens-browser-test)
set_tests_properties(lens-browser PROPERTIES TIMEOUT 120)

# Gate G3.6, part 1: the editor's buffer never loses text. The buffer alone,
# with no model, no keys and no screen.
add_executable(lens-editor-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/editor-test.cpp"
)
target_link_libraries(lens-editor-test PRIVATE lens-model)
if(NOT MSVC)
    target_compile_options(lens-editor-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-editor COMMAND lens-editor-test)
set_tests_properties(lens-editor PROPERTIES TIMEOUT 120)

# Gate G3.6, part 2: a CJK and combining-mark corpus lines up -- measured,
# drawn, in the Solutions table and under the Source panel's cursor.
add_executable(lens-width-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/width-test.cpp"
)
lens_use_shell(lens-width-test)
target_link_libraries(lens-width-test PRIVATE lens-model lens-modreg lens-layout)
if(NOT MSVC)
    target_compile_options(lens-width-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-width COMMAND lens-width-test)
set_tests_properties(lens-width PROPERTIES TIMEOUT 120)

# Gate G3.6, part 3: Tab in the Source editor completes catalogue predicates,
# builtins from describe() and the variables of the clause the point is in.
add_executable(lens-completion-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/completion-test.cpp"
)
lens_use_shell(lens-completion-test)
target_link_libraries(lens-completion-test PRIVATE lens-model lens-modreg lens-layout)
if(NOT MSVC)
    target_compile_options(lens-completion-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-completion COMMAND lens-completion-test)
set_tests_properties(lens-completion PROPERTIES TIMEOUT 120)

# The third test category: what happens BETWEEN frames. See the file's own
# comment for why neither the model tests nor the golden screens could see
# the bug it was written for.
add_executable(lens-interaction-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/interaction-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/driver.cpp"
)
lens_use_shell(lens-interaction-test)
target_link_libraries(lens-interaction-test PRIVATE lens-model lens-modreg lens-layout)
if(NOT MSVC)
    target_compile_options(lens-interaction-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-interaction COMMAND lens-interaction-test)
set_tests_properties(lens-interaction PROPERTIES TIMEOUT 120)

# The transcript against a REAL engine (gate G2). Every other model test runs
# with no engine at all, which is what the boundary is for -- and it means
# none of them can say what ten thousand solutions or a cancel that crosses
# to a core which cannot stop actually do. This suite holds the pair: a Model
# and a SessionBridge, driven the way --script drives them, and asserted on
# the model rather than on a grid.
add_executable(lens-session-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/session-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/session-bridge.cpp"
)
lens_use_shell(lens-session-test)
target_link_libraries(lens-session-test PRIVATE lens-model lens-modreg lens-layout
                                              vault-unify-core vault-unify-remote)
target_include_directories(lens-session-test PRIVATE "${LENS_UNIFY_DIR}/src")
if(NOT MSVC)
    target_compile_options(lens-session-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-session COMMAND lens-session-test)
set_tests_properties(lens-session PROPERTIES TIMEOUT 300)
# G7.8: the same suite with the engine across a socket -- a SessionServer in
# front of it and the bridge connected as `unify-lens --connect` connects.
# The model-level half of "no panel behaves differently when remote": every
# assertion here, on the model and never on a grid, holds both ways.
add_test(NAME lens-session-remote COMMAND lens-session-test --remote)
set_tests_properties(lens-session-remote PROPERTIES TIMEOUT 300)

# Gate G4 from lens's side: save, load and insert through the commands, the
# startup goal in the transcript, and the confirmation before a load over
# unsaved changes -- against a real engine, asserted on the model.
# G6: lens's debugger -- the Trace panel, the step keys, the Source mark
# and the help topic -- on the model, and against a real engine.
add_executable(lens-debug-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/debug-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/session-bridge.cpp"
)
lens_use_shell(lens-debug-test)
target_link_libraries(lens-debug-test PRIVATE lens-model lens-modreg lens-layout
                                            vault-unify-core vault-unify-remote)
target_include_directories(lens-debug-test PRIVATE "${LENS_UNIFY_DIR}/src")
if(NOT MSVC)
    target_compile_options(lens-debug-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-debug COMMAND lens-debug-test)
set_tests_properties(lens-debug PROPERTIES TIMEOUT 300)
add_test(NAME lens-debug-remote COMMAND lens-debug-test --remote)
set_tests_properties(lens-debug-remote PROPERTIES TIMEOUT 300)

add_executable(lens-image-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/image-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/session-bridge.cpp"
)
lens_use_shell(lens-image-test)
target_link_libraries(lens-image-test PRIVATE lens-model lens-modreg lens-layout
                                            vault-unify-core vault-unify-remote)
target_include_directories(lens-image-test PRIVATE "${LENS_UNIFY_DIR}/src")
if(NOT MSVC)
    target_compile_options(lens-image-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-image COMMAND lens-image-test)
set_tests_properties(lens-image PROPERTIES TIMEOUT 300)
add_test(NAME lens-image-remote COMMAND lens-image-test --remote)
set_tests_properties(lens-image-remote PROPERTIES TIMEOUT 300)

# G7.3 and G7.4: the engine across a socket going out of reach, and coming
# back -- the same session, one that expired, one replaced. Remote only.
add_executable(lens-remote-test
    "${CMAKE_CURRENT_SOURCE_DIR}/test/remote-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/session-bridge.cpp"
)
lens_use_shell(lens-remote-test)
target_link_libraries(lens-remote-test PRIVATE lens-model lens-modreg lens-layout
                                             vault-unify-core vault-unify-remote)
target_include_directories(lens-remote-test PRIVATE "${LENS_UNIFY_DIR}/src")
if(NOT MSVC)
    target_compile_options(lens-remote-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-remote COMMAND lens-remote-test)
set_tests_properties(lens-remote PROPERTIES TIMEOUT 300)

add_executable(lens-grid-test "${CMAKE_CURRENT_SOURCE_DIR}/test/grid-test.cpp")
target_link_libraries(lens-grid-test PRIVATE lens-model)
if(NOT MSVC)
    target_compile_options(lens-grid-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-grid COMMAND lens-grid-test)
set_tests_properties(lens-grid PROPERTIES TIMEOUT 120)

# ---------------------------------------------------------------------------
# term/ -- FTXUI, and nothing else in the tree sees it (gate G1.5).
#
# Optional so that everything above the seam still builds, and every gate
# except the ones that need a screen still runs, on a machine with no network
# to fetch it. That is not a hypothetical convenience: the whole of G1.2,
# G1.3, G1.7 and the "H" criteria are provable without a terminal, and making
# them depend on a git fetch would be coupling the testable parts to the
# untestable one.
# ---------------------------------------------------------------------------

option(LENS_BUILD_TERM "Build the FTXUI terminal backend (fetches FTXUI)" ON)

if(LENS_BUILD_TERM)
    include(FetchContent)
    # Pinned, never a branch: a terminal library that changed under the
    # goldens would look like a lens regression.
    FetchContent_Declare(ftxui
        GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI.git
        GIT_TAG        v7.0.3
        GIT_SHALLOW    TRUE
    )
    set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(FTXUI_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
    set(FTXUI_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
    set(FTXUI_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(ftxui)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch-ftxui.cmake")

    add_library(lens-term STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/term/ftxui-terminal.cpp"
    )
    target_include_directories(lens-term PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(lens-term
        PUBLIC  lens-model lens-modreg
        PRIVATE ftxui::screen ftxui::dom ftxui::component
    )
    if(NOT MSVC)
        target_compile_options(lens-term PRIVATE -Wall -Wextra)
    endif()
endif()

# ---------------------------------------------------------------------------
# app/ -- the composition root, and the only place that knows both the
# terminal and the model exist.
# ---------------------------------------------------------------------------

add_executable(unify-lens
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/main.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/session-bridge.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/local-requests.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/history-file.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/driver.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/spec.cpp"
)
lens_use_shell(unify-lens)
target_link_libraries(unify-lens PRIVATE lens-model lens-modreg lens-layout
                                       vault-unify-core vault-unify-remote)
target_include_directories(unify-lens PRIVATE "${LENS_UNIFY_DIR}/src")
if(LENS_BUILD_TERM)
    target_link_libraries(unify-lens PRIVATE lens-term)
    target_compile_definitions(unify-lens PRIVATE LENS_HAVE_TERM=1)
endif()
if(NOT MSVC)
    target_compile_options(unify-lens PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# unify-lensd -- an engine on a socket, for `unify-lens --connect` (G7).
#
# A LocalSession with a SessionServer in front, and nothing of lens's: no
# model, no terminal. Built here because it ships with lens; it would build
# the same in the engine's tree.
# ---------------------------------------------------------------------------

add_executable(unify-lensd "${CMAKE_CURRENT_SOURCE_DIR}/src/daemon/main.cpp")
target_link_libraries(unify-lensd PRIVATE vault-unify-core vault-unify-remote)
target_include_directories(unify-lensd PRIVATE "${LENS_UNIFY_DIR}/src")
if(NOT MSVC)
    target_compile_options(unify-lensd PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# The interaction cases lens states in Unify -- src/app/spec.hpp.
#
# Runs through the shipped binary rather than a test harness, because that
# is the claim: a user can write a case for the bug they hit, in the
# language this project documents, and run it with the program they already
# have. Portable -- no pty, no bash -- so it runs everywhere unify-lens does.
# ---------------------------------------------------------------------------
add_test(
    NAME lens-spec
    COMMAND unify-lens --spec
            "${CMAKE_CURRENT_SOURCE_DIR}/test/spec/interaction.ufy"
)
set_tests_properties(lens-spec PROPERTIES TIMEOUT 120)

# And the runner's own gate: a spec runner that quietly passes everything is
# worse than none, because it looks like coverage. Each fixture in
# test/spec/bad/ is a way the suite could be wrong; this asserts each one is
# still caught, with the right exit code and a message that names it.
if(BASH_PROGRAM)
    add_test(
        NAME lens-spec-runner
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-spec-runner.sh"
                "$<TARGET_FILE:unify-lens>"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/spec/bad"
    )
    set_tests_properties(lens-spec-runner PROPERTIES TIMEOUT 120)
endif()

# ---------------------------------------------------------------------------
# The fourth test category: the real binary, on a real pseudo-terminal.
#
# Everything else in this file tests lens with the terminal taken away --
# which is right, and is why the model is testable at all, and is also why
# src/term/ was the one place a user-visible bug could live unseen. This runs
# unify-lens on a pty, types at it, and reads the bytes that come back.
#
# POSIX only: it needs posix_openpt, and Windows would need ConPTY, which is
# a different enough API to be its own file if it ever earns one. The bug
# class is not platform-specific, so catching it on one platform is enough.
# It needs the terminal backend, obviously, so it follows LENS_BUILD_TERM.
# ---------------------------------------------------------------------------
if(UNIX AND LENS_BUILD_TERM)
    add_executable(lens-pty-interaction-test
        "${CMAKE_CURRENT_SOURCE_DIR}/test/pty-interaction-test.cpp"
    )
    target_include_directories(lens-pty-interaction-test PRIVATE
        "${LENS_UNIFY_DIR}/test/session"
    )
    target_compile_options(lens-pty-interaction-test PRIVATE -Wall -Wextra)
    # G8.2's cases compare what the terminal shows with the goldens.
    target_compile_definitions(lens-pty-interaction-test PRIVATE
        LENS_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/test/golden"
    )

    # The G2.8 cases also drive unify-run -i, and can only do so where it was
    # built with readline -- without it the REPL keeps no history file, so
    # they skip and say why rather than passing over nothing.
    if(UNIFY_USE_READLINE AND UNIFY_READLINE_INCLUDE_DIR AND UNIFY_READLINE_LIBRARY)
        set(LENS_UNIFY_RUN_READLINE readline)
    else()
        set(LENS_UNIFY_RUN_READLINE no-readline)
    endif()
    add_test(
        NAME lens-pty-interaction
        COMMAND lens-pty-interaction-test "$<TARGET_FILE:unify-lens>"
                "$<TARGET_FILE:unify-run>" "${LENS_UNIFY_RUN_READLINE}"
                "$<TARGET_FILE:unify-lensd>"
    )
    set_tests_properties(lens-pty-interaction PROPERTIES
        SKIP_RETURN_CODE 77
        # Every wait inside has its own deadline; this is the backstop for a
        # child that neither draws nor dies.
        TIMEOUT 120
    )
endif()

# ---------------------------------------------------------------------------
# G8.2 on Windows -- the real binary on a pseudo console (ConPTY, what
# Windows Terminal hosts every shell through), its screen read back and
# compared with the goldens. The POSIX twin is the G8.2 case above.
#
# No _WIN32_WINNT here on purpose: CreatePseudoConsole is declared only for
# Windows 10 1809 and later, and naming 0x0A00 would pin the headers to the
# first Windows 10 -- before it. Unset, they default to the newest.
# ---------------------------------------------------------------------------
if(WIN32 AND LENS_BUILD_TERM)
    add_executable(lens-conpty-test "${CMAKE_CURRENT_SOURCE_DIR}/test/conpty-test.cpp")
    target_include_directories(lens-conpty-test PRIVATE "${LENS_UNIFY_DIR}/test/session")
    add_test(
        NAME lens-conpty
        COMMAND lens-conpty-test "$<TARGET_FILE:unify-lens>"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/golden"
    )
    set_tests_properties(lens-conpty PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
endif()

# ---------------------------------------------------------------------------
# G1.1 / G1.2 / G1.7 -- golden screens.
#
# Every one runs through `--script`, which is the mechanism G1.7 asks for and
# also what makes a lens bug reproducible by a file. No terminal is involved,
# so these run in CI exactly as they run here.
#
# What these goldens are FOR: rule 6 of the method says assert on the model
# and use grids for layout. So they check that a panel renders, that the four
# stock layouts are what they claim to be, and that 80x24 degrades rather
# than clips. Behaviour is asserted in the model tests, where a cosmetic
# change does not force a dozen re-recordings.
# ---------------------------------------------------------------------------

if(BASH_PROGRAM)

    # name | geometry | layout | key script
    set(LENS_SCREENS
        "browse-120x40|120x40|browse|empty"
        "browse-80x24|80x24|browse|empty"
        "run-120x40|120x40|run|empty"
        "run-80x24|80x24|run|empty"
        "debug-120x40|120x40|debug|empty"
        "debug-80x24|80x24|debug|empty"
        "full-120x40|120x40|full|empty"
        "full-80x24|80x24|full|empty"
        "tiling-120x40|120x40|browse|tiling"
        "tiling-80x24|80x24|browse|tiling"
        "maximise-120x40|120x40|browse|maximise"
        "resize-roundtrip|120x40|browse|resize-roundtrip"
        "chord-pending|120x40|browse|chord-pending"
        "help-120x40|120x40|browse|help"
        "help-80x24|80x24|browse|help"
        "palette-120x40|120x40|browse|palette"
        "palette-filtered|120x40|browse|palette-filtered"
        "menu-120x40|120x40|browse|menu"
        "menu-file-80x24|80x24|browse|menu-file"
        "menu-window-80x24|80x24|browse|menu-window"
        "menu-debug-80x24|80x24|browse|menu-debug"
        "source-new-120x40|120x40|browse|source-new"
        "source-new-80x24|80x24|browse|source-new"
    )

    # The welcome page, which needs --welcome. Its own list for the same
    # reason the session screens have one: the extra argument.
    set(LENS_WELCOME_SCREENS
        "welcome-120x40|120x40|browse|welcome"
        "welcome-80x24|80x24|browse|welcome"
    )

    # The Borland key profile: numbered tiles, its hint line, the zoom, and
    # the welcome page respelled.
    set(LENS_BORLAND_SCREENS
        "borland-80x24|80x24|browse|empty"
        "borland-zoom-80x24|80x24|browse|borland-zoom"
        "borland-help-80x24|80x24|browse|borland-help"
    )

    # Screens that need a real engine behind the transcript (gate G2). Kept
    # in their own list because they carry the extra `session` argument --
    # and because a shell golden must stay a test of the shell.
    set(LENS_SESSION_SCREENS
        "transcript-define-query|80x24|run|transcript-define-query"
        "transcript-complete|80x24|run|transcript-complete"
        "transcript-parse-error|80x24|run|transcript-parse-error"
        "transcript-output|80x24|run|transcript-output"
        "transcript-endless|80x24|run|transcript-endless"
        "inspect-tree|120x40|full|inspect-tree"
        "image-startup|120x40|run|image-startup"
        "load-confirm-80x24|80x24|run|load-confirm"
        "source-drop-edit|80x24|browse|source-drop-edit"
        "rule-menu|80x24|browse|rule-menu"
        "rule-delete|80x24|browse|rule-delete"
        "rule-renamed|80x24|browse|rule-renamed"
        "rule-name-changed|80x24|browse|rule-name-changed"
        "debug-halt-80x24|80x24|debug|debug-halt"
        "debug-halt-120x40|120x40|debug|debug-halt"
        "debug-trace-120x40|120x40|debug|debug-trace"
    )

    foreach(LENS_SCREEN ${LENS_SCREENS})
        string(REPLACE "|" ";" PARTS "${LENS_SCREEN}")
        list(GET PARTS 0 SCREEN_NAME)
        list(GET PARTS 1 SCREEN_GEOMETRY)
        list(GET PARTS 2 SCREEN_LAYOUT)
        list(GET PARTS 3 SCREEN_SCRIPT)

        add_test(
            NAME "lens-screen-${SCREEN_NAME}"
            COMMAND "${BASH_PROGRAM}" "${LENS_SCREEN_RUNNER}"
                    "$<TARGET_FILE:unify-lens>"
                    "${SCREEN_GEOMETRY}"
                    "${SCREEN_LAYOUT}"
                    "${LENS_SCREEN_DIR}/${SCREEN_SCRIPT}.keys"
                    "${LENS_GOLDEN_DIR}/${SCREEN_NAME}.expected"
        )
        set_tests_properties("lens-screen-${SCREEN_NAME}" PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 60
        )
    endforeach()

    foreach(LENS_SCREEN ${LENS_WELCOME_SCREENS})
        string(REPLACE "|" ";" PARTS "${LENS_SCREEN}")
        list(GET PARTS 0 SCREEN_NAME)
        list(GET PARTS 1 SCREEN_GEOMETRY)
        list(GET PARTS 2 SCREEN_LAYOUT)
        list(GET PARTS 3 SCREEN_SCRIPT)

        add_test(
            NAME "lens-screen-${SCREEN_NAME}"
            COMMAND "${BASH_PROGRAM}" "${LENS_SCREEN_RUNNER}"
                    "$<TARGET_FILE:unify-lens>"
                    "${SCREEN_GEOMETRY}"
                    "${SCREEN_LAYOUT}"
                    "${LENS_SCREEN_DIR}/${SCREEN_SCRIPT}.keys"
                    "${LENS_GOLDEN_DIR}/${SCREEN_NAME}.expected"
                    "welcome"
        )
        set_tests_properties("lens-screen-${SCREEN_NAME}" PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 60
        )
    endforeach()

    foreach(LENS_SCREEN ${LENS_BORLAND_SCREENS})
        string(REPLACE "|" ";" PARTS "${LENS_SCREEN}")
        list(GET PARTS 0 SCREEN_NAME)
        list(GET PARTS 1 SCREEN_GEOMETRY)
        list(GET PARTS 2 SCREEN_LAYOUT)
        list(GET PARTS 3 SCREEN_SCRIPT)

        add_test(
            NAME "lens-screen-${SCREEN_NAME}"
            COMMAND "${BASH_PROGRAM}" "${LENS_SCREEN_RUNNER}"
                    "$<TARGET_FILE:unify-lens>"
                    "${SCREEN_GEOMETRY}"
                    "${SCREEN_LAYOUT}"
                    "${LENS_SCREEN_DIR}/${SCREEN_SCRIPT}.keys"
                    "${LENS_GOLDEN_DIR}/${SCREEN_NAME}.expected"
                    "borland"
        )
        set_tests_properties("lens-screen-${SCREEN_NAME}" PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 60
        )
    endforeach()

    foreach(LENS_SCREEN ${LENS_SESSION_SCREENS})
        string(REPLACE "|" ";" PARTS "${LENS_SCREEN}")
        list(GET PARTS 0 SCREEN_NAME)
        list(GET PARTS 1 SCREEN_GEOMETRY)
        list(GET PARTS 2 SCREEN_LAYOUT)
        list(GET PARTS 3 SCREEN_SCRIPT)

        add_test(
            NAME "lens-screen-${SCREEN_NAME}"
            COMMAND "${BASH_PROGRAM}" "${LENS_SCREEN_RUNNER}"
                    "$<TARGET_FILE:unify-lens>"
                    "${SCREEN_GEOMETRY}"
                    "${SCREEN_LAYOUT}"
                    "${LENS_SCREEN_DIR}/${SCREEN_SCRIPT}.keys"
                    "${LENS_GOLDEN_DIR}/${SCREEN_NAME}.expected"
                    "session"
        )
        set_tests_properties("lens-screen-${SCREEN_NAME}" PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
        )
    endforeach()

    # G7.2: every session screen again, with the engine in unify-lensd and
    # lens given --connect -- against the SAME golden. That the screen is
    # identical is the assertion: no panel behaves differently when remote.
    # The one exception is the one G7.5 asks for: the Image panel says
    # whose filesystem its paths are on, so image-startup has a golden of
    # its own, and lens-remote-image-label holds the two to differing in
    # that line and nothing else.
    foreach(LENS_SCREEN ${LENS_SESSION_SCREENS})
        string(REPLACE "|" ";" PARTS "${LENS_SCREEN}")
        list(GET PARTS 0 SCREEN_NAME)
        list(GET PARTS 1 SCREEN_GEOMETRY)
        list(GET PARTS 2 SCREEN_LAYOUT)
        list(GET PARTS 3 SCREEN_SCRIPT)

        set(SCREEN_GOLDEN "${LENS_GOLDEN_DIR}/${SCREEN_NAME}.expected")
        if(SCREEN_NAME STREQUAL "image-startup")
            set(SCREEN_GOLDEN "${LENS_GOLDEN_DIR}/${SCREEN_NAME}-remote.expected")
        endif()
        add_test(
            NAME "lens-screen-remote-${SCREEN_NAME}"
            COMMAND "${BASH_PROGRAM}" "${LENS_SCREEN_RUNNER}"
                    "$<TARGET_FILE:unify-lens>"
                    "${SCREEN_GEOMETRY}"
                    "${SCREEN_LAYOUT}"
                    "${LENS_SCREEN_DIR}/${SCREEN_SCRIPT}.keys"
                    "${SCREEN_GOLDEN}"
                    "remote"
                    "$<TARGET_FILE:unify-lensd>"
        )
        set_tests_properties("lens-screen-remote-${SCREEN_NAME}" PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
        )
    endforeach()

    # G7.5: the remote Image panel differs from the local one by the line
    # naming the daemon's filesystem, and by nothing else.
    add_test(
        NAME lens-remote-image-label
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-remote-label.sh"
                "${LENS_GOLDEN_DIR}/image-startup.expected"
                "${LENS_GOLDEN_DIR}/image-startup-remote.expected"
    )
    set_tests_properties(lens-remote-image-label PROPERTIES TIMEOUT 60)

    # G7: what unify-lensd and unify-lens --connect refuse, and that they
    # say why.
    add_test(
        NAME lens-connect-cli
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-connect-cli.sh"
                "$<TARGET_FILE:unify-lens>"
                "$<TARGET_FILE:unify-lensd>"
                "${LENS_SCREEN_DIR}/empty.keys"
    )
    set_tests_properties(lens-connect-cli PROPERTIES TIMEOUT 120)

    # G7.5: the image it saved is on the daemon's side; and G7.2: the world
    # outlives the front end, for the next one to find.
    add_test(
        NAME lens-remote-daemon
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-remote-daemon.sh"
                "$<TARGET_FILE:unify-lens>"
                "$<TARGET_FILE:unify-lensd>"
                "${LENS_SCREEN_DIR}/image-startup.keys"
    )
    set_tests_properties(lens-remote-daemon PROPERTIES TIMEOUT 120)

    # G2.9: the transcript written to disk by the shipped binary with a real
    # engine. Not a golden screen, because the file is not on the screen.
    add_test(
        NAME lens-transcript-write
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-transcript-write.sh"
                "$<TARGET_FILE:unify-lens>"
                "${LENS_GOLDEN_DIR}/transcript-write.txt"
    )
    set_tests_properties(lens-transcript-write PROPERTIES TIMEOUT 120)

    # The help extractor's own gate: it must still REFUSE a document it can
    # no longer read, or its strictness is strictness in name only.
    add_test(
        NAME lens-help-extract
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-help-extract.sh"
                "$<TARGET_FILE:lens-help-extract>"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/help-extract"
    )
    set_tests_properties(lens-help-extract PROPERTIES TIMEOUT 60)

    # G2.8: the history file, read and written by the shipped binary. The
    # unify-run half needs a terminal and is in lens-pty-interaction.
    add_test(
        NAME lens-history
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-history.sh"
                "$<TARGET_FILE:unify-lens>"
    )
    set_tests_properties(lens-history PROPERTIES TIMEOUT 60)

    # G1.4: below 80x24 lens exits with the pinned message and a non-zero
    # status, and does not render. Its own test because "it refuses" cannot
    # be a golden screen -- there is no screen.
    add_test(
        NAME lens-too-small
        COMMAND "${BASH_PROGRAM}" "${CMAKE_CURRENT_SOURCE_DIR}/test/check-too-small.sh"
                "$<TARGET_FILE:unify-lens>"
                "${LENS_SCREEN_DIR}/empty.keys"
    )
    set_tests_properties(lens-too-small PROPERTIES TIMEOUT 60)

    # G8.3: with no console -- Git Bash's mintty, a pipe, the null device --
    # lens says the pinned line and draws nothing. Needs the interactive
    # path, which only exists with the terminal backend.
    if(LENS_BUILD_TERM)
        add_test(
            NAME lens-no-console
            COMMAND "${BASH_PROGRAM}" "${CMAKE_CURRENT_SOURCE_DIR}/test/check-no-console.sh"
                    "$<TARGET_FILE:unify-lens>"
                    "${LENS_GOLDEN_DIR}/no-console.expected"
        )
        set_tests_properties(lens-no-console PROPERTIES TIMEOUT 60)
    endif()

    # G9.2: lens.toml through the real binary -- the parser and its rules are
    # lens-modreg's; this is the wiring, and when the file is read at all.
    add_test(
        NAME lens-config
        COMMAND "${BASH_PROGRAM}" "${CMAKE_CURRENT_SOURCE_DIR}/test/check-config.sh"
                "$<TARGET_FILE:unify-lens>"
    )
    set_tests_properties(lens-config PROPERTIES TIMEOUT 60)

    # Leaving with changes unsaved: what the answer leaves on the disk.
    add_test(
        NAME lens-quit
        COMMAND "${BASH_PROGRAM}" "${CMAKE_CURRENT_SOURCE_DIR}/test/check-quit.sh"
                "$<TARGET_FILE:unify-lens>"
    )
    set_tests_properties(lens-quit PROPERTIES TIMEOUT 60)

    # G1.3 on the screen: an equivalence between two runs, so a script
    # rather than a golden -- it stays true when the screen changes.
    add_test(
        NAME lens-resize-roundtrip
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-resize-roundtrip.sh"
                "$<TARGET_FILE:unify-lens>"
                "${LENS_SCREEN_DIR}"
    )
    set_tests_properties(lens-resize-roundtrip PROPERTIES TIMEOUT 60)
endif()

# ---------------------------------------------------------------------------
# G1.5 / G1.6 -- the layering gates.
#
# A script rather than a compile check, because what they forbid is an
# #include, and the cheapest honest way to prove a file does not include
# something is to look. Verified to be able to FAIL, not just to pass.
# ---------------------------------------------------------------------------

if(BASH_PROGRAM)
    add_test(
        NAME lens-layering
        COMMAND "${BASH_PROGRAM}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/check-layering.sh"
                "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
else()
    message(WARNING "bash not found; skipping the lens layering gates.")
endif()

add_executable(lens-layout-test "${CMAKE_CURRENT_SOURCE_DIR}/test/layout-test.cpp")
target_link_libraries(lens-layout-test PRIVATE lens-layout)
if(NOT MSVC)
    target_compile_options(lens-layout-test PRIVATE -Wall -Wextra)
endif()
add_test(NAME lens-layout COMMAND lens-layout-test)
set_tests_properties(lens-layout PROPERTIES TIMEOUT 120)
