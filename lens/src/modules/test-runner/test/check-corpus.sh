#!/usr/bin/env bash
#
# check-corpus.sh -- the test runner over lens's real golden corpus.
#
# Every screen that needs no engine must pass when the runner replays it in
# process. ctest runs the same screens through run-screen-test.sh -- the
# real binary, --script -- so the two agreeing is what says the in-process
# replay is the harness's, and not an approximation of it.
#
# usage: check-corpus.sh <unify-lens> <run-corpus.keys>

set -u
if [ "$#" -ne 2 ]; then
    echo "usage: $0 <unify-lens> <run-corpus.keys>" >&2
    exit 2
fi

WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT

"$1" --geometry 120x40 --layout browse --no-session --no-welcome \
     --check-monochrome --script "$2" > "$WORKDIR/screen" 2> "$WORKDIR/err"
RC=$?
tr -d '\r' < "$WORKDIR/screen" > "$WORKDIR/screen.lf"

# Row 3 is the panel's first: its summary, without the tile's frame.
HEAD="$(sed -n '3p' "$WORKDIR/screen.lf" | sed 's/^│//; s/[ │]*$//')"
STATUS=0
if [ "$RC" -ne 0 ] || [ -s "$WORKDIR/err" ]; then
    echo "check-corpus.sh: lens exited $RC, or said:" >&2
    sed 's/^/    /' "$WORKDIR/err" >&2
    STATUS=1
fi
case "$HEAD" in
    *" ok · 0 failed · "*" need an engine"*) ;;
    *)
        echo "check-corpus.sh: the corpus did not all pass in the test runner:" >&2
        sed 's/^/    /' "$WORKDIR/screen.lf" >&2
        STATUS=1
        ;;
esac
case "$HEAD" in
    *": 0 ok"*)
        echo "check-corpus.sh: no screen ran at all: '$HEAD'" >&2
        STATUS=1
        ;;
esac
if [ "$STATUS" -eq 0 ]; then
    echo "the test runner ran lens's corpus in process -- $HEAD"
fi
exit "$STATUS"
