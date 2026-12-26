#!/bin/bash
# PC renders of the standalone app talking only to tests/fake_romm.py. From Git Bash: bash tests/ps_session_frames.sh
set -euo pipefail
cd "$(dirname "$0")/.."
root=$(pwd -W 2>/dev/null || pwd)
mkdir -p out/ps5/native-library
export MSYS_NO_PATHCONV=1
mounts=(-v "$root:/work:ro" -v "$root/out/ps5/native-library:/out")
docker run --rm --network none "${mounts[@]}" rb-ps5-starter:1 \
    python3 /work/ps5/standalone/make-fonts.py /work/shared/fonts /out/fonts.hpp
docker run --rm --network none "${mounts[@]}" -w /work sb-hosttest:local bash -euc '
    mkdir /tmp/server
    PYTHONDONTWRITEBYTECODE=1 python3 tests/fake_romm.py /tmp/server &
    server=$!
    gcc -O2 -c shared/qrcodegen/qrcodegen.c -o /tmp/qr.o
    export flags="-std=c++23 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections
        -I. -I/out -Icore/include -isystem shared/stb -isystem shared/qrcodegen -pthread"
    printf "%s\n" core/source/{http,url,text}.cpp shared/ui/ps/{browser,preview}.cpp ps5/standalone/{heartbeat,session}.cpp |
        xargs -P 4 -I{} sh -c "g++ \$flags -c {} -o /tmp/\$(basename {}).o"
    for test in ps_session_test ps_session_frames; do
        g++ $flags "tests/$test.cpp" /tmp/*.o -Wl,--gc-sections -lcurl -ljson-c -lz -o /tmp/$test
    done
    echo "#define RB_VERSION \"pc-loop\"" > /tmp/version.hpp
    g++ $flags -Itests/ps5_stub -I/tmp tests/ps_standalone_loop.cpp ps5/standalone/main.cpp /tmp/*.o \
        -Wl,--gc-sections -lcurl -ljson-c -lz -o /tmp/loop
    kill -0 "$server"
    source /tmp/server/ports.env
    cd /out
    export RB_CERTIFICATES=/tmp/server
    /tmp/ps_session_test
    /tmp/ps_session_frames
    timeout 75 /tmp/loop
    kill "$server"
    rm -f /out/fonts.hpp
'
