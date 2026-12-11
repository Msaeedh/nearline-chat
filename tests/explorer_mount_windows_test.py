"""Exercise the actual WinFsp drive using a synthetic parent (no phone files)."""
import base64
import ctypes
import json
import pathlib
import subprocess
import sys
import threading
import time

CONTENTS = bytes(range(256)) * 129
ENTRY = dict(name="Probe.bin", directory=False, size=len(CONTENTS))
VOLUME = dict(name="Internal storage", directory=True, size=-1)
ROWS = {"": [VOLUME], "Internal storage": [ENTRY]}
FILES = {"Internal storage/Probe.bin": CONTENTS}


def serve(process, errors, lifecycle):
    try:
        for line in process.stdout:
            request = json.loads(line)
            if request == {"event": "mount-ready"}:
                lifecycle.set()
                continue
            action, path = request["action"], request["path"]
            response = {"ok": False}
            if action == "explorer-stat":
                if path in ROWS:
                    response = dict(ok=True, directory=True, size=-1)
                elif path in FILES:
                    response = dict(ok=True, **ENTRY)
            elif action == "explorer-list" and path in ROWS and request["offset"] == 0:
                response = dict(ok=True, rows=ROWS[path], nextOffset=-1)
            elif action == "explorer-read" and path in FILES:
                offset = request["offset"]
                count = request["count"]
                if 0 <= offset and 0 < count <= 20 * 1024:
                    data = FILES[path][offset:offset + count]
                    response = dict(ok=True, data=base64.b64encode(data).decode())
            process.stdin.write((json.dumps(response) + "\n").encode())
            process.stdin.flush()
    except Exception as error:
        errors.append(error)


def main():
    drives = ctypes.windll.kernel32.GetLogicalDrives()
    if not drives:
        raise RuntimeError("Could not enumerate Windows drives")
    unused = next(chr(65 + i) for i in range(25, 2, -1) if not drives & (1 << i))
    drive_path = pathlib.Path(f"{unused}:\\")
    process = subprocess.Popen([sys.argv[1], f"{unused}:"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    errors = []
    lifecycle = threading.Event()
    server = threading.Thread(target=serve, args=(process, errors, lifecycle), daemon=True)
    server.start()
    try:
        for _ in range(150):
            if process.poll() is not None or errors:
                raise RuntimeError(f"Mount worker stopped: {process.returncode or errors}")
            if lifecycle.is_set() and drive_path.is_dir():
                break
            time.sleep(0.1)
        else:
            raise RuntimeError("Mounted drive did not appear")
        assert VOLUME["name"] in {p.name for p in drive_path.iterdir()}
        probe = drive_path / VOLUME["name"] / ENTRY["name"]
        assert probe.stat().st_size == len(CONTENTS)
        assert probe.read_bytes() == CONTENTS
        with probe.open("rb") as f:
            f.seek(20562)
            assert f.read(9) == CONTENTS[20562:20571]
        try:
            (probe.parent / "must-not-write.txt").write_text("no")
        except OSError:
            pass
        else:
            raise RuntimeError("Read-only laboratory mount accepted a write")
    finally:
        process.stdin.close()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
        for _ in range(40):
            if not ctypes.windll.kernel32.GetLogicalDrives() & (1 << (ord(unused) - 65)):
                break
            time.sleep(0.1)
        else:
            raise RuntimeError("The drive remained visible after parent disconnect")
        server.join(timeout=2)
    if errors:
        raise RuntimeError(errors)
    print("WinFsp test: mounted, listed, read, sought, refused a write, and unmounted on disconnect")


if __name__ == "__main__":
    main()
