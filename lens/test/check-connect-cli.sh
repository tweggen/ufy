#!/usr/bin/env bash
#
# check-connect-cli.sh -- the command lines of gate G7: `unify-lensd` and
# `unify-lens --connect`, and G7.7, the daemon's security.
#
# Usage:
#   check-connect-cli.sh <unify-lens> <unify-lensd> <key-script>
#
# What each refuses, and that it says why: a refusal that exits 0, or exits
# non-zero without a reason, is a daemon someone will start wrongly and
# not find out. G7.7: unify-lensd binds loopback by default; any other
# address without a token refuses to start; a front end without the token
# is refused; and --help says an SSH tunnel is the supported way in from
# elsewhere, and that TLS is not implemented.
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
PIDS=""
cleanup() {
    for p in $PIDS; do
        kill "$p" 2>/dev/null
        wait "$p" 2>/dev/null
    done
    rm -rf "$WORKDIR"
}
trap cleanup EXIT
STATUS=0
# A token from the environment of whoever runs this must not leak in.
unset UNIFY_LENSD_TOKEN

# start_lensd <out-file> [args...] -- in the background; sets PORT, or fails.
start_lensd() {
    local out="$1"
    shift
    ( exec "$LENSD" "$@" ) > "$out" 2> "$out.err" &
    PIDS="$PIDS $!"
    PORT=""
    for _ in $(seq 1 300); do
        PORT="$(sed -n 's/^unify-lensd: listening on [^ ]*:\([0-9][0-9]*\)\r*$/\1/p' \
                    "$out" 2>/dev/null)"
        [ -n "$PORT" ] && return 0
        sleep 0.1
    done
    echo "FAIL could not start unify-lensd $*:" >&2
    cat "$out" "$out.err" >&2
    STATUS=1
    return 1
}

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
expect "lensd --help says TLS is not implemented" 0 "TLS is not implemented" -- "$LENSD" --help
expect "lensd --help says loopback is the default" 0 "listens on loopback unless told otherwise" -- \
    "$LENSD" --help
expect "lensd refuses a non-loopback address without a token" 2 \
    "will not listen on 0.0.0.0 without a token" -- "$LENSD" --listen 0.0.0.0:0
printf '\n' > "$WORKDIR/empty-token"
expect "lensd refuses a token file with no token" 2 "has no token in its first line" -- \
    "$LENSD" --token-file "$WORKDIR/empty-token"
expect "lensd refuses a token file it cannot read" 2 "cannot read the token file" -- \
    "$LENSD" --token-file "$WORKDIR/no-such-file"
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
expect "lens refuses --token-file without --connect" 2 "--token-file is for --connect" -- \
    "$LENS" --token-file "$WORKDIR/empty-token" --geometry 80x24 --script "$KEYS"

printf 's3cret\n' > "$WORKDIR/token"
printf 'guess\n' > "$WORKDIR/wrong-token"

# G7.7: any other address starts with a token -- and says, on stderr, that
# what crosses the network is not encrypted.
if start_lensd "$WORKDIR/any.out" --listen 0.0.0.0:0 --token-file "$WORKDIR/token"; then
    if grep -qF "TLS is not" "$WORKDIR/any.out.err"; then
        echo "ok   lensd listens beyond loopback with a token, and warns"
    else
        echo "FAIL lensd listened beyond loopback without saying it is unencrypted" >&2
        STATUS=1
    fi
fi

# G7.7: a front end without the daemon's token is refused, and told why.
if start_lensd "$WORKDIR/tok.out" --listen 127.0.0.1:0 --token-file "$WORKDIR/token"; then
    expect "lens without the token is refused" 2 "this server requires a token" -- \
        "$LENS" --connect "127.0.0.1:$PORT" --geometry 80x24 --script "$KEYS"
    expect "lens with the wrong token is refused" 2 "the token is wrong" -- \
        "$LENS" --connect "127.0.0.1:$PORT" --token-file "$WORKDIR/wrong-token" \
        --geometry 80x24 --script "$KEYS"
    expect "lens with the token from a file is served" 0 "remote:127.0.0.1" -- \
        "$LENS" --connect "127.0.0.1:$PORT" --token-file "$WORKDIR/token" \
        --geometry 80x24 --script "$KEYS"
    expect "lens with the token from the environment is served" 0 "remote:127.0.0.1" -- \
        env UNIFY_LENSD_TOKEN=s3cret \
        "$LENS" --connect "127.0.0.1:$PORT" --geometry 80x24 --script "$KEYS"
    expect "lens refuses a token file it cannot read" 2 "cannot read the token file" -- \
        "$LENS" --connect "127.0.0.1:$PORT" --token-file "$WORKDIR/no-such-file" \
        --geometry 80x24 --script "$KEYS"
fi

# The daemon takes its token from the environment too.
if UNIFY_LENSD_TOKEN=s3cret start_lensd "$WORKDIR/env.out" --listen 127.0.0.1:0; then
    expect "lensd's token from the environment is required" 2 "this server requires a token" -- \
        "$LENS" --connect "127.0.0.1:$PORT" --geometry 80x24 --script "$KEYS"
fi

# Nothing listening: a port a daemon held and let go of is the nearest
# thing to one known to be free.
if start_lensd "$WORKDIR/gone.out" --listen 127.0.0.1:0; then
    GONE="$PORT"
    for p in $PIDS; do
        kill "$p" 2>/dev/null
        wait "$p" 2>/dev/null
    done
    PIDS=""
    expect "lens says when nothing is listening" 2 "cannot connect to 127.0.0.1:$GONE" -- \
        "$LENS" --connect "127.0.0.1:$GONE" --geometry 80x24 --script "$KEYS"
fi

exit "$STATUS"
