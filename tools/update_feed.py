#!/usr/bin/env python3
"""Makes the feed of an update, see docs/updates.md. It has no key and signs nothing: minisign does, between the two steps.

  update_feed.py body --url URL --channel stable --version 0.2.0 --notes notes.txt --package EBOOT.PBP --out OUT
      needs EBOOT.PBP.minisig beside the package. Writes OUT/body.json, which is to be signed, and the package with its name.
  update_feed.py feed --out OUT
      needs OUT/body.json.minisig. Writes OUT/psp.json, the feed.
"""
import argparse
import base64
import json
import re
import shutil
import sys
from pathlib import Path

MOST = 16 << 20  # these three as in shared/updates/feed.hpp
MOST_NOTES = 8192
MOST_FEED = 65536


def fail(text):
    sys.exit(f"update_feed.py: {text}")


def signature(path, version):
    """The .minisig file beside `path`, in base64."""
    file = Path(f"{path}.minisig")
    if not file.is_file():
        fail(f"{file} is missing: sign {path} first")
    data = file.read_bytes().replace(b"\r\n", b"\n")
    lines = data.decode().split("\n")
    if len(lines) != 5 or lines[4] or not base64.b64decode(lines[1]).startswith(b"ED"):
        fail(f"{file} isn't a signature of minisign 0.10 or newer")
    if not lines[2].startswith("trusted comment: ") or not lines[2].endswith(f"\tversion:{version}"):
        fail(f"the trusted comment of {file} has to end with a tab and version:{version}")
    return base64.b64encode(data).decode()


def body(args):
    if not re.fullmatch(r"(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})(-beta\.(0|[1-9]\d{0,8}))?", args.version):
        fail("a version is such as 0.2.0 or 0.2.0-beta.1")
    if args.channel == "stable" and "-" in args.version:
        fail("the channel stable takes no beta")
    if not re.fullmatch(r"https://[A-Za-z0-9.-]+(:\d+)?(/[A-Za-z0-9._~-]+)*", args.url):
        fail("the address has to start with https:// and end without a slash")
    package = args.package.read_bytes()
    if not package.startswith(b"\0PBP") or len(package) > MOST:
        fail(f"{args.package} isn't an EBOOT.PBP, or is too large")
    notes = args.notes.read_text(encoding="utf-8").strip()
    if not notes or len(notes.encode()) > MOST_NOTES:
        fail(f"the notes need 1 to {MOST_NOTES} bytes")
    name = f"RomMBridge-{args.version}-psp.pbp"
    text = json.dumps({
        "product": "rommbridge", "channel": args.channel, "target": "psp", "layout": "psp-eboot-1", "version": args.version, "notes": notes,
        "url": f"{args.url}/{args.channel}/{args.version}/{name}", "size": len(package),
        "signature": signature(args.package, args.version)}, ensure_ascii=False)
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "body.json").write_bytes(text.encode())
    (args.out / args.version).mkdir(exist_ok=True)
    shutil.copyfile(args.package, args.out / args.version / name)
    print(f"Now sign {args.out / 'body.json'} with the same trusted comment.")


def feed(args):
    text = (args.out / "body.json").read_bytes().decode()
    result = json.dumps({"signed": text, "signature": signature(args.out / "body.json", json.loads(text)["version"])}, ensure_ascii=False).encode()
    if len(result) > MOST_FEED:
        fail("the feed is too large: shorten the notes")
    (args.out / "psp.json").write_bytes(result)
    print(f"{args.out / 'psp.json'} is ready.")


parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
steps = parser.add_subparsers(required=True)
first = steps.add_parser("body")
first.add_argument("--url", required=True)
first.add_argument("--channel", required=True, choices=["stable", "beta"])
first.add_argument("--version", required=True)
first.add_argument("--notes", required=True, type=Path)
first.add_argument("--package", required=True, type=Path)
first.add_argument("--out", required=True, type=Path)
first.set_defaults(run=body)
second = steps.add_parser("feed")
second.add_argument("--out", required=True, type=Path)
second.set_defaults(run=feed)
arguments = parser.parse_args()
arguments.run(arguments)
