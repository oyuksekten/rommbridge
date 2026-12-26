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
    standalone)
        name=RomMBridgeStandalone
        folder=ps5/standalone
        files=(ps5/standalone/{main.cpp,buttons.hpp,canvas.hpp} shared/ui/ps/{preview.cpp,preview.hpp,preview_draw.hpp})
        ;;
    *) exit 2 ;;
esac
for file in "${files[@]}"; do
    mkdir -p "src/$(dirname "$file")"
    cp "$repo/$file" "src/$file"
done
printf '#pragma once\n#define RB_VERSION "%s"\n' "$VERSION" > "src/$folder/version.hpp"

if [ "$folder" = ps5/standalone ]; then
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
sed 's/"contentVersion": "0/"contentVersion": "/' "$repo/$folder/param.json" > sce_sys/param.json

APP_ASSETS= APP_INCLUDE_PATHS=src USE_CCACHE=0 BUILD_JOBS=4 bash tools/build.sh > /tmp/build.log 2>&1 || { cat /tmp/build.log; exit 1; }
if grep -E 'src/(ps5|core|shared)/.*warning:' /tmp/build.log; then exit 1; fi
cp "$repo/$folder/param.json" "dist/$title/sce_sys/param.json"

pkgkit() { PYTHONPATH=$(echo "$source"/ps5_pkgkit-*.whl) python3 -m ps5_pkgkit "$@"; }
pkgkit build "dist/$title" -o "/tmp/$name.pkg" --level stored
pkgkit verify "/tmp/$name.pkg"
# What went into the package, for whoever wants to compare.
rm -rf "/out/$name-files"
cp -r "dist/$title" "/out/$name-files"
cp build/eboot.elf "/out/$name-files.elf"
cp "/tmp/$name.pkg" "/out/$name.pkg"
ls -l "/out/$name.pkg"
