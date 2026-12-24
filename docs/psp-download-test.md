# PSP download test

This test decides whether a PSP app is worth building, and whether its downloads can only run unattended. It measures Wi-Fi, HTTPS and
the memory stick apart from each other, at 333 and 222 MHz, and downloads one whole game with a resume in the middle.

It needs custom firmware (ARK-4). The program writes only in its own folder, `PSP/GAME/ROMMBRIDGEPROBE/data`.

## On the PC

1. Build it: `bash psp/build.sh`. It writes the folder `out/ROMMBRIDGEPROBE`.
2. Choose a game of about 100 MB that is on the RomM server, and copy its download address from RomM. It looks like
   `https://<romm-name>/api/roms/<id>/content/<file>?file_ids=<file-id>`. Use the server's name, not its IP address.
3. Make the test files from the same game. `<pc-address>` is the PC's address on the home network:

   ```
   python tools/psp_probe_files.py <test-folder> "<game-file>" --address <pc-address>:8000 --romm-url "<file-address>"
   ```

   Three more tests are optional: `--cover`, `--screen 60` (minutes) and `--announce`. See "The three later tests".
4. Start the server and leave it running: `python tools/range_server.py serve <test-folder>`.
5. Copy `out/ROMMBRIDGEPROBE` to `PSP/GAME` on the memory stick, and `<test-folder>/probe.json` into its `data` folder.
   With `--cover`, copy the two `cover-*.png` files from `<test-folder>` into `data` as well.
6. Make a RomM token that can read games. Put only the token in `data/token.txt` on the memory stick.

The Http run gets the game from the PC, so the token never crosses the network unencrypted. The Https run gets it from RomM.

## On the PSP

1. Check the date and time: HTTPS needs them. Switch Wi-Fi on. Plug the charger in or note the battery.
2. Start "RomMBridge Probe" from Game > Memory Stick. L and R choose the Wi-Fi connection.
3. Choose "Everything" and press Cross. It takes about 5 minutes for the speeds, and then as long as two downloads of the game.
   The PSP stays awake until it is done.
4. Optional, for closing the app: choose "Whole file Https", press HOME in the middle and quit. Start it again: the log must
   say `going on from`, and `PASS` at the end.

Circle stops. Square, pressed twice, deletes the test files.

### The three later tests

They are in the menu only when `probe.json` asks for them. "Everything" has "Cover", but not the other two.

- **Cover** decodes two PNG files with stb_image and scales them to 126 x 190. The PC makes them: a gradient with blocks and noise,
  compressed, about 1 MB for 600 x 900 and 2.7 MB for 1000 x 1500. The noise makes them as slow to decode as large real covers.
- **Screen off** downloads the first file of `probe.json` over and over and keeps nothing. After a minute it turns the screen off for the
  time asked for, then it turns it on and goes on for half a minute. Putting the PSP to sleep ends the dark time when it wakes. Any button
  turns the screen on and does nothing else, and the test ends half a minute later. The volume, screen and note buttons don't count: a
  program can't see them. Before pressing HOME, turn the screen on with another button. If the program can't turn the screen off, the log
  says why and the PSP's own timer does it, so set one in Power Save Settings. On the charger that timer may not run.
- **No announce** and **Announce** download the same file in the same way for 20 minutes each. "Announce" also sends one small datagram to
  the server and one to the router every 60 seconds (UDP, port 9). How to compare the two:
  - Leave the server on the PC running all the time. A stopped server looks the same as a PSP that can't be reached.
  - Several minutes into each half, clear the PC's record of the PSP: `arp -d <psp-address>` as administrator.
  - Compare only the silences that ended "without joining Wi-Fi again". Joining makes the PSP known again by itself, and the program
    does it after about 80 seconds without an answer.
  - Both halves open new connections during a silence, as the app would, and that can help by itself. So "no difference" means that
    announcing adds nothing to a downloader that already tries again. The app would only use it together with that.

## Reading the log

`data/probe.log` holds everything, with times in UTC. It has the server's name in it, so don't commit it.

