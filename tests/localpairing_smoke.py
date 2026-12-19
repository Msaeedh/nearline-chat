"""Run an isolated loopback pairing fixture; not a physical LAN test."""
import json
import os
import secrets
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
            env = dict(os.environ, QT_QPA_PLATFORM="offscreen", XDG_DATA_HOME=str(role_home), XDG_CONFIG_HOME=str(role_home),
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


def clipboard_topology(exe, work):
    roles = ("phone", "pc", "phone2")
    sockets = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in roles]
    for sock in sockets:
        sock.bind(("127.0.0.1", 0))
    ports = {role: sock.getsockname()[1] for role, sock in zip(roles, sockets)}
    for sock in sockets:
        sock.close()
    envs = {}
    files = {}

    def record(role, field):
        return (work / f"fixture-{role}.{field}").read_text()

    for role in roles:
        home = work / role
        home.mkdir()
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", XDG_DATA_HOME=str(home),
                   XDG_CONFIG_HOME=str(home), CLIPBOARD_PORT=str(ports[role]),
                   CLIPBOARD_TARGETS=",".join(str(ports[peer]) for peer in roles if role != peer))
        envs[role] = env
        subprocess.run([exe, role, str(work), "clipboard-id"], env=env, check=True, timeout=5)
        files[role] = pathlib.Path(record(role, "data")) / "local-paired-devices-v1.json"
    # Isolated fixture: the PCs and phones get their own real TLS identities.
    # Seed only phone ↔ owner-PC relationships, not trust between phones.
    for role in roles:
        members = [peer for peer in roles if peer != role and (role == "pc" or peer == "pc")]
        devices = [{"id": record(peer, "id"), "pin": record(peer, "pin"), "name": peer,
                    "type": "pc" if peer == "pc" else "phone", "suffix": str(1000 + i),
                    "permissions": 4, "scope": secrets.token_hex(32)}
                   for i, peer in enumerate(members)]
        files[role].write_text(json.dumps({"self": record(role, "id"), "pin": record(role, "pin"),
                                           "devices": devices}))
    children = [subprocess.Popen([exe, role, str(work), "clipboard"], env=envs[role]) for role in roles]
    try:
        for role, child in zip(roles, children):
            if child.wait(timeout=23) != 0:
                raise RuntimeError(f"linked clipboard {role} failed: {child.returncode}")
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
    with tempfile.TemporaryDirectory() as clipboard:
        clipboard_topology(sys.argv[1], pathlib.Path(clipboard))
    with tempfile.TemporaryDirectory() as presenter:
        fixture(sys.argv[1], pathlib.Path(presenter), "presenter-pair")
    for mode in ("cancel", "cancel-pc", "expire"):
        with tempfile.TemporaryDirectory() as cancelled:
            fixture(sys.argv[1], pathlib.Path(cancelled), mode)
            fixture(sys.argv[1], pathlib.Path(cancelled), "unpaired-reload")
    print("Paired, rejected wrong code, automatically reconnected and synced tasks after relaunch, approved storage over the Nearby listener, probed lock status while approval waited, honored decline, denied default shutdown and accepted one explicitly authorized paired request via an OS mock, forgot local pins, and rejected canceled authorization.")
