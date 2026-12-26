#!/bin/bash
# Cross-builds the PS5 libraries into the git-ignored ps5/prefix: zlib, json-c, mbedTLS 2.16.12 and curl 7.64.1 (the PS4 app's
# versions) and ps5-payload-dev's SDL2 port. Sources are fetched at pinned refs into build/ps5-libs-src.
# ps5/build.sh runs it when they are missing. It re-runs itself inside the toolchain image (docker/ps5.Dockerfile) and needs the network.
set -eo pipefail
here=$(cd "$(dirname "$0")/../.." && pwd)
IMAGE=sb-ps5:0.50

if [ -z "$SB_IN_IMAGE" ]; then
    root=$(cd "$here" && (pwd -W 2>/dev/null || pwd))
    MSYS_NO_PATHCONV=1 exec docker run --rm -e SB_IN_IMAGE=1 -v "$root:/work" "$IMAGE" bash /work/ps5/toolchain/build-libs.sh
fi

# ---- inside the image: repo is at /work ----
W=/work
SRC=$W/build/ps5-libs-src
P=$W/ps5/prefix
B=/tmp/b
mkdir -p "$SRC" "$P/include" "$P/lib" "$B"
# ps5/build.sh looks for this file: it is there only when all of them were built.
rm -f "$P/all-built"

# fetch <name> <url> <ref>: a shallow checkout of a tag or commit, skipped when already there.
fetch() {
    [ -e "$SRC/$1/.fetched-$3" ] && return 0
    rm -rf "${SRC:?}/$1" && mkdir -p "$SRC/$1" && cd "$SRC/$1"
    git init -q && git remote add origin "$2" && git fetch -q --depth 1 origin "$3" && git checkout -q FETCH_HEAD
    touch ".fetched-$3"
}
fetch zlib    https://github.com/madler/zlib                v1.3.1
fetch json-c  https://github.com/json-c/json-c              json-c-0.17-20230812
fetch mbedtls https://github.com/Mbed-TLS/mbedtls           v2.16.12
fetch oosdk   https://github.com/bucanero/oosdk_libraries   5b86e2d25e674f64b8dce9aee319a9f8aa6a09ea
fetch SDL     https://github.com/ps5-payload-dev/SDL        ee4c47dc0d617b3bc8f35108f9956baf228a1322

# The SDK keeps the maths functions in libc and has no libm, which json-c's checks link: an empty one stands in.
mkdir -p "$B/nolibm" && printf '!<arch>\n' > "$B/nolibm/libm.a"
cm() { "$PS5_PAYLOAD_SDK/bin/prospero-cmake" -Wno-dev -Wno-deprecated -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$P" -DCMAKE_PREFIX_PATH="$P" -DCMAKE_EXE_LINKER_FLAGS="-L$B/nolibm" "$@"; }
fresh() { rm -rf "${B:?}/$1"; mkdir -p "$B/$1"; cd "$B/$1"; }

build_zlib() {
    fresh zlib
    cm -DZLIB_BUILD_EXAMPLES=OFF "$SRC/zlib"
    make -j4 zlibstatic
    cp libz.a "$P/lib/" 2>/dev/null || cp libzlibstatic.a "$P/lib/libz.a"
    cp "$SRC/zlib/zlib.h" zconf.h "$P/include/"
}
build_json_c() {
    fresh json-c
    cm -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_TESTING=OFF -DBUILD_APPS=OFF -DDISABLE_WERROR=ON "$SRC/json-c"
    make -j4
    make install
}
build_sdl() {
    fresh SDL
    cm -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF "$SRC/SDL"
    make -j8
    make install
}
# curl needs mbedTLS first.
build_tls_curl() {
    fresh mbedtls-src
    cp -r "$SRC/mbedtls/." .
    sed -i 's|^//#define MBEDTLS_NO_UDBL_DIVISION|#define MBEDTLS_NO_UDBL_DIVISION|' include/mbedtls/config.h
    fresh mbedtls
    cm -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DCMAKE_C_FLAGS=-Wno-error "$B/mbedtls-src"
    make -j6
    cp -R "$B/mbedtls-src/include/mbedtls" "$P/include/"
    cp library/libmbed*.a "$P/lib/"
    fresh curl
    cm -DCMAKE_USE_MBEDTLS=1 -DCMAKE_USE_OPENSSL=0 -DUSE_UNIX_SOCKETS=0 -DENABLE_THREADED_RESOLVER=0 -DENABLE_IPV6=0 -DBUILD_CURL_EXE=OFF \
       -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=OFF -DCURL_ZLIB=OFF -DHTTP_ONLY=ON -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none \
       -DMBEDTLS_INCLUDE_DIRS="$P/include" -DMBEDTLS_LIBRARY="$P/lib/libmbedtls.a" -DMBEDX509_LIBRARY="$P/lib/libmbedx509.a" \
       -DMBEDCRYPTO_LIBRARY="$P/lib/libmbedcrypto.a" "$SRC/oosdk/curl-7.64.1"
    make -j6 libcurl
    find . -name 'libcurl*.a' -exec cp {} "$P/lib/libcurl.a" \;
    cp -R "$SRC/oosdk/curl-7.64.1/include/curl" "$P/include/"
}

# Side by side, each with a log of its own; a failed one shows its errors.
declare -A jobs=()
for name in zlib json_c sdl tls_curl; do
    ( set -eo pipefail; "build_$name" ) > "$B/$name.log" 2>&1 &
    jobs[$name]=$!
done
failed=0
for name in "${!jobs[@]}"; do
    wait "${jobs[$name]}" && echo "### $name: built" && continue
    failed=1
    echo "### $name: FAILED"; grep -nE 'error|Error' "$B/$name.log" | head -20; tail -5 "$B/$name.log"
done
[ "$failed" = 0 ] || exit 1

ls -l "$P/lib"
for lib in z json-c mbedtls mbedx509 mbedcrypto curl SDL2; do
    [ -s "$P/lib/lib$lib.a" ] || { echo "missing: lib$lib.a" >&2; exit 1; }
done
touch "$P/all-built"
