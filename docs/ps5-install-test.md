# PS5 install test

## Standalone preview

**Verified offline on PS5 — SDL 01.000.013, commit `c579a0f`.** The installed payload matched
the PC build. Two console captures showed the Home tiles for PS4 and PS5 and the Settings
screen with a D-pad input recorded. The tester confirmed the PS button opened Control Center
and the app closed normally. This run establishes a working offline baseline. It did not
verify the in-app close confirmation, server access, pairing or a separate PS4 executable.

The previous SDL build returned to Home before drawing. Reserving the display buffers and
adding startup diagnostics restored launch on this run. No allocation failure was directly
observed in the previous build. Preserve this SDL baseline for the next HTTPS-only comparison.

### Earlier direct-renderer test

Version `01.000.007` reached the PS4 and PS5
tiles and the controller worked. The PS button did not open the system UI inside the app. The test
ended with CE-108262-9 on Circle exit. The PS button worked again on the console Home screen.
The only new capture found was the system error. [PlayStation Support](https://www.playstation.com/en-ca/support/error-codes/ps5/ce-108262-9/)
lists system software or application data read errors. The code does not identify which operation failed.

The direct-renderer preview now uses Circle for navigation only. The build checks that the app has no
`sceSystemServiceLoadExec` import. The startup notification was removed while preserving renderer
errors. The navigation change cannot establish why system controls were unavailable. Keep the
diagnostics on the PC until there is a reliable way to leave the foreground app even if the PS button
does not respond. The PC tests cannot exercise that system behaviour.

Build with `bash ps5/build.sh standalone` from Git Bash. The output is `out/ps5/RomMBridgeStandalone.pkg`.
The default build and `all` still make the three earlier test programs below. The two packages share the test title ID
`PPSA97512` and content ID. The preview uses version `01.000.010` and the name **RomMBridge preview**.
Installing it targets the existing test tile.

### Launch investigation

The PS5 accepted `01.000.005` over the starter and showed the new name and version. On launch it
reported “The data is corrupted” without a code. No preview screen was confirmed. The staged package
matched the PC build. The installed app payload also matched the first 7,340,032 bytes of that package.
Compare the payload separately because the transfer package contains additional data.

The pinned SDK linked json-c's `arc4random` to `libScePosixForWebKit`. The boilerplate's
`docs/CURL.md` warns that native apps cannot rely on this module. Version `01.000.006` uses json-c's
portable hash seed path instead and rejects the WebKit dependency at build time. The device identifier
still uses `sceRandomGetRandomNumber`. The same launch message appeared on `01.000.006`. All 7,340,032 installed
bytes matched that build too. Removing the WebKit import was insufficient to restore launch.
The earlier helper crash in `f4609ab` involved a separate startup path.

### PC diagnostic builds

| Build command | Output under `out/ps5/` | Purpose |
| --- | --- | --- |
| `bash ps5/build.sh offline` | `RomMBridgeOffline.pkg` (01.000.008) | Shared screens with both requests stubbed out |
| `bash ps5/build.sh check` | `RomMBridgeCheck.pkg` (01.000.009) | Adds the HTTPS version check and JSON parser, without pairing |

The original offline diagnostic (01.000.007) was prepared from `759ac76` with the network calls
disabled. That launch established that the shared screens can run on hardware. The linked libraries
and executable size differ from the connected build, so the specific cause of the earlier launch
failures is still open. The offline build checks for dependencies outside the six libraries used
by that diagnostic. The HTTPS test checks for the HTTP, TLS and network libraries and rejects the
pairing library dependency. Neither diagnostic includes the real pairing client.

### SDL comparison with SaveBridge test D

The SaveBridge hardware notes record three successful runs of test D, build `b912252`.
Those checks included screen output, ordinary controller input and HTTPS. They did not test
opening the system menu with the PS button. Test D used the same exit API as the failed
RomMBridge session. That observation does not establish the cause of CE-108262-9.

The installed 01.000.012 payload matched the PC build. It returned to the console Home screen
before the tiles appeared, with no error message. The PS button was never tested in that build.
SDL's PS5 backend allocates a 1920 by 1080 display surface during initialization. SaveBridge
test D provided a separate heap. Running out of memory on startup is a hypothesis.

Version 01.000.013 reserves four reusable slots for large SDL allocations, each sized for a
1080p surface plus 64 KiB of padding. Smaller allocations stay on the normal heap. If startup
fails, the app requests a notification identifying the stage before it returns to Home.

`bash ps5/build.sh sdl` produces `out/ps5/RomMBridgeSDL.pkg` (01.000.013) for the RomMBridge
test tile. This separate comparison uses SDL2 for video, current controller state and events.
It keeps the existing shared screens. It uses the same pinned SDL2 archive as test D, resolves
`strcasestr` from the SDK C library, and leaves USB keyboard support unavailable. The build
limits dependencies to the subset of D's libraries needed without networking. The server row
is disabled. L3 switches views. Circle on the focused Home menu item asks to close. Square
confirms, Circle cancels, and the prompt expires after eight seconds. Losing window focus or
disconnecting the active controller cancels the prompt. A close request that returns without
ending the app allows input to resume. The hardware caveats above still apply.

For PC checks, mount this repository read-only at `/work` and a dedicated output folder at
`/out` in `rb-ps5-starter:1`. Run `bash /work/tests/ps_sdl_frames.sh` with the pinned SDL
source already in `build/ps5-libs-src/SDL`. The first run builds the Linux SDL library.
The test uses a software renderer with synthetic input and exports three 1080p frames. It
does not call the PS5 system exit function.

### SDL HTTPS check

**PS5 result for 01.000.014 (commit `0a8683a`)** — The Settings capture shows a successful
HTTPS version check against RomM 5.5.2 after controller entry of the host. This confirms the
successful request path only. Invalid certificates, redirects, pairing and library access were
not exercised on the console.

**PS5 result for 01.000.015 (commit `3b6f9d9`)** — Captures show the native server
and game search dialogs and a successful RomM 5.5.2 check. An HTTPS prefix caused
a duplicate scheme in the fallback editor. Search submission and cancellation remain unverified.

**PS5 result for 01.000.016 (commit `ec1275b`)** — The tester entered a full HTTPS
address with a trailing slash using the system keyboard. Settings showed the normalized
host and a successful RomM 5.5.2 version check. The installed app matched the local build.
This verifies server entry and version checking only. The library still shows sample data.

Build with `bash ps5/build.sh sdl-check`. The output is `out/ps5/RomMBridgeSDLCheck.pkg`
(01.000.016, **RomMBridge SDL HTTPS**). The offline target remains separate. The new build
uses the same display buffers, renderer and controls. Its additional runtime dependencies
are Net, SSL and HTTP2. It includes the version parser and excludes account pairing.

Open Settings and select RomM server with Cross. Enter a host and optional port, with or without an HTTPS prefix and root slash.
The PS5 keyboard's Go action requests the version once on a background thread.
Triangle on Home or in the library searches sample titles. Cancel preserves the current
host or search. Text is limited to printable ASCII, 96 characters for hosts and 24 for search.
Hold L1 while opening either field for the controller editor, then use Options to submit.
That editor also appears if the dialog fails to open. No address is saved to disk.
Check native prefill, cancellation, PS menu access and normal close on hardware.
The sample library stays in place even on success. Close through the PS5 menu.

The SDL frame test runs both builds. A simulated heartbeat checks that the screen remains
responsive, retries work and pairing stays unavailable. The separate heartbeat tests use a
local HTTPS fixture and substitute the PS5 HTTP functions. Native certificate rejection still needs hardware
verification.

### Single-file transfers on the PC

The native SDL build through .030 requests metadata and covers only. In the host
tests, `rb::tv::open_source` connects the shared HTTPS client to `StreamSource`.
It uses the individual file route from RomM 5.5.2. Give it a fresh file record,
a normalized HTTPS origin, a bearer and an HTTP factory safe to call concurrently.
The first one-byte request must return a range of the expected total size and
a strong ETag. No tag means the source stays closed. Each reader uses its own
HTTP client and checks the version again. A matching tag is not a content hash.

Run `bash tests/run.sh tv_source` in the host test image. The local fixture
models a 12 GiB file. The tests read small ranges across 4 GiB and near the end,
check changed size and cancellation, and exercise loopback delivery without a
token on the consumer side. No console installer runs in these tests.

For comparison, [RommPS v1.5.1](https://github.com/s0liton/RommPS/tree/v1.5.1)
uses the individual file route in [its library client](https://github.com/s0liton/RommPS/blob/v1.5.1/src/library.c).
Its [HTTP implementation](https://github.com/s0liton/RommPS/blob/v1.5.1/src/http.c)
also distinguishes an incomplete transfer from the final file. This is a design
reference only. No third-party implementation is included here.

### SDL read-only library

**PS5 result for 01.000.017 (commit `7534ecb`)** — The corrected address passed
the HTTPS check at 23:37:40 local time. System captures at 23:37:44 and 23:37:46
show the RomMBridge Library app error after Triangle. The console's error history
records CE-108255-1 for PPSA97512 with an empty logReport. All 8,650,752 installed
bytes match. The tester saw no QR code before the crash. Whether the pairing request
reached RomM is unknown.
The helper log predates this run. Avoid repeating the same test on this build.

**PS5 result for 01.000.018 (commit `d4f5585`)** — The first prompt appeared at
23:54:14. Pressing Cross on step 1 caused CE-108255-1 before step 2 appeared.
The system capture at 23:54:24 and the error history confirm the crash. The pairing
request was still queued locally. The crash location inside this step is unknown.

**PS5 result for 01.000.020 (commit `624a39a`)** — The console passed all three
pairing steps, received approval and displayed PS4 and PS5 shelves from the server.
The PS5 list and file details opened. Two records with no available package each
showed a single file marked missing. One filename also appeared on an available
record with a different game title. Equal filenames alone cannot identify a file.

Build `bash ps5/build.sh sdl-library` for `out/ps5/RomMBridgeSDLLibrary.pkg`
(01.000.034, **RomMBridge Library**). This diagnostic uses the same test tile.
On .031 Square reported a missing folder. The .032 attempt to use
`/data/RomMBridge` returned access denied. The .033 library build follows the
[pinned template's application storage notes](https://github.com/BlackBearRevived/ps5-native-app-boilerplate/blob/1b8dc0181f8cbfefdea43985cdc84967f5500ee1/docs/PLATFORM_NOTES.md).
It sets `downloadDataSize` to 256 and expects the system to mount `/download0`.
The installed .033 retained the reservation. The app could see the mount but
reported access denied while checking or creating the profile directory.
In .034 each profile gets a separate settings file directly under the mount.
Before entering an address, press Options on Connect to RomM. The app writes
a dummy value to a separate test file, syncs, renames, reads and removes it.
Record the operation and error number on failure. If it passes, try saving
with Square after the version check. This is title-local storage. Removing the app
or clearing its data may erase settings. No game saves are involved.
If the installer requests deletion, stop. If the mount is missing, record
the connection screen message. Pairing still works without storage.
After a successful save close through the system menu and reopen to check
that the host appears without a network request. No pairing is needed.

On .030 the reopened connection screen showed no remembered host. In .031
press Square after a successful version check. The app verifies the saved file
by reopening it and reading back the host. Note the storage message before
closing. If saving fails, pairing is still available. Do not share the address.
In .030 the worker fills a preallocated response and the UI resets from static
storage. A compiler check of the SDL, browser, preview and session objects found
the largest individual stack reservation went from 9,304 to 5,336 bytes.
This is a per-function measurement and does not establish total stack usage.

In .029 Cross on Selected packages requests the current game metadata for each
selected file. It compares console, game ID, file ID, availability, .pkg extension
and size, bypassing the display cache. Circle stops after the current request.
Cross checks again. This does not fetch package contents or establish integrity.

In .028 the left stick navigates alongside the D-pad. A held direction or page
button repeats after 400 ms and then every 90 ms. Action buttons do not repeat.

In .027 L3 at Home opens Library settings. The connected client keeps up to 64
recent pages of lists and file details in memory. A repeat visit shows a recent
copy during refresh and labels it if RomM becomes unreachable. Choose a shelf
to load its game list in the current sort (up to 512 games). Circle stops after
the current page. Clearing the recent pages asks first. A successful Home refresh
or disconnect also drops them. This cache is separate from the 16 cover slots.

In .026 Square after the version check saves only the host and optional port to
the active user's SDL preference directory. Square again forgets it. Check that
after reopening the app the host is prefilled and the user must still press Cross
and confirm to connect. If the directory is unavailable, check that the app says
so and pairing still works. No tokens or device codes go to disk.

In .023 L3 or touchpad switches between list and grid. R3 opens the six PS3 sort
orders. L2 and R2 jump through the server's name index where available. L1 and R1
page. Directional movement continues onto adjacent pages. Sort and view survive
returning to Home until disconnect. In .024 the grid fetches small PNG covers from the connected server. A missing,
oversized or unreadable cover keeps the placeholder. The in-memory cache holds
16 results and clears on refresh or disconnect.
In .025 Square in the library selects available packages for a game. Open the game
to select individual packages. Options shows the total and up to 64 choices across
consoles. Square removes the highlighted choice. This list lasts until disconnect.
It does not start downloads. For more than eight packages choose files individually.
Square on **Your consoles** refreshes the shelf counts without pairing again.
Long titles and filenames wrap in the list and the selected name appears in the sidebar.
The native client distinguishes missing games, missing or empty packages, no listed
files and lists without a .pkg. Sizes count available .pkg files only. These labels
describe RomM metadata, without checking file contents or modifying server records.
It includes .019's device ID change. The PS5 keyboard uses the system's default input
type. Suggestions need hardware verification. The app takes a copy of submitted text
before closing the dialog and trims outer spaces from addresses. If validation fails,
Cross reopens the PS5 keyboard with the draft and Circle cancels. Hold L1 on initial
entry for the controller editor. That editor also handles failure to open the first dialog.
The app accepts printable ASCII only.
The HTTPS-only package remains available. The PS5 compiler's stack reservation in
Browser::start dropped from 25,368 to 304 bytes by copying a static empty browser.
This does not establish why .017 crashed.

On .021 the console displayed the authenticated shelves and library.
The connected build now starts on the server address. After the version check,
Triangle prepares a temporary device ID, requests the QR and begins polling.
The worker requires a complete 16-byte read from `/dev/urandom`. On failure
it sends no request. Circle cancels. Hidden codes still expire. The QR includes
the code so phone users only approve or deny. Manual entry uses the displayed code.

For a subsequent QR check, cancel at the QR screen without approving. For a later
full test, follow **Pair and browse** below. Use a test account and
keep the approval screen private. The PS5 keyboard's Search action submits a library
query. Hold L1 while opening search for the controller editor. Disconnect from the
connected Home screen with Circle then Square before closing the app.

For the offline simulation run `bash /work/tests/ps_sdl_frames.sh` in `rb-ps5-starter:1`,
then `bash /work/tests/ps_sdl_library.sh` in `sb-hosttest:local`, both with networking
disabled, the repository mounted read-only at /work and the same private /out directory.
The latter drives SDL through pairing, shelves, search, file details and token revocation
using the loopback server. No approval on a real server is needed for the tests.

### Isolated controller test

`bash ps5/build.sh controller` builds `out/ps5/RomMBridgeController.pkg` (01.000.011). This is a
separate, offline diagnostic. It uses the same tile ID as the preview. It has no library,
account, network client, file logging or background worker. Verification has been limited to
the PC. A system hang or an error while leaving the app remains possible.

The test draws for 12 seconds before initializing the controller. The first screen can distinguish
a problem that is already present before input from one that begins after opening the controller.
Cross releases the app's controller handle for another 12 seconds. The focus counter reflects
the system flag in the received input records. A missing signal alone cannot establish whether
the PS button was physically pressed or the control center appeared.

Only this diagnostic has a close confirmation. Square shows it for eight seconds. Options confirms
and Circle cancels. A read error, disconnect or focus change also cancels. The test releases the
controller before making a single system exit request. If release fails, the test stays open.
If the exit request returns an error, polling resumes after one second. If it returns successfully
but the app still renders five seconds later, polling resumes then. These timers require the frame
callback to keep running. They cannot recover a blocked system call or an unresponsive system UI.
This uses the same application exit API as the earlier starter. It has not been proven to resolve
CE-108262-9.

Both the preview and the diagnostic follow the controller sequence in the pinned boilerplate's
`docs/RECIPES.md`. The shared reader accepts the newest timestamped state in a batch of up to 64
records. It drops stale events and resets held buttons across a focus or connection change. This
favours the latest state when a press and its release arrive in the same frame.

To reproduce the PC test, mount the repository as `/work:ro` and an empty output folder as `/out`
in `rb-ps5-starter:1`. Run `bash /work/tests/ps_controller_frames.sh`. The test links the real
diagnostic entry point against a simulated clock, controller, display and exit service. It checks
out-of-order samples, loss and return of focus within one frame, cancellation, failed release,
failed exit, and recovery without repeated exit requests. Six PNGs show the simulated screens.
`tests/ps_session_frames.sh` also checks that holding Circle when returning to the Home tiles
does not change the picture.

### Preview behaviour

The package starts its own screen and controller loop in `ps5/standalone/main.cpp`. The shared code in
`shared/ui/ps/preview*` uses sample games and keeps choices in memory. The PS4 mode has PS4 samples only.
There is no PS4 executable yet. The preview opens without a helper, network access or account.
Settings offers an optional version check and read-only RomM session. The sample queue stays separate.
The preview does not read installed games, download games or perform installations.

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

### Pair and browse

After a successful version check, leave **RomM server** focused and press Triangle. The app requests
`platforms.read` and `roms.read`. It uses a fresh random device identifier per launch. Approve the short
code on the intended RomM server, or press Circle to cancel. Check the server address before approval.
The QR link uses the entered HTTPS host and RomM's device approval page. The worker keeps the device code
and token separate from the screen. It follows the server's polling interval, backoff and expiry.

- Choose a shelf with Cross. PS5 mode can show PS4 and PS5 games. PS4 mode in the PC test only shows PS4.
- Triangle searches the current shelf, or all supported shelves from Home. Use Options to submit the search.
  R3 reverses the sort order. L1 and R1 move between pages of eight games or files.
- Open a game with Cross. The total counts available single-file packages. The list also shows missing files
  and other file types. The preview never requests their contents. Circle goes back and keeps your place.
- Circle on the connected Home screen opens the disconnect question. Square confirms, Circle cancels.
  Disconnect clears local access and asks RomM to revoke the session token. Cancelling during an approval
  request also tries to revoke a token returned by that request.
- If the app closes unexpectedly, the connection is lost during sign-out or revocation fails, check the
  device in RomM and revoke any remaining token there. Pair again on the next launch. A new launch may
  add a separate device to RomM. The app does not persist an account or install identifier.

The standalone client in `ps5/standalone/session.cpp` uses a single network worker and bounded messages.
Pairing replies are limited to 16 KiB and library replies to 2 MiB. The shared browser and controller code
is in `shared/ui/ps/browser.*`. The standalone client and PC reference client both use `tv_paint.hpp`.
The current font substitutes a question mark for characters outside printable ASCII.

### PC checks

- Run `bash tests/ps_session_frames.sh` in Git Bash with both local Docker images below. It runs the
  standalone controller and session tests, then writes ten PNGs under `out/ps5/native-library/`.
  It also links the actual standalone entry point and its worker thread on the PC. Simulated pad events
  drive a second pass through the PS5 screens and compare ten frames pixel for pixel, including the
  return to Settings. The fixture substitutes the pad, clock, drawing, HTTP and random-number APIs. Only a temporary loopback server
  receives HTTPS requests. The approval is simulated, and the QR code is only for that fixture.
- `bash tests/run.sh ps_session` in the host test image covers both console modes, retries, expiry during
  a request, cancellation during approval, extra permissions, malformed replies and revocation failures.

- `bash tests/run.sh ps_preview` in the host test image checks navigation, held buttons, duplicate entries, removal
  and the method saved with each choice. It also checks entering, editing and cancelling a server address.
- `bash tests/run.sh ps_heartbeat` runs the standalone request code with PC substitutes for the console API.
  It uses curl for a loopback HTTPS request and checks errors and handle cleanup with simulated SDK failures.
- In `rb-ps5-starter:1`, mount this repo at `/work:ro` and an empty output folder at `/out`, then run
  `bash /work/tests/ps_preview_frames.sh`. It draws 20 PNGs with the same layout, glyphs and colour conversion as
  the package. The clock, button names and server results are examples. This checks drawing bounds on a PC.

### Remaining checks for the connected preview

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
7. Once HTTPS behaviour is confirmed, use a test account to check pairing, cancellation, browsing and
   disconnect. Check that RomM revoked the token. Do not share a live QR screenshot or pairing code.
8. From Home, press Circle twice and check that the selected tile stays focused. Check a return from
   the system menu with Circle held. Verify the queue and Installed are empty after a normal relaunch.

These checks cannot establish the cause of the earlier crash or verify the workaround in `f4609ab`.
Background work and actual downloads remain separate from this preview.

## Read-only TV library on the PC

This is a reference test of the PS4 and PS5 screens using the existing RomM client with curl, json-c
and C++ exceptions. The standalone test above uses the native request code with PC substitutes for SDK calls.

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
