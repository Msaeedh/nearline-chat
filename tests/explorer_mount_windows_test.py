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


def serve(process, errors, lifecycle, writable, files, failed_write, discarded):
    pending = {}
    try:
        for line in process.stdout:
            request = json.loads(line)
            if request == {"event": "mount-ready"}:
                lifecycle.set()
                continue
            if request == {"event": "write-failed"}:
                failed_write.set()
                continue
            action, path = request["action"], request["path"]
            response = {"ok": False}
            if action == "explorer-stat":
                if path in ROWS:
                    response = dict(ok=True, directory=True, size=-1, createFiles=writable and not path)
                elif path in files or path in pending:
                    data = files[path] if path in files else pending[path]
                    response = dict(ok=True, name=path.rsplit("/", 1)[-1], directory=False, size=len(data))
            elif action == "explorer-list" and path in ROWS and request["offset"] == 0:
                response = dict(ok=True, rows=ROWS[path], nextOffset=-1)
            elif action == "explorer-read" and path in files:
                offset = request["offset"]
                count = request["count"]
                if 0 <= offset and 0 < count <= 20 * 1024:
                    data = files[path][offset:offset + count]
                    response = dict(ok=True, data=base64.b64encode(data).decode())
            elif writable and action == "explorer-create" and path.startswith("Internal storage/"):
                if not pending and path not in files:
                    pending[path] = bytearray()
                    response = dict(ok=True)
            elif writable and path in pending:
                if action == "explorer-write":
                    offset = request["offset"]
                    data = base64.b64decode(request["data"], validate=True)
                    dest = pending[path]
                    if not (0 <= offset < 100000 and 0 < len(data) <= 20 * 1024):
                        raise RuntimeError("Invalid write range from drive bridge")
                    if offset + len(data) > len(dest):
                        dest.extend(bytes(offset + len(data) - len(dest)))
                    dest[offset:offset + len(data)] = data
                    response = dict(ok=True)
                elif action == "explorer-resize":
                    size = request["offset"]
                    dest = pending[path]
                    if not 0 <= size <= 100000:
                        raise RuntimeError("Invalid resize range from drive bridge")
                    if size > len(dest):
                        dest.extend(bytes(size - len(dest)))
                    else:
                        del dest[size:]
                    response = dict(ok=True)
                elif action == "explorer-sync":
                    response = dict(ok=True)
                elif action == "explorer-finish":
                    # Refuse the last step after accepting the writes and sync.
                    if path != "Internal storage/Rejected.bin":
                        files[path] = bytes(pending.pop(path))
                        response = dict(ok=True)
                elif action == "explorer-abort":
                    pending.pop(path)
                    discarded.add(path)
                    response = dict(ok=True)
            process.stdin.write((json.dumps(response) + "\n").encode())
            process.stdin.flush()
    except Exception as error:
        errors.append(error)


def run_case(writable):
    drives = ctypes.windll.kernel32.GetLogicalDrives()
    if not drives:
        raise RuntimeError("Could not enumerate Windows drives")
    unused = next(chr(65 + i) for i in range(25, 2, -1) if not drives & (1 << i))
    drive_path = pathlib.Path(f"{unused}:\\")
    process = subprocess.Popen([sys.argv[1], f"{unused}:"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    errors = []
    files = FILES.copy()
    lifecycle = threading.Event()
    failed_write = threading.Event()
    discarded = set()
    server = threading.Thread(target=serve,
                              args=(process, errors, lifecycle, writable, files, failed_write, discarded),
                              daemon=True)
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
        if writable:
            new_name = "New.bin"
            new_data = CONTENTS[::-1]
            (probe.parent / new_name).write_bytes(new_data)
            for _ in range(40):
                if files.get("Internal storage/" + new_name) == new_data:
                    break
                time.sleep(0.1)
            else:
                raise RuntimeError("Drive did not finish its multi-chunk write")
            assert (probe.parent / new_name).read_bytes() == new_data
            rejected = "Rejected.bin"
            rejected_wire = "Internal storage/" + rejected
            try:
                (probe.parent / rejected).write_bytes(new_data)
            except OSError:
                # The driver may propagate an error, but Nearline must always
                # receive its own event because Close often cannot surface one.
                pass
            if not failed_write.wait(8):
                raise RuntimeError("The failed finalization did not notify Nearline")
            if rejected_wire not in discarded or rejected_wire in files or (probe.parent / rejected).exists():
                raise RuntimeError("The failed copy was not discarded")
            protected = probe
        else:
            protected = probe.parent / "must-not-write.txt"
        try:
            protected.write_bytes(b"must not replace contents")
        except OSError:
            pass
        else:
            raise RuntimeError("Mount accepted an unsupported write")
        assert probe.read_bytes() == CONTENTS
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
    print("WinFsp test:", "read/write-new" if writable else "read-only",
          "mounted, listed, read, sought, checked write policy, and unmounted on disconnect")


if __name__ == "__main__":
    run_case(False)
    run_case(True)
