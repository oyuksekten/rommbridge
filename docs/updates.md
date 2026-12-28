# Updates of the app

The PSP's app can replace itself with a newer version: Settings > "App updates". The PS3's app can't yet, but what checks a feed and a file
(`shared/updates/`) knows its packages too.

Only a build that was given an address and a public key has this. Every other build has no row for it and never asks a server.

## The build's setting

`RB_UPDATE_CONFIG` names a file **outside this repository**:

```
# made-up values
RB_UPDATE_URL=https://updates.example.invalid/rommbridge
RB_UPDATE_CHANNEL=stable
RB_UPDATE_KEY=<the whole .pub file of minisign in base64, on one line>
```

```
RB_UPDATE_CONFIG=/path/to/that/file bash psp/build.sh app
```

`base64 -w0 rommbridge.pub` gives the last line. The channel is `stable` or `beta`. `tools/update_config.sh` checks the file, never runs it, and refuses
the tests' keys. All of it is public. The secret key is never needed for a build, and never goes near this repository.

The server's certificate must be one that `ps3/assets/roots.pem` covers, because the app checks it with that file.

## What is on the server

```
<url>/stable/psp.json                                the feed, not kept by caches for long
<url>/stable/0.2.0/RomMBridge-0.2.0-psp.pbp          the new EBOOT.PBP, never changed again
```

No redirects: the app refuses them. The feed is `{"signed": "<JSON as text>", "signature": "<base64>"}`, and the text in `signed` has `product` (rommbridge),
`channel`, `target` (psp), `layout` (psp-eboot-1), `version`, `url`, `size`, `notes` and `signature`. Both signatures are whole `.minisig` files of
minisign in base64: the outer one of that text, the inner one of the EBOOT.PBP. The trusted comment of each ends with a tab and `version:0.2.0`. A PS3's
feed has `titleId` and `packageVersion` in place of `layout`.

A version is `0.2.0` or `0.2.0-beta.1`, and `0.2.0` comes after its betas. The channel stable takes no beta. The app's own version is `appVersion` in
`core/include/rb/romm.hpp`; `0.1` there counts as `0.1.0`.

## Making a release

1. Set `appVersion`, and `APP_VER` in `ps3/sfo.xml` with it. Commit, and run all tests.
2. Build with `RB_UPDATE_CONFIG`. Try `out/ROMMBRIDGE` on a PSP: also Settings > "App updates", because only an app that can update itself gets the next one.
3. Sign the program, on the computer that has the secret key (minisign 0.10 or newer; `-H` for an older one):

   ```
   minisign -S -s rommbridge.key -m EBOOT.PBP -t "$(printf 'timestamp:%s\tversion:0.2.0' "$(date +%s)")"
   ```
4. Write `notes.txt`: what is new, in one or two short sentences. The question shows about 260 letters.
5. ```
   python tools/update_feed.py body --config /path/to/that/file --version 0.2.0 --notes notes.txt --package EBOOT.PBP --out release
   minisign -S -s rommbridge.key -m release/body.json -t "$(printf 'timestamp:%s\tversion:0.2.0' "$(date +%s)")"
   python tools/update_feed.py feed --out release
   ```
   The program says in itself which version it is and what it was built with (`psp/source/update_mark.hpp`). `body` refuses it when it was built without the
   setting, or with another address, channel or key: it could never update itself again. It also refuses another version than the one in the program, because
   the app would then offer the same update for ever, and a signature that was made with another key.
6. Upload `release/0.2.0/` first and `release/psp.json` last. `body.json` isn't needed there.

The key is made once with `minisign -G -s rommbridge.key -p rommbridge.pub`. Whoever has the secret file and its password can put any program on every PSP
that has the app, so it belongs offline, with a backup. When it is lost, no PSP takes updates any more and each has to get a new version by hand.

Only `EBOOT.PBP` comes with an update. A release that needs other fonts, another `assets/roots.pem` or other files has to be copied by hand once: give it
another `layout`, and older apps refuse it.

## How it is installed

The files are in `core/source/update_files.hpp`, the order of things in `core/source/updater.hpp`.

1. The feed is asked for again and has to be the one that the player saw.
2. The file comes to `EBOOT.PBP.update-part` and is hashed on its way. Its size and signature have to be right, the stick has to give back the same bytes, and it
   has to be a homebrew program. Then it is called `EBOOT.PBP.update-new`.
3. The old program is copied to `PSP/GAME/ROMMBRIDGE-SPARE`, and compared. `data/old-version.txt` is written before, and says that this folder is an update's.
   A folder with that name but without this note is the player's: nothing changes it, and the update asks to rename or move it.
4. `EBOOT.PBP` becomes `EBOOT.PBP.before-update`, `EBOOT.PBP.update-new` gets its name, and the old one is deleted. This can't be stopped by the player, the battery check or a sleep that is asked for.
5. The app asks to start again. When the new version has run for 20 seconds, it deletes `ROMMBRIDGE-SPARE` and the note.

From step 1 on nobody looks through the memory stick, and an update that finds such a look under way waits for its end. Play ends an update up to step 3. During step 4,
and while it is unfinished or repaired, no game starts.

A PSP can't replace a file in one step. So when the power goes between the two halves of step 4, the PSP's menu starts the program in `ROMMBRIDGE-SPARE`. That one
uses the data in `ROMMBRIDGE`, puts a program back there and asks to start again. It is also the way back when a new version doesn't start. Until step 5 the
menu shows RomMBridge twice.

Nothing in `data/` changes but that note. An update needs room for the old and the new program and 4 MB more, and it doesn't begin while a game is downloaded or deleted, below
15% battery without the charger, or while USB is on. USB is asked for again before every change on the stick, also for steps 4 and 5 and for the repair: a PC and
the PSP that both write can damage the whole stick. The rest then waits until USB is off. When the PSP doesn't say whether USB is on, there is no update, and
`data/app.log` has the three answers.

A check may take 30 seconds in all, and the one at the start 10. "Stop" ends it, and leaving the page.
