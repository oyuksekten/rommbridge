# TV settings service on Linux

The SDL library screen can use a separate process for the HTTPS host. The
normal console build still uses its existing per-user title storage. Only the
PC harness enables both `RB_SDL_PC` and `RB_TV_SERVICE`.

## Why separate the processes

In RommPS v1.5.1 the [app](https://github.com/s0liton/RommPS/blob/v1.5.1/platform/ps5/app/rommps/examples/rommps/kit/rommps_app.cpp#L1763)
sends configuration to the [service](https://github.com/s0liton/RommPS/blob/v1.5.1/src/web.c#L1168),
which owns [configuration storage](https://github.com/s0liton/RommPS/blob/v1.5.1/src/config.c#L394).
That division lets the interface exit independently. RomMBridge's existing
status helper has no settings or queue API. This experiment implements the
storage boundary separately, using the same address validation and verified
write as the standalone build.

## Running the experiment

Use the offline Linux host test image and mounts used by
`tests/ps_sdl_library.sh`. Run `tests/ps_sdl_frames.sh` first to prepare the
SDL library and fonts under `/out`. Then run `bash /work/tests/tv_service.sh`.
The harness compiles with ASan and UBSan and uses temporary directories.
Each UI command starts a fresh SDL App with simulated controller actions
and a synthetic version result. Transfers use the local fake RomM server.

A launcher starts `service PROFILE` in a dedicated directory owned by the
current user with mode 0700. PROFILE is a positive decimal user ID. The
client uses the same working directory. The service holds an exclusive
directory lock, recovers a stale socket after a crash and exits on SIGTERM.
It has no TCP listener, background registration or credential store.

Each local connection carries one packet of at most 4096 bytes and one reply.
The client prefixes each command with its active decimal profile and a space.
The server compares that prefix with the launch profile before dispatching
`RB1 GET`, `RB1 PUT host[:port]`, `RB1 TEST` or `RB1 FORGET`. It never uses a
client-supplied path. Both endpoints verify the peer UID. Processes running
as that UID are trusted. Profile checks protect against accidental user
switches and do not isolate malicious processes running under one UID.

Saving requires Square after a successful version check. Loading a host
does not start a connection. Options probes a separate temporary file.
If a reply is lost after a write, reopen to read the actual saved value.

## Favorites and saved selections

Triangle on a game adds it to local favorites. Open Favorites on Home to
look up the IDs in RomM, eight at a time, with the existing read-only
permissions. Removing a favorite leaves the RomM account unchanged.
Unavailable games remain removable. Without service storage the Home row
says "This session" and favorites disappear at disconnect.

On the Linux test backend, save an address before pairing to enable local
lists. From Selected packages, press Cross to check the files, then Triangle
to save the queue. Restoring the queue always resets availability. Use Cross
to check it again. To remove the stored queue, remove all selections and
press Triangle on the empty list. Saving never starts a transfer.

The PC service links SQLite and libcrypto. Each profile has a separate
database. The server key is a SHA-256 digest of the exact saved host and
port. This avoids duplicating the plaintext address and does not hide a
guessable name. Forgetting the address leaves the lists dormant until that
address is saved again. The scope is the local profile and server, so two
RomM accounts on the same profile and server share these IDs. Neither
credentials nor game titles and filenames are saved.

The profile prefix is followed by `RB2 GET host` or `RB2 SET host data`.
Data starts with a revision, a count and up to 64 favorite game IDs, then
a count and up to 64 package records (generation, game ID, file ID and byte
size). Updates use a single conditional transaction. A stale revision fails
without replacing another UI's changes. Restart the UI to reload if a
response is lost. An idle sender has 300 ms to supply its packet. A caller
waits up to two seconds for a disk commit.

## Background transfer test

The Linux worker consumes a snapshot of the saved queue. The normal build
has no source provider and rejects transfer requests. Only the offline test
build defines `RB_TV_TEST_SOURCE`. Its provider is restricted to two generated
files at the loopback HTTPS fixture. No device credential crosses the local
socket. There is no installation step.

From Selected packages, L3 opens Transfers. Cross prepares the saved queue
and a second Cross starts it. Cross then toggles pause and resume. Square
cancels the batch. Circle returns to the selection without stopping the
worker. The display polls for file count, byte count and progress once a
second and estimates speed and remaining time from successive samples.

After the profile prefix, requests use `RB3 host` followed by `PREPARE revision`,
`STATUS`, `PAUSE`, `RESUME` or `CANCEL`. While a batch is active the service
rejects changes to the saved lists or address. It checks each source size,
pins the HTTP version tag and retrieves ranges of up to 1 MiB. A pause takes
effect at a range boundary. A complete, synced file is linked into its own
private batch directory as a numeric .bin without replacing existing files.
On cancellation the partial file is removed. Earlier completed files stay.

Tests start and close independent UI processes and check every generated
byte. The queue survives a service restart. In-flight byte offsets do not.
An abrupt service kill can leave an unpublished .part file. There is no
automatic retry, cleanup of prior batches or live-server transfer provider.

## Console boundary

This proves process separation on Linux. It does not give a PS5 application
permission to write, establish a supported service lifetime on the console,
or provide authenticated console IPC. Those need independent verification
before enabling a console backend. Pairing stays in the UI session. The
console build does not include the Linux worker.
