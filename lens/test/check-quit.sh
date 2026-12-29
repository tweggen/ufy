#!/usr/bin/env bash
#
# check-quit.sh -- leaving with changes unsaved, through the real binary: what
# is left on the disk afterwards is not on any screen.
#
#   y  leaves, and the journal stays for the next start to offer
#   d  leaves, and the journal is gone -- this session's, and nothing else
#
# usage: check-quit.sh <unify-lens>

set -u
if [ "$#" -ne 1 ]; then
    echo "usage: $0 <unify-lens>" >&2
    exit 2
fi
LENS_BIN="$1"
STATUS=0
WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT

fail() {
    echo "check-quit.sh: $1" >&2
    STATUS=1
}

leave() {   # leave <directory> <answer>
    mkdir -p "$WORKDIR/$1"
    echo "not lens's to touch" > "$WORKDIR/$1/other.ufyjournal"
    printf 'type colour( red );\nEnter\nC-x C-c\n%s\n' "$2" > "$WORKDIR/$1/keys"
    ( cd "$WORKDIR/$1" && "$LENS_BIN" --geometry 80x24 --layout run --session --journal \
        --no-welcome --script keys w.ufyimg ) > "$WORKDIR/$1/out" 2> "$WORKDIR/$1/err" \
        || { fail "answering $2, lens failed:"; sed 's/^/    /' "$WORKDIR/$1/err" >&2; }
    [ -f "$WORKDIR/$1/other.ufyjournal" ] || fail "answering $2 deleted another file"
}

leave kept y
[ -s "$WORKDIR/kept/w.ufyjournal" ] || fail "y: the journal that was promised is not there"
leave gone d
[ -e "$WORKDIR/gone/w.ufyjournal" ] && fail "d: the journal is still there"
leave stay n
[ -s "$WORKDIR/stay/w.ufyjournal" ] || fail "n: staying lost the journal"

if [ "$STATUS" -eq 0 ]; then
    echo "leaving keeps the journal, or drops it when told to."
fi
exit "$STATUS"
