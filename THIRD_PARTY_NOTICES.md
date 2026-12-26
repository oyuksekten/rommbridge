# Third-party notices

RomMBridge is licensed under the GNU General Public License, version 3 (`LICENSE`). It uses the components below under their own
licences. The texts are in `licenses/`. Every PS3 package carries `LICENSE`, this file and `licenses/` in `USRDIR/`, and the PSP's
folder has them beside `EBOOT.PBP`.

## In this repository

`shared/ORIGIN.md` says where each copied file comes from.

| Component | Where | Licence |
| --- | --- | --- |
| SaveBridge for PlayStation (Copyright (C) 2026 The SaveBridge authors) | see `shared/ORIGIN.md` | GPL-3.0, `LICENSE` |
| PKG Manager (itsPLK): its rules for reading a PS5 package and its description of the installer's requests, followed | `core/install/package.cpp`, `tests/installer_sim.hpp` | GPL-3.0, `LICENSE` |
| ps5-payload-dev/websrv (Copyright (C) 2024 John Törnblom), `src/ps5/`: how it starts a program in a full-screen app, with its ELF loader and tracing code | `ps5/launcher/` | GPL-3.0-or-later, `LICENSE` |
| ps5-payload-dev/elfldr (John Törnblom): the ELF loader that websrv's is a copy of, and the two stops on firmware 14.x of its commit `2a8da00` | `ps5/launcher/` | GPL-3.0-or-later, `LICENSE` |
| ps5-native-app-boilerplate (Copyright (C) 2026 BlackBearReloaded): reading the controller, ending a native app, its param.json | `ps5/starter/` and `ps5/standalone/` (`main.cpp`, `param.json`) | GPL-3.0-or-later, `LICENSE` |
| PSL1GHT sample code: screen setup and debug font (Copyright (c) 2011 PSL1GHT Development Team) | `shared/ps3/rsxutil.cpp`, `rsxutil.h`, `fontdata.h` | MIT, `licenses/PSL1GHT.txt` |
| stb_image 2.30 (Sean Barrett) | `shared/stb/stb_image.h` | MIT or public domain, `licenses/stb.txt` |
| stb_image_write 1.16 (Sean Barrett), in the PSP app and PC screen tests | `shared/stb/stb_image_write.h` | MIT or public domain, `licenses/stb.txt` |
| stb_truetype 1.26 (Sean Barrett) | `shared/stb/stb_truetype.h` | MIT or public domain, `licenses/stb.txt` |
| QR Code generator (Copyright (c) Project Nayuki) | `shared/qrcodegen/` | MIT, `licenses/qrcodegen.txt` |
| IBM Plex Sans (Copyright (c) 2017 IBM Corp., reserved font name "Plex") | `shared/fonts/` | OFL-1.1, `licenses/OFL.txt` |
| Mozilla's root certificates | `ps3/assets/roots.pem` | MPL-2.0, `licenses/MPL-2.0.txt` |

## From the PS3 build image (`docker/ps3*.Dockerfile`)

| Component | Version | Licence |
| --- | --- | --- |
| PSL1GHT runtime and its default package icon | ps3toolchain f671e11 | MIT, `licenses/PSL1GHT.txt` |
| curl | 7.64.1 | curl (MIT-style), `licenses/curl-7.64.1.txt` |
| mbedTLS | 2.28.10 | Apache-2.0, `licenses/Apache-2.0.txt` |
| json-c | 0.17 | MIT, `licenses/json-c.txt` |
| zlib | 1.2.13 | zlib, `licenses/zlib.txt` |
| SDL (Copyright (C) 1997-2025 Sam Lantinga) | 2.0.13 for PSL1GHT | zlib, `licenses/SDL2.txt` |
| newlib | 1.20.0 | BSD-style and others, `licenses/newlib.txt` |

## From the PS5 build image (`docker/ps5.Dockerfile`) and `ps5/toolchain/build-libs.sh`

Only test programs so far. `ps5/build.sh` makes single files, so whoever passes one on has to add `LICENSE`, this file and `licenses/`.

| Component | Version | Licence |
| --- | --- | --- |
| PS5 payload SDK (ps5-payload-dev/sdk, John Törnblom): start-up code, kernel access and C library parts | 0.50 | GPL-3.0-or-later, `LICENSE`; its FreeBSD, OpenBSD and musl files under their own notices, `licenses/ps5-sdk-libc.txt` |
| LLVM libc++, libc++abi and libunwind, as in the SDK | 18.1.8 | Apache-2.0 with LLVM exceptions, `licenses/Apache-2.0.txt` and `licenses/LLVM-exception.txt` |
| SDL2, ps5-payload-dev's PS5 port (Sam Lantinga and, for the PS5 parts, John Törnblom), in the test app and the optional SDL diagnostic | ee4c47d | zlib, `licenses/SDL2.txt` |
| curl | 7.64.1 of bucanero/oosdk_libraries 5b86e2d | curl (MIT-style), `licenses/curl-7.64.1.txt` |
| mbedTLS | 2.16.12 | Apache-2.0, `licenses/Apache-2.0.txt` |
| json-c | 0.17, used by the helper and standalone preview | MIT, `licenses/json-c.txt` |

### In the starter and standalone packages (`ps5/starter/`, `ps5/standalone/`)

`ps5/starter/fetch.sh` fetches these at a pinned commit or hash into the git-ignored `build/`.

| Component | Version | Licence |
| --- | --- | --- |
| ps5-native-app-boilerplate (Copyright (C) 2026 BlackBearReloaded): start code, picture, the tool that makes the console's program format, and its own `libc.prx`, which has no Sony code | 1b8dc01 | GPL-3.0-or-later, `LICENSE` |
| ps5-pkgkit: makes the package. Its fixed test keys are from LibProsperoPKG, as its notices say, and are no retail keys | 0.3.0 | GPL-3.0-or-later, `LICENSE` |

Both packages use IBM Plex Sans for text. The standalone preview includes the Nayuki QR Code generator
(MIT, `licenses/qrcodegen.txt`) and json-c 0.17 (MIT, `licenses/json-c.txt`). It calls the system HTTP2
library. The SDL builds include the PS5 SDL2 port listed above.
The SDL version check and library builds include json-c 0.17 and use the system HTTP2 library.
The SDL library build also includes the Nayuki QR Code generator (MIT, `licenses/qrcodegen.txt`). The starter and
the standalone preview do not contain SDL2, curl or mbedTLS.

## From the PSP build image (`sb-psp:2026.11`, for the app and the download test)

| Component | Version | Licence |
| --- | --- | --- |
| PSPSDK and its runtime | pspdev image of SaveBridge | BSD, `licenses/pspsdk.txt` |
| curl | 7.64.1 | curl (MIT-style), `licenses/curl-7.64.1.txt` |
| mbedTLS | 2.28.10 | Apache-2.0, `licenses/Apache-2.0.txt` |
| json-c | 0.17 | MIT, `licenses/json-c.txt` |
| zlib | as in the image | zlib, `licenses/zlib.txt` |
| newlib | as in the image | BSD-style and others, `licenses/newlib.txt` |
| pthread-embedded | as in the image | LGPL-2.1, `licenses/LGPL-2.1.txt` |
| GCC's libstdc++ and libgcc | 15.2.0 | GPL-3.0 with the GCC Runtime Library Exception, `LICENSE` |
