#!/usr/bin/env bash
#
# check-remote-label.sh -- gate G7.5, the label half.
#
# Usage:
#   check-remote-label.sh <local-golden> <remote-golden>
#
# The Image panel says whose filesystem its paths are on (SESSION-API.md
# section 7): with --connect it gains the row "paths are on remote:<host>".
# That row is the one way a remote screen may differ from the local one
# (G7.2), so the two goldens of the same script must differ by exactly it:
# that row added, and the blank row it pushed out of the bottom of the
# tile gone. Anything else is a panel behaving differently when remote.
#
# Exit codes: 0 they differ by the label alone; 1 they differ otherwise;
# 2 usage/setup error.

set -u

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <local-golden> <remote-golden>" >&2
    exit 2
fi
for f in "$1" "$2"; do
    if [ ! -f "$f" ]; then
        echo "check-remote-label.sh: '$f' does not exist." >&2
        exit 2
    fi
done

# Plain diff, read back: `<` is a row of the local screen only, `>` of the
# remote one. (It used GNU diff's --*-line-format options, which macOS's
# diff does not have -- found by the first macOS CI run, gate G8.1.)
CHANGES="$(diff "$1" "$2" | sed -n -e 's/^< /-/p' -e 's/^> /+/p')"

ADDED="$(printf '%s\n' "$CHANGES" | grep -c '^+')"
REMOVED="$(printf '%s\n' "$CHANGES" | grep -c '^-')"
LABEL="$(printf '%s\n' "$CHANGES" | grep -c '^+.* paths are on remote:127\.0\.0\.1 ')"
# A row of the tile with nothing in it: frame characters and spaces only.
BLANK="$(printf '%s\n' "$CHANGES" | grep '^-' | sed 's/^-//' \
             | grep -cv '[^│ ]')"

if [ "$ADDED" -eq 1 ] && [ "$LABEL" -eq 1 ] && [ "$REMOVED" -eq 1 ] && [ "$BLANK" -eq 1 ]; then
    echo "G7.5: the remote Image panel differs by its label alone."
    exit 0
fi

echo "check-remote-label.sh: the remote screen differs from the local one by" >&2
echo "  more than the 'paths are on remote:127.0.0.1' row:" >&2
printf '%s\n' "$CHANGES" | sed 's/^/    /' >&2
exit 1
