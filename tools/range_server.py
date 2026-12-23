#!/usr/bin/env python3
"""Test files and a small HTTP server for the PS3 download test (docs/ps3-download-test.md).

make   writes FOLDER/files (a random file and two sets of 12 pictures) and FOLDER/probe.json for the PS3
serve  serves FOLDER/files, and nothing else, with Range requests
"""
import argparse
import datetime
import hashlib
import http.server
import json
import os
import pathlib
import random
import re
import shutil
import struct
import sys
import time
import urllib.error
import urllib.request
import zlib
from email.utils import formatdate

CHUNK = 1 << 20
COVERS = 12
# Run D: large originals. Run D2: about the largest small cover RomM makes, which is what the app asks for.
COVER_RUNS = [("D", "cover", 1000, 1500), ("D2", "small", 266, 399)]


def parse_size(text):
    match = re.fullmatch(r"(\d+(?:\.\d+)?)\s*(B|KB|MB|GB)?", text.strip(), re.IGNORECASE)
    if not match:
        raise argparse.ArgumentTypeError("use a size like 5.5GB, 20MB or 123456")
    size = round(float(match[1]) * {"B": 1, "KB": 10**3, "MB": 10**6, "GB": 10**9}[(match[2] or "B").upper()])
    if size < 1:
        raise argparse.ArgumentTypeError("the size must be at least 1 byte")
    return size


def png(seed, width, height):
    """A made-up cover: a gradient, some blocks and a little noise, so it packs about as well as real artwork."""
    rng = random.Random(seed)
    stride = width * 3
    high = int.from_bytes(b"\x80" * stride, "big")
    low = int.from_bytes(b"\x7f" * stride, "big")

    def minus(a, b):  # each byte on its own, modulo 256
        return ((a | high) - (b & low)) ^ ((a ^ b ^ high) & high)

    corners = [[rng.randrange(20, 230) for _ in range(3)] for _ in range(3)]
    blocks = []
    for _ in range(14):
        across, tall = rng.randrange(width * 2 // 25, width // 2), rng.randrange(height // 25, height * 4 // 15)
        blocks.append((rng.randrange(width - across), rng.randrange(height - tall), across, tall,
                       bytes(rng.randrange(20, 230) for _ in range(3))))
    noise_levels = bytes(value % 12 for value in range(256))

    rows, above = [], 0
    for y in range(height):
        down = y / height
        row = bytearray(stride)
        for channel in range(3):
            start = corners[0][channel] * (1 - down) + corners[1][channel] * down
            step = (corners[2][channel] - start) / width
            row[channel::3] = bytes(int(start + step * x) for x in range(width))
        for left, top, across, tall, color in blocks:
            if top <= y < top + tall:
                row[left * 3:(left + across) * 3] = color * across
        noise = rng.randbytes(stride).translate(noise_levels)
        pixels = int.from_bytes(row, "big") + int.from_bytes(noise, "big")
        if y % 2:
            rows.append(b"\x02" + minus(pixels, above).to_bytes(stride, "big"))
        else:
            rows.append(b"\x01" + minus(pixels, pixels >> 24).to_bytes(stride, "big"))
        above = pixels

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"".join(rows), 6)) +
            chunk(b"IEND", b""))


def random_file(path, size):
    """Writes the file, or keeps one that already has this size. Returns its SHA-1."""
    digest = hashlib.sha1()
    if path.exists() and path.stat().st_size == size:
        print(f"{path} already has this size; reading it")
        with open(path, "rb") as file:
            while block := file.read(CHUNK):
                digest.update(block)
        return digest.hexdigest()
    if shutil.disk_usage(path.parent).free < size + (1 << 30):
        sys.exit("not enough free space: the file and 1 GB more are needed")
    partial = path.with_suffix(".tmp")
    left = size
    with open(partial, "wb") as file:
        while left:
            block = os.urandom(min(CHUNK, left))
            file.write(block)
            digest.update(block)
            left -= len(block)
    partial.replace(path)
    return digest.hexdigest()


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_):
        return None


def measure(url, token):
    """Size and SHA-1 of a file on the RomM server, read once in full."""
    request = urllib.request.Request(url, headers={"Authorization": f"Bearer {token}", "Accept-Encoding": "identity"})
    digest, size = hashlib.sha1(), 0
    try:
        with urllib.request.build_opener(NoRedirect).open(request, timeout=60) as reply:
            if reply.status != 200 or reply.headers.get_content_type() == "text/html":
                sys.exit("the RomM address did not give a file; check it")
            expected = reply.headers.get("Content-Length")
            while block := reply.read(CHUNK):
                digest.update(block)
                size += len(block)
    except urllib.error.HTTPError as error:
        sys.exit(f"the RomM server answered {error.code}")
    except OSError as error:
        sys.exit(f"could not read from the RomM server: {error}")
    if size == 0 or (expected and int(expected) != size):
        sys.exit("the file from the RomM server was cut short; try again")
    return size, digest.hexdigest()


