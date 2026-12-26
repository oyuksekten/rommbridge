# PS5 install test

## Standalone preview

Build with `bash ps5/build.sh standalone` from Git Bash. The output is `out/ps5/RomMBridgeStandalone.pkg`.
The default build and `all` still make the three earlier test programs below. The two packages share the test title ID
`PPSA97512` and content ID. The preview uses version `01.000.004` and the name **RomMBridge preview**.
Installing it would target the existing test tile. Whether the console accepts it as an update is untested.

The package starts its own screen and controller loop in `ps5/standalone/main.cpp`. The shared code in
`shared/ui/ps/preview*` uses sample games and keeps choices in memory. The PS4 mode has PS4 samples only.
There is no PS4 executable yet. The preview needs no helper or RomM account. It uses the network only when
the player requests the server check in Settings. The preview does not read installed games, download games
or perform installations. Its font covers printable ASCII.

The TV layout uses the PS3 measurements at 1.5 times their original size. The on-screen keyboard searches the
sample titles. The preview simulates 256 MB per second while open. Each game comes with a 1 GB update selected
and an optional 1 GB add-on. The library size includes the default update. The Installed page shows only samples
that finished in this session. Stream, Save first and package retention are choices saved with a queue entry.
They have no effect on disk or on the simulated speed.

### Server check

In Settings, choose **RomM server** with Cross. Use the direction buttons to select a character, Cross to
type it, Square to delete it or Circle to discard the draft. Enter a DNS name or a dotted decimal IPv4 address
and optionally a port from 1 to 65535. The editor accepts up to 96 characters. It supplies `https://`.
Paths, credentials, IPv6 literals and HTTP are unsupported. The address stays in memory until exit.

Options sends one unauthenticated GET to `/api/heartbeat` on a worker. The native HTTP2 client uses system
TLS settings, requests a timeout and disables automatic redirects. The worker reads at most 16 KiB plus
one byte to detect overflow. It checks `SYSTEM.VERSION` with the same RomM 5.5.2 minimum as the PC client.
A compatible version leaves the sample library in place. The check never starts pairing or sends a token.

The standalone build reuses the pinned json-c source under `build/ps5-libs-src/`. It compiles a separate
copy for this package with thread-local storage and locale switching disabled. Only one worker parses JSON.

### PC checks

- `bash tests/run.sh ps_preview` in the host test image checks navigation, held buttons, duplicate entries, removal
  and the method saved with each choice. It also checks entering, editing and cancelling a server address.
- `bash tests/run.sh ps_heartbeat` runs the standalone request code with PC substitutes for the console API.
  It uses curl for a loopback HTTPS request and checks errors and handle cleanup with simulated SDK failures.
- In `rb-ps5-starter:1`, mount this repo at `/work:ro` and an empty output folder at `/out`, then run
  `bash /work/tests/ps_preview_frames.sh`. It draws 20 PNGs with the same layout, glyphs and colour conversion as
  the package. The clock, button names and server results are examples. This checks drawing bounds on a PC.

### Console checks still open

1. With the helper stopped, opening the preview should go straight to the PS4 and PS5 tiles. Open a console with Cross.
2. Try the touch pad for list or covers, R3 for sort, L1/R1 for a page and L2/R2 for a letter.
   Triangle searches the current console, or both consoles from Home. Options submits a search, Square deletes a letter.
3. Select games with Square and add them together with Options. For a single game press Cross to see its files.
   Down moves to the optional update and add-on. Cross changes a choice or adds the game on the top button.
4. In Downloads, Cross pauses or resumes, Square applies to all, and Triangle opens options for one entry.
   Check that Cancel has focus on the removal question. Let a sample finish and find it in Installed.
5. Circle opens the side menu from Home, Downloads, Installed or Settings. Check the build label, clock and
   controller in Settings. Switch to Save first, then choose whether to keep packages. Earlier entries keep their method.
6. Confirm that the version check works with a test server and a valid certificate and fails on an untrusted
   certificate. Check the timeout and redirect behaviour. The PC tests cannot verify the native API or TLS settings.
7. Circle from the Home tile grid opens the menu, then Circle with Home focused closes the app. Reopen it three times.
   The queue and Installed should start empty. Check a return from the system menu with Circle held.

This test checks direct startup, input, drawing and an optional version request. It cannot establish what caused the earlier crash or verify
the workaround in `f4609ab`. Pairing, real library data and background work need separate tests.

## Read-only TV library on the PC

This is a separate test of the PS4 and PS5 screens. The PC uses the existing RomM client with curl,
json-c and C++ exceptions. The standalone package only checks the version. It still needs device pairing,
authenticated requests and library browsing with the native network API.

Run `bash tests/tv_library_frames.sh` in Git Bash with the local `rb-ps5-starter:1` and `sb-hosttest:local`
images. Both containers run with external networking disabled. The second one starts a temporary RomM
test server on loopback, trusts its test certificate and drives the screens through pairing and browsing.
The server simulates approval. The QR code and user code in the pictures only belong to that test.

