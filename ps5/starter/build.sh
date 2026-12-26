#!/bin/bash
# Build one native package offline in the container. Only explicitly listed files go into its src/.
set -euo pipefail
repo=/work
source=$repo/build/ps5-starter-src
app=/tmp/app
title=PPSA97512

mkdir "$app"
tar -C "$app" --strip-components=1 -xf "$source/boilerplate.tar"
cd "$app"
# Of its app only the picture stays. Ours goes into its place with the folders as in the repository.
rm src/main.cpp src/asset_text.cpp
rm -rf assets sce_sys
mkdir sce_sys
case "${1:-starter}" in
    starter)
        name=RomMBridgeStarter
        folder=ps5/starter
        files=(ps5/starter/{main,ask,mark}.cpp ps5/starter/{ask,mark,pictures}.hpp ps5/shared.hpp ps5/launcher/starter_mark.h
               core/install/local_socket.hpp)
        ;;
    sdl | sdl-check | sdl-library)
        name=RomMBridgeSDL
        folder=ps5/standalone
        files=(ps5/standalone/{sdl.cpp,canvas.hpp,sdl_memory.hpp} shared/ui/ps/{preview.cpp,preview.hpp,preview_draw.hpp,server.hpp})
        if [ "$1" != sdl ]; then
            name=RomMBridgeSDLCheck
            files+=(ps5/standalone/{heartbeat.cpp,heartbeat.hpp,system_keyboard.hpp} core/include/rb/romm_version.hpp)
        fi
        if [ "$1" = sdl-library ]; then
            name=RomMBridgeSDLLibrary
            files+=(ps5/standalone/{session.cpp,session.hpp,art.hpp,preferences.hpp} shared/stb/stb_image.h shared/ui/ps/{browser.cpp,browser.hpp,tv_paint.hpp,address_store.hpp}
                    shared/qrcodegen/{qrcodegen.c,qrcodegen.h} core/include/rb/{view_keys,tv_files}.hpp)
        fi
        cp -R "$repo/ps5/prefix/include/SDL2" src/
        cp "$repo/ps5/prefix/lib/libSDL2.a" .
        # SDL's string helper also exists in WebKit. Select the native C library implementation.
        ar p "$PS5_PAYLOAD_SDK/target/lib/libc.a" strcasestr.o > strcasestr.o
        ar rcs libstring.a strcasestr.o
        export APP_STATIC_ARCHIVES="libSDL2.a libstring.a"
        ;;
    controller)
        name=RomMBridgeController
        folder=ps5/standalone
        files=(ps5/standalone/{controller.cpp,buttons.hpp,pad.hpp,canvas.hpp}
               shared/ui/ps/{preview.hpp,preview_draw.hpp,server.hpp})
        ;;
    standalone | offline | check)
        name=RomMBridgeStandalone
        folder=ps5/standalone
        files=(ps5/standalone/{main.cpp,buttons.hpp,pad.hpp,canvas.hpp,heartbeat.hpp,session.hpp}
               shared/ui/ps/{preview.cpp,preview.hpp,preview_draw.hpp,server.hpp,browser.hpp,browser.cpp,tv_paint.hpp}
               shared/qrcodegen/{qrcodegen.c,qrcodegen.h} core/include/rb/{romm_version.hpp,view_keys.hpp,tv_files.hpp})
        if [ "$1" = offline ]; then
            name=RomMBridgeOffline
            files+=(ps5/standalone/offline.cpp)
        elif [ "$1" = check ]; then
            name=RomMBridgeCheck
            files+=(ps5/standalone/{heartbeat,offline}.cpp)
        else
            files+=(ps5/standalone/{heartbeat,session}.cpp)
        fi
        ;;
    *) exit 2 ;;
esac
for file in "${files[@]}"; do
    mkdir -p "src/$(dirname "$file")"
    cp "$repo/$file" "src/$file"
done
printf '#pragma once\n#define RB_VERSION "%s"\n' "$VERSION" > "src/$folder/version.hpp"

