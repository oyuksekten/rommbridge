# On sb-ps3dev-libs: SDL2 for the PPU (ps3libraries' step 14), as the spike built it. Build from the repo root.
FROM sb-ps3dev-libs
RUN cd /build/ps3libraries && ./libraries.sh 14 > /build/sdl2.log 2>&1 || { tail -30 /build/sdl2.log; exit 1; }