The eight PNGs under `out/ps5/library/` show pairing, both Home screens, two pages of PS4 games,
the keyboard, search results and a game's files. Run `bash tests/run.sh tv_library` in the host test
image for the session and controller tests, including failures and retries.

- PS4 mode shows PS4 games. PS5 mode shows PS4 and PS5 games. Home searches all supported consoles.
  Inside a console, Triangle searches just that console. Cross types a letter, Square deletes it and Options submits.
- L1 and R1 change pages. R3 reverses the alphabetical order. Cross opens the file list, and Circle goes back.
- File totals include available single-file packages by extension. Missing files and other file types are
  listed separately. The browser never requests package contents or changes the library.
- The session asks for `platforms.read` and `roms.read`. It keeps the account in memory and requests token
  revocation on disconnect. No account is saved. Run network operations on one worker and pass copies
  of the resulting view and controller state to the renderer.

## Earlier helper tests

This test decides how RomMBridge can work on a jailbroken PS5: whether a helper without a picture can go on running, start by itself
after a jailbreak, and open the app from a tile of its own. Installing packages is tested later, with the same helper.

### The programs

`bash ps5/build.sh` makes all three.

| Program | Goes to | What it does |
| --- | --- | --- |
| `out/ps5/rommbridge-helper.elf` | the ELF loader, port 9021 | goes on running, answers the test app, does the steps in `steps.json` |
| `out/ps5/RomMBridgeTest/eboot.elf` | `/data/rommbridge-test/RomMBridgeTest/eboot.elf` | shows whether the helper runs and the last button; Circle closes it |
| `out/ps5/RomMBridgeStarter.pkg` | the console's package installer | the tile "RomMBridge test" with the id `PPSA97512`; the helper puts the test app into it |

Everything is in `/data/rommbridge-test`. Don't put the test app in `/data/homebrew`: ShadowMountPlus, where it runs, writes to the system
partition `/system_ex` for each app that is there.

| File | Who writes it | What it is |
| --- | --- | --- |
| `steps.json` | you | what the helper does after its start; without it, nothing. The format is in `core/include/rb/probe_steps.hpp` |
| `token.txt` | you | the token of a RomM test account, for the server that `steps.json` names. Optional |
| `open` | you | any content. While it is there, the helper opens the test app at each start |
| `stop` | you | any content. A running helper deletes it and ends within a few seconds |
| `key.txt` | the helper | the key with which the test app asks the helper |
| `roots.pem` | the helper | the certificates for `https`, from inside the helper |
| `log.txt` | the helper | what happened, with `[hidden]` in place of the token, the key and the servers' names |
| `packages/` | the helper | packages of `save` steps |

- From its tile the test app needs only the running helper. The starter asks it for 5 seconds. When nobody answers, it says that the
  helper isn't running; when the helper couldn't do it, that `log.txt` says why. Circle closes both messages.
- With the file `open`, the test app opens in the app of nexHEN's Homebrew Launcher (`FAKE00000`), which has to have been started once.
  With a game or the starter open or suspended the helper refuses, says so, and closes nothing.
- Sending the helper a second time, while one runs, only opens the test app. So before a new build is sent, end the old one with `stop`.
  Else the old one goes on, and the new one says so when their versions differ. Two builds from one commit with uncommitted changes
  have the same version (with "+").
- `log.txt` names both versions: "helper ..." at its start, and "version ..." of the starter with each request. The starter only changes
  with files in `ps5/starter`, `ps5/launcher/starter_mark.h`, `ps5/shared.hpp` or `core/install/local_socket.hpp`; a new helper or test app needs no new package.
- The helper has the ports 9471 and 9472, on 127.0.0.1 only. When one is taken, it says so and ends. That can be another program, or a
  helper that hangs or has another key, because `key.txt` was deleted or changed meanwhile. `stop` ends such a helper too, unless it
  hangs completely.
- After `stop`, the helper can stay longer in one case: while it still holds a process of the system from opening the test app. It says so
  on the screen and in the log, and ends once that process is free. Ending it before would kill the process.
- In this first version the helper can't install, start or uninstall anything yet: such steps fail with `code 0x52420001`.

## What is known

From reading the sources of nexHEN 1.50 (commit `c8c04e5`), PKG Manager (`914311f`), Payload Manager (`f4f014e`), ps5-payload-dev/websrv
(`7748df9`), ShadowMountPlus (`34206a5`) and dump_installer (`413b647`). Nothing in this part was tried yet.

### Starting the helper after a jailbreak

nexHEN starts programs by itself:

- The programs are in `/data/nexHEN/payloads/`, as `.elf` or `.self`. On the PS5 it doesn't take `.bin`.
- The list is `/data/nexHEN/payloads.ini`: one file name per line, without a path. `?autoload` behind the name turns it on; `;` and `#`
  begin a comment.

  ```ini
  rommbridge-helper.elf?autoload
  ```

- They start in the order of the lines, 1 s apart, about 5 s after nexHEN's own start, and only once per boot. So a helper that ends isn't
  started again before the next boot.
