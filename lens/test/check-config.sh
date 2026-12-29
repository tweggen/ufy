#!/usr/bin/env bash
#
# check-config.sh -- lens.toml, end to end (gate G9.2's "config-file
# rebinding"), through the real binary.
#
# - A binding in the file works: F6 bound to window.split-rows splits, as
#   C-x 2 does, and the hint line says so; F2 bound to "" is gone from it.
# - Under --script only a file named with --config is read: a lens.toml in
#   $XDG_CONFIG_HOME changes nothing, so no golden can depend on a user's.
# - A file with mistakes still starts lens; each mistake is on stderr with
#   its line. A named file that cannot be read is exit 2.
#
# The parser and the rules are tested in lens-modreg; this is the wiring.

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
    echo "G9.2: $1" >&2
    STATUS=1
}

screen() {   # screen <name> <keys> [lens args...]
    local name="$1" keys="$2"
    shift 2
    printf '%s\n' "$keys" > "$WORKDIR/$name.keys"
    "$LENS_BIN" --geometry 120x40 --layout browse --no-session --no-welcome \
        "$@" --script "$WORKDIR/$name.keys" \
        > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err"
    echo $? > "$WORKDIR/$name.rc"
    tr -d '\r' < "$WORKDIR/$name.out" > "$WORKDIR/$name.txt"
    tr -d '\r' < "$WORKDIR/$name.err" > "$WORKDIR/$name.errtxt"
}

cat > "$WORKDIR/lens.toml" <<'TOML'
# rebind
[keys]
F6 = "window.split-rows"
"F2" = ""
TOML

# 1. The binding works, and the hint line follows the keymap in effect.
screen plain "C-x 2"
screen bound "F6" --config "$WORKDIR/lens.toml"
if [ -s "$WORKDIR/bound.errtxt" ]; then
    fail "a clean config made lens say something:"
    sed 's/^/    /' "$WORKDIR/bound.errtxt" >&2
fi
if ! cmp -s <(sed '$d' "$WORKDIR/plain.txt") <(sed '$d' "$WORKDIR/bound.txt"); then
    fail "F6, bound to window.split-rows in lens.toml, did not do what C-x 2 does:"
    diff "$WORKDIR/plain.txt" "$WORKDIR/bound.txt" | sed 's/^/    /' >&2
fi
HINT="$(tail -1 "$WORKDIR/bound.txt")"
case "$HINT" in
    *"F6 Split above/below"*) ;;
    *) fail "the hint line does not show the new F6: '$HINT'" ;;
esac
case "$HINT" in
    *"F2 "*) fail "the hint line still shows F2, unbound in lens.toml: '$HINT'" ;;
esac

# 2. Under --script, a config nobody named is not read.
mkdir -p "$WORKDIR/xdg/unify"
cp "$WORKDIR/lens.toml" "$WORKDIR/xdg/unify/lens.toml"
XDG_CONFIG_HOME="$WORKDIR/xdg" HOME="$WORKDIR" screen unnamed "F6"
screen none "F6"
if ! cmp -s "$WORKDIR/unnamed.txt" "$WORKDIR/none.txt"; then
    fail "under --script, the default lens.toml was read though no --config named it"
fi

# 3. Mistakes are named with their lines, and lens still runs.
cat > "$WORKDIR/bad.toml" <<'TOML'
[keys]
F6 = window.split-rows
F7 = "no.such.command"
F8 = "window.split-rows"
TOML
screen bad "F8" --config "$WORKDIR/bad.toml"
if [ "$(cat "$WORKDIR/bad.rc")" -ne 0 ]; then
    fail "a config with mistakes stopped lens (exit $(cat "$WORKDIR/bad.rc"))"
fi
grep -q "bad.toml:2:" "$WORKDIR/bad.errtxt" || fail "line 2's unquoted value was not reported"
grep -q "bad.toml:3:.*no.such.command" "$WORKDIR/bad.errtxt" || fail "line 3's unknown command was not reported"
if ! cmp -s <(sed '$d' "$WORKDIR/plain.txt") <(sed '$d' "$WORKDIR/bad.txt"); then
    fail "the good line of a config with mistakes was not applied"
fi

# 4. A named file that is not there.
screen missing "F6" --config "$WORKDIR/nowhere.toml"
if [ "$(cat "$WORKDIR/missing.rc")" -ne 2 ]; then
    fail "--config naming no file exited $(cat "$WORKDIR/missing.rc"), not 2"
fi
grep -q "nowhere.toml" "$WORKDIR/missing.errtxt" || fail "the missing config file was not named"

# 5. --no-config wins.
screen off "F6" --config "$WORKDIR/lens.toml" --no-config
if ! cmp -s "$WORKDIR/off.txt" "$WORKDIR/none.txt"; then
    fail "--no-config read the config anyway"
fi

# 6. The key profile: from the file, from the command line, which wins, and
# a name nobody knows is refused before anything starts.
printf 'profile = "borland"\n' > "$WORKDIR/borland.toml"
screen closed "C-x 0"
screen file "M-F3" --config "$WORKDIR/borland.toml"
screen flag "M-F3" --profile borland
screen over "C-x 0" --config "$WORKDIR/borland.toml" --profile emacs
grep -q "zoomed" "$WORKDIR/file.txt" && fail "M-F3 zoomed rather than closed"
if ! cmp -s "$WORKDIR/file.txt" "$WORKDIR/flag.txt"; then
    fail "profile = \"borland\" and --profile borland differ"
fi
if ! cmp -s "$WORKDIR/over.txt" "$WORKDIR/closed.txt"; then
    fail "--profile emacs did not win over the file's borland"
fi
case "$(tail -1 "$WORKDIR/file.txt")" in
    *"F5 Zoom tile"*"F6 Next tile"*) ;;
    *) fail "the hint line does not follow the profile: '$(tail -1 "$WORKDIR/file.txt")'" ;;
esac
screen wrong "F1" --profile wordstar
if [ "$(cat "$WORKDIR/wrong.rc")" -ne 2 ] || ! grep -q "wordstar" "$WORKDIR/wrong.errtxt"; then
    fail "--profile wordstar was not refused by name (exit $(cat "$WORKDIR/wrong.rc"))"
fi

if [ "$STATUS" -eq 0 ]; then
    echo "G9.2: lens.toml rebinds, unbinds, names its mistakes, and is read only when it should be."
fi
exit "$STATUS"
