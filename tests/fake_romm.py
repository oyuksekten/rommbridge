"""A fake RomM server for the PC tests.

A path is any number of faults followed by a resource, for example /drop/1000/file/5000/a.bin:
the 5000-byte file a.bin, cut off after 1000 bytes. Byte i of every file is i * 7 % 251.
Add a fault by writing a function under @fault; its extra parameters are path parts.

GET /_requests/<server>/<path> lists the requests that server ("main", "away", ...) got for that path.
"""
import email.utils
import inspect
import os
import re
import ssl
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from itertools import count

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
        self.use_range = True
        self.cut_after = self.stall_after = None
        self.silent = False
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
def silent(answer):
    answer.silent = True


@fault
def norange(answer):
    answer.use_range = False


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
    if condition and condition not in (answer.etag, answer.last_modified):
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
            if answer.body is not None:
                piece = answer.body[position:position + left]
            else:
                piece = pattern(answer.start + position, min(left, CHUNK))
            self.wfile.write(b"%x\r\n%b\r\n" % (len(piece), piece) if chunked_body else piece)
            position += len(piece)
            left -= len(piece)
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
    for server in servers:
        threading.Thread(target=server.serve_forever, daemon=True).start()
    with open(f"{folder}/ports.new", "w") as out:
        out.writelines(f"export RB_PORT_{name.upper()}={port}\n" for name, port in ports.items())
    os.rename(f"{folder}/ports.new", f"{folder}/ports.env")
    threading.Event().wait()


if __name__ == "__main__":
    main(sys.argv[1])
