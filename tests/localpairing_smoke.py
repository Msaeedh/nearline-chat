"""Run an isolated loopback pairing fixture; not a physical LAN test."""
import os
import pathlib
import subprocess
import socket
import sys
import tempfile


def fixture(exe, work, mode):
    children = []
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as phone_sock, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as pc_sock:
        phone_sock.bind(("127.0.0.1", 0))
        pc_sock.bind(("127.0.0.1", 0))
        phone_port, pc_port = phone_sock.getsockname()[1], pc_sock.getsockname()[1]
    try:
        for role in ("phone", "pc"):
            role_home = work / role
            role_home.mkdir(exist_ok=True)
            env = dict(os.environ, XDG_DATA_HOME=str(role_home), XDG_CONFIG_HOME=str(role_home),
                       PAIR_PHONE_UDP=str(phone_port), PAIR_PC_UDP=str(pc_port))
            children.append(subprocess.Popen([exe, role, str(work), mode], env=env))
        for child in children:
            if child.wait(timeout=17) != 0:
                raise RuntimeError(f"{mode} child failed: {child.returncode}")
    finally:
        for child in children:
            if child.poll() is None:
                child.kill()
                child.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as pair:
        fixture(sys.argv[1], pathlib.Path(pair), "pair")
        fixture(sys.argv[1], pathlib.Path(pair), "tasks")
        fixture(sys.argv[1], pathlib.Path(pair), "tasks-reconnect")
        fixture(sys.argv[1], pathlib.Path(pair), "reload")
    with tempfile.TemporaryDirectory() as presenter:
        fixture(sys.argv[1], pathlib.Path(presenter), "presenter-pair")
    for mode in ("cancel", "cancel-pc", "expire"):
        with tempfile.TemporaryDirectory() as cancelled:
            fixture(sys.argv[1], pathlib.Path(cancelled), mode)
            fixture(sys.argv[1], pathlib.Path(cancelled), "unpaired-reload")
    print("Paired, rejected wrong code, automatically reconnected and synced tasks after relaunch, approved storage over the Nearby listener, probed lock status while approval waited, honored decline, denied default shutdown and accepted one explicitly authorized paired request via an OS mock, forgot local pins, and rejected canceled authorization.")
