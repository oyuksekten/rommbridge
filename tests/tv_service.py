"""Independent UI and service lifetimes in a disposable, private directory."""
from contextlib import contextmanager
from pathlib import Path
from select import select
from socket import AF_UNIX, SOCK_SEQPACKET, socket
import subprocess
import sys
import tempfile

out = Path(sys.argv[1])


def ui(action):
    subprocess.run([out / "ui", action], cwd=root, check=True, timeout=4)


def reject(profile):
    result = subprocess.run([out / "service", profile], cwd=root, timeout=3)
    assert result.returncode in (2, 3)


@contextmanager
def service(profile="5"):
    with subprocess.Popen([out / "service", profile], cwd=root, stdout=subprocess.PIPE) as proc:
        try:
            assert select([proc.stdout], [], [], 3)[0] and proc.stdout.readline() == b"ready\n"
            yield proc
        finally:
            if proc.poll() is None:
                proc.terminate()
                assert proc.wait(timeout=3) == 0


def exchange(packet, profile=b"5"):
    with socket(AF_UNIX, SOCK_SEQPACKET) as client:
        client.settimeout(2)
        client.connect(str(root / "bridge.sock"))
        client.sendall(profile + b" " + packet)
        return client.recv(200)


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    saved = root / "server-v1-00000005.txt"
    endpoint = root / "bridge.sock"
    ui("offline")
    assert not list(root.iterdir())
    reject("0")
    reject("../5")
    root.chmod(0o755)
    reject("5")
    root.chmod(0o700)
    endpoint.write_bytes(b"keep")
    reject("5")
    assert endpoint.read_bytes() == b"keep"
    endpoint.unlink()
    with service() as proc:
        reject("6")
        ui("empty")
        ui("test")
        assert list(root.iterdir()) == [endpoint]
        ui("save")
        ui("load")
        assert saved.read_bytes() == b"fixture.invalid:8443"
        assert saved.stat().st_mode & 0o777 == 0o600
        for packet in (b"RB2 GET", b"RB1 GET 6", b"RB1 PUT ../other", b"RB1 PUT x.invalid\0",
                       b"RB1 PUT https://test.invalid", b"RB1 PUT user@host.invalid",
                       b"RB1 PUT " + b"a" * 60 + b"." + b"b" * 36, b"RB1 FORGET" + b" " * 180):
            assert exchange(packet) == b"RB1 INVALID"
        assert exchange(b"RB1 FORGET", b"6") == b"RB1 INVALID"
        ui("switched")
        blocked = saved.with_suffix(".txt.tmp")
        blocked.mkdir()
        ui("blocked")
        blocked.rmdir()
        assert exchange(b"RB1 GET") == b"RB1 HOST fixture.invalid:8443"
        proc.kill()
        assert proc.wait(timeout=3) < 0
    assert endpoint.is_socket()
    with service():
        ui("load")
    assert not endpoint.exists()
    with service("6"):
        ui("second")
        ui("invalid")
    with service():
        ui("load")
        ui("forget")
    with service():
        ui("empty")
    saved.write_bytes(b"invalid/address")
    with service():
        ui("invalid")
        ui("save")
    with service():
        ui("load")
print("SDL service passed save, restart, crash recovery, isolation, malformed requests, denial and forget.")
