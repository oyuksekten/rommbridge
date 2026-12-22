# On sb-ps3dev: json-c 0.17 for the PPU (ps3libraries ships 0.11; sbsync needs 0.13 or newer). Build from the repo root.
FROM sb-ps3dev
COPY ps3/toolchain/ppu-toolchain.cmake ps3/toolchain/build-jsonc.sh /work/ps3/toolchain/
RUN rm -f $PS3DEV/portlibs/ppu/lib/libjson* && rm -rf $PS3DEV/portlibs/ppu/include/json $PS3DEV/portlibs/ppu/include/json-c && sh /work/ps3/toolchain/build-jsonc.sh
