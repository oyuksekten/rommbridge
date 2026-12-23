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

4. Start the server and leave it running: `python tools/range_server.py serve <test-folder>`.
5. Copy `out/ROMMBRIDGEPROBE` to `PSP/GAME` on the memory stick, and `<test-folder>/probe.json` into its `data` folder.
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

## Reading the log

`data/probe.log` holds everything, with times in UTC. It has the server's name in it, so don't commit it.

- `memory`: decryption and SHA-1 without any network. HTTPS can't be faster than the decryption.
- `stick`: writing and reading 8 MB in blocks of four sizes.
- `speed ... RESULT`: 30 seconds each. "own" is the PSP's own receive buffer, "64K" a larger one. "receive only" throws the bytes away.
- `whole ... PASS`: the file on the stick is right. The program cuts the download at half and goes on from what the stick holds.
- `back after`: how long nothing answered, although Wi-Fi was up or while it joined again.

1 MB is 1,000,000 bytes.

## Results

PSP-3000 with ARK-4, 2026-12-23, a WPA2-AES network in 802.11b/g/n mode on 2.4 GHz. PSP Go: not run yet.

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
