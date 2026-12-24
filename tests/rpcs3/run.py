"""Runs what build.sh made in the emulator RPCS3 on Windows, against the fake server of the PC tests.

  python tests/rpcs3/run.py <folder with RPCS3 and the PS3's system software> <http.elf> <new folder>

Everything is copied to the new folder, so no settings or drives of another RPCS3 are used. Only 127.0.0.1 is used, except that
the address of "nowhere" is one that belongs to nobody (RFC 5737). Leave that out with RB_NOWHERE=0. The names
are looked up at a DNS server here, on UDP port 53 of 127.0.0.1.
"""
import os
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import fake_romm

# The interpreter is slower, but it needs no minutes to compile the program first.
SETTINGS = """Core:
  PPU Decoder: Interpreter (static)
Video:
  Renderer: "Null"
Audio:
  Renderer: "Null"
Net:
  Internet enabled: Connected
  DNS address: 127.0.0.1
Miscellaneous:
  Exit RPCS3 when process finishes: true
"""


def serve_names(server):
    """Says 127.0.0.1 for each name and 127.0.0.2 for "two", but nothing for "silent" and for the first question about "late" only after 1.5 s."""
    asked = set()
    while True:
        try:
            question, client = server.recvfrom(1500)
        except OSError:
            continue  # Windows tells here that the client's socket is gone
        name = question[13:13 + question[12]].decode()
        end = question.index(0, 12) + 5
        answer = (question[:2] + bytes.fromhex("8180 0001 0001 0000 0000") + question[12:end]
                  + bytes.fromhex("c00c 0001 0001 0000003c 0004 7f0000") + (b"\2" if name == "two" else b"\1"))
        if name == "silent":
            continue
        delay = 1.5 if name == "late" and name not in asked else 0
        asked.add(name)
        threading.Timer(delay, server.sendto, (answer, client)).start()


def main(install, program, root):
    install, root = Path(install), Path(root).resolve()
    root.mkdir()
    for name in ("log", "config", "dev_hdd0/tmp", "dev_hdd1", "cache", "GuiConfigs", "server"):
        (root / name).mkdir(parents=True)
    for source in (install / "rpcs3.exe", *install.glob("*.dll")):
        shutil.copy2(source, root)
    for name in ("qt6", "dev_flash"):
        shutil.copytree(install / name, root / name)
    (root / "settings.yml").write_text(SETTINGS, newline="\n")

    folder = (root / "server").as_posix()
    # curl asks for the name "127.0.0.1", and mbedTLS ignores the IP addresses in a certificate.
    server = fake_romm.Server("tls_address", fake_romm.make_certificate(folder, "tls_address", "DNS:127.0.0.1", -1, 30))
    plain = fake_romm.Server("main")
    for each in (server, plain):
        threading.Thread(target=each.serve_forever, daemon=True).start()
    fake_romm.serve_half_handshake()
    names = fake_romm.socket.socket(fake_romm.socket.AF_INET, fake_romm.socket.SOCK_DGRAM)
    names.bind(("127.0.0.1", 53))
    threading.Thread(target=serve_names, args=(names,), daemon=True).start()
    accepts = fake_romm.socket.create_server(("127.0.0.1", 0))
    tls = f"https://127.0.0.1:{server.server_port}"
    urls = {"echo": f"{tls}/echo", "file": f"{tls}/file/5000000/a", "accepts": f"https://127.0.0.1:{accepts.getsockname()[1]}/",
            "handshake": f"https://127.0.0.1:{fake_romm.ports['half_handshake']}/", "record": f"{tls}/halfrecord/0/file/1000/a",
            "record-later": f"{tls}/halfrecord/400/file/1000/a", "plain": f"http://127.0.0.1:{plain.server_port}/stall/400/file/1000/a",
            "silent-name": "https://silent.test/", "name": f"http://good.test:{plain.server_port}/echo",
            "late-name": f"http://late.test:{plain.server_port}/echo"}
    if os.environ.get("RB_NOWHERE") != "0":
        urls["nowhere"] = "https://192.0.2.1/"
    (root / "dev_hdd0/urls.txt").write_text("".join(f"{name} {url}\n" for name, url in urls.items()), newline="\n")
    shutil.copy(root / "server/tls_address.pem", root / "dev_hdd0/good.pem")

    start = time.time()
    emulator = subprocess.Popen([root / "rpcs3.exe", "--headless", "--config", root / "settings.yml", Path(program).resolve()],
                                cwd=root, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        code = emulator.wait(600)
    except subprocess.TimeoutExpired:
        emulator.kill()  # only the one started here
        code = "killed after 600 s"
    report = root / "dev_hdd0/tmp/report.txt"
    text = report.read_text() if report.exists() else "no report\n"
    print(f"{text}RPCS3 ended with {code} after {time.time() - start:.0f} s")
    return 0 if code == 0 and text.endswith("\nall passed\n") else 1


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    sys.exit(main(*sys.argv[1:]))
