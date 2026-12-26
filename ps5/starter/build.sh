#!/bin/bash
# In the starter's image, without the network, after fetch.sh. Makes /out/RomMBridgeStarter.pkg from this folder and the boilerplate,
# in the container's own disk. VERSION: what the starter says of itself to the helper.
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
for file in ps5/starter/{main,ask,mark}.cpp ps5/starter/{ask,mark,pictures}.hpp ps5/shared.hpp ps5/launcher/starter_mark.h \
            core/install/local_socket.hpp; do
    mkdir -p "src/$(dirname "$file")"
    cp "$repo/$file" "src/$file"
done
printf '#pragma once\n#define RB_VERSION "%s"\n' "$VERSION" > src/ps5/starter/version.hpp

mkdir -p ~/.fonts
cp "$repo"/shared/fonts/*.ttf ~/.fonts/
fc-list | grep -q 'IBM Plex Sans'
python3 "$repo/ps5/starter/make-pictures.py" "$repo/ps5/starter/message.svg" src/ps5/starter
# The logo's middle, without the wide ground.
sed 's/width="320" height="176" viewBox="0 0 320 176"/width="512" height="512" viewBox="72 0 176 176"/' "$repo/shared/logo.svg" > /tmp/icon.svg
rsvg-convert -w 512 -h 512 -b '#11151B' /tmp/icon.svg -o sce_sys/icon0.png
# The boilerplate wants a version of one digit first, installed games have two: ours goes into the finished folder.
sed 's/"contentVersion": "0/"contentVersion": "/' "$repo/ps5/starter/param.json" > sce_sys/param.json

APP_ASSETS= APP_INCLUDE_PATHS=src USE_CCACHE=0 BUILD_JOBS=4 bash tools/build.sh > /tmp/build.log 2>&1 || { cat /tmp/build.log; exit 1; }
if grep -E 'src/(ps5|core)/.*warning:' /tmp/build.log; then exit 1; fi
cp "$repo/ps5/starter/param.json" "dist/$title/sce_sys/param.json"

pkgkit() { PYTHONPATH=$(echo "$source"/ps5_pkgkit-*.whl) python3 -m ps5_pkgkit "$@"; }
pkgkit build "dist/$title" -o /tmp/starter.pkg --level stored
pkgkit verify /tmp/starter.pkg
# What went into the package, for whoever wants to compare.
rm -rf /out/RomMBridgeStarter-files
cp -r "dist/$title" /out/RomMBridgeStarter-files
cp build/eboot.elf /out/RomMBridgeStarter-files.elf
cp /tmp/starter.pkg /out/RomMBridgeStarter.pkg
ls -l /out/RomMBridgeStarter.pkg