if [ "$name" = RomMBridgeStandalone ] || [ "$name" = RomMBridgeSDLLibrary ] || [ "$name" = RomMBridgeCheck ] || [ "$name" = RomMBridgeSDLCheck ]; then
    # A single worker parses JSON. Native libc lacks the optional locale and thread-local facilities.
    # The SDK finds arc4random in WebKit, which native apps don't load. Use json-c's
    # portable hash seed path. The device ID uses a separate OS randomness source.
    mkdir -p /tmp/nolibm
    printf "!<arch>\n" > /tmp/nolibm/libm.a
    "$PS5_PAYLOAD_SDK/bin/prospero-cmake" -Wno-dev -Wno-deprecated -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/tmp/json -DCMAKE_EXE_LINKER_FLAGS=-L/tmp/nolibm -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON \
        -DBUILD_TESTING=OFF -DBUILD_APPS=OFF -DDISABLE_WERROR=ON -DDISABLE_THREAD_LOCAL_STORAGE=ON \
        -DHAVE_ARC4RANDOM=OFF -DDISABLE_EXTRA_LIBS=ON -DHAVE_SETLOCALE=OFF -DHAVE_USELOCALE=OFF \
        -S "$repo/build/ps5-libs-src/json-c" -B /tmp/json-build > /tmp/json.log 2>&1 || { tail /tmp/json.log; exit 1; }
    cmake --build /tmp/json-build --target install -j4 >>/tmp/json.log 2>&1 || { tail /tmp/json.log; exit 1; }
    cp -R /tmp/json/include/json-c src/
    cp /tmp/json/lib/libjson-c.a .
    export APP_STATIC_ARCHIVES="${APP_STATIC_ARCHIVES:+$APP_STATIC_ARCHIVES }libjson-c.a"
fi
if [ "$folder" = ps5/standalone ]; then
    export APP_DEFINITIONS=NDEBUG
    if [ "$name" = RomMBridgeCheck ] || [ "$name" = RomMBridgeSDLCheck ]; then
        export APP_DEFINITIONS="NDEBUG RB_PS_VERSION_ONLY"
    elif [ "$name" = RomMBridgeSDLLibrary ]; then
        export APP_DEFINITIONS="NDEBUG RB_PS_LIBRARY"
    fi
    # The pinned renderer sends a startup notification unconditionally. Keep error notifications.
    grep -Fq 'notify(ready_message);' src/demo_renderer.cpp
    sed -i 's/notify(ready_message);/(void)ready_message;/' src/demo_renderer.cpp
    python3 "$repo/$folder/make-fonts.py" "$repo/shared/fonts" "src/$folder/fonts.hpp"
