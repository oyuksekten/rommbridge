#!/bin/sh
# builds json-c 0.17 for the PPU into $PS3DEV/portlibs/ppu (replaces ps3libraries' json-c 0.11)
set -e
cd /tmp && rm -rf json-c && git clone -q --depth 1 --branch json-c-0.17-20230812 https://github.com/json-c/json-c
mkdir json-c/b && cd json-c/b
cmake .. -DCMAKE_TOOLCHAIN_FILE=/work/ps3/toolchain/ppu-toolchain.cmake -DCMAKE_INSTALL_PREFIX=$PS3DEV/portlibs/ppu \
  -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_TESTING=OFF -DDISABLE_EXTRA_LIBS=ON -DDISABLE_WERROR=ON -DBUILD_APPS=OFF \
  -DHAVE_SNPRINTF=1 -DHAVE_VSNPRINTF=1 -DHAVE_VASPRINTF=1 -DHAVE_STRDUP=1 -DHAVE_STRNCASECMP=1 -DHAVE_STRERROR=1 -DHAVE_OPEN=1 -DHAVE_REALLOC=1 -DHAVE_VPRINTF=1 -DHAVE_USELOCALE=0 -DHAVE_ARC4RANDOM=0 -DHAVE_GETRANDOM=0 -DHAVE_BSD_STDLIB=0 -DCMAKE_BUILD_TYPE=Release
make -j8 && make install
ls $PS3DEV/portlibs/ppu/lib | grep json
