#!/usr/bin/env python3
"""Test files for the PSP download test (docs/psp-download-test.md).

Copies GAME to FOLDER/files/test.bin, for "range_server.py serve FOLDER", and writes FOLDER/probe.json for the PSP.
With --cover it also makes two covers, which go into the data folder on the memory stick next to probe.json.
The same game on the RomM server is the HTTPS run. Its token is not needed here: it goes into token.txt on the memory stick.
"""
import argparse
import hashlib
import json
import pathlib

from range_server import png

CHUNK = 1 << 20
LARGEST = (1 << 32) - 1  # the memory stick is FAT32
COVERS = [(600, 900), (1000, 1500)]  # the names are in psp/source/probe.cpp too
LONGEST = 600  # minutes, as in ps3/source/probe_plan.hpp


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder")
    parser.add_argument("game", help="a game file, about 100 MB")
    parser.add_argument("--address", required=True, help="this PC as the PSP reaches it: <pc-address>:8000")
    parser.add_argument("--romm-url", help="https address of the same file on the RomM server")
    parser.add_argument("--auto", action="store_true", help="the PSP does everything by itself, then closes the test")
    parser.add_argument("--cover", action="store_true", help="also measure how long covers take, with two made-up ones")
    parser.add_argument("--screen", type=int, metavar="MINUTES", help="also offer a download with the screen off")
    parser.add_argument("--announce", action="store_true", help="also offer 20 minutes with and without announcing")
    options = parser.parse_args()
    if options.screen is not None and not 1 <= options.screen <= LONGEST:
        parser.error(f"--screen must be 1 to {LONGEST} minutes")
    if options.romm_url and not options.romm_url.lower().startswith("https://"):
        parser.error("--romm-url must start with https://, or the token could be read on the way")

    folder = pathlib.Path(options.folder)
    files = folder / "files"
    files.mkdir(parents=True, exist_ok=True)
    digest, size = hashlib.sha1(), 0
    with open(options.game, "rb") as source, open(files / "test.bin", "wb") as copy:
        while block := source.read(CHUNK):
            copy.write(block)
            digest.update(block)
            size += len(block)
    if not 0 < size <= LARGEST:
        parser.error("the game must be larger than 0 bytes and smaller than 4 GB")

    file = {"size": size, "sha1": digest.hexdigest()}
    runs = [{"name": "Http", "url": f"http://{options.address}/test.bin", **file}]
    if options.romm_url:
        runs.append({"name": "Https", "url": options.romm_url, **file, "bearer": "token.txt"})
    plan = {"auto": True, "runs": runs} if options.auto else {"runs": runs}
    if options.screen:
        plan["screen"] = options.screen
    if options.announce:
        plan["announce"] = True
    if options.cover:
        plan["cover"] = True
        for width, height in COVERS:
            picture = folder / f"cover-{width}x{height}.png"
            picture.write_bytes(png(f"psp {width}", width, height))
            print(f"wrote {picture}: {picture.stat().st_size} bytes")
    target = folder / "probe.json"
    target.write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {target}: {size} bytes, sha1 {file['sha1']}")


if __name__ == "__main__":
    main()
