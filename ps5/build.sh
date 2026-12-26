#!/bin/sh
# Builds the PS5's test programs in Docker (docs/ps5-install-test.md). From Git Bash:  bash ps5/build.sh [helper|test-app|starter|standalone|offline|check|controller|sdl|sdl-check|sdl-library|all]
#   helper    out/ps5/rommbridge-helper.elf, which goes to the PS5's ELF loader
#   test-app  out/ps5/RomMBridgeTest/eboot.elf, which goes to /data/rommbridge-test/RomMBridgeTest/eboot.elf
#   starter   out/ps5/RomMBridgeStarter.pkg, the tile with our own id, installed with a package installer
#   standalone   out/ps5/RomMBridgeStandalone.pkg, the screen and HTTPS test, built separately from the helper tests
#   offline   out/ps5/RomMBridgeOffline.pkg, same UI with the network worker's requests disabled
#   check     out/ps5/RomMBridgeCheck.pkg, standalone version check without account support
#   controller   out/ps5/RomMBridgeController.pkg, separate offline controller lifecycle diagnostic
#   sdl   out/ps5/RomMBridgeSDL.pkg, offline screen and input comparison
#   sdl-library   out/ps5/RomMBridgeSDLLibrary.pkg, SDL with read-only device pairing and library
#   sdl-check   out/ps5/RomMBridgeSDLCheck.pkg, SDL with HTTPS version check only
# The first build also makes the libraries in ps5/prefix and fetches the starter's tools into build/, which takes some minutes and the
# network.
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
what=${1:-all}
case "$what" in
    helper | test-app | starter | standalone | offline | check | controller | sdl | sdl-check | sdl-library) targets=$what ;;
    all) targets="helper test-app starter" ;;
    *) echo "usage: ps5/build.sh [helper|test-app|starter|standalone|offline|check|controller|sdl|sdl-check|sdl-library|all]" >&2; exit 2 ;;
esac

# Before anything can fail, so a failed build leaves no older program there.
for target in $targets; do
    case "$target" in
        helper) rm -f "$here/out/ps5/rommbridge-helper.elf" ;;
        test-app) rm -rf "$here/out/ps5/RomMBridgeTest" ;;
        sdl-library) rm -f "$here/out/ps5/RomMBridgeSDLLibrary.pkg" ;;
        sdl-check) rm -f "$here/out/ps5/RomMBridgeSDLCheck.pkg" ;;
        sdl) rm -f "$here/out/ps5/RomMBridgeSDL.pkg" ;;
        controller) rm -f "$here/out/ps5/RomMBridgeController.pkg" ;;
        check) rm -f "$here/out/ps5/RomMBridgeCheck.pkg" ;;
        offline) rm -f "$here/out/ps5/RomMBridgeOffline.pkg" ;;
        standalone) rm -f "$here/out/ps5/RomMBridgeStandalone.pkg" ;;
        starter) rm -rf "$here"/out/ps5/RomMBridgeStarter* ;;
    esac
done

image=sb-ps5:0.50
if ! docker image inspect "$image" >/dev/null 2>&1; then
    # Not built from here: it takes about 1 GB of disk.
    cat >&2 <<END
The Docker image $image is missing. Build it once, from the repository's folder:
  docker build -f docker/ps5.Dockerfile -t $image docker
END
    exit 1
fi
programs=$(echo "$targets" | sed 's/sdl-library//;s/sdl-check//;s/ *starter//;s/standalone//;s/offline//;s/check//;s/controller//;s/sdl//')
if { [ "$what" = sdl ] || [ "$what" = sdl-check ] || [ "$what" = sdl-library ]; } && [ ! -f "$here/ps5/prefix/lib/libSDL2.a" ]; then
    bash "$here/ps5/toolchain/build-libs.sh"
fi
[ -z "$programs" ] || [ -e "$here/ps5/prefix/all-built" ] || bash "$here/ps5/toolchain/build-libs.sh"

# From here, where git is: the short commit, and "+" when files have changes that aren't in it.
version=$(git -C "$here" rev-parse --short HEAD)
[ -z "$(git -C "$here" status --porcelain)" ] || version="$version+"

root=$(cd "$here" && (pwd -W 2>/dev/null || pwd))
mkdir -p "$here/out/ps5"
[ -z "$programs" ] || MSYS_NO_PATHCONV=1 docker run --rm --network none -e TARGETS="$programs" -e VERSION="$version" -v "$root:/work:ro" \
    -v "$root/out/ps5:/out" "$image" sh -ec '
mkdir /tmp/build
cd /tmp/build
make -j4 -f /work/ps5/Makefile VERSION="$VERSION" $TARGETS
for target in $TARGETS; do
    case "$target" in
        helper) to=/out/rommbridge-helper.elf ;;
        test-app) to=/out/RomMBridgeTest/eboot.elf ;;
    esac
    mkdir -p "$(dirname "$to")"
    cp "$target.elf" "$to"
    ls -l "$to"
done'

case "$targets" in
    *starter*) package=starter ;;
    standalone | offline | check | controller | sdl | sdl-check | sdl-library) package=$targets ;;
    *) exit 0 ;;
esac
image=rb-ps5-starter:1
docker image inspect "$image" >/dev/null 2>&1 || docker build -f "$here/docker/ps5-starter.Dockerfile" -t "$image" "$here/docker"
export MSYS_NO_PATHCONV=1
if [ "$package" = standalone ] || [ "$package" = check ] || [ "$package" = sdl-check ] || [ "$package" = sdl-library ]; then
    json="$root/build/ps5-libs-src/json-c"
    pin=b4c371fa0cbc4dcbaccc359ce9e957a22988fb34
    if [ ! -d "$json/.git" ]; then
        mkdir -p "$json"
        docker run --rm -v "$json:/json" "$image" git clone -q --depth 1 --branch json-c-0.17-20230812 https://github.com/json-c/json-c /json
    fi
    [ "$(git -C "$json" rev-parse HEAD)" = "$pin" ] || { echo "Unexpected json-c revision" >&2; exit 1; }
fi
# all-fetched is the pins that the tools there were fetched with. The container with the network can only write there.
if ! cmp -s "$here/ps5/starter/pins" "$here/build/ps5-starter-src/all-fetched"; then
    mkdir -p "$here/build/ps5-starter-src"
    docker run --rm -v "$root/build/ps5-starter-src:/tools" -v "$root/ps5/starter/fetch.sh:/fetch/fetch.sh:ro" \
        -v "$root/ps5/starter/pins:/fetch/pins:ro" "$image" bash /fetch/fetch.sh
fi
docker run --rm --network none -e VERSION="$version" -v "$root:/work:ro" -v "$root/out/ps5:/out" "$image" bash /work/ps5/starter/build.sh "$package"
