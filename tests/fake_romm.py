"""A fake RomM server for the PC tests.

A path is any number of faults followed by a resource, for example /drop/1000/file/5000/a.bin:
the 5000-byte file a.bin, cut off after 1000 bytes. Byte i of every file is i * 7 % 251.
Add a fault by writing a function under @fault; its extra parameters are path parts.

/api/... and /assets/... answer like RomM 5.5.2 with made-up games. Any token that starts with rmm_ is signed in. A pairing
code is pending when it is first asked for, then approved once, then expired.

GET /_requests/<server>/<path> lists the requests that server ("main", "away", ...) got for that path.
"""
import email.utils
import inspect
import json
import os
import re
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from itertools import count
from urllib.parse import parse_qs, unquote, urlsplit

PERIOD = 251
PATTERN = bytes(i * 7 % PERIOD for i in range(PERIOD)) * 1024
CHUNK = len(PATTERN) - PERIOD
LAST_MODIFIED = email.utils.formatdate(1_700_000_000, usegmt=True)
ERROR_PAGE = b"<html><body>Bad Gateway</body></html>"

ports = {}
requests = {}
requests_lock = threading.Lock()
versions = count(1)


def pattern(start, length):
    skip = start % PERIOD
    return PATTERN[skip:skip + length]


class Answer:
    """What the handler will send. Resources fill it in; faults change it before or after that."""

    def __init__(self, request):
        self.request = request
        self.status = 200
        self.headers = {}
        self.body = None
        self.size = self.start = self.end = 0
        self.etag = None
        self.last_modified = LAST_MODIFIED
        self.use_range = self.use_if_range = True
        self.cut_after = self.stall_after = self.pause_after = None
        self.silent = self.half_record = False
        self.version = "5.5.2"
        self.after = []

    def page(self, status, body, content_type):
        self.status, self.body = status, body
        self.headers = {"Content-Type": content_type}

    def length(self):
        return len(self.body) if self.body is not None else self.end - self.start


FAULTS = {}
RESOURCES = {}


def fault(function):
    FAULTS[function.__name__] = (function, len(inspect.signature(function).parameters) - 1)
    return function


def resource(function):
    RESOURCES[function.__name__] = function
    return function


@fault
def drop(answer, sent):
    answer.cut_after = int(sent)


@fault
def stall(answer, sent):
    answer.stall_after = int(sent)


@fault
def pause(answer, sent, milliseconds):
    """Says nothing for this long after so many bytes, and then goes on."""
    answer.pause_after, answer.pause_seconds = int(sent), int(milliseconds) / 1000


@fault
def halfrecord(answer, sent):
    """Like stall, but over TLS another record has begun by then: its first 100 bytes of 4096 come too."""
    answer.stall_after = int(sent)
    answer.half_record = True


@fault
def silent(answer):
    answer.silent = True


@fault
def rested(answer, milliseconds):
    """Silent on a connection without a request for that long, like a router that has dropped it and tells nobody."""
    last = answer.request.last_answer
    answer.silent = last is not None and time.monotonic() - last > int(milliseconds) / 1000


@fault
def norange(answer):
    answer.use_range = False


@fault
def noifrange(answer):
    """Sends the rest of the file even when If-Range names another version."""
    answer.use_if_range = False


@fault
def shift(answer):
    def move(a):
        a.start -= 1
        a.headers["Content-Range"] = f"bytes {a.start}-{a.end - 1}/{a.size}"
    answer.after.append(move)


@fault
def shortrange(answer, length):
    def shorten(a):
        a.end = min(a.end, a.start + int(length))
        a.headers["Content-Range"] = f"bytes {a.start}-{a.end - 1}/{a.size}"
    answer.after.append(shorten)


@fault
def total(answer, value):
    """The total in Content-Range; "unknown" gives *."""
    shown = "*" if value == "unknown" else value
    answer.after.append(lambda a: a.headers.update(
        {"Content-Range": f"bytes {a.start}-{a.end - 1}/{shown}"}))


@fault
def contentrange(answer, value):
    """A raw Content-Range, with _ for a space and ~ for a slash; "none" leaves the header out."""
    def replace(a):
        a.headers.pop("Content-Range", None)
        if value != "none":
            a.headers["Content-Range"] = value.replace("_", " ").replace("~", "/")
    answer.after.append(replace)