- `memory`: decryption and SHA-1 without any network. HTTPS can't be faster than the decryption.
- `stick`: writing and reading 8 MB in blocks of four sizes.
- `speed ... RESULT`: 30 seconds each. "own" is the PSP's own receive buffer, "64K" a larger one. "receive only" throws the bytes away.
- `whole ... PASS`: the file on the stick is right. The program cuts the download at half and goes on from what the stick holds.
- `cover ... RESULT`: "most memory" is what decoding held at once; the file itself comes on top of it.
- `screen off ... RESULT`: the speed before, during and after. `PASS` means that data still came when the screen came on again,
  and that Wi-Fi was never joined again meanwhile. The line also counts the silences in that time.
- `screen off:` and `screen on:`: what the PSP answered, and how many pictures its display counted in 0.1 seconds (about 6 when it
  runs). A negative answer (0x8... or higher) counts as refused.
- `silence of`: nothing came for 20 seconds or more, with the times, and whether Wi-Fi was joined again meanwhile. It also says how many
  datagrams and new connections there were during the silence, and how long before its end the last one was. The last lines of the test
  count them all; one that is still open at the end is counted by itself. After a break the program tries again every 5 seconds, and joins
  Wi-Fi again after every third failure in a row. These tests leave out some lines about the network, to stay near 100 lines.
- `back after`: how long nothing answered, although Wi-Fi was up or while it joined again.

1 MB is 1,000,000 bytes.

## Results

PSP-3000 with ARK-4, 2026-12-23, a WPA2-AES network in 802.11b/g/n mode on 2.4 GHz.

| Step | Speed |
| --- | --- |
| HTTP from the internet, 30 s each | 0.57 to 0.64 MB/s |
| HTTPS from RomM, 30 s each | 0.47 to 0.56 MB/s |
| Whole 110 MB file over HTTPS, with a cut at half and a resume | 0.42 MB/s, PASS |
| Writing to the memory stick, 16 KB to 1 MB at a time | 12 to 13 MB/s |
| Decrypting ChaCha20-Poly1305 / AES-128-GCM / AES-256-GCM | 5.8 / 1.8 / 1.6 MB/s |
| SHA-1 in memory / reading and hashing the file | 14 to 16 / 7.8 MB/s |

- Wi-Fi is the limit. A 64 KB receive buffer and writing to the stick make little difference.
- The 222 MHz steps ran at 333 MHz: the custom firmware's overclock setting kept the clock up. 222 MHz is still to be measured.
- One stick write in each of two steps took about 3 seconds, so a download needs a buffer or must survive the pause.
- HTTPS takes about 2 seconds to the first byte. The heap held at most 1035 KB.
- Joining Wi-Fi took 6 to 10 seconds, and failed once after 30.
- On a guest network that is cut off from the home network, neither the PC nor RomM can be reached. Sometimes nothing answers there at all,
  although the PSP has an address and full signal. While online on the home network, the PSP did not answer broadcast ARP requests.
  ARK's WPA2 support is a possible cause; not proven.

PSP-3000, 2026-12-24, on the home network:

- Screen off for 60 minutes on the charger: 0.54 MB/s, against 0.57 before. The download never fell silent, and the screen came back by
  itself. A button also turns it on.
- Covers: 600 x 900 takes 0.4 s to decode, 1000 x 1500 takes 1.1 s.
- After the PC forgot the PSP's address, nothing came for 96 and 203 s without announcing, and for 76 and 95 s with it. Announcing does
  not prevent the silence, so the app joins Wi-Fi again instead.

PSP Go with ARK-5 on 6.61, 2026-12-24, on the home network, everything on its own storage (`ef0:`). HTTPS and the screen test were not run.

| Step | Result |
| --- | --- |
| HTTP from the PC, 30 s each | 0.65 to 0.66 MB/s, no lost connection |
| Whole 110 MB file over HTTP, with a cut at half and a resume | 0.60 MB/s with pauses, PASS |
| Writing during the download | 33 ms a write on average, 58 ms at most |
| Reading and hashing the file | 8.3 MB/s |
| Covers, 600 x 900 / 1000 x 1500 | 0.4 s / 1.2 s to decode |
