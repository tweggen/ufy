#!/usr/bin/env bash
#
# check-connect-cli.sh -- the command lines of gate G7: `unify-lensd` and
# `unify-lens --connect`.
#
# Usage:
#   check-connect-cli.sh <unify-lens> <unify-lensd> <key-script>
#
# What each refuses, and that it says why: a refusal that exits 0, or exits
# non-zero without a reason, is a daemon someone will start wrongly and
# not find out. Until a front end can be asked for a credential (G7.7),
# unify-lensd listens on loopback only, and its --help says how to reach it
# from elsewhere (an SSH tunnel) and that TLS is not implemented.
#
# Exit codes: 0 pass; 1 a case failed; 2 usage error.

set -u

if [ "$#" -ne 3 ]; then
    echo "usage: $0 <unify-lens> <unify-lensd> <key-script>" >&2
    exit 2
fi
LENS="$1"
LENSD="$2"
KEYS="$3"

WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT
STATUS=0

# expect <name> <exit-code> <text-in-output> -- command...
expect() {
    local name="$1" code="$2" text="$3"
    shift 4
    "$@" > "$WORKDIR/out" 2>&1
    local rc=$?
    if [ "$rc" -ne "$code" ]; then
        echo "FAIL $name: exited $rc, expected $code" >&2
        sed 's/^/    /' "$WORKDIR/out" >&2
        STATUS=1
        return
    fi
    if ! grep -qF -- "$text" "$WORKDIR/out"; then
        echo "FAIL $name: the output does not say '$text'" >&2
        sed 's/^/    /' "$WORKDIR/out" >&2
        STATUS=1
        return
    fi
    echo "ok   $name"
}

expect "lensd --help names the SSH tunnel" 0 "ssh -N -L" -- "$LENSD" --help
expect "lensd --help says TLS is not implemented" 0 "TLS is not implemented." -- "$LENSD" --help
expect "lensd refuses a non-loopback address" 2 "not a loopback address" -- \
    "$LENSD" --listen 0.0.0.0:0
expect "lensd refuses what is not an address" 2 "is not an address to listen on" -- \
    "$LENSD" --listen no.such.host.invalid:0
expect "lensd refuses a listen without a port" 2 "--listen needs ADDRESS:PORT" -- \
    "$LENSD" --listen 127.0.0.1
expect "lensd refuses an unknown option" 2 "unknown option '--frobnicate'" -- \
    "$LENSD" --frobnicate

expect "lens --help offers --connect" 0 "--connect HOST:PORT" -- "$LENS" --help
expect "lens refuses --connect without a port" 2 "--connect needs HOST:PORT" -- \
    "$LENS" --connect localhost --geometry 80x24 --script "$KEYS"
expect "lens refuses port 0" 2 "--connect needs HOST:PORT" -- \
    "$LENS" --connect 127.0.0.1:0 --geometry 80x24 --script "$KEYS"
expect "lens refuses --connect with --no-session" 2 "contradict" -- \
    "$LENS" --connect 127.0.0.1:7411 --no-session --geometry 80x24 --script "$KEYS"

# Nothing listening: a port this script held and let go of is the nearest
# thing to one known to be free, so take the daemon's own word for one.
( exec "$LENSD" --listen 127.0.0.1:0 ) > "$WORKDIR/lensd.out" 2>&1 &
PID=$!
PORT=""
for _ in $(seq 1 300); do
    PORT="$(sed -n 's/^unify-lensd: listening on 127\.0\.0\.1:\([0-9][0-9]*\)\r*$/\1/p' \
                "$WORKDIR/lensd.out" 2>/dev/null)"
    [ -n "$PORT" ] && break
    sleep 0.1
done
kill "$PID" 2>/dev/null
wait "$PID" 2>/dev/null
if [ -z "$PORT" ]; then
    echo "FAIL could not start unify-lensd to find a port" >&2
    exit 1
fi
expect "lens says when nothing is listening" 2 "cannot connect to 127.0.0.1:$PORT" -- \
    "$LENS" --connect "127.0.0.1:$PORT" --geometry 80x24 --script "$KEYS"

exit "$STATUS"