@fault
def length(answer, value):
    """A Content-Length that may be wrong."""
    answer.after.append(lambda a: a.headers.update({"Content-Length": value}))


@fault
def nolength(answer):
    answer.after.append(lambda a: a.headers.update({"Content-Length": None}))


@fault
def chunked(answer):
    answer.after.append(lambda a: a.headers.update(
        {"Content-Length": None, "Transfer-Encoding": "chunked"}))


@fault
def html(answer):
    answer.after.append(lambda a: a.headers.update({"Content-Type": "Text/HTML; charset=utf-8"}))


@fault
def busy(answer):
    answer.after.append(lambda a: a.page(502, ERROR_PAGE, "text/html"))


@fault
def status(answer, code):
    answer.after.append(lambda a: a.page(int(code), b"status " + code.encode(), "text/plain"))


@fault
def away(answer):
    def redirect(a):
        a.page(302, b"moved", "text/plain")
        rest = answer.request.path.split("/away", 1)[1]
        a.headers["Location"] = f"http://127.0.0.1:{ports['away']}{rest}"
    answer.after.append(redirect)


@fault
def changing(answer):
    """The file is a new version on every request, with the same size."""
    answer.etag = f'"version-{next(versions)}"'


@fault
def weaktag(answer):
    answer.etag = 'W/"weak"'


@fault
def notags(answer):
    answer.etag = answer.last_modified = ""


@fault
def version(answer, value):
    answer.version = value


@fault
def detail(answer, code, text):
    """An error in the form RomM gives it."""
    answer.after.append(lambda a: send_json(a, {"detail": text}, int(code)))


@fault
def login_page(answer):
    """A page with status 200, as a proxy in front of RomM may send."""
    answer.after.append(lambda a: a.page(200, b"<!DOCTYPE html><html>Sign in</html>", "text/html"))


@resource
def file(answer, size, name):
    request = answer.request
    answer.size = answer.end = int(size)
    answer.headers["Content-Type"] = "application/octet-stream"
    if answer.etag is None:
        answer.etag = f'"{size}-{name}"'
    if answer.etag:
        answer.headers["ETag"] = answer.etag
    if answer.last_modified:
        answer.headers["Last-Modified"] = answer.last_modified

    asked = re.fullmatch(r"bytes=(\d+)-(\d*)", request.headers.get("Range", ""))
    condition = request.headers.get("If-Range")
    if not asked or not answer.use_range:
        return
    if condition and answer.use_if_range and condition not in (answer.etag, answer.last_modified):
        return
    start = int(asked[1])
    if start >= answer.size:
        answer.page(416, b"", "text/plain")
        return
    answer.status = 206
    answer.start = start
    if asked[2]:
        answer.end = min(answer.size, int(asked[2]) + 1)
    answer.headers["Content-Range"] = f"bytes {start}-{answer.end - 1}/{answer.size}"


@resource
def echo(answer, *_):
    request = answer.request
    kind = request.headers.get("Content-Type", "none")
    answer.page(200, f"{request.command} {kind} ".encode() + request.received, "text/plain")


@resource
def connection(answer, *_):
    """A number that is another one on each connection."""
    answer.page(200, str(answer.request.client_address[1]).encode(), "text/plain")


stored = {}


@resource
def put(answer, *parts):
    """Keeps what a test sends, for `kept`. The word "redirect" stands for a file that has moved to another server, and "busy" for trouble there."""
    stored["/".join(parts)] = answer.request.received
    answer.page(200, b"", "text/plain")


@resource
def kept(answer, *parts):
    body = stored.get("/".join(parts))
    if body == b"redirect":
        answer.page(302, b"moved", "text/plain")
        answer.headers["Location"] = f"http://127.0.0.1:{ports['away']}/echo/kept"
    elif body == b"busy":
        answer.page(500, b"busy", "text/plain")
    elif body is None:
        answer.page(404, b"not found", "text/plain")
    else:
        answer.page(200, body, "application/octet-stream")


def send_json(answer, value, status=200):
    answer.page(status, json.dumps(value, ensure_ascii=False).encode(), "application/json")


