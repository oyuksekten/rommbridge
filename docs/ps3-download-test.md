# PS3 download test

This test decides whether the PS3 app is worth building as planned. It checks four things on a real console: a file over 4 GB over
HTTP, going on after the app was closed, HTTPS with certificate checks, and drawing a page of covers.

The test app and RomMBridge share the id `RMBR00001`. The test app writes only in `/dev_hdd0/game/RMBR00001/USRDIR/data`.

## Pass rules

| Run | Passes when |
| --- | --- |
| A | after the cable was out for 60 s, the log says by itself `going on from` a number above 4294967296, then `PASS`, and the speed "while receiving" is 3 MB/s or more |
| B | after the app was reopened, the log says `going on from` a number above 4294967296, and then `PASS` |
| C | the log says `PASS` over an `https` address |
| D2 | the log says `PASS` (12 small covers decoded and drawn in under 2 s) |

4294967296 bytes (4 GiB) is the largest size that old 32-bit code can handle, so going on from below it proves little. For A and B
the app itself writes `FAIL` instead of `PASS` when that number was never passed. In runs D and D2 the lowest free memory is only
recorded: a picture that doesn't fit in memory fails the run by itself.

Run D was the cover rule at first, with pictures of 1000 x 1500, and failed on 2026-12-23. The app asks RomM for small covers, which
are about 266 x 399 at most, and refuses covers over 1 MB. So D2 was added with that size and the same limit, and it decides. D stays
as a record of what large pictures cost.

If any run fails, stop and discuss it before building the app's screens. The name lookup and idle tests only record what happens.

1 MB is 1,000,000 bytes. "While receiving" leaves out only the time from a failed connection to the next received
byte. The app needs up to 30 s to notice a pulled cable, and those seconds count.

## On the PC, before the session

`<pc-address>` is the PC's address on the home network (`ipconfig`, "IPv4 Address"). `<test-folder>` needs 7 GB free. Keep it outside
the repository.

1. Build the package: `bash ps3/build.sh probe`. It writes `out/RomMBridgeProbe.pkg`.
2. For run C, choose a game file of about 500 MB on the RomM server. Copy its download address from RomM. It looks like
   `https://<romm-name>/api/roms/<id>/content/<file>?file_ids=<file-id>`. Use the server's name, not its IP address: the PS3 can't
   check a certificate for an IP address.
3. Make a token for a RomM test account that can read games. Put only the token in a text file, `<token-file>`.
4. Make the test files, with run C:

   ```
   python tools/range_server.py make <test-folder> --address <pc-address>:8000 --romm-url "<file-address>" --token-file <token-file>
   ```

   Without the last two options there is no run C. The command writes a 5.5 GB random file, two sets of 12 pictures and `probe.json`. It reads the
   RomM file once to learn its size and SHA-1. Running it again keeps the 5.5 GB file. The RomM address must start with `https://`.
5. Start the server and leave it running: `python tools/range_server.py serve <test-folder>`. If Windows asks, allow Python on
   private networks. It serves only `<test-folder>/files`, so `probe.json` with the token is not reachable.
6. Check it from a phone or another PC: `http://<pc-address>:8000/cover-01.png` shows a picture.

## On the PS3, once

1. Turn HEN on. Check that the date and time are right: HTTPS needs them. Use a network cable.
2. Check for 7 GB of free space. Each run needs 5.6 GB, so delete the test files after each one.
3. Copy `RomMBridgeProbe.pkg` to a USB stick and install it from Game > Package Manager > Install Package Files > Standard.
4. Start "RomMBridge Probe". It says `probe.json is missing`. That start also makes the data folder.
5. Send `<test-folder>/probe.json` by FTP to `/dev_hdd0/game/RMBR00001/USRDIR/data/probe.json`.
6. Press Triangle. The screen lists the runs A, B, C, D, D2, Idle and DNS.

Up and Down choose a run, Cross starts it, Circle stops it. Square, pressed twice, deletes the test files. To close the app, press the
PS button and choose Quit Game.

## Run A: over 4 GB, with the cable out

1. Choose A and press Cross. Wait until about 4.8 GB are done (4800000000 bytes), but no more
   than 5.2 GB.
