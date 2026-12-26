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
| PSL1GHT sample code: screen setup and debug font (Copyright (c) 2011 PSL1GHT Development Team) | `shared/ps3/rsxutil.cpp`, `rsxutil.h`, `fontdata.h` | MIT, `licenses/PSL1GHT.txt` |
| stb_image 2.30 (Sean Barrett) | `shared/stb/stb_image.h` | MIT or public domain, `licenses/stb.txt` |
| stb_image_write 1.16 (Sean Barrett), only in the PSP's app | `shared/stb/stb_image_write.h` | MIT or public domain, `licenses/stb.txt` |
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