- The same without editing the file: Toolbox > Payloads > Load at Startup, and press the program. That also starts it at once. Pressing
  it again turns it off.
- nexHEN itself still has to be started after each boot.

Payload Manager has a list too (`/data/pldmgr/autoload.txt`), but asks other programs not to write there. Use only one list, or the helper
starts twice.

### A tile and an id of our own

A package made with ps5-pkgkit from a small native app installs, and has its own tile and id (see the results). So two older ideas aren't
needed: a tile that opens a page of the helper in the console's browser, and an app in `/system_ex`, a system partition.

How the starter becomes the test app (`ps5/launcher/hbldr.c`, `hbldr_take_over`):

1. The starter loads the system modules that the app needs. Later the system wouldn't find them: it looks for them in the sandbox, which
   the process has left by then.
2. It asks the helper with its process id and version, gets a random number, and waits in a loop with this number in its registers.
3. The helper asks the system for the title id of that process, stops it, asks again, and looks for the number and the loop. Only then does
   it change anything. Any other process goes on as it was.
4. It gives the process the same rights as in `FAKE00000`, loads the ELF into it and lets it go on there.

### Installing the starter over an older one

The package has the content id of the first test package and a higher version, `01.000.001`. nexHEN 1.50 doesn't ask for the old one to be
deleted: it hands every package to the system (`source/daemon/source/pkg_install.cpp`) and only watches what comes of it. Whether the
system replaces a whole app this way isn't known. "Conflicts with installed title" (`0x80990088` or `0x80990015`), or still the old tile
afterwards, means no: then delete the tile (Options > Delete) and install again.

## Results

| Step | What | Expected | Result |
| --- | --- | --- | --- |
| 5 | Send the helper, let it open the test app, close it with Circle, send the helper again | "Helper" both times, and its time goes on | Passed on firmware 14.00 with build `58cf334`: opened in under 3 s each time, the time went on from 35 s to 1 min 20 s. All buttons work. With the test app still open, the helper refused to open it again. `stop` ended the helper in 0.2 s |
| 6a | Start the helper without a PC after a restart and a jailbreak | a new `start` line in the log | |
| 7a | A package with an id of our own | it installs, starts from its tile and closes | Passed on firmware 14.00 through nexHEN's Package Installer: own tile, own id `PPSA97512`, clean end with Circle |
| 7b | The starter without the helper | its message after about 5 s; Circle closes it | Passed |
| 7c | The starter with the helper | the test app, with "Helper" and its time | First run: the helper puts the app in, and the app then crashes, twice in the same way. See "The crash in 7c" |
| 7d | Close it with Circle and open it again, three times | the same each time | |
| 8 | Decision | | |

## The crash in 7c

SDL's first use of data for each thread, `pthread_setspecific`, read address 0x70 inside libkernel. The same app works in `FAKE00000`. In the
crash's registers: the address in our app that the call returns to, handed to a function that had just come back with 0. That fits a search
for the module that the caller is in. The app's code is in none, because the helper puts it into memory without the system's loader.

The same is true in `FAKE00000`, so libkernel must search only in some processes. The known difference is the SDK version that the kernel log
names: 8.05/2.00 for our starter, 14.09/14.00 for `FAKE00000`. That this decides it is a guess.

So the app now calls `pthread_setspecific` in a way that returns through the starter's own code, which is in a module
(`ps5/test-app/starter_call.hpp`). The app also tries what it needs step by step before its picture, and writes each step into `log.txt`.
**Not yet tried on a console.** If "keys" is ok there, the explanation is right.

## Steps 7b to 7d

Close every game first and save. A mistake in taking over a process can freeze the console.

1. Copy the new test app to `/data/rommbridge-test/RomMBridgeTest/eboot.elf`. Delete the file `open`, if it is there.
2. End an older helper with `stop`. Record the kernel log (port 3232) from here on.
3. Only when the starter isn't installed yet, or `ps5/starter` has changed: copy `RomMBridgeStarter.pkg` to `/data/nexHEN/pkgs/` and install it: Toolbox > Package Installer. The tile's name is then
   "RomMBridge test".
4. 7b: open the tile. Close the message with Circle.
5. Send the helper. 7c: open the tile, look at both lines, press some buttons, close with Circle.
6. 7d. Then `stop`, and read `log.txt`.

The app's own lines in `log.txt` begin with `app:`. Each step has a line before it and one after it: versions, memory, locks, keys, files,
sockets, exceptions, threads. Then `SDL_Init...`, `the window is open`, `the picture is there`, `the helper answered`, `closed`. If a step
fails, the app writes that and closes by itself: one opening is enough, don't repeat it.

What `log.txt` says of each opening: `starter: version ... asks for the test app, process ...`, with the modules that couldn't be loaded, and
then `the test app is in the starter now` or the reason. When it says the first and the screen still goes dark or back to the home screen, the
kernel log has the reason of the SDK's start code, such as `Unable to load` or `Unable to resolve` with a name.
