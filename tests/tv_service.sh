#!/bin/bash
# Run after ps_sdl_frames.sh in sb-hosttest:local with networking disabled.
set -euo pipefail
cd /work
out=$(mktemp -d)
export flags="-std=c++23 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread -I. -Icore/include -Itests -isystem shared/ui -isystem shared/stb -isystem shared/qrcodegen -ffunction-sections -fdata-sections"
g++ $flags host/tv/service.cpp -lsqlite3 -lcrypto -o "$out/service"
echo '#define RB_VERSION "SDL service test"' > "$out/version.hpp"
gcc -O2 -c shared/qrcodegen/qrcodegen.c -o "$out/qr.o"
export out
printf "%s\n" core/source/{http,url,text}.cpp shared/ui/ps/{browser,preview}.cpp ps5/standalone/{heartbeat,session}.cpp tests/ps_sdl_frames.cpp | xargs -P 4 -I{} sh -c 'g++ $flags -DRB_TV_SERVICE -DRB_PS_LIBRARY -I"$out" -I/out -I/out/linux/include -c {} -o "$out/$(basename {}).o"'
g++ $flags -Wl,--wrap=fopen,--wrap=open "$out"/*.o /out/linux/lib/libSDL2.a -Wl,--gc-sections -lcurl -ljson-c -lz -lm -ldl -o "$out/ui"
timeout 70 python3 tests/tv_service.py "$out"
