#!/usr/bin/env bash
# Builds and runs the PC tests. "run.sh http" runs only http_test.cpp.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

if [ $# -gt 0 ]; then
  names=("$1")
else
  names=()
  for file in tests/*_test.cpp; do
    name=$(basename "$file" _test.cpp)
    names+=("$name")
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

mkdir "$out/server"
PYTHONDONTWRITEBYTECODE=1 python3 tests/fake_romm.py "$out/server" &
server=$!

export out
export flags="-std=c++23 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread"
# The SaveBridge and stb files are system headers: only our own code has to be free of warnings.
export includes="-Icore/include -Ips3/source -Itests -isystem shared/ui -isystem shared/stb"
compile() { g++ $flags $includes -c "$1" -o "$out/$(basename "$1" .cpp).o"; }
link() {
  local wraps=
  # As in ps3/Makefile, but only what the PC has too.
  if [ "$1" = speed ]; then wraps="-Wl,--wrap=_ZN4disk5writeEiPKcm,--wrap=_ZN4disk4syncEi,--wrap=curl_multi_wait"; fi
  g++ $flags $wraps "$out/$1_test.o" "$out"/core.a -lcurl -ljson-c -lz -o "$out/$1_test"
}
run() {
  local code=0
  timeout 60 "$out/$1_test" >"$out/$1.log" 2>&1 || code=$?
  if [ $code -ne 0 ]; then echo "$1_test FAILED (exit $code)" >>"$out/$1.log"; fi
  cat "$out/$1.log"
  return $code
}
export -f compile link run
in_parallel() { xargs -P "$(nproc)" -I{} bash -c "$1 {}"; }

core=(core/source/*.cpp)
# The parts of the PS3 app that use nothing of the console.
core+=(ps3/source/{covers,files_ps3,input,layout,speed,speed_wraps,startup_mark}.cpp shared/ui/sbui/nav.cpp)
tests=("${names[@]/#/tests/}")
printf '%s\n' "${core[@]}" "${tests[@]/%/_test.cpp}" | in_parallel compile
for source in "${core[@]}"; do echo "$out/$(basename "$source" .cpp).o"; done | xargs ar rcs "$out/core.a"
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
