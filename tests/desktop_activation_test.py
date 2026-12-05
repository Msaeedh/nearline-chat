#!/usr/bin/env python3
"""Check that the real desktop process reopens its existing Qt window."""
import errno
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time


def await_marker(process, marker):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline and process.poll() is None:
        if marker.is_file():
            return
        time.sleep(0.05)
    raise AssertionError(f"missing {marker.name} (process exit: {process.poll()})")


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


def verify_activation(app, profile, state, env, verify_recovery=False):
    mode = [app, "--smoke", "--desktop-activation-preview", profile, state]
    ready, restored = profile / "ready", profile / "restored"
    owner = subprocess.Popen(mode, env=env)
    try:
        await_marker(owner, ready)
        assert not restored.exists(), "window wasn't initially hidden/minimized"
        duplicate = subprocess.run(mode, env=env, timeout=7, check=False)
        assert duplicate.returncode == 0, f"second launcher returned {duplicate.returncode}"
        await_marker(owner, restored)
        assert owner.poll() is None, "launching a second copy stopped the existing session"
        if verify_recovery:
            owner.kill()
            owner.wait(timeout=5)
            ready.unlink()
            restored.unlink()
            owner = subprocess.Popen(mode, env=env)
            await_marker(owner, ready)
    finally:
        stop(owner)


def main():
    if len(sys.argv) != 2:
        print("Usage: desktop_activation_test.py /path/to/NearlineChat", file=sys.stderr)
        return 2
    if os.name == "posix":
        try:
            with socket.socket(socket.AF_UNIX):
                pass
        except OSError as error:
            if error.errno in {errno.EPERM, errno.EACCES, errno.EAFNOSUPPORT}:
                print(f"SKIP: Unix sockets unavailable in this test environment: {error}")
                return 77
            raise
    app = Path(sys.argv[1]).resolve(strict=True)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    with tempfile.TemporaryDirectory(prefix="nl-activate-") as raw_dir:
        profile = Path(raw_dir).resolve()
        for state in ("hidden", "minimized"):
            room = profile / state
            room.mkdir(mode=0o700)
            verify_activation(app, room, state, env, verify_recovery=(state == "hidden"))
    print("A second desktop launch restored the hidden and minimized windows; restart after exit passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
