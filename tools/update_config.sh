#!/bin/sh
# Turns the build's setting for updates into a header for psp/source/main.cpp. psp/build.sh runs it; it only reads.
#   sh tools/update_config.sh /path/to/file > rb_updates.hpp
#   sh tools/update_config.sh > rb_updates.hpp       without updates
# The file has these lines, and no others but empty ones and those that start with a #. See docs/updates.md.
#   RB_UPDATE_URL=https://updates.example.invalid/rommbridge
#   RB_UPDATE_CHANNEL=stable          or beta
#   RB_UPDATE_KEY=dW50cnVzdGVk...     the whole .pub file of minisign in base64, on one line
# It is read and never run. Nothing secret belongs in it.
set -eu
fail() { echo "update_config.sh: $1" >&2; exit 2; }
if [ $# -eq 0 ]; then
    printf '#pragma once\n#define RB_UPDATE_URL ""\n#define RB_UPDATE_CHANNEL ""\n#define RB_UPDATE_KEY ""\n'
    exit 0
fi
[ -f "$1" ] || fail "no file '$1'"
if tr -d '\r' < "$1" | grep -Ev '^(#.*|[[:space:]]*|RB_UPDATE_(URL|CHANNEL|KEY)=[^[:space:]]*)$' >&2; then fail "the lines above aren't settings"; fi
value() {
    [ "$(tr -d '\r' < "$1" | grep -c "^$2=")" = 1 ] || fail "$2 has to be there once"
    tr -d '\r' < "$1" | sed -n "s/^$2=//p"
}
url=$(value "$1" RB_UPDATE_URL)
channel=$(value "$1" RB_UPDATE_CHANNEL)
key=$(value "$1" RB_UPDATE_KEY)
url=${url%/}
printf '%s\n' "$url" | grep -Eq '^https://[A-Za-z0-9.-]+(:[0-9]+)?(/[A-Za-z0-9._~-]+)*$' || fail "RB_UPDATE_URL has to be an address with https://"
case $channel in stable | beta) ;; *) fail "RB_UPDATE_CHANNEL has to be stable or beta" ;; esac
printf '%s\n' "$key" | grep -Eq '^[A-Za-z0-9+/]+=*$' || fail "RB_UPDATE_KEY has to be a .pub file in base64"
public=$(printf '%s' "$key" | base64 -d 2>/dev/null) || fail "RB_UPDATE_KEY has to be a .pub file in base64"
printf '%s\n' "$public" | awk '
    NR == 1 && /^untrusted comment: / { first = 1 }
    NR == 2 && /^RW[A-Za-z0-9+\/]+$/ && length($0) == 56 { second = 1 }
    END { exit !(NR == 2 && first && second) }' || fail "RB_UPDATE_KEY isn't a public key of minisign"
# The tests' keys can be made by anybody.
case $public in *TEST*) fail "RB_UPDATE_KEY is a key for tests" ;; esac
# Also with another first line: the number of such a key begins with "testkey", after the two letters for its kind.
if printf '%s\n' "$public" | sed -n 2p | base64 -d | head -c 9 | grep -aq '^Edtestkey'; then fail "RB_UPDATE_KEY is a key for tests"; fi
printf '#pragma once\n#define RB_UPDATE_URL "%s"\n#define RB_UPDATE_CHANNEL "%s"\n#define RB_UPDATE_KEY "%s"\n' "$url" "$channel" "$key"
