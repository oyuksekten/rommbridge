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
The harness compiles with ASan and UBSan and uses disposable directories.
Each UI command starts a fresh SDL App with simulated controller actions
and a synthetic version result. It never contacts RomM.

A launcher starts `service PROFILE` in a dedicated directory owned by the
current user with mode 0700. PROFILE is a positive decimal user ID. The
client uses the same working directory. The service holds an exclusive
directory lock, recovers a stale socket after a crash and exits on SIGTERM.
It has no TCP listener, background registration or credential store.

Each local connection carries one packet of at most 160 bytes and one reply.
The client prefixes each command with its active decimal profile and a space.
The server compares that prefix with the launch profile before dispatching
`RB1 GET`, `RB1 PUT host[:port]`, `RB1 TEST` or `RB1 FORGET`. It never uses a
client-supplied path. Both endpoints verify the peer UID. Processes running
as that UID are trusted. Profile checks protect against accidental user
switches and do not isolate malicious processes running under one UID.

Saving requires Square after a successful version check. Loading a host
does not start a connection. Options probes a separate temporary file.
If a reply is lost after a write, reopen to read the actual saved value.

## Console boundary

This proves process separation on Linux. It does not give a PS5 application
permission to write, establish a supported service lifetime on the console,
or provide authenticated console IPC. Those need independent verification
before enabling a console backend. Pairing stays in the UI session. The
service has no download or installation commands.
