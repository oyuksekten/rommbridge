#!/bin/bash
# In the starter's image, with the network, once: the tools for the package into the git-ignored build/ps5-starter-src. Pinned by commit and
# hash. The work is done on the container's own disk: on a folder of Windows a renamed file can be missing for a moment.
set -euo pipefail
to=/work/build/ps5-starter-src
boilerplate=1b8dc0181f8cbfefdea43985cdc84967f5500ee1
pkgkit=0.3.0
pkgkit_hash=71e087cb516503c3c47d255d7be665dfa4f9c858c8f47d78ad41b41f08c49759

mkdir /tmp/boilerplate
cd /tmp/boilerplate
git init -q
git remote add origin https://github.com/BlackBearRevived/ps5-native-app-boilerplate.git
git fetch -q --depth 1 origin "$boilerplate"
git checkout -q FETCH_HEAD
[ "$(git rev-parse HEAD)" = "$boilerplate" ]
rm -rf .git
# Its own pins (deps.json) for zlib and the SDK. zlib is built here too.
bash tools/setup-native-dependencies.sh >/tmp/setup.log 2>&1 || { cat /tmp/setup.log; exit 1; }

wheel=ps5_pkgkit-$pkgkit-py3-none-any.whl
curl -fsSL -o "/tmp/$wheel" "https://github.com/BlackBearRevived/ps5-pkgkit/releases/download/v$pkgkit/$wheel"
echo "$pkgkit_hash  /tmp/$wheel" | sha256sum -c -

rm -rf "$to"
mkdir -p "$to"
tar -C /tmp -cf "$to/boilerplate.tar" boilerplate
cp "/tmp/$wheel" "$to/"
touch "$to/all-fetched"
