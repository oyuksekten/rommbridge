#!/bin/bash
# Run in sb-hosttest:local after ps_sdl_frames.sh, with the same output directory.
set -euo pipefail
cd /work
mkdir /tmp/server
PYTHONDONTWRITEBYTECODE=1 python3 tests/fake_romm.py /tmp/server &
server=$!
export flags="-std=c++23 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread -I. -Icore/include -Itests -isystem shared/ui -isystem shared/stb -isystem shared/qrcodegen -ffunction-sections -fdata-sections"
gcc -O2 -c shared/qrcodegen/qrcodegen.c -o /tmp/qr.o
printf "%s\n" core/source/{http,url,text}.cpp shared/ui/ps/{browser,preview}.cpp ps5/standalone/{heartbeat,session}.cpp | xargs -P 4 -I{} sh -c 'g++ $flags -c {} -o /tmp/$(basename {}).o'
source /tmp/server/ports.env
export RB_CERTIFICATES=/tmp/server
for part in ps_preview ps_heartbeat ps_session; do
  g++ $flags tests/${part}_test.cpp /tmp/*.o -Wl,--gc-sections -lcurl -ljson-c -lz -o /tmp/test
  /tmp/test
done
echo '#define RB_VERSION "SDL library test"' > /tmp/version.hpp
g++ $flags -DRB_PS_LIBRARY -c ps5/standalone/session.cpp -o /tmp/session.cpp.o
g++ $flags -DRB_PS_LIBRARY -Wl,--wrap=fopen,--wrap=open -I/tmp -I/out -I/out/linux/include tests/ps_sdl_frames.cpp /tmp/*.o /out/linux/lib/libSDL2.a -Wl,--gc-sections -lcurl -ljson-c -lz -lm -ldl -o /tmp/app
mkdir -p /out/browser
cd /out/browser
SDL_VIDEODRIVER=dummy timeout 50 /tmp/app
kill "$server"
