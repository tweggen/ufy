#!/usr/bin/env bash
#
# check-language-examples.sh -- the examples in LANGUAGE.md's "Builtins, one by
# one" do what they say.
#
# usage: check-language-examples.sh <unify-run> <LANGUAGE.md>
#
# Each code block there is a program followed by `// print: ...` lines. The
# program is run and its output must be those lines, in that order. The same
# text is lens's help for the builtin, so an example that stopped being true
# would mislead in two places.

set -u -o pipefail
if [ "$#" -ne 2 ]; then
    echo "usage: $0 <unify-run> <LANGUAGE.md>" >&2
    exit 2
fi
RUN="$1"
DOC="$2"
WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT

# One file per block: N.ufy as it stands (the // lines are comments).
tr -d '\r' < "$DOC" | awk -v dir="$WORKDIR" '
    /^### / { on = ( $0 == "### Builtins, one by one" ) }
    on && /^```/ { if( inside ) { inside = 0 } else { inside = 1; ++n; print NR > ( dir "/" n ".line" ) } next }
    on && inside { print > ( dir "/" n ".ufy" ) }
'

COUNT=0
STATUS=0
for PROGRAM in "$WORKDIR"/*.ufy; do
    [ -f "$PROGRAM" ] || break
    COUNT=$(( COUNT + 1 ))
    LINE="$(cat "${PROGRAM%.ufy}.line")"
    sed -n 's|^// ||p' "$PROGRAM" > "$WORKDIR/expected"
    if [ ! -s "$WORKDIR/expected" ]; then
        echo "LANGUAGE.md:$LINE: the example does not say what it prints" >&2
        STATUS=1
        continue
    fi
    : > "$WORKDIR/diff"
    if ! "$RUN" "$PROGRAM" 2> "$WORKDIR/stderr" | tr -d '\r' > "$WORKDIR/actual" \
            || ! diff -u "$WORKDIR/expected" "$WORKDIR/actual" > "$WORKDIR/diff"; then
        echo "LANGUAGE.md:$LINE: the example fails or prints something else:" >&2
        sed 's/^/    /' "$WORKDIR/diff" >&2
        grep -a 'error' "$WORKDIR/stderr" | head -5 >&2
        STATUS=1
    fi
done

# An extractor that found nothing would pass for ever.
if [ "$COUNT" -lt 10 ]; then
    echo "only $COUNT examples found in 'Builtins, one by one'" >&2
    exit 1
fi
[ "$STATUS" -eq 0 ] && echo "$COUNT examples do what they say."
exit "$STATUS"
