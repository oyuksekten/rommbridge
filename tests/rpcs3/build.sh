#!/usr/bin/env bash
# Builds http_ppu.cpp in sb-ps3dev-sdl:  bash tests/rpcs3/build.sh <new folder> [fixed|old|callback|refused|libnet]
#   fixed     as the app
#   old       as before the fix: every socket blocks
#   callback  without --wrap=fcntl, so only Http's own callback sets the socket
#   refused   SO_NBIO always fails
#   libnet    with libnet's own lookup
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
out=${1:?name a new folder}
kind=${2:-fixed}
libraries=$PS3DEV/portlibs/ppu
work=$(mktemp -d)
wrap=("$work/flags.o" -Wl,--wrap=fcntl)
lookup=(-Wl,--wrap=gethostbyname)
extra=()
case "$kind" in
  fixed) ;;
  callback) wrap=() ;;
  old) wrap=(-Wl,--wrap=setsockopt); extra=(-DRB_OLD) ;;
  refused) wrap+=(-Wl,--wrap=setsockopt); extra=(-DRB_REFUSED) ;;
  libnet) lookup=() ;;
  *) echo "unknown: $kind" >&2; exit 2 ;;
esac
# So that the app can't lose them unnoticed.
grep -q -e '-Wl,--wrap=fcntl' ps3/Makefile
grep -q -e '-Wl,--wrap=gethostbyname' ps3/Makefile
mkdir "$out"
ppu-gcc -mcpu=cell -O2 -Wall -Wextra -Werror -isystem "$PSL1GHT/ppu/include" -c shared/ps3/socket_flags.c -o "$work/flags.o"
ppu-g++ -mcpu=cell -O2 -std=gnu++23 -D_GLIBCXX11_USE_C99_STDIO -Wall -Wextra -Werror "${extra[@]}" -include shared/ps3/compat.hpp \
  -Icore/include -Ips3/source -isystem "$PSL1GHT/ppu/include" -isystem "$libraries/include" \
  tests/rpcs3/http_ppu.cpp ps3/source/lookup_ps3.cpp core/source/http.cpp core/source/url.cpp "${wrap[@]}" "${lookup[@]}" \
  -L"$libraries/lib" -L"$PSL1GHT/ppu/lib" -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz -lnetctl -lnet -lsysutil -lsysmodule -lrt \
  -llv2 -lm -o "$work/http.elf"
ppu-strip "$work/http.elf" -o "$out/http.elf"
sprxlinker "$out/http.elf"
