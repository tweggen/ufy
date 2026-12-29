#!/usr/bin/env bash
#
# run-screen-test.sh -- golden-screen test runner for unify-lens.
#
# Usage:
#   run-screen-test.sh <unify-lens-binary> <geometry> <layout> <script> <expected>
#                      [session | welcome | borland | remote <unify-lensd-binary>]
#
# Runs unify-lens headlessly (`--script`, gate G1.7), captures the final
# character grid from stdout, and diffs it against <expected>.
#
# Deliberately the same conventions as the engine's test/run-golden-test.sh,
# so a CI log reads the same way whichever suite produced it:
#
#   0   the screen matches (or UNIFY_UPDATE_GOLDEN just recorded it)
#   77  no golden file yet -> CTest SKIP
#   1   the screen differs; a unified diff is printed
#   2   usage/setup error
#
# Regenerate every screen with:
#   UNIFY_UPDATE_GOLDEN=1 ctest --test-dir <build> -R lens-screen
#
# What these goldens are FOR, and what they are not for: rule 6 of the
# method (ACCEPTANCE.md) says to assert on the model and use grids for
# layout. So these check that a panel renders, that the four stock layouts
# are what they claim to be, and that 80x24 degrades rather than clips. They
# are NOT the oracle for behaviour -- that lives in the model tests, where a
# cosmetic change does not force a dozen re-recordings.

set -u

if [ "$#" -lt 5 ] || [ "$#" -gt 7 ]; then
    echo "usage: $0 <unify-lens> <geometry> <layout> <script> <expected>" \
         "[session | welcome | borland | remote <unify-lensd>]" >&2
    exit 2
fi

LENS_BIN="$1"
GEOMETRY="$2"
LAYOUT="$3"
SCRIPT="$4"
EXPECTED="$5"
# A sixth argument of "session" starts a real engine. Off by default so a
# shell golden stays a test of the shell: a screen recorded with an engine
# attached moves whenever the engine's output moves.
SESSION_FLAG="--no-session"
WELCOME_FLAG="--no-welcome"
PROFILE_FLAG="--profile=emacs"
# "remote" (gate G7.2) runs the same screen with the engine in another
# process: unify-lensd, started here in a directory of its own, and lens
# given --connect. Compared against the same golden -- that the screen is
# identical is the assertion.
REMOTE=0
LENSD_BIN=""
case "${6:-}" in
    session) SESSION_FLAG="--session" ;;
    welcome) WELCOME_FLAG="--welcome" ;;
    borland) PROFILE_FLAG="--profile=borland" ;;
    remote)
        REMOTE=1
        LENSD_BIN="${7:-}"
        if [ ! -x "$LENSD_BIN" ]; then
            echo "run-screen-test.sh: remote needs unify-lensd; '$LENSD_BIN' is not executable." >&2
            exit 2
        fi
        ;;
esac

if [ ! -x "$LENS_BIN" ]; then
    echo "run-screen-test.sh: '$LENS_BIN' is not executable." >&2
    exit 2
fi
if [ ! -f "$SCRIPT" ]; then
    echo "run-screen-test.sh: script '$SCRIPT' does not exist." >&2
    exit 2
fi

WORKDIR="$(mktemp -d)"
LENSD_PID=""
cleanup() {
    if [ -n "$LENSD_PID" ]; then
        kill "$LENSD_PID" 2>/dev/null
        wait "$LENSD_PID" 2>/dev/null
    fi
    rm -rf "$WORKDIR"
}
trap cleanup EXIT
ACTUAL="$WORKDIR/actual"

