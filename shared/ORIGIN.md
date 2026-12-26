# Where copied files come from

RomMBridge and SaveBridge are both GPL-3.0. No RomM code is used.

## SaveBridge for PlayStation

Repository `savebridge-ps`, branch `open-source`, commit `e35c47ab2eb7870cb53f984f6ff181d568f5c321`.

| Here | There | Changed |
| --- | --- | --- |
| `docker/ps3.Dockerfile` | same path | no |
| `docker/ps3-libs.Dockerfile` | same path | no |
| `docker/ps3-sdl.Dockerfile` | same path | no |
| `ps3/toolchain/build-jsonc.sh` | same path | no |
| `ps3/toolchain/ppu-toolchain.cmake` | same path | no |
| `ps3/sfo.xml` | same path | id, version and licence text; the title comes from `ps3/Makefile` |
| `ps3/Makefile` | same path | rewritten: other sources, warnings are errors |
| `ps3/build.sh` | same path | rewritten: no keys, secrets, engine or updates; doesn't build the images |
| `ps3/source/probe.cpp` | `ps3/source/cellos/probe_main.cpp`, `system.cpp` | new program; the text drawing, screen and network start follow the original |
| `shared/ps3/compat.hpp` | `ps3/source/compat.hpp` | shorter |
| `shared/ps3/rsxutil.cpp`, `rsxutil.h` | `ps3/source/cellos/` | `waitflip` ends after 200 ms, says whether the flip happened and can be called before `flip`, which does nothing while the last one is late; `finish_rsx` is new, and `init_screen` waits with it, so not for ever, and says whether there is a screen; it can tell its steps for a trace; first from PSL1GHT's `samples/graphics/blitting` |
| `shared/ps3/keyboard.hpp`, `keyboard.cpp` | `ps3/include/ps3/keyboard.hpp`, `ps3/source/cellos/keyboard.cpp` | the include path; `close` is new |
| `shared/logo.svg`, `ps3/pkgfiles/ICON0.PNG`, `ps3/assets/logo.png` | `ps3/pkgfiles/ICON0.PNG` | redrawn: only the frame and the bridge are SaveBridge's, the arrow and the tray are new. Both pictures are made from the SVG |
| `shared/ui/ps/gfx.hpp`, `gfx_sdl.cpp` | `common/sdl/include/ps/gfx.hpp`, `common/sdl/gfx_sdl.cpp` | shorter: no logos, no pictures from files; fonts can come from memory; what allocates isn't `noexcept`, and with little memory nothing leaks and what couldn't be made is tried again |
| `shared/ui/ps/bar_glyph.hpp`, `bar_glyph.cpp`, `texture_pixels.hpp`, `texture_pixels.cpp`, `ui_size.hpp`, `keyboard_text.hpp`, `keyboard_text.cpp` | `common/include/ps/`, `common/source/` | no |
| `shared/ui/sbui/widgets.hpp`, `widgets.cpp` | `common/sdl/sbui/` | only rounded boxes, button glyphs and the colour of a missing cover; the boxes `L1 R1`, `L2 R2` and `SELECT` follow its `R3` |
| `shared/qrcodegen/`, `licenses/qrcodegen.txt` | `common/vendor/qrcodegen/` | no; Project Nayuki's QR Code generator |
| `shared/stb/stb_truetype.h` (1.26) | `common/vendor/stb/stb_truetype.h` | no |
| `shared/fonts/`, `licenses/OFL.txt` | `common/assets/fonts/` | no; IBM Plex Sans |
| `licenses/SDL2.txt` | same path | no |
| `shared/ps3/fontdata.h` | `ps3/source/cellos/` | no; first from PSL1GHT's `debugfont_renderer` sample |
| `licenses/PSL1GHT.txt`, `curl-7.64.1.txt`, `Apache-2.0.txt`, `json-c.txt`, `zlib.txt` | same path | no |

From the same repository, commit `75be6d91`:

