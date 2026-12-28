#!/usr/bin/env python3
"""Makes the feed of an update, see docs/updates.md. It has no key and signs nothing: minisign does, between the two steps.

  update_feed.py body --config FILE --version 0.2.0 --notes notes.txt --package EBOOT.PBP --out OUT
      FILE is the setting that the build got as RB_UPDATE_CONFIG. Needs EBOOT.PBP.minisig beside the package. Writes OUT/body.json, which is to be signed, and the package with its name.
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


def setting(path):
    """The address, the channel and the key. tools/update_config.sh has checked them for the build."""
    values = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.strip() and not line.startswith("#"):
            name, _, value = line.partition("=")
            values[name] = value
    if set(values) != {"RB_UPDATE_URL", "RB_UPDATE_CHANNEL", "RB_UPDATE_KEY"}:
        fail(f"{path} isn't a setting for updates, see docs/updates.md")
    return values["RB_UPDATE_URL"].removesuffix("/"), values["RB_UPDATE_CHANNEL"], values["RB_UPDATE_KEY"]


def check_mark(package, version, url, channel, key):
    """The program says what it was built with: psp/source/update_mark.hpp. Another one could never update itself again."""
    begin = b"RomMBridge-update-mark\n"
    at = package.find(begin)
    if at < 0:
        fail("no mark of an update in the package: is it an older build?")
    lines = package[at + len(begin):at + len(begin) + 4096].split(b"\n")[:4]
    built, *others = [line.decode("utf-8", "replace") for line in lines]
    if not any(others):
        fail("the package was built without RB_UPDATE_CONFIG")
    for name, value, wanted in zip(("address", "channel", "key"), others, (url, channel, key)):
        if value != wanted:
            fail(f"the package was built with another {name}")
    if built != version and built + ".0" != version:
        fail(f"the package is version {built}, not {version}: set appVersion and build again")


def signature(path, version, key=None):
    """The .minisig file beside `path`, in base64. key: the public one that it has to be of."""
    file = Path(f"{path}.minisig")
    if not file.is_file():
        fail(f"{file} is missing: sign {path} first")
    data = file.read_bytes().replace(b"\r\n", b"\n")
    lines = data.decode().split("\n")
    if len(lines) != 5 or lines[4] or not base64.b64decode(lines[1]).startswith(b"ED"):
        fail(f"{file} isn't a signature of minisign 0.10 or newer")
    if not lines[2].startswith("trusted comment: ") or not lines[2].endswith(f"\tversion:{version}"):
        fail(f"the trusted comment of {file} has to end with a tab and version:{version}")
    if key and base64.b64decode(base64.b64decode(key).split(b"\n")[1])[2:10] != base64.b64decode(lines[1])[2:10]:
        fail(f"{file} was made with another key than the setting's")
    return base64.b64encode(data).decode()


def body(args):
    if not re.fullmatch(r"(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})(-beta\.(0|[1-9]\d{0,8}))?", args.version):
        fail("a version is such as 0.2.0 or 0.2.0-beta.1")
    url, channel, key = setting(args.config)
    if channel == "stable" and "-" in args.version:
        fail("the channel stable takes no beta")
    if not re.fullmatch(r"https://[A-Za-z0-9.-]+(:\d+)?(/[A-Za-z0-9._~-]+)*", url):
        fail("the address has to start with https:// and end without a slash")
    package = args.package.read_bytes()
    if not package.startswith(b"\0PBP") or len(package) > MOST:
        fail(f"{args.package} isn't an EBOOT.PBP, or is too large")
    signed = signature(args.package, args.version, key)
    check_mark(package, args.version, url, channel, key)
    notes = args.notes.read_text(encoding="utf-8").strip()
    if not notes or len(notes.encode()) > MOST_NOTES:
        fail(f"the notes need 1 to {MOST_NOTES} bytes")
    name = f"RomMBridge-{args.version}-psp.pbp"
    text = json.dumps({
        "product": "rommbridge", "channel": channel, "target": "psp", "layout": "psp-eboot-1", "version": args.version, "notes": notes,
        "url": f"{url}/{channel}/{args.version}/{name}", "size": len(package),
        "signature": signed}, ensure_ascii=False)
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
first.add_argument("--config", required=True, type=Path)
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
