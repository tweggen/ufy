# patch-ftxui.cmake -- let Alt-F3 through.
#
# Terminals send a modified F3 as `ESC [ 1 ; m R`, which has the shape of a
# cursor position report. FTXUI 7.0.3 takes every CSI ending in R for one and
# consumes it before any component sees it, so lens could never bind M-F3.
#
# lens runs on the alternate screen, where FTXUI does not ask for the cursor
# position, so no report ever arrives there. Row 1 with a "column" of 2 to 8
# is therefore a key.
#
# Applied to the fetched source rather than as FetchContent's PATCH_COMMAND,
# which would fetch again wherever FTXUI is already there. Idempotent, and an
# error if the pinned version changes under it.

set(LENS_FTXUI_PARSER
    "${ftxui_SOURCE_DIR}/src/ftxui/component/terminal_input_parser.cpp")
file(READ "${LENS_FTXUI_PARSER}" LENS_FTXUI_TEXT)
string(FIND "${LENS_FTXUI_TEXT}" "lens: a modified F3" LENS_FTXUI_PATCHED)
if(LENS_FTXUI_PATCHED EQUAL -1)
    set(LENS_FTXUI_OLD "        case 'R':\n")
    set(LENS_FTXUI_NEW "        case 'R':
          // lens: a modified F3, not a cursor position report.
          if (arguments.size() == 2 && arguments[0] == 1 &&
              arguments[1] >= 2 && arguments[1] <= 8) {
            return SPECIAL;
          }\n")
    string(FIND "${LENS_FTXUI_TEXT}" "${LENS_FTXUI_OLD}" LENS_FTXUI_AT)
    if(LENS_FTXUI_AT EQUAL -1)
        message(FATAL_ERROR
            "cmake/patch-ftxui.cmake: ${LENS_FTXUI_PARSER} is not the FTXUI "
            "this patch was written for. See the comment at its top.")
    endif()
    string(REPLACE "${LENS_FTXUI_OLD}" "${LENS_FTXUI_NEW}"
        LENS_FTXUI_TEXT "${LENS_FTXUI_TEXT}")
    file(WRITE "${LENS_FTXUI_PARSER}" "${LENS_FTXUI_TEXT}")
endif()