| Here | There | Changed |
| --- | --- | --- |
| `shared/ps3/socket_flags.c` | `ps3/source/cellos/socket_flags.c` | no |

From the same repository, commit `98a96612`:

| Here | There | Changed |
| --- | --- | --- |
| `core/include/rb/startup_mark.hpp`, `core/source/startup_mark.cpp` | `common/include/ps/startup_mark.hpp`, `common/source/startup_mark.cpp` | rewritten: only the timing, the colours and the light are SaveBridge's; the mark is that of `shared/logo.svg` |
| `core/include/rb/logo_player.hpp`, `tests/logo_player_test.cpp` | `ps3/include/ps3/logo_player.hpp`, `tests/ps3_logo_player_test.cpp` | a late flip ends it, it takes the console's events, and quitting works while the start hangs; it can leave the whole mark still, as on the PSP |
| `core/include/rb/fade.hpp`, `tests/fade_test.cpp` | `ps3/include/ps3/picture.hpp`, `fade_in` in `ps3/source/cellos/main.cpp`, `tests/ps3_picture_test.cpp` | only the fade, as a class of its own |

### For the PSP

From the branch `save-sharing`, commit `2ba2eb9c889847779481b6d4aa1b0df630e652c5`.

| Here | There | Changed |
| --- | --- | --- |
| `shared/psp/include/psp/net.hpp`, `net_plan.hpp`, `dns.hpp`, `dns_message.hpp`, `clock.hpp` | `psp/include/psp/` | a comment and `dns_name_missing` in `dns.hpp`, `dns_name_state` in `dns_message.hpp` |
| `shared/psp/source/net.cpp` | `psp/source/pspos/net.cpp` | the network's memory is 256 KB, not 128 |
| `shared/psp/source/dns.cpp` | `psp/source/pspos/dns.cpp` | each thread has its own answer, and a lookup has a time limit for all servers together and keeps whether the name is missing; `dns_threads.hpp` beside `dns.hpp` is new |
| `shared/psp/source/clock.cpp`, `entropy.cpp` | `psp/source/pspos/` | no |
| `shared/psp/source/net_plan.cpp` | `psp/source/` | no |
| `shared/psp/source/dns_message.cpp` | `psp/source/` | `dns_name_state` |
| `shared/psp/source/ark_stubs.S` | `psp/plugin/ark_stubs.S` | no |
| `licenses/pspsdk.txt` | same path | no |
| `psp/app.mk` | same path | rewritten: other sources, no SDL, warnings are errors |
| `psp/source/net_psp.cpp` | `psp/source/pspos/net.cpp` | new; only the order of the network's start and its numbers follow the original |
| `psp/assets/ICON0.PNG` | none | `ps3/pkgfiles/ICON0.PNG`, made smaller |

### For the PS5

From the branch `ps5-app`, commit `4822f83a3016589c1a6f89b8e62688f5e9c46456`.

| Here | There | Changed |
| --- | --- | --- |
| `docker/ps5.Dockerfile` | same path | no |
| `ps5/toolchain/build-libs.sh` | `scripts/build-ps5-libs.sh` | its place; doesn't build the image |
| `ps5/launcher/elfldr.c`, `elfldr.h`, `pt.c`, `pt.h` | same path | no; first from ps5-payload-dev/websrv, commit `7748df9d2a43822a5ebfda149f43d4f2696d640b` |
| `ps5/launcher/hbldr.c`, `hbldr.h` | same path | for a program that goes on running and launches again, and for our own starter: the note at its top says what; first from the same websrv |
| `ps5/launcher/open_app.c`, `whole_elf.c` | `ps5/launcher/main.c` | a function instead of a program; puts the program's rights back |
| `ps5/launcher/proc_entry.c`, `proc_entry.h` | none | ours; the table's form is that of `proc_cache` in `crt/kernel.c` of ps5-payload-dev/sdk v0.50 |
| `ps5/helper/system_ps5.cpp` | `ps5/launcher/main.c` | new; only the notification's struct and call are the original's |
| `ps5/test-app/main.cpp` | `ps5/screen-test/main.cpp` | new; the start of the picture, the controller and the end follow the original |
| `ps5/Makefile`, `ps5/build.sh` | same path | rewritten: other programs, warnings are errors; no keys, secrets, engine or updates |
| `licenses/ps5-sdk-libc.txt`, `LLVM-exception.txt` | same path | no |

