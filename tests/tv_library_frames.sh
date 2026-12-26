#!/bin/bash
# PC renders of the TV library talking only to tests/fake_romm.py. From Git Bash: bash tests/tv_library_frames.sh
set -euo pipefail
cd "$(dirname "$0")/.."
root=$(pwd -W 2>/dev/null || pwd)
mkdir -p out/ps5/library
export MSYS_NO_PATHCONV=1
mounts=(-v "$root:/work:ro" -v "$root/out/ps5/library:/out")
docker run --rm --network none "${mounts[@]}" rb-ps5-starter:1 \
    python3 /work/ps5/standalone/make-fonts.py /work/shared/fonts /out/fonts.hpp
docker run --rm --network none "${mounts[@]}" -w /work sb-hosttest:local bash -euc '
    mkdir /tmp/server
    PYTHONDONTWRITEBYTECODE=1 python3 tests/fake_romm.py /tmp/server &
    server=$!
    gcc -O2 -c shared/qrcodegen/qrcodegen.c -o /tmp/qr.o
    export flags="-std=c++23 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections
        -I. -I/out -Icore/include -isystem shared/stb -isystem shared/qrcodegen -pthread"
    printf "%s\n" core/source/{romm,http,url,text,ico,app_text}.cpp core/install/tv_library.cpp tests/tv_library_frames.cpp |
        xargs -P 4 -I{} sh -c "g++ \$flags -c {} -o /tmp/\$(basename {}).o"
    g++ $flags /tmp/*.o -Wl,--gc-sections -lcurl -ljson-c -lz -o /tmp/browser
    kill -0 "$server"
    source /tmp/server/ports.env
    cd /out
    /tmp/browser
    kill "$server"
    rm -f /out/fonts.hpp
'
