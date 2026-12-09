"""Run an isolated loopback pairing fixture; not a physical LAN test."""
import os
import pathlib
import subprocess
import sys
import tempfile


def fixture(exe, work, mode):
    children = []
    try:
        for role in ("phone", "pc"):
            role_home = work / role
            role_home.mkdir(exist_ok=True)
            env = dict(os.environ, XDG_DATA_HOME=str(role_home), XDG_CONFIG_HOME=str(role_home))
            children.append(subprocess.Popen([exe, role, str(work), mode], env=env))
        for child in children:
            if child.wait(timeout=12) != 0:
                raise RuntimeError(f"{mode} child failed: {child.returncode}")
    finally:
        for child in children:
            if child.poll() is None:
                child.kill()
                child.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as pair, tempfile.TemporaryDirectory() as cancel:
        fixture(sys.argv[1], pathlib.Path(pair), "pair")
        fixture(sys.argv[1], pathlib.Path(pair), "tasks")
        fixture(sys.argv[1], pathlib.Path(pair), "lock")
        fixture(sys.argv[1], pathlib.Path(pair), "reload")
        fixture(sys.argv[1], pathlib.Path(cancel), "cancel")
    print("Paired, rejected wrong code, automatically reconnected and synced tasks after relaunch, authenticated lock status without a session grant, forgot local pins, and rejected canceled authorization.")