# Run from the scratch directory, so a script that saves or loads an image
# (gate G4) names it by a relative path -- which is what the screen shows --
# and leaves nothing behind in the build tree. Every argument is absolute.
absolute() {
    case "$1" in
        /*|[A-Za-z]:*) printf '%s' "$1" ;;
        *)             printf '%s/%s' "$PWD" "$1" ;;
    esac
}
LENS_BIN="$(absolute "$LENS_BIN")"
SCRIPT="$(absolute "$SCRIPT")"
SCREEN_CWD="$WORKDIR/cwd"
mkdir -p "$SCREEN_CWD"

if [ "$REMOTE" -eq 1 ]; then
    # The daemon in a directory of its own, so a path the script names
    # resolves there and not beside lens (G7.5). Port 0: any free one,
    # which it says on its first line.
    LENSD_BIN="$(absolute "$LENSD_BIN")"
    LENSD_CWD="$WORKDIR/daemon"
    mkdir -p "$LENSD_CWD"
    ( cd "$LENSD_CWD" && exec "$LENSD_BIN" --listen 127.0.0.1:0 ) \
        > "$WORKDIR/lensd.out" 2> "$WORKDIR/lensd.err" &
    LENSD_PID=$!
    PORT=""
    for _ in $(seq 1 300); do
        PORT="$(sed -n 's/^unify-lensd: listening on 127\.0\.0\.1:\([0-9][0-9]*\)\r*$/\1/p' \
                    "$WORKDIR/lensd.out" 2>/dev/null)"
        [ -n "$PORT" ] && break
        if ! kill -0 "$LENSD_PID" 2>/dev/null; then break; fi
        sleep 0.1
    done
    if [ -z "$PORT" ]; then
        echo "run-screen-test.sh: unify-lensd did not start:" >&2
        sed 's/^/    /' "$WORKDIR/lensd.out" "$WORKDIR/lensd.err" >&2
        exit 2
    fi
    SESSION_FLAG="--connect=127.0.0.1:$PORT"
fi

# --check-monochrome: gate G8.4. The golden records characters only, so it
# cannot see colour -- and this makes lens fail the run if any frame on the
# way said something with colour alone, which the golden could not see either.
( cd "$SCREEN_CWD" && "$LENS_BIN" --geometry "$GEOMETRY" --layout "$LAYOUT" \
    "$SESSION_FLAG" "$WELCOME_FLAG" "$PROFILE_FLAG" --check-monochrome \
    --script "$SCRIPT" ) > "$ACTUAL" 2>"$WORKDIR/stderr"
RC=$?

if [ "$REMOTE" -eq 1 ]; then
    # Stopped as it would be, and it must go quietly: the daemon writes
    # nothing to stderr on a run that went right.
    kill "$LENSD_PID" 2>/dev/null
    wait "$LENSD_PID"
    LENSD_RC=$?
    LENSD_PID=""
    if [ -s "$WORKDIR/lensd.err" ]; then
        echo "run-screen-test.sh: unify-lensd wrote to stderr:" >&2
        sed 's/^/    /' "$WORKDIR/lensd.err" >&2
        exit 1
    fi
    # On POSIX, SIGTERM is a request it answers by stopping cleanly. Git
    # Bash's kill terminates a native Windows process outright, so there
    # the status says only that it was killed.
    case "$(uname -s)" in
        MINGW*|MSYS*|CYGWIN*) ;;
        *)
            if [ "$LENSD_RC" -ne 0 ]; then
                echo "run-screen-test.sh: unify-lensd exited $LENSD_RC when stopped" >&2
                exit 1
            fi
            ;;
    esac
    # G7.5: whatever the engine wrote, it wrote where it runs -- never
    # beside lens.
    if [ -n "$(ls -A "$SCREEN_CWD")" ]; then
        echo "run-screen-test.sh: with --connect, files appeared beside lens:" >&2
        ls -A "$SCREEN_CWD" | sed 's/^/    /' >&2
        exit 1
    fi
fi

# On Windows the C runtime writes \r\n for every \n on a text-mode stream,
# so a golden recorded on Unix differs on every line and the diff shows two
# lines that look identical. Strip the CR here rather than reopening stdout
# in binary mode in the program: a character grid never legitimately holds
# one -- control characters have display width 0 and are never drawn.
tr -d '\r' < "$ACTUAL" > "$ACTUAL.lf" && mv "$ACTUAL.lf" "$ACTUAL"

# Engine item E4's user-visible proof (G2.3): a program's output belongs in
# the transcript, so nothing may reach lens's own streams. The screen is
# exactly as many lines as the geometry has rows -- an extra line means
# something printed past the renderer.
EXPECTED_ROWS="${GEOMETRY#*x}"
ACTUAL_ROWS="$(wc -l < "$ACTUAL")"
if [ "$ACTUAL_ROWS" -ne "$EXPECTED_ROWS" ]; then
    echo "run-screen-test.sh: the screen is $ACTUAL_ROWS lines but the" >&2
    echo "  geometry has $EXPECTED_ROWS rows -- something printed to stdout" >&2
    echo "  outside the renderer (engine item E4 leaking?)." >&2
    exit 1
fi
if [ -s "$WORKDIR/stderr" ]; then
    echo "run-screen-test.sh: lens wrote to stderr:" >&2
    sed 's/^/    /' "$WORKDIR/stderr" >&2
    exit 1
fi

if [ "$RC" -ne 0 ]; then
    echo "run-screen-test.sh: unify-lens exited $RC" >&2
    cat "$WORKDIR/stderr" >&2
    exit 1
fi

# The status line names where the engine is -- `local`, or with --connect
# `remote:<host>` (SESSION-API.md section 7) -- when it is not showing a
# message instead. That one word is the difference a remote run is meant to
# show, so a remote run may never say `local`, and its `remote:127.0.0.1`
# is read as `local`: everything else on the screen has to match the local
# golden as it is.
if [ "$REMOTE" -eq 1 ]; then
    STATUS_ROW=$(( EXPECTED_ROWS - 1 ))
    if sed -n "${STATUS_ROW}p" "$ACTUAL" | grep -q ' local$'; then
        echo "run-screen-test.sh: with --connect, the status line says local:" >&2
        sed -n "${STATUS_ROW}p" "$ACTUAL" | sed 's/^/    /' >&2
        exit 1
    fi
    sed "${STATUS_ROW}s/ remote:127\\.0\\.0\\.1\$/ local/" "$ACTUAL" > "$ACTUAL.local" \
        && mv "$ACTUAL.local" "$ACTUAL"
fi

if [ "${UNIFY_UPDATE_GOLDEN:-0}" = "1" ]; then
    mkdir -p "$(dirname "$EXPECTED")"
    cp "$ACTUAL" "$EXPECTED"
    echo "recorded $(basename "$EXPECTED")"
    exit 0
fi

if [ ! -f "$EXPECTED" ]; then
    echo "run-screen-test.sh: no golden file '$EXPECTED' yet; skipping." >&2
    exit 77
fi

if diff -u "$EXPECTED" "$ACTUAL" > "$WORKDIR/diff"; then
    exit 0
fi

echo "screen differs from $(basename "$EXPECTED"):" >&2
cat "$WORKDIR/diff" >&2
exit 1
