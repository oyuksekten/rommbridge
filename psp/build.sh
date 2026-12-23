#!/bin/sh
# Builds the PSP download test (docs/psp-download-test.md) in Docker. From Git Bash:  bash psp/build.sh
# out/ROMMBRIDGEPROBE is the folder that goes into PSP/GAME on the memory stick.
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
image=sb-psp:2026.11
if ! docker image inspect "$image" >/dev/null 2>&1; then
    echo "The Docker image $image is missing. SaveBridge for PlayStation builds it (psp/build.sh)." >&2
    exit 1
fi
root=$(cd "$here" && (pwd -W 2>/dev/null || pwd))
mkdir -p "$here/out"
MSYS_NO_PATHCONV=1 docker run --rm --network none -v "$root:/work:ro" -v "$root/out:/out" "$image" sh -ec '
mkdir /tmp/build
cd /tmp/build
make -j4 -f /work/psp/probe.mk
# These come from shared/psp, never from the C library: it has no date, and its random numbers start from the time.
for symbol in time gettimeofday; do grep -qE "^$symbol +shared__psp__source__clock\.o" probe.map; done
grep -qE "^getentropy +shared__psp__source__entropy\.o" probe.map || { echo "getentropy is the wrong one" >&2; exit 1; }
target=/out/ROMMBRIDGEPROBE
mkdir -p "$target/assets" "$target/licenses" "$target/data"
cp EBOOT.PBP "$target/"
cp /work/ps3/assets/roots.pem "$target/assets/"
cp /work/LICENSE /work/THIRD_PARTY_NOTICES.md "$target/"
cp /work/licenses/*.txt "$target/licenses/"
psp-size probe.elf
ls -l "$target/EBOOT.PBP"'
