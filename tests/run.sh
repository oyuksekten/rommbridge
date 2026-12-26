#!/usr/bin/env bash
# Builds and runs the PC tests. "run.sh http" runs only http_test.cpp, "run.sh psp/console" only psp/console_test.cpp.
# The tests in psp/ are built as the PSP's: with RB_PSP, their own core and nothing of the PS3 app.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

if [ $# -gt 0 ]; then
  names=("$1")
else
  names=()
  for file in tests/*_test.cpp tests/psp/*_test.cpp; do
    name=${file#tests/}
    names+=("${name%_test.cpp}")
  done
fi
for name in "${names[@]}"; do
  if [ ! -f "tests/${name}_test.cpp" ]; then
    echo "no test matches '$name'" >&2
    exit 1
  fi
done

out=$(mktemp -d)
server=
clean_up() {
  if [ -n "$server" ]; then
    kill "$server" 2>/dev/null || true
    wait "$server" 2>/dev/null || true
  fi
  rm -rf "$out"
}
trap clean_up EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

mkdir "$out/server" "$out/ps3" "$out/psp"
PYTHONDONTWRITEBYTECODE=1 python3 tests/fake_romm.py "$out/server" &
server=$!

export out
export flags="-std=c++23 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread"
# The SaveBridge and stb files are system headers: only our own code has to be free of warnings.
export includes="-I. -Icore/include -Ipsp/source -Itests -isystem shared/ui -isystem shared/stb -isystem shared/qrcodegen -isystem shared/psp/include"
# The console that a test is of. A name is also the test's place below $out, so two consoles can use the same one.
console_of() { if [[ $1 == psp/* ]]; then echo psp; else echo ps3; fi; }
# compile <console> <source>: the object goes into the console's folder. Both consoles have a disk.hpp: their own comes first.
compile() {
  local own=-Ips3/source
  if [ "$1" = psp ]; then own=-DRB_PSP; fi
  # Not ours, and C.
  if [[ $2 == *.c ]]; then
    gcc -O1 -g -w -c "$2" -o "$out/$1/$(basename "$2" .c).o"
    return
  fi
  g++ $flags $own $includes -c "$2" -o "$out/$1/$(basename "$2" .cpp).o"
}
link() {
  local console wraps=
  console=$(console_of "$1")
  # As in ps3/Makefile, but only what the PC has too.
  if [ "$1" = speed ]; then wraps="-Wl,--wrap=_ZN4disk5writeEiPKcm,--wrap=_ZN4disk4syncEi,--wrap=curl_multi_wait"; fi
  g++ $flags $wraps "$out/$console/$(basename "$1")_test.o" "$out/$console/core.a" -lcurl -ljson-c -lz -o "$out/$1_test"
}
run() {
  local code=0 limit=60
  # Some of the PSP's tests go through every call of a download: about 30 s, and twice that on a busy PC.
  if [ "$(console_of "$1")" = psp ]; then limit=150; fi
  timeout $limit "$out/$1_test" >"$out/$1.log" 2>&1 || code=$?
  if [ $code -ne 0 ]; then echo "$1_test FAILED (exit $code)" >>"$out/$1.log"; fi
  cat "$out/$1.log"
  return $code
}
export -f console_of compile link run
in_parallel() { xargs -P "$(nproc)" -I{} bash -c "$1 {}"; }

# Builds the console's core, only when one of its tests is asked for, and those tests.
build() {
  local console=$1 name source core tests=()
  for name in "${names[@]}"; do
    if [ "$(console_of "$name")" = "$console" ]; then tests+=("tests/${name}_test.cpp"); fi
  done
  if [ ${#tests[@]} -eq 0 ]; then return 0; fi
  core=(core/source/*.cpp shared/ui/sbui/nav.cpp)
  # The parts of the console's app that use nothing of the console.
  # core/install is in no app of the PS3 or PSP: their makefiles take all of core/source.
  if [ "$console" = ps3 ]; then core+=(core/install/*.cpp ps5/launcher/{proc_entry,starter_mark,whole_elf}.c ps5/starter/{ask,mark}.cpp ps5/test-app/starter_call.cpp shared/ui/ps/{preview,browser}.cpp ps5/standalone/{heartbeat,session}.cpp ps3/source/{covers,files_ps3,input,layout,speed,speed_wraps}.cpp); fi
  if [ "$console" = psp ]; then core+=(psp/source/{choice,files_psp,canvas,glyphs,input,layout,log,pictures,pilot,power,shell,wifi}.cpp
    shared/psp/source/dns_message.cpp shared/qrcodegen/qrcodegen.c shared/ui/ps/keyboard_text.cpp); fi
  printf '%s\n' "${core[@]}" "${tests[@]}" | in_parallel "compile $console"
  for source in "${core[@]}"; do echo "$out/$console/$(basename "${source%.*}").o"; done | xargs ar rcs "$out/$console/core.a"
}
build ps3
build psp
printf '%s\n' "${names[@]}" | in_parallel link

give_up=$((SECONDS + 20))
until [ -f "$out/server/ports.env" ]; do
  if ! kill -0 "$server" 2>/dev/null; then
    echo "the fake server did not start" >&2
    exit 1
  fi
  if [ $SECONDS -ge $give_up ]; then
    echo "the fake server was not ready after 20 s" >&2
    exit 1
  fi
  sleep 0.05
done
source "$out/server/ports.env"
export RB_CERTIFICATES="$out/server"

if printf '%s\n' "${names[@]}" | in_parallel run; then
  echo "all tests passed"
else
  echo "TESTS FAILED"
  exit 1
fi