def make(options):
    folder = pathlib.Path(options.folder)
    files = folder / "files"
    files.mkdir(parents=True, exist_ok=True)
    base = f"http://{options.address}"

    sha1 = random_file(files / "test.bin", options.size)
    print(f"test.bin  size {options.size}  sha1 {sha1}")
    test = {"url": f"{base}/test.bin", "size": options.size, "sha1": sha1}
    runs = [{"name": "A", **test}, {"name": "B", **test}]

    if options.romm_url:
        token = pathlib.Path(options.token_file).read_text(encoding="utf-8").strip()
        size, sha1 = measure(options.romm_url, token)
        print(f"RomM file  size {size}  sha1 {sha1}")
        runs.append({"name": "C", "url": options.romm_url, "size": size, "sha1": sha1, "bearer": token})

    for run, prefix, width, height in COVER_RUNS:
        covers = [f"{prefix}-{number:02}.png" for number in range(1, COVERS + 1)]
        for seed, name in enumerate(covers):
            if not (files / name).exists():
                (files / name).write_bytes(png(seed, width, height))
        print(f"{COVERS} pictures of {width} x {height}, {sum((files / n).stat().st_size for n in covers)} bytes")
        runs.append({"name": run, "kind": "covers", "urls": [f"{base}/{name}" for name in covers]})
    runs.append({"name": "Idle", "kind": "idle", **test})
    runs.append({"name": "DNS", "kind": "lookup", "url": "http://example.com/"})

    plan = {"auto": True, "runs": runs} if options.auto else {"runs": runs}
    target = folder / "probe.json"
    target.write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {target}")
    if options.romm_url:
        print("It holds the token: delete it after the test, on the PC and on the PS3.")


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 60  # so an unplugged console shows up in the log
    server_version, sys_version = "range_server", ""
    folder = None

    def log_message(self, format, *args):
        now = datetime.datetime.now().strftime("%H:%M:%S")
        print(f"{now} {self.client_address[0]} {format % args}", flush=True)

    def log_request(self, code="-", size="-"):
        pass

    def answer(self, status, headers=()):
        self.send_response(status)
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()

    def do_HEAD(self):
        self.serve(body=False)

    def do_GET(self):
        self.serve(body=True)

    def serve(self, body):
        name = self.path.split("?")[0].lstrip("/")
        path = self.folder / name
        if not re.fullmatch(r"[A-Za-z0-9_-][A-Za-z0-9._-]*", name) or not path.is_file():
            self.log_message("%s: 404", self.command)
            return self.answer(404, [("Content-Length", "0")])
        with open(path, "rb") as file:
            info = os.fstat(file.fileno())
            total = info.st_size
            etag = f'"{total:x}-{info.st_mtime_ns:x}"'
            modified = formatdate(info.st_mtime, usegmt=True)
            asked = self.headers.get("Range")
            common = [("Accept-Ranges", "bytes"), ("ETag", etag), ("Last-Modified", modified)]

            first, last, status = 0, total - 1, 200
            match = re.fullmatch(r"bytes=(\d*)-(\d*)", asked.strip()) if asked else None
            same = self.headers.get("If-Range", etag) in (etag, modified)
            if match and same and (match[1] or match[2]):
                if match[1]:
                    first = int(match[1])
                    last = min(int(match[2]), total - 1) if match[2] else total - 1
                else:
                    first = max(total - int(match[2]), 0)
                status = 206
                if first > last:
                    self.log_message("%s %s %s: 416", self.command, name, asked)
                    return self.answer(416, [("Content-Range", f"bytes */{total}"), ("Content-Length", "0")])
                common.append(("Content-Range", f"bytes {first}-{last}/{total}"))

            kind = "image/png" if name.endswith(".png") else "application/octet-stream"
            length = last - first + 1
            note = "" if same else ", If-Range did not match"
            self.log_message("%s %s %s: %d, %d bytes from %d%s", self.command, name, asked or "whole file", status,
                             length, first, note)
            self.answer(status, common + [("Content-Type", kind), ("Content-Length", str(length))])
            if body:
                self.send_part(file, name, first, length)

    def send_part(self, file, name, first, length):
        start, sent, end = time.monotonic(), 0, "done"
        file.seek(first)
        try:
            while sent < length:
                block = file.read(min(CHUNK, length - sent))
                if not block:
                    raise OSError("the file got shorter")
                self.wfile.write(block)
                sent += len(block)
        except OSError:
            end = "connection lost"
            self.close_connection = True
        seconds = max(time.monotonic() - start, 0.001)
        self.log_message("%s from %d: %s after %d bytes in %.1f s, %.2f MB/s", name, first, end, sent, seconds,
                         sent / seconds / 1e6)


class Server(http.server.ThreadingHTTPServer):
    allow_reuse_address = os.name != "nt"  # on Windows it would let two servers share the port


def serve(options):
    Handler.folder = pathlib.Path(options.folder) / "files"
    if not Handler.folder.is_dir():
        sys.exit(f"{Handler.folder} does not exist: run make first")
    with Server((options.bind, options.port), Handler) as server:
        print(f"serving {Handler.folder} on port {options.port}; Ctrl+C stops", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)
    maker = commands.add_parser("make", help="write the test files and probe.json")
    maker.add_argument("folder")
    maker.add_argument("--address", required=True, help="this PC as the PS3 reaches it: <pc-address>:8000")
    maker.add_argument("--size", type=parse_size, default="5.5GB", help="size of test.bin (default 5.5GB)")
    maker.add_argument("--romm-url", help="https address of a file on the RomM server, for run C")
    maker.add_argument("--token-file", help="text file with the RomM token, for run C")
    maker.add_argument("--auto", action="store_true", help="the probe starts every run by itself, then closes")
    maker.set_defaults(run=make)
    server = commands.add_parser("serve", help="serve the test files")
    server.add_argument("folder")
    server.add_argument("--port", type=int, default=8000)
    server.add_argument("--bind", default="", help="only this address (default: all)")
    server.set_defaults(run=serve)
    options = parser.parse_args()
    if options.run is make and bool(options.romm_url) != bool(options.token_file):
        parser.error("--romm-url and --token-file go together")
    if options.run is make and options.romm_url and not options.romm_url.lower().startswith("https://"):
        parser.error("--romm-url must start with https://, or the token could be read on the way")
    options.run(options)


if __name__ == "__main__":
    main()
