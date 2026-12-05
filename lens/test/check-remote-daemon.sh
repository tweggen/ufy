#!/usr/bin/env bash
#
# check-remote-daemon.sh -- gates G7.2 and G7.5, end to end.
#
# Usage:
#   check-remote-daemon.sh <unify-lens> <unify-lensd> <key-script>
#
# One unify-lensd, two unify-lens --connect runs, one after the other.
#
#   G7.5  With --connect, a path lens names resolves on the daemon's
#         filesystem (SESSION-API.md section 7). The first run's script
#         saves `a.ufyimg` by a relative path, with the daemon and lens
#         each in a directory of its own: the image must land beside the
#         daemon and not beside lens, and the Image panel must say so.
#   G7.2  The world is the daemon's, not the front end's: lens quitting
#         lets go of the connection and leaves the world. A second lens,
#         connecting after the first quit, finds what the first defined --
#         and gets its own answers, not the first one's (the two number
#         their queries from the same start).
#
# Exit codes: 0 pass; 1 a gate failed; 2 setup error.

set -u

if [ "$#" -ne 3 ]; then
    echo "usage: $0 <unify-lens> <unify-lensd> <key-script>" >&2
    exit 2
fi

absolute() {
    case "$1" in
        /*|[A-Za-z]:*) printf '%s' "$1" ;;
        *)             printf '%s/%s' "$PWD" "$1" ;;
    esac
}
LENS_BIN="$(absolute "$1")"
LENSD_BIN="$(absolute "$2")"
SCRIPT="$(absolute "$3")"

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

mkdir -p "$WORKDIR/lens" "$WORKDIR/daemon"
( cd "$WORKDIR/daemon" && exec "$LENSD_BIN" --listen 127.0.0.1:0 ) \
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
    echo "check-remote-daemon.sh: unify-lensd did not start:" >&2
    cat "$WORKDIR/lensd.out" "$WORKDIR/lensd.err" >&2
    exit 2
fi

if ! ( cd "$WORKDIR/lens" && "$LENS_BIN" --geometry 120x40 --layout run \
        --connect "127.0.0.1:$PORT" --no-welcome --script "$SCRIPT" ) \
        > "$WORKDIR/screen" 2> "$WORKDIR/lens.err"; then
    echo "check-remote-daemon.sh: unify-lens failed:" >&2
    cat "$WORKDIR/lens.err" >&2
    exit 2
fi

STATUS=0
if [ ! -f "$WORKDIR/daemon/a.ufyimg" ]; then
    echo "check-remote-daemon.sh: no a.ufyimg beside unify-lensd." >&2
    STATUS=1
fi
if [ -e "$WORKDIR/lens/a.ufyimg" ]; then
    echo "check-remote-daemon.sh: a.ufyimg was written beside unify-lens." >&2
    STATUS=1
fi
if ! grep -q 'paths are on remote:127\.0\.0\.1' "$WORKDIR/screen"; then
    echo "check-remote-daemon.sh: the Image panel does not say whose paths these are." >&2
    STATUS=1
fi

# The second front end, after the first has gone.
printf '%s\n' 'type colour( $x )' 'Enter' > "$WORKDIR/second.keys"
if ! ( cd "$WORKDIR/lens" && "$LENS_BIN" --geometry 80x24 --layout run \
        --connect "127.0.0.1:$PORT" --no-welcome --script "$WORKDIR/second.keys" ) \
        > "$WORKDIR/screen2" 2> "$WORKDIR/lens2.err"; then
    echo "check-remote-daemon.sh: the second unify-lens failed:" >&2
    cat "$WORKDIR/lens2.err" >&2
    exit 1
fi
if ! grep -q '^│\$x = red ' "$WORKDIR/screen2" \
   || ! grep -q '^│-- 1 solution ' "$WORKDIR/screen2"; then
    echo "check-remote-daemon.sh: the second lens did not find the world the first left:" >&2
    sed 's/^/    /' "$WORKDIR/screen2" >&2
    STATUS=1
fi

if [ "$STATUS" -eq 0 ]; then
    echo "G7.5: the image was saved on the daemon's side, and the panel says so."
    echo "G7.2: a second lens found the world the first one left, and its own answers."
fi
exit "$STATUS"
