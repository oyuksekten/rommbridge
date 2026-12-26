#!/bin/sh
# Builds the PS5's test programs in Docker (docs/ps5-install-test.md). From Git Bash:  bash ps5/build.sh [helper|test-app|all]
#   helper    out/ps5/rommbridge-helper.elf, which goes to the PS5's ELF loader
#   test-app  out/ps5/RomMBridgeTest/eboot.elf, which goes to /data/rommbridge-test/RomMBridgeTest/eboot.elf
# The first build also makes the libraries in ps5/prefix, which takes some minutes and the network.
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
what=${1:-all}
case "$what" in
    helper | test-app) targets=$what ;;
    all) targets="helper test-app" ;;
    *) echo "usage: ps5/build.sh [helper|test-app|all]" >&2; exit 2 ;;
esac

# Before anything can fail, so a failed build leaves no older program there.
for target in $targets; do
    case "$target" in
        helper) rm -f "$here/out/ps5/rommbridge-helper.elf" ;;
        test-app) rm -rf "$here/out/ps5/RomMBridgeTest" ;;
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
# curl is the last of them.
[ -s "$here/ps5/prefix/lib/libcurl.a" ] && [ -s "$here/ps5/prefix/lib/libSDL2.a" ] || bash "$here/ps5/toolchain/build-libs.sh"

# From here, where git is: the short commit, and "+" when files have changes that aren't in it.
version=$(git -C "$here" rev-parse --short HEAD)
[ -z "$(git -C "$here" status --porcelain)" ] || version="$version+"

root=$(cd "$here" && (pwd -W 2>/dev/null || pwd))
mkdir -p "$here/out/ps5"
MSYS_NO_PATHCONV=1 docker run --rm --network none -e TARGETS="$targets" -e VERSION="$version" -v "$root:/work:ro" \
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
