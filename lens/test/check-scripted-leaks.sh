#!/usr/bin/env bash
#
# G8.5 on macOS: zero leaks on a scripted session.
#
# On Linux the leak bar is held by LeakSanitizer -- the ASan build runs every
# golden screen with detect_leaks=1, and a leak report on stderr fails the
# golden (run-screen-test.sh refuses any stderr). Apple's toolchain has no
# LeakSanitizer: ASAN_OPTIONS=detect_leaks=1 aborts with "not supported on
# this platform". macOS's own answer is leaks(1), which this runs instead,
# over the scripted sessions the session goldens already use -- the ones with
# an engine behind them, so the engine, the session boundary and lens are
# all on the heap when it looks.
#
# usage: check-scripted-leaks.sh <unify-lens> <screens-dir>
#
# Exits 0 when every session ended with no leaked block, 1 otherwise, 77 when
# there is no leaks(1) to ask (anything but macOS).

set -u

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <unify-lens> <screens-dir>" >&2
    exit 2
fi

LENS_BIN="$1"
SCREENS="$2"

if ! command -v leaks >/dev/null 2>&1; then
    echo "check-scripted-leaks.sh: no leaks(1) here; this check is for macOS." >&2
    exit 77
fi

case "$LENS_BIN" in /*) ;; *) LENS_BIN="$PWD/$LENS_BIN" ;; esac
case "$SCREENS" in /*) ;; *) SCREENS="$PWD/$SCREENS" ;; esac

# name | geometry | layout -- the session screens of lens/CMakeLists.txt.
SESSIONS="
transcript-define-query|80x24|run
transcript-parse-error|80x24|run
transcript-output|80x24|run
transcript-endless|80x24|run
inspect-tree|120x40|full
image-startup|120x40|run
load-confirm|80x24|run
debug-halt|120x40|debug
debug-trace|120x40|debug
"

WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT

FAILED=0
for entry in $SESSIONS; do
    IFS='|' read -r name geometry layout <<EOF
$entry
EOF
    cwd="$WORKDIR/$name"
    mkdir -p "$cwd"
    report="$WORKDIR/$name.leaks"

    # MallocStackLogging gives a leak, if there is one, the stack that
    # allocated it -- a report that only says "16 bytes" is a search, not a
    # finding.
    ( cd "$cwd" && MallocStackLogging=1 leaks --atExit -- \
        "$LENS_BIN" --geometry "$geometry" --layout "$layout" \
        --session --no-welcome --script "$SCREENS/$name.keys" ) \
        > "$report" 2>&1
    rc=$?

    # leaks(1): 0 none, 1 some, anything else it could not look.
    summary="$(grep -E '[0-9]+ leaks? for [0-9]+ total leaked bytes' "$report" | tail -1)"
    if [ "$rc" -eq 0 ] && [ -n "$summary" ]; then
        echo "$name: ${summary#*: }"
    else
        echo "$name: FAILED (leaks exited $rc)"
        sed 's/^/    /' "$report" | tail -80
        FAILED=1
    fi
done

exit "$FAILED"
