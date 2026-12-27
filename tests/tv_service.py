"""Independent UI and service lifetimes in a disposable, private directory."""
from contextlib import contextmanager
from pathlib import Path
from select import select
from socket import AF_UNIX, SOCK_SEQPACKET, socket
import subprocess
import sys
import tempfile
import time

out = Path(sys.argv[1])


def ui(action):
    subprocess.run([out / "ui", action], cwd=root, check=True, timeout=8)


def reject(profile):
    result = subprocess.run([out / "service", profile], cwd=root, timeout=3)
    assert result.returncode in (2, 3)


@contextmanager
def service(profile="5"):
    with subprocess.Popen([out / "service", profile], cwd=root, stdout=subprocess.PIPE) as proc:
        try:
            assert select([proc.stdout], [], [], 6)[0] and proc.stdout.readline() == b"ready\n"
            yield proc
        finally:
            if proc.poll() is None:
                proc.terminate()
                assert proc.wait(timeout=3) == 0


def exchange(packet, profile=b"5"):
    with socket(AF_UNIX, SOCK_SEQPACKET) as client:
        client.settimeout(4)
        client.connect(str(root / "bridge.sock"))
        client.sendall(profile + b" " + packet)
        return client.recv(200)


def wait_state(state, minimum=0):
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        status = exchange(b"RB3 fixture.invalid:8443 STATUS").split()
        assert len(status) == 6 and status[0] == b"RB3", status
        if status[1] == state and int(status[4]) >= minimum:
            return status
        assert status[1] in (b"PAUSED", b"RUNNING"), status
        time.sleep(0.01)
    raise AssertionError(status)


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
        assert not list(root.glob("check-v1*")) and not saved.exists()
        ui("save")
        ui("load")
        assert saved.read_bytes() == b"fixture.invalid:8443"
        assert saved.stat().st_mode & 0o777 == 0o600
        for packet in (b"RB4 GET", b"RB1 GET 6", b"RB1 PUT ../other", b"RB1 PUT x.invalid\0",
                       b"RB1 PUT https://test.invalid", b"RB1 PUT user@host.invalid",
                       b"RB1 PUT " + b"a" * 60 + b"." + b"b" * 36, b"RB1 FORGET" + b" " * 4200):
            assert exchange(packet) == b"RB1 INVALID"
        assert exchange(b"RB1 FORGET", b"6") == b"RB1 INVALID"
        ui("switched")
        blocked = saved.with_suffix(".txt.tmp")
        blocked.mkdir()
        ui("blocked")
        blocked.rmdir()
        assert exchange(b"RB1 GET") == b"RB1 HOST fixture.invalid:8443"
        initial = exchange(b"RB2 GET fixture.invalid:8443")
        assert initial == b"RB2 LISTS 0 0 0", initial
        ui("queue")
        get = b"RB2 GET fixture.invalid:8443"
        put = b"RB2 SET fixture.invalid:8443 "
        stored = b"RB2 LISTS 2 1 400 1 4 400 800 12884901888"
        assert exchange(get) == stored
        assert exchange(put + b"1 0 0") == b"RB2 ERROR"
        for bad in (b"2 0 1 4 0 1 1", b"2 0 1 3 1 1 1", b"2 0 1 4 1 1 0",
                    b"2 0 2 5 1 1 1 5 1 1 2", b"2 0 0 extra", b"2 2 1 1 0",
                    b"2 65 0", b"2 0 1 4 1 2 18446744073709551616", b"2 0 0\0"):
            assert exchange(put + bad) == b"RB2 INVALID"
        assert exchange(get) == stored
        assert exchange(get, b"6") == b"RB1 INVALID"
        assert exchange(b"RB1 PUT other.invalid") == b"RB1 OK"
        assert exchange(get) == b"RB2 INVALID"
        assert exchange(b"RB2 GET other.invalid") == b"RB2 LISTS 0 0 0"
        assert exchange(b"RB1 PUT fixture.invalid:8443") == b"RB1 OK"
        data = (root / "lists-v1-5.sqlite").read_bytes()
        assert b"Private" not in data and b"fixture.invalid" not in data
        ui("restore")
        proc.kill()
        assert proc.wait(timeout=3) < 0
    assert endpoint.is_socket()
    with service():
        ui("load")
        ui("restore")
        ui("clear")
        assert exchange(get) == b"RB2 LISTS 3 1 400 0"
        assert exchange(put + b"3 1 400 2 4 400 800 3145759 4 400 801 4097") == b"RB2 OK"
        prepare = b"RB3 fixture.invalid:8443 PREPARE "
        assert exchange(prepare + b"3") == b"RB3 ERROR"
        assert exchange(prepare + b"4") == b"RB3 OK"
        assert wait_state(b"PAUSED")[4] == b"0"
        assert exchange(b"RB3 other.invalid RESUME") == b"RB3 ERROR"
        assert exchange(b"RB1 FORGET") == b"RB3 BUSY"
        assert exchange(put + b"4 0 0") == b"RB3 BUSY"
        assert exchange(b"RB3 fixture.invalid:8443 RESUME") == b"RB3 OK"
        wait_state(b"RUNNING", 1)
        assert exchange(b"RB3 fixture.invalid:8443 PAUSE") == b"RB3 OK"
        paused = wait_state(b"PAUSED", 1)
        assert int(paused[4]) < 3145759 and not list(root.glob("transfer-*/*.bin"))
        ui("paused")
        assert exchange(b"RB3 fixture.invalid:8443 STATUS").split() == paused
        assert exchange(b"RB3 fixture.invalid:8443 CANCEL") == b"RB3 OK"
        wait_state(b"CANCELLED")
        assert not list(root.glob("transfer-*/*.part"))
        ui("prepare")
        ui("resume")
        wait_state(b"RUNNING", 1)
        assert exchange(b"RB3 fixture.invalid:8443 PAUSE") == b"RB3 OK"
        wait_state(b"PAUSED", 1)
        assert exchange(b"RB3 fixture.invalid:8443 RESUME") == b"RB3 OK"
        assert wait_state(b"DONE")[2:] == [b"2", b"2", b"3149856", b"3149856"]
        ui("complete")
        for file_id, size in ((800, 3145759), (801, 4097)):
            path, = root.glob(f"transfer-*/{file_id}.bin")
            pattern = bytes(i * 7 % 251 for i in range(251))
            assert path.read_bytes() == (pattern * (size // 251 + 1))[:size]
        assert exchange(put + b"4 0 1 4 400 800 13") == b"RB2 OK"
        assert exchange(prepare + b"5") == b"RB3 OK"
        assert exchange(b"RB3 fixture.invalid:8443 RESUME") == b"RB3 OK"
        wait_state(b"CHANGED")
        assert len(list(root.glob("transfer-*/*.bin"))) == 2
        assert not list(root.glob("transfer-*/*.part"))
    assert not endpoint.exists()
    with service("6"):
        ui("second")
        assert exchange(b"RB1 PUT fixture.invalid:8443", b"6") == b"RB1 OK"
        assert exchange(get, b"6") == b"RB2 LISTS 0 0 0"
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
print("Passed settings, isolation, restart, queue, TLS downloads, pause, resume, cancel and changed source.")
