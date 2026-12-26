# PS5 install test

This test decides how RomMBridge can work on a jailbroken PS5: whether a helper without a picture can go on running, start by itself
after a jailbreak, and be reached from a tile of its own. Installing packages is tested later, with the same helper.

## The programs

`bash ps5/build.sh` makes both.

| Program | Goes to | What it does |
| --- | --- | --- |
| `out/ps5/rommbridge-helper.elf` | the ELF loader, port 9021 | goes on running, answers the test app, does the steps in `steps.json` |
| `out/ps5/RomMBridgeTest/eboot.elf` | `/data/rommbridge-test/RomMBridgeTest/eboot.elf` | shows whether the helper runs and the last button; Circle closes it |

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

- The test app opens in the app of nexHEN's Homebrew Launcher (`FAKE00000`), which has to have been started once. With a game open or
  suspended the helper refuses, says so, and closes nothing.
- Sending the helper a second time, while one runs, only opens the test app. So before a new build is sent, end the old one with `stop`.
  Else the old one goes on, and the new one says so when their versions differ. Two builds from one commit with uncommitted changes
  have the same version (with "+").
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

### A tile

A tile with an address (`deeplinkUri`) opens only that page, in the console's browser. It starts no program: without a running helper
there is no page. PKG Manager makes its tile like this:

1. It writes `/user/app/<id>/sce_sys/param.json` and `icon0.png`. The first has `titleId`, `applicationCategoryType` 65536 (Media),
   `deeplinkUri` with an address on 127.0.0.1, and the name.
2. A small program calls `sceAppInstUtilInitialize()`, then `sceAppInstUtilAppInstallTitleDir(id, "/user/app/", NULL)`, which it finds in
   `libSceAppInstUtil.sprx` as `Wudg3Xe3heE`. When that isn't there: `sceAppInstUtilAppInstallAll(NULL)`. Then `sceAppInstUtilTerminate()`.

The code `0x80990002` means that the id is registered already. ShadowMountPlus doesn't use this call from firmware 12.00 on, so it may be
missing or refused there: log its code. To remove a tile: its options on the home screen, or `sceAppInstUtilAppUnInstall(id)`.

### An id of our own

- Native homebrew with its own id works up to firmware 12.70 at least. The projects that do it with loose files (websrv,
  ShadowMountPlus, dump_installer) all put them in `/system_ex/app/<id>`, which is on a system partition that they make writable first.
- None tries an `eboot.bin` in `/user/app/<id>`, and none says that it fails. It probably does.
- Without an id of our own: a tile whose page is served by the helper, which then opens the app in `FAKE00000`. This writes nothing to a
  system partition.

## Results

| Step | What | Expected | Result |
| --- | --- | --- | --- |
| 5 | Send the helper, let it open the test app, close it with Circle, send the helper again | "Helper" both times, and its time goes on | Passed on firmware 14.00 with build `58cf334`: opened in under 3 s each time, the time went on from 35 s to 1 min 20 s. All buttons work. With the test app still open, the helper refused to open it again. `stop` ended the helper in 0.2 s |
| 6a | Start the helper without a PC after a restart and a jailbreak | a new `start` line in the log | |
| 6b | A tile whose page asks the helper to open the test app | the test app opens | |
| 7 | An app of our own id from `/user/app` | it starts, or the code | |
| 8 | Decision | | |
