#!/usr/bin/env bash
#
# check-no-console.sh -- gate G8.3.
#
# "Git Bash / mintty: the no-real-console detection fires and prints the
# pinned one-line message naming winpty and the unify-run -i fallback.
# Golden-pinned. A broken screen is a gate failure; a clear refusal is a
# pass."
#
# What mintty gives a native program is pipes where its console should be,
# and that is what this gives lens: standard input from the null device, and
# from a pipe, with standard output a file. Under Git Bash on Windows (the
# windows-msvc CI job runs this through Git Bash's own bash), /dev/null is
# the NUL device -- which the old _isatty test took for a console, so this
# is the case that caught it. On Linux and macOS it is the same refusal for
# the POSIX reason: no tty.
#
# All of it is asserted: the status (a script must not think it worked),
# nothing on stdout (nothing drawn), and stderr byte for byte the golden.

set -u

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <unify-lens> <no-console.expected>" >&2
    exit 2
fi

LENS_BIN="$1"
GOLDEN="$2"
STATUS=0
WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT

check() {
    local how="$1"
    tr -d '\r' < "$WORKDIR/err" > "$WORKDIR/err.lf"

    if [ "$RC" -ne 2 ]; then
        echo "G8.3: with standard input $how, lens exited $RC; it must exit 2." >&2
        STATUS=1
    fi
    if [ -s "$WORKDIR/out" ]; then
        echo "G8.3: with standard input $how, lens wrote to standard output:" >&2
        head -c 400 "$WORKDIR/out" | sed 's/^/    /' >&2
        STATUS=1
    fi
    if ! cmp -s "$WORKDIR/err.lf" "$GOLDEN"; then
        echo "G8.3: with standard input $how, lens did not say the pinned line." >&2
        echo "  said:" >&2
        sed 's/^/    /' "$WORKDIR/err.lf" >&2
        echo "  the golden ($GOLDEN):" >&2
        sed 's/^/    /' "$GOLDEN" >&2
        STATUS=1
    fi
}

"$LENS_BIN" --no-session --no-welcome --no-history \
    < /dev/null > "$WORKDIR/out" 2> "$WORKDIR/err"
RC=$?
check "the null device"

echo "" | "$LENS_BIN" --no-session --no-welcome --no-history \
    > "$WORKDIR/out" 2> "$WORKDIR/err"
RC=$?
check "a pipe"

if [ "$STATUS" -eq 0 ]; then
    echo "G8.3: with no console lens refuses in the pinned line, and draws nothing."
fi
exit "$STATUS"