2. Pull the network cable out of the PS3. Wait 60 s by a clock. Put it back.
3. Don't press anything. Within about two minutes the log shows `trying again`, and then `going on
   from` with a number. Write it down. It must be above 4294967296.
4. Wait for `A: PASS`. After the download the app reads the whole file back, which takes a few minutes.
   Don't press Circle or quit while the screen says `reading the file back`. Starting again after
   that ends in `FAIL`, although the file is right.
5. Write down the "while receiving" speed.
6. Press Square twice to delete the file.

## Run B: closing the app in the middle

1. Choose B and press Cross. Wait until about 4.8 GB are done, but no more than 5.2 GB.
2. Press the PS button and choose Quit Game. The app closes within a few seconds.
3. Start the app again, choose B and press Cross.
4. The log says `going on from` with a number up to 65 MiB lower than where it stopped. Write it down. It must be above 4294967296.
   The lower number is on purpose: the app goes on only from what it knows is on the disk, as after a power cut.
5. Wait for `B: PASS`. Don't press Circle or quit while the screen says `reading the file back`. Starting again after
   that ends in `FAIL`, although the file is right.
6. Press Square twice.

## Run C: HTTPS from RomM

1. Choose C and press Cross. Wait for `C: PASS`. Write down the speed.
2. Press Square twice.

`the server's certificate was refused` means the name, the date or the certificate is wrong. `the server is busy or sent a web page`
means the address leads to a login page.

## Runs D and D2: covers

1. Choose D, later D2, and press Cross. A page of 12 pictures appears. If the network is dead, Circle or Quit Game can take up to 30 s here,
   because a cover request can't be interrupted.
2. Press any button to go back. Write down the times and the lowest free memory.

The pictures come from the PC and not from the data folder, because the app will get covers over the network too. Only decoding and
drawing count towards the 2 s. The pictures are 1000 x 1500 in run D and 266 x 399 in run D2.

## Name lookup without a network

This measures how long Circle can hang. The PS3's name lookup can't be interrupted.

1. Choose DNS and press Cross. A line appears every 5 s. `not found` is the right answer: the names are made up.
2. Pull the cable out. Wait for two more lines and write down their times.
3. While the screen says `looking up a name`, press Circle. Write down the line `stopping took`.
4. Put the cable back.

## Idle and automatic power-off

1. Write down the current value of Settings > Power Save Settings > System Auto-Off. Then set it to 1 hour. Leave the menu, open it
   again and check that it still says 1 hour. Check it once more after the test, before changing it.
   Don't use FTP from here until the test is over: webMAN MOD would change the setting.
2. Start the app, choose Idle and press Cross. It downloads the 5.5 GB file again and again.
3. Put the controller down for 90 minutes.
4. If the PS3 is off, turn it on, turn HEN on and read the log: the last line before the new `---- start` gives the time it went
   off. A line is written at least every 30 s. If it is still on, write that down and press Circle.
5. Put the setting back.

## Turning off the PS3

This shows whether an app may turn off the console. It needs no PC, network or `probe.json`, and it never starts by itself.

1. Nothing may be downloading, copying or installing.
2. Turn HEN on. If the data folder still has a `probe.json` with `"auto"`, delete it by FTP: the app would start its runs by itself.
3. Install `RomMBridgeProbe.pkg`. It takes the place of RomMBridge, which has the same id `RMBR00001`.
4. Close any FTP connection to the PS3, take out USB drives and mount no game.
5. Start "RomMBridge Probe" and choose `Turn off the PS3`: press Up on the first line. Without `probe.json` it is already chosen, and
   the red line about that file is fine. Press Cross and let go of it.
6. Hold Cross for 3 seconds. The screen counts down, and letting go starts over. Circle goes back, but only until the 3 seconds are over.
7. The screen says that the PS3 turns off in about 2 seconds. Then it should turn off by itself: the light on its front turns red and
   stays red. Wait a minute before turning it on again.
8. If it stays on, press nothing for 15 s. Then the screen shows why, with the number that the call returned. Write it down. Circle
   leaves the app. Turn off the PS3 from its own menu, not with the switch at the back: the app has already removed the system's sign
   that the PS3 is on.