## SaveBridge for Switch

SaveBridge's repository for Switch, branch `open-source`, commit `a301819cba051c603624449d37a73886288a2b4e`.

| Here | There | Changed |
| --- | --- | --- |
| `shared/ui/sb/gfx.hpp`, `image.hpp` | `app/include/sb/` | no |
| `shared/ui/sbui/theme.hpp`, `nav.hpp`, `nav.cpp` | `app/include/sbui/`, `app/source/sbui/` | no |
| `shared/ui/sbui/qr.hpp`, `qr.cpp` | `app/include/sbui/`, `app/source/sbui/` | takes the size of the whole code |

## Other sources

| Here | From | Changed |
| --- | --- | --- |
| `core/install/package.cpp`: where the CNT header is in an `FIH` and an `LIH` file, and what makes a PS5 package an update or an add-on | `src/pkg_parser.c` of PKG Manager, github.com/itsPLK/ps5-pkg-manager, commit `914311f945d14a555e1c09635346bb069c3368e8` (GPL-3.0) | written anew; only those rules are followed. PKG Manager also recognises entries by name; ours does by entry id only |
| `tests/installer_sim.hpp`: which requests the PS5's installer makes, and in which order | section 5 of `ARCHITECTURE.md` of PKG Manager, the same commit (GPL-3.0) | written anew from the description |
| `shared/stb/stb_image.h` (2.30), `licenses/stb.txt` | github.com/nothings/stb, commit `4e9b368bfc071e97206ea5c6adba68dd0cbf8897` | no |
| `shared/stb/stb_image_write.h` (1.16), only for the PSP | the PSP build image `sb-psp:2026.11`, SHA-256 `cbd5f0ad7a9cf4468affb36354a1d2338034f2c12473cf1a8e32053cb6914a05` | `STBIW_JPG_HALVES_COLOUR`, so that a JPEG below quality 91 can keep its colours whole |
| `main.cpp` and `param.json` in `ps5/starter/` and `ps5/standalone/` for the controller, exit, picture and tile | `examples/self-update/src/main.cpp`, `src/main.cpp` and `sce_sys/param.json` of github.com/BlackBearRevived/ps5-native-app-boilerplate, commit `1b8dc0181f8cbfefdea43985cdc84967f5500ee1` (GPL-3.0-or-later) | written anew around those parts; own ids, name and version |
| `ps5/standalone/sdl.cpp` | SaveBridge PS5 test D, commit `b912252c0233aa196be0979459ef44cd897bcb12`, `ps5/package-test/main.cpp` and `ps5/package/absent.cpp` | Adapted the SDL startup sequence and unavailable USB keyboard functions. Screens, controls and confirmation use RomMBridge code. |
| `ps3/assets/roots.pem` | Mozilla's root certificates as `certifi/cacert.pem` in github.com/certifi/python-certifi 2026.11.20, commit `bf6a4859116b0cba96673893e394298bbe529b1f`, SHA-256 `bb92c6ac31c92f4f553bffd6bf093db02c858c23e111b0b4df9bafa3fdbe00d1` | no |
| `licenses/LGPL-2.1.txt` | `COPYING.LIB` of pthread-embedded, from the PSP build image | no |
| `licenses/newlib.txt` | `COPYING.NEWLIB` of newlib 1.20.0, from the build image | no |
| `licenses/MPL-2.0.txt` | mozilla.org/media/MPL/2.0/index.txt | no |
