#!/bin/bash
# In rb-ps5-starter:1 with /work:ro and a private /out directory.
set -euo pipefail
cd /tmp
export CC=clang-18 CXX=clang++-18
if [ ! -f /out/linux/lib/libSDL2.a ]; then
    cmake -S /work/build/ps5-libs-src/SDL -B /tmp/native-sdl -DCMAKE_BUILD_TYPE=Release \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_TESTS=OFF -DSDL_OPENGL=OFF \
        -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF -DCMAKE_INSTALL_PREFIX=/out/linux
    cmake --build /tmp/native-sdl --target install -j6
fi
python3 /work/ps5/standalone/make-fonts.py /work/shared/fonts fonts.hpp
cp fonts.hpp /out/fonts.hpp
echo '#define RB_VERSION "PC simulation"' > version.hpp
for variant in offline check; do
flags=()
if [ "$variant" = check ]; then flags+=(-DRB_PS_VERSION_ONLY); fi
clang++-18 "${flags[@]}" -std=c++20 -O2 -Wall -Wextra -Werror -I/work -I/tmp -I/out/linux/include \
    /work/tests/ps_sdl_frames.cpp /work/shared/ui/ps/preview.cpp /out/linux/lib/libSDL2.a -lm -pthread -ldl -o screens
SDL_VIDEODRIVER=dummy timeout 20 ./screens
done
python3 - <<'PY'
from pathlib import Path
from PIL import Image
for path in Path(".").glob("*.rgba"):
    image = Image.frombytes("RGBA", (1920, 1080), path.read_bytes())
    image.convert("RGB").save(Path("/out") / path.with_suffix(".png"))
PY