9. If the picture stands still for two minutes, press the PS button and look for Turn Off System. If nothing comes, press the power
   button on the console once, briefly, and wait a minute. Only then hold that button until the PS3 is off. After that, start the PS3 in
   Safe Mode and run Restore File System: the sign is gone, so the PS3 won't offer to check its drive by itself.
10. Turn the PS3 on again. Write down whether it starts as usual, and whether it says that it was not turned off properly or wants to
    check its drive. No such message doesn't prove that the drive was closed well, because the app removes the sign that leads to it.
    The whole log and a normal start count too.
11. Turn HEN on again and read `probe.log` by FTP. The lines have to be whole. The last one of that try tells what happened:
    - `the call that turns off the PS3 comes now`: nothing was written after it. This is right when the PS3 turned off. It
      also ends like this when you quit the app within the 15 s.
    - `the call returned 0x00000000, still on after 15 s`: the system said yes. The PS3 may have turned off later, so what you saw
      decides.
    - `FAIL the PS3 stays on`, with the reason: it was not turned off.
12. Install RomMBridge again.

## Afterwards

1. Get `/dev_hdd0/game/RMBR00001/USRDIR/data/probe.log` by FTP. Times in it are UTC. It holds no token, but it does hold the server's
   name and the file name, so don't commit it.
2. In the app, press Square twice. By FTP, delete `probe.json` from the data folder: it holds the token.
3. On the PC, stop the server with Ctrl+C. Delete `<test-folder>` and `<token-file>`, and remove the token in RomM.

## Results

Date: 2026-12-23. Firmware: 4.91 with HEN. Network: cable.

| Run | Result | Speed while receiving | Speed with pauses | Free memory | Notes |
| --- | --- | --- | --- | --- | --- |
| A | PASS | 6.97 MB/s | 5.95 MB/s | 168 MB | 5 retries; went on from 5184236907. A first try without pulling the cable ran at 7.85 MB/s |
| B | PASS | 7.90 MB/s after reopening | 7.90 MB/s | 168 MB | went on from 4831838208 |
| C | PASS | 5.78 MB/s | 5.77 MB/s | 168 MB | 2.67 GB; went on from 805306368 with the faster build, see below |

| Covers | Run D | Run D2 |
| --- | --- | --- |
| Result | FAIL, 3628 ms | PASS, 302 ms |
| Decoding, 12 covers | 3440 ms | 250 ms |
| Drawing, 12 covers | 187 ms | 52 ms |
| Copying the page to the screen | 4 ms | 4 ms |
| Lowest free memory | 147176 KB | 164584 KB |

| Other tests | Value |
| --- | --- |
| Name lookup with the cable in | 7 to 16 ms, once 1013 ms |
| Name lookup with the cable out | 0 ms |
| `stopping took`, cable out | 80 ms |
| Auto-off setting used | set to 1 hour, but most likely Off during the test: see below |
| Minutes until the PS3 turned off, or still on after 90 | still on after 93, which proves nothing |

What the runs showed:

- HTTPS first ran at 1.48 MB/s, because the build image's mbedTLS was compiled without optimization. With `-O2` (`ps3/build.sh`) it
  runs at 7 to 7.8 MB/s, about as fast as HTTP. In memory the console then does ChaCha20-Poly1305 at 32.6 MB/s, AES-256-GCM at 15.6 MB/s
  and SHA-1 at 127.8 MB/s. Reading a file back went from 12.2 to 37.5 MB/s. A, B, D, D2 and the name lookup ran with the slow build.
- The idle test downloaded the 5.5 GB file 11 times in 93 minutes, each with the right SHA-1, at 10.3 to 10.9 MB/s in the later rounds.
- webMAN MOD turns System Auto-Off off while an FTP session is open. Afterwards it writes back the value from the first FTP session since
  the PS3 started, which here was Off. The log was read by FTP just after the idle test began. The cause was found in webMAN's source
  (`include/init/autopoweroff.h`) and fits what was seen.
- During C the server sent almost nothing for about 80 s, twice. A PC saw gaps of 4 to 7 s at the first of these. The cause is unknown.
- A download that starts just after a 5.5 GB file was deleted runs at about 1 MB/s for the first 80 s. Seen twice.
- After the cable was back, the app waited out its full 60 s pause. It should try again as soon as the network is ready.

Decision: pass. D2 decides for the covers. The idle test only records, and whether a
download keeps the console on is still open.