WHEN = "2026-01-02T03:04:05+00:00"
SCOPES = {"platforms.read", "roms.read", "collections.read", "firmware.read"}
TOKEN_ID = 41
WEBP = b"RIFF\x16\0\0\0WEBPmade-up picture"
PNG = b"\x89PNG\r\n\x1a\n\0made-up picture"
pairings = {}


def an_ico(*images):
    """An icon file with these (width, bytes)."""
    offset = 6 + 16 * len(images)
    entries = b""
    for width, data in images:
        entries += struct.pack("<BBBBHHII", width, width, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    return struct.pack("<HHH", 0, 1, len(images)) + entries + b"".join(data for _, data in images)


BITMAP = struct.pack("<IiiHHIIiiII", 40, 16, 32, 1, 32, 0, 0, 0, 0, 0, 0) + bytes(16 * 16 * 4 + 16 * 4)
ICONS = {"platforms/ps3.ico": an_ico((16, BITMAP), (0, PNG)), "platforms/super%20nes.ico": an_ico((0, PNG))}


def a_platform(id, slug, name, custom_name, rom_count, fs_slug=None):
    empty = ("igdb_slug", "moby_slug", "hltb_slug", "libretro_slug", "description", "igdb_id", "sgdb_id", "moby_id",
             "launchbox_id", "ss_id", "ra_id", "hasheous_id", "tgdb_id", "flashpoint_id", "category", "generation",
             "first_release_year", "family_name", "family_slug", "url", "url_logo")
    return dict.fromkeys(empty) | {
        "id": id, "slug": slug, "fs_slug": fs_slug or slug, "rom_count": rom_count, "name": name, "custom_name": custom_name,
        "firmware": [], "created_at": WHEN, "updated_at": WHEN, "fs_size_bytes": 1, "is_unidentified": False,
        "is_identified": True, "missing_from_fs": False, "display_name": custom_name or name, "abbreviation": slug,
        "alternative_names": [], "firmware_count": 0}


def a_file(id, name, size, folder="roms/ps3", top=True, category="game", sha1=None, md5=None, missing=False):
    return {
        "id": id, "rom_id": 0, "file_name": name, "file_path": folder, "file_size_bytes": size,
        "full_path": f"{folder}/{name}", "is_top_level": top, "missing_from_fs": missing, "created_at": WHEN,
        "updated_at": WHEN, "last_modified": WHEN, "crc_hash": None, "md5_hash": md5, "sha1_hash": sha1, "ra_hash": None,
        "chd_sha1_hash": None, "archive_members": None, "category": category, "track_meta": None, "doc_meta": None}


def a_rom(id, name, fs_name, files, platform=(1, "ps3"), missing=False, created=WHEN, released=None, rated=None, webp=False, updated=WHEN):
    empty = ("igdb_id", "sgdb_id", "moby_id", "ss_id", "ra_id", "launchbox_id", "hasheous_id", "tgdb_id", "flashpoint_id",
             "hltb_id", "demozoo_id", "pouet_id", "csdb_id", "steam_id", "gamelist_id", "libretro_id",
             "platform_custom_name", "slug", "summary", "youtube_video_id", "igdb_metadata", "moby_metadata",
             "ss_metadata", "launchbox_metadata", "hasheous_metadata", "flashpoint_metadata", "hltb_metadata",
             "demozoo_metadata", "pouet_metadata", "csdb_metadata", "steam_metadata", "gamelist_metadata",
             "manual_metadata", "path_manual", "url_manual", "path_video", "revision", "version", "crc_hash", "md5_hash",
             "sha1_hash", "ra_hash", "title_id", "save_target", "save_target_layout", "upc", "merged_ra_metadata",
             "screenshot_path")
    lists = ("alternative_names", "regions", "languages", "tags", "merged_screenshots", "sibling_roms")
    no = ("has_manual", "has_soundtrack", "is_identifying", "is_unidentified", "has_nested_single_file",
          "is_easyrpg_game", "has_jsdos_bundle", "is_physical", "has_notes")
    console = next(p for p in PLATFORMS if p["id"] == platform[0])
    folder = f"roms/{console['fs_slug']}"
    # RomM puts a plain date after ?ts=, with its space.
    cover = f"/assets/romm/resources/roms/{platform[0]}/{id}/cover/%s.{'webp' if webp else 'png'}?ts=2026-01-02 03:04:05+00:00" if name else ""
    return dict.fromkeys(empty) | {key: [] for key in lists} | dict.fromkeys(no, False) | {
        "id": id, "platform_id": platform[0], "platform_slug": platform[1], "platform_fs_slug": console["fs_slug"],
        "platform_display_name": console["display_name"], "fs_name": fs_name, "fs_name_no_tags": fs_name,
        "fs_name_no_ext": fs_name.rsplit(".", 1)[0], "fs_extension": "", "fs_path": folder,
        "fs_size_bytes": sum(f["file_size_bytes"] for f in files), "name": name, "name_sort_key": name and name.lower(),
        "metadatum": {"rom_id": id, "genres": [], "franchises": [], "collections": [], "companies": [], "publishers": [],
                      "developers": [], "game_modes": [], "age_ratings": [], "player_count": None,
                      "first_release_date": released, "average_rating": rated},
        "path_cover_small": cover and cover % "small", "path_cover_large": cover and cover % "big",
        "url_cover": "https://covers.example.com/1.jpg", "is_identified": True,
        "has_simple_single_file": len(files) == 1, "has_multiple_files": len(files) > 1,
        "full_path": f"{folder}/{fs_name}", "created_at": created, "updated_at": updated, "missing_from_fs": missing,
        "has_file_on_disk": not missing, "rom_user": {"id": -1, "user_id": -1, "rom_id": -1, "status": None},
        "files": [f | {"rom_id": id} for f in files]}


PLATFORMS = [a_platform(1, "ps3", "PlayStation 3", None, 3),
             a_platform(2, "snes", "Super Nintendo", "Süper", 1, "super nes")]
ROMS = [
    a_rom(11, "Example Quest", "Örnek oyun #1 ş.pkg", [a_file(101, "Örnek oyun #1 ş.pkg", 5_000_000_000)],
          created="2026-01-03T00:00:00+00:00", released=1_100_000_000_000, rated=70.5),
    a_rom(12, "Folder Game", "Folder Game", [
        a_file(102, "base.pkg", 3000, "roms/ps3/Folder Game", sha1="AB" * 20, md5="cd" * 16),
        a_file(103, "extra.pkg", 2000, "roms/ps3/Folder Game/dlc", False, "dlc", sha1="not a hash", md5=""),
        a_file(104, "gone.pkg", 1000, "roms/ps3/Folder Game", missing=True),
        a_file(106, "guide.pdf", 50, "roms/ps3/Folder Game/manual", False, "manual"),
        a_file(107, "track.bin", 60, "roms/ps3/Folder Game/discs/1", False),
        a_file(108, "track.bin", 70, "roms/ps3/Folder Game/discs/2", False)],
          released=1_300_000_000_000, rated=8.0, updated="2026-02-01T00:00:00.250000+00:00"),
    a_rom(13, None, "unmatched.iso", [a_file(105, "unmatched.iso", 10)], missing=True,
          created="2026-01-05T00:00:00+00:00"),
    a_rom(21, "Small Game", "small.sfc", [a_file(201, "small.sfc", 512, "roms/super nes")], platform=(2, "snes"), webp=True,
          created="2026-01-04T00:00:00+00:00", released=1_200_000_000_000, rated=91.0),
]
ORDERS = {
    "name": lambda rom: rom["name_sort_key"] or "",
    "created_at": lambda rom: rom["created_at"],
    "updated_at": lambda rom: rom["updated_at"],
    "fs_size_bytes": lambda rom: rom["fs_size_bytes"],
    "first_release_date": lambda rom: rom["metadatum"]["first_release_date"],
    "average_rating": lambda rom: rom["metadatum"]["average_rating"],
}


# What only some of the games have, by id: genres, players and regions.
ABOUT = {11: (["Puzzle", "Role-playing (RPG)"], "1-2", ["Europe", "Türkiye"]), 12: (["Puzzle"], "1", ["Japan"]), 21: (["Racing"], "1-4", ["USA"])}
for one in ROMS:
    if one["id"] in ABOUT:
        one["metadatum"]["genres"], one["metadatum"]["player_count"], one["regions"] = ABOUT[one["id"]]
FAVOURITES = {12}


def values_of(rom):
    return {"genres": rom["metadatum"]["genres"], "player_counts": [rom["metadatum"]["player_count"]], "regions": rom["regions"]}


def matches(rom, filters):
    if filters.get("favorite") == ["true"] and rom["id"] not in FAVOURITES:
        return False
    return all(set(filters[name]) & set(values) for name, values in values_of(rom).items() if name in filters)


def filter_values(answer, platforms):
    found = [values_of(rom) for rom in ROMS if not platforms or str(rom["platform_id"]) in platforms]
    names = ("genres", "franchises", "collections", "companies", "game_modes", "age_ratings", "player_counts", "regions", "languages", "platforms")
    send_json(answer, {name: sorted({value for rom in found for value in rom.get(name, []) if value}) for name in names})


def pair_init(answer, sent):
    texts = {"client_device_identifier": 255, "name": 255, "client": 50, "platform": 50, "client_version": 50}
    scopes = sent.get("requested_scopes")
    if not all(isinstance(sent.get(key), str) and 0 < len(sent[key]) <= most for key, most in texts.items()) \
            or not scopes or not SCOPES.issuperset(scopes):
        send_json(answer, {"detail": [{"type": "value_error", "loc": ["body"], "msg": "Value error"}]}, 422)
        return
    code = f"{len(pairings):064x}"
    pairings[code] = ["pending", "approved"]
    send_json(answer, {"device_code": code, "user_code": "ABCD2345", "verification_path": "/pair/device",
                       "verification_path_complete": "/pair/device?user_code=ABCD2345", "expires_in": 600,
                       "interval": 5}, 201)


def pair_token(answer, sent):
    states = pairings.get(sent.get("device_code"))
    state = states.pop(0) if states else "expired"
    if state == "approved":
        send_json(answer, {"id": TOKEN_ID, "access_token": "rmm_made-up", "device_id": "device-7",
                           "scopes": sorted(SCOPES), "expires_at": None})
    else:
        send_json(answer, {"detail": "authorization_pending" if state == "pending" else "expired_token"}, 400)


def rom_list(answer, query, platforms, ids, filters):
    def on(name):
        return query.get(name, "true") == "true"
    if ids:  # in their order, and without a total
        by_id = {str(rom["id"]): rom for rom in ROMS}
        send_json(answer, {"items": [by_id[id] for id in ids if id in by_id], "total": None, "limit": 50, "offset": 0,
                           "char_index": {}, "rom_id_index": []})
        return
    found = [rom for rom in ROMS if (not platforms or str(rom["platform_id"]) in platforms)
             and query.get("search_term", "").lower() in (rom["name"] or rom["fs_name"]).lower() and matches(rom, filters)]
    if "updated_after" in query:
        after = datetime.fromisoformat(query["updated_after"])
        found = [rom for rom in found if datetime.fromisoformat(rom["updated_at"]) > after]
    order_by = query.get("order_by", "name")
    value = ORDERS[order_by]
    # Games of the same value are ordered by id, in the same direction. Those without one come last in both.
    known = [rom for rom in found if value(rom) is not None]
    known.sort(key=lambda rom: (value(rom), rom["id"]), reverse=query.get("order_dir") == "desc")
    found = known + [rom for rom in found if value(rom) is None]
    letters = {}
    for place, rom in enumerate(found):
        if order_by == "name" and rom["name_sort_key"]:
            letters.setdefault(rom["name_sort_key"][0], place)
    offset, limit = int(query.get("offset", 0)), int(query.get("limit", 50))
    files = query.get("with_files") == "true"
    send_json(answer, {
        "items": [rom if files else rom | {"files": []} for rom in found[offset:offset + limit]],
        "total": len(found), "limit": limit, "offset": offset, "char_index": letters if on("with_char_index") else {},
        "rom_id_index": [rom["id"] for rom in found] if on("with_rom_id_index") else []})


def rom_content(answer, rom_id, query):
    for rom in ROMS:
        for f in rom["files"]:
            if str(rom["id"]) == rom_id and str(f["id"]) == query.get("file_ids") and rom["has_file_on_disk"]:
                file(answer, f["file_size_bytes"], str(f["id"]))
                return
    send_json(answer, {"detail": f"No files found for ROM {rom_id}"}, 404)


@resource
def api(answer, *parts):
    request = answer.request
    address = urlsplit("/".join(parts))
    query = {name: values[-1] for name, values in parse_qs(address.query).items()}
    path = tuple(unquote(part) for part in address.path.split("/"))
    match request.command, path:
        case "GET", ("heartbeat",):
            send_json(answer, {"SYSTEM": {"VERSION": answer.version, "GIT_BRANCH": None, "SHOW_SETUP_WIZARD": False}})
            return
        case "POST", ("auth", "device", "init"):
            pair_init(answer, json.loads(request.received))
            return
        case "POST", ("auth", "device", "token"):
            pair_token(answer, json.loads(request.received))
            return
    if not request.headers.get("Authorization", "").startswith("Bearer rmm_"):
        send_json(answer, {"detail": "Not authenticated"}, 401)
        return
    match request.command, path:
        case "GET", ("platforms",):
            send_json(answer, PLATFORMS)
        case "GET", ("roms",):
            every = parse_qs(address.query)
            rom_list(answer, query, every.get("platform_ids"), every.get("rom_ids"), every)
        case "GET", ("roms", "filter-values"):
            filter_values(answer, parse_qs(address.query).get("platform_ids"))
        case "GET", ("roms", rom_id):
            found = [rom for rom in ROMS if str(rom["id"]) == rom_id]
            send_json(answer, found[0] if found else {"detail": f"Rom {rom_id} not found"}, 200 if found else 404)
        case "GET", ("roms", rom_id, "content", _):
            rom_content(answer, rom_id, query)
        case "DELETE", ("client-tokens", token_id):
            own = token_id == str(TOKEN_ID)
            send_json(answer, None if own else {"detail": "Forbidden"}, 200 if own else 403)
        case _:
            send_json(answer, {"detail": "Not Found"}, 404)


@resource
def assets(answer, *parts):
    path = urlsplit("/".join(parts)).path
    covers = [rom["path_cover_small"].split("?")[0] for rom in ROMS if rom["path_cover_small"]]
    if f"/assets/{path}" in covers:
        answer.page(200, *((WEBP, "image/webp") if path.endswith(".webp") else (PNG, "image/png")))
    elif path.endswith(".png") and f"/assets/{path[:-4]}.webp" in covers:
        answer.page(200, PNG, "image/png")  # RomM keeps the picture from which it made the WebP
    elif path in ICONS:
        answer.page(200, ICONS[path], "image/x-icon")
    else:
        answer.page(404, b"<html>404 Not Found</html>", "text/html")


def answer_for(request):
    parts = request.path.strip("/").split("/")
    answer = Answer(request)
    while parts and parts[0] in FAULTS:
        change, needs = FAULTS[parts[0]]
        change(answer, *parts[1:1 + needs])
        parts = parts[1 + needs:]
    if parts and parts[0] in RESOURCES:
        RESOURCES[parts[0]](answer, *parts[1:])
    else:
        answer.page(404, b"not found", "text/plain")
    for change in answer.after:
        change(answer)
    return answer


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    disable_nagle_algorithm = True
    last_answer = None  # when, on this connection

    def log_message(self, *_):
        pass

    def handle_request(self):
        self.received = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if self.path.startswith("/_requests/"):
            self.send_log()
            return
        self.record()
        answer = answer_for(self)
        if answer.silent:
            self.wait_for_close()
            return
        self.send(answer)
        self.last_answer = time.monotonic()

    do_GET = do_POST = do_DELETE = handle_request

    def record(self):
        lines = [f"{self.command} {self.path}"]
        lines += [f"{name.lower()}: {value}" for name, value in self.headers.items()]
        with requests_lock:
            requests.setdefault(f"/{self.server.name}{self.path}", []).append("\n".join(lines) + "\n\n")

    def send_log(self):
        with requests_lock:
            body = "".join(requests.get(self.path.removeprefix("/_requests"), [])).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def send(self, answer):
        self.send_response(answer.status)
        for name, value in ({"Content-Length": answer.length()} | answer.headers).items():
            if value is not None:
                self.send_header(name, str(value))
        chunked_body = "Transfer-Encoding" in answer.headers
        if answer.headers.get("Content-Length", 0) is None and not chunked_body:
            self.close_connection = True
        self.end_headers()

        limits = [n for n in (answer.cut_after, answer.stall_after) if n is not None]
        left = min([answer.length(), *limits])
        position = 0
        while left:
            if answer.pause_after is not None and position >= answer.pause_after:
                answer.pause_after = None
                time.sleep(answer.pause_seconds)
            if answer.body is not None:
                piece = answer.body[position:position + left]
            else:
                piece = pattern(answer.start + position, min(left, CHUNK))
            self.wfile.write(b"%x\r\n%b\r\n" % (len(piece), piece) if chunked_body else piece)
            position += len(piece)
            left -= len(piece)
        if answer.half_record:
            socket.socket.sendall(self.connection, b"\x17\x03\x03\x10\x00" + bytes(100))  # past the TLS layer
        if answer.stall_after is not None:
            self.wait_for_close()
        elif answer.cut_after is not None:
            self.close_connection = True
        elif chunked_body:
            self.wfile.write(b"0\r\n\r\n")

    def wait_for_close(self):
        """Sends nothing more until the client leaves."""
        self.close_connection = True
        while self.connection.recv(4096):
            pass


class Server(ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 128

    def __init__(self, name, certificate=None):
        super().__init__(("127.0.0.1", 0), Handler)
        self.name = name
        if certificate:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(*certificate)
            self.socket = context.wrap_socket(self.socket, server_side=True, do_handshake_on_connect=False)
        ports[name] = self.server_port

    def handle_error(self, request, client_address):
        if not isinstance(sys.exception(), (ConnectionError, ssl.SSLError)):
            super().handle_error(request, client_address)


def serve_half_handshake():
    """Answers a client's first message with the start of a TLS record, and never sends the rest."""
    listener = socket.create_server(("127.0.0.1", 0))
    ports["half_handshake"] = listener.getsockname()[1]

    def talk(client):
        try:
            client.recv(4096)
            client.sendall(b"\x16\x03\x03\x10\x00\x02" + bytes(100))
            while client.recv(4096):
                pass
        except ConnectionError:
            pass
        finally:
            client.close()

    def accept():
        while True:
            threading.Thread(target=talk, args=(listener.accept()[0],), daemon=True).start()
    threading.Thread(target=accept, daemon=True).start()


def make_certificate(folder, name, host, start_days, end_days):
    """Self-signed, so a client can trust exactly this one by using it as its CA file."""
    def date(days):
        return time.strftime("%Y%m%d%H%M%SZ", time.gmtime(time.time() + days * 86400))
    certificate, key = f"{folder}/{name}.pem", f"{folder}/{name}.key"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes",
         "-keyout", key, "-out", certificate, "-subj", f"/CN={name}", "-addext", f"subjectAltName={host}",
         "-not_before", date(start_days), "-not_after", date(end_days)],
        check=True, stderr=subprocess.PIPE)
    return certificate, key


def main(folder):
    here = "DNS:localhost"
    servers = [
        Server("main"),
        Server("away"),
        Server("tls_good", make_certificate(folder, "tls_good", here, -1, 30)),
        Server("tls_expired", make_certificate(folder, "tls_expired", here, -30, -1)),
        Server("tls_future", make_certificate(folder, "tls_future", here, 1, 30)),
        Server("tls_other_host", make_certificate(folder, "tls_other_host", "DNS:other.example.com", -1, 30)),
    ]
    serve_half_handshake()
    for server in servers:
        threading.Thread(target=server.serve_forever, daemon=True).start()
    with open(f"{folder}/ports.new", "w") as out:
        out.writelines(f"export RB_PORT_{name.upper()}={port}\n" for name, port in ports.items())
    os.rename(f"{folder}/ports.new", f"{folder}/ports.env")
    threading.Event().wait()


if __name__ == "__main__":
    main(sys.argv[1])