else
    mkdir -p ~/.fonts
    cp "$repo"/shared/fonts/*.ttf ~/.fonts/
    fc-list | grep -q 'IBM Plex Sans'
    python3 "$repo/$folder/make-pictures.py" "$repo/$folder/message.svg" "src/$folder"
fi
# The logo's middle, without the wide ground.
sed 's/width="320" height="176" viewBox="0 0 320 176"/width="512" height="512" viewBox="72 0 176 176"/' "$repo/shared/logo.svg" > /tmp/icon.svg
rsvg-convert -w 512 -h 512 -b '#11151B' /tmp/icon.svg -o sce_sys/icon0.png
# The boilerplate wants a version of one digit first, installed games have two: ours goes into the finished folder.
param="$repo/$folder/param.json"
if [ "$folder" = ps5/standalone ] && [ "$name" != RomMBridgeStandalone ]; then
    python3 - "$param" "$name" > /tmp/test-param.json <<'PY'
import json, sys
with open(sys.argv[1]) as source:
    param = json.load(source)
title, version = {
    "RomMBridgeOffline": ("RomMBridge offline test", "01.000.008"),
    "RomMBridgeCheck": ("RomMBridge HTTPS test", "01.000.009"),
    "RomMBridgeSDLLibrary": ("RomMBridge Library", "01.000.034"),
    "RomMBridgeSDLCheck": ("RomMBridge SDL HTTPS", "01.000.016"),
    "RomMBridgeSDL": ("RomMBridge SDL test", "01.000.013"),
    "RomMBridgeController": ("RomMBridge controller test", "01.000.011"),
}[sys.argv[2]]
param["localizedParameters"]["en-US"]["titleName"] = title
param["contentVersion"] = version
if sys.argv[2] == "RomMBridgeSDLLibrary":
    # Match the native template's reservation for title-local /download0.
    param["downloadDataSize"] = 256
print(json.dumps(param, indent=2))
PY
    param=/tmp/test-param.json
fi
sed 's/"contentVersion": "0/"contentVersion": "/' "$param" > sce_sys/param.json

includes=src
if [ -d src/shared/qrcodegen ]; then includes+=" src/shared/qrcodegen"; fi
APP_ASSETS= APP_INCLUDE_PATHS="$includes" USE_CCACHE=0 BUILD_JOBS=4 bash tools/build.sh > /tmp/build.log 2>&1 || { cat /tmp/build.log; exit 1; }
if grep -E 'src/(ps5|core|shared)/.*warning:' /tmp/build.log; then exit 1; fi
if [ "$folder" = ps5/standalone ]; then
    # Only the controller and SDL diagnostics include a system exit request.
    nm -D -u build/llvm-pie.elf > /tmp/app-undefined.txt
    if [ "$name" = RomMBridgeSDL ] || [ "$name" = RomMBridgeSDLLibrary ] || [ "$name" = RomMBridgeSDLCheck ]; then
        grep -Fwq sceSystemServiceLoadExec /tmp/app-undefined.txt
    elif [ "$name" = RomMBridgeController ]; then
        grep -Fwq scePadClose /tmp/app-undefined.txt
        grep -Fwq sceSystemServiceLoadExec /tmp/app-undefined.txt
    elif grep -F 'sceSystemServiceLoadExec' /tmp/app-undefined.txt; then
        echo 'Unexpected process exit request in standalone app' >&2
        exit 1
    fi
    # Check the final executable, including imports pulled in by static archives.
    readelf -W -d build/eboot.elf > /tmp/app-dynamic.txt
    grep -Fq 'libkernel.prx' /tmp/app-dynamic.txt || { echo 'Cannot read native imports' >&2; exit 1; }
    if grep -F 'libScePosixForWebKit.prx' /tmp/app-dynamic.txt; then
        echo 'Standalone app depends on a WebKit-only library' >&2
        exit 1
    fi
fi
if [ "$name" = RomMBridgeOffline ] || [ "$name" = RomMBridgeController ]; then
    # Only the display, controller and system libraries used by the working starter.
    awk '/NEEDED/ { print $NF }' /tmp/app-dynamic.txt > /tmp/offline-imports.txt
    if grep -Ev '^\[(libkernel|libSce(LibcInternal|Pad|SystemService|UserService|VideoOut))\.prx\]$' /tmp/offline-imports.txt; then
        echo 'Unexpected dependency in the offline launch test' >&2
        exit 1
    fi
fi
if [ "$name" = RomMBridgeSDL ] || [ "$name" = RomMBridgeSDLLibrary ] || [ "$name" = RomMBridgeSDLCheck ]; then
    awk '/NEEDED/ { print $NF }' /tmp/app-dynamic.txt > /tmp/sdl-imports.txt
    libs='LibcInternal|Pad|SystemService|UserService|VideoOut|Sysmodule|AudioOut|ImeDialog'
    if [ "$name" = RomMBridgeSDLCheck ]; then libs+='|Net|Ssl|Http2'; fi
    if [ "$name" = RomMBridgeSDLLibrary ]; then
        libs+='|Net|Ssl|Http2'
        if grep -Fq sceRandomGetRandomNumber /tmp/app-undefined.txt; then
            echo 'Unexpected RNG import in SDL library app' >&2
            exit 1
        fi
    fi
    if grep -Ev "^\[(libkernel|libSce($libs))\.prx\]$" /tmp/sdl-imports.txt; then
        echo 'Unexpected SDL diagnostic dependency' >&2
        exit 1
    fi
fi
if [ "$name" = RomMBridgeCheck ] || [ "$name" = RomMBridgeSDLCheck ]; then
    for lib in libSceHttp2 libSceNet libSceSsl; do
        grep -Fq "[$lib.prx]" /tmp/app-dynamic.txt || { echo "Missing $lib" >&2; exit 1; }
    done
    if grep -F 'libSceRandom.prx' /tmp/app-dynamic.txt; then
        echo 'Unexpected pairing dependency in the HTTPS test' >&2
        exit 1
    fi
fi
cp "$param" "dist/$title/sce_sys/param.json"

pkgkit() { PYTHONPATH=$(echo "$source"/ps5_pkgkit-*.whl) python3 -m ps5_pkgkit "$@"; }
pkgkit build "dist/$title" -o "/tmp/$name.pkg" --level stored
pkgkit verify "/tmp/$name.pkg"
# What went into the package, for whoever wants to compare.
rm -rf "/out/$name-files"
cp -r "dist/$title" "/out/$name-files"
cp build/eboot.elf "/out/$name-files.elf"
cp "/tmp/$name.pkg" "/out/$name.pkg"
ls -l "/out/$name.pkg"
