#!/bin/sh
# Builds a PS3 package in Docker. From Git Bash:  bash ps3/build.sh [app|test|speed|probe]
#   app    out/RomMBridge.pkg
#   probe  out/RomMBridgeProbe.pkg, the download test (docs/ps3-download-test.md)
#   test   out/RomMBridgeTest.pkg, the app again as "RomMBridge Test", to try it next to the installed one
# app and probe have the id RMBR00001, so installing one replaces the other. test has RMBR00002 and its own data folder.
#   speed  out/RomMBridgeSpeed.pkg, a test of what a download spends its time on. It replaces "RomMBridge Test" until that is
#          installed again, uses its pairing and writes only data/speed-log.txt there
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
what=${1:-app}
case "$what" in
    probe) name=RomMBridgeProbe ;;
    app) name=RomMBridge ;;
    test) name=RomMBridgeTest ;;
    speed) name=RomMBridgeSpeed ;;
    *) echo "usage: ps3/build.sh [app|test|speed|probe]" >&2; exit 2 ;;
esac

image=sb-ps3dev-sdl
if ! docker image inspect "$image" >/dev/null 2>&1; then
    # Not built from here: it takes long and about 9 GB of disk.
    cat >&2 <<END
The Docker image $image is missing. Build it once, from the repository's folder:
  docker build -f docker/ps3.Dockerfile -t sb-ps3dev docker
  docker build -f docker/ps3-libs.Dockerfile -t sb-ps3dev-libs .
  docker build -f docker/ps3-sdl.Dockerfile -t $image .
END
    exit 1
fi

root=$(cd "$here" && (pwd -W 2>/dev/null || pwd))
mkdir -p "$here/out"
MSYS_NO_PATHCONV=1 docker run --rm --network none -e WHAT="$what" -e NAME="$name" -v "$root:/work:ro" -v "$root/out:/out" "$image" sh -ec '
usrdir=/tmp/pkgfiles/USRDIR
mkdir -p "$usrdir/assets" "$usrdir/licenses" /tmp/build
cp /work/ps3/assets/roots.pem "$usrdir/assets/"
if [ "$WHAT" != probe ]; then
    cp /work/ps3/assets/logo.png "$usrdir/assets/"
    mkdir "$usrdir/fonts"
    cp /work/shared/fonts/*.ttf "$usrdir/fonts/"
fi
cp /work/LICENSE /work/THIRD_PARTY_NOTICES.md "$usrdir/"
cp /work/licenses/*.txt "$usrdir/licenses/"
# The image has mbedTLS built without optimization, which made HTTPS and SHA-1 slow. Same source and flags, plus -O2.
cp -r /build/ps3libraries/build/mbedtls-2.28.10 /tmp/mbedtls
rm -f /tmp/mbedtls/library/*.o /tmp/mbedtls/library/*.a
make -s -j4 -C /tmp/mbedtls/library CC=ppu-gcc AR=ppu-ar RANLIB=ppu-ranlib \
    CFLAGS="-O2 -mcpu=cell -I../include -I$PS3DEV/ppu/powerpc64-ps3-elf/include -I$PSL1GHT/ppu/include -I$PS3DEV/portlibs/ppu/include" static
cd /tmp/build
make -j4 -f /work/ps3/Makefile APP="$WHAT" MBEDTLS=/tmp/mbedtls/library PKGFILES=/tmp/pkgfiles pkg
cp "$NAME.pkg" "$NAME.elf" /out/
ls -l "/out/$NAME.pkg"'
