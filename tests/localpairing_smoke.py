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
        principals = {record(role,"account-principal") for role in roles}
        if len(principals) != 1 or len(next(iter(principals))) != 64:
            raise RuntimeError("three verified devices did not derive one owner-account principal")
    finally:
        for child in children:
            if child.poll() is None:
                child.kill()
                child.wait()


def chat_history_topology(exe, work, modes=("chat-sync", "chat-sync-reconnect", "chat-sync-action-stage", "chat-sync-action-run", "chat-sync-default-off", "chat-sync-disabled")):
    roles = ("phone", "pc")
    envs = {}
    for role in roles:
        home = work / role
        home.mkdir()
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", XDG_DATA_HOME=str(home),
                   XDG_CONFIG_HOME=str(home), CLIPBOARD_PORT="0", CLIPBOARD_TARGETS="")
        envs[role] = env
        subprocess.run([exe, role, str(work), "clipboard-id"], env=env, check=True, timeout=5)
    def record(role, field):
        return (work / f"fixture-{role}.{field}").read_text()
    scope = secrets.token_hex(32)
    for role in roles:
        peer = "pc" if role == "phone" else "phone"
        path = pathlib.Path(record(role, "data")) / "local-paired-devices-v1.json"
        path.write_text(json.dumps({"self": record(role, "id"), "pin": record(role, "pin"), "devices": [
            {"id": record(peer, "id"), "pin": record(peer, "pin"), "name": peer,
             "type": peer, "suffix": "1000", "permissions": 4, "scope": scope}]}))
    for mode in modes:
        children = [subprocess.Popen([exe, role, str(work), mode], env=envs[role]) for role in roles]
        try:
            for child in children:
                if child.wait(timeout=32) != 0:
                    raise RuntimeError(f"{mode} child failed: {child.returncode}")
        finally:
            for child in children:
                if child.poll() is None:
                    child.kill()
                    child.wait()


def mutation_topology(exe, work, replies=False, membership=False):
    roles=("phone","pc","third")
    sockets=[socket.socket(socket.AF_INET,socket.SOCK_DGRAM) for _ in roles]
    for sock in sockets: sock.bind(("127.0.0.1",0))
    ports=dict(zip(roles,[sock.getsockname()[1] for sock in sockets]))
    for sock in sockets: sock.close()
    envs={}
    for role in roles:
        home=work/role;home.mkdir()
        envs[role]=dict(os.environ,QT_QPA_PLATFORM="offscreen",XDG_DATA_HOME=str(home),XDG_CONFIG_HOME=str(home),
                        CLIPBOARD_PORT=str(ports[role]),CLIPBOARD_TARGETS=",".join(str(ports[r]) for r in roles if r!=role))
        subprocess.run([exe,role,str(work),"clipboard-id"],env=envs[role],check=True,timeout=5)
    def record(role, field): return (work/f"fixture-{role}.{field}").read_text()
    scope=secrets.token_hex(32)
    for role in ("phone","pc"):
        peer="pc" if role=="phone" else "phone"
        path=pathlib.Path(record(role,"data"))/"local-paired-devices-v1.json"
        path.write_text(json.dumps({"self":record(role,"id"),"pin":record(role,"pin"),"devices":[
            {"id":record(peer,"id"),"pin":record(peer,"pin"),"name":peer,"type":peer,"suffix":"1000","permissions":4,"scope":scope}]}))
    steps=[("seed",roles),("edit-stage",("phone",)),("edit-capability-missing",("pc",)),("edit-run",("phone","pc")),("edit-replay",("pc",)),
           ("edit-deliver",roles),("delete-stage",("phone",)),("delete-run",("phone","pc")),
           ("delete-replay",("pc",)),("delete-deliver",roles),("revoke-stage",("phone",)),("revoke-run",("phone","pc")),
           ("revoke-check",("pc",)),("revoke-deliver",("pc","third")),("revoke-requester",("phone",)),("revoke-requester-restart",("phone",))]
    if replies:
        steps=[("seed",roles),("stage",("phone",)),("invalid",("pc",)),("run",("phone","pc")),("replay",("pc",)),
               ("deliver",roles),("edit-target",roles),("delete-target",roles),("delete-reply",roles),("clear-requester",("phone",)),("cleared-requester",("phone",)),("ambiguous",("pc",))]
    if membership:
        steps=[("seed",roles),("direct",("phone","third")),("restart",("phone","third")),("catchup",("phone","pc")),("expiry",("phone",))]
    for mode, participants in steps:
        children=[subprocess.Popen([exe,r,str(work),("chat-sync-member-" if membership else "chat-sync-reply-" if replies else "chat-sync-mutation-")+mode],env=envs[r]) for r in participants]
        try:
            for role, child in zip(participants,children):
                code=child.wait(timeout=32)
                if code: raise RuntimeError(f"{mode}/{role} failed: {code}")
        finally:
            for child in children:
                if child.poll() is None: child.kill();child.wait()


if __name__ == "__main__":
    if len(sys.argv)>2 and sys.argv[2]=="--member-evidence":
        with tempfile.TemporaryDirectory() as work: mutation_topology(sys.argv[1],pathlib.Path(work),membership=True)
        print("Verified actual paired signed evidence, PC-off direct owner-independent text, external ACK, replay and catch-up")
        sys.exit(0)
    if len(sys.argv)>2 and sys.argv[2]=="--capture-coalescing":
        with tempfile.TemporaryDirectory() as work:
            chat_history_topology(sys.argv[1],pathlib.Path(work),("chat-sync-capture-first","chat-sync-capture-restart"))
        print("Verified coalesced persisted source bursts, no idle UI rescans, per-protocol reconciliation, restart and redacted reply target")
        sys.exit(0)
    if len(sys.argv)>2 and sys.argv[2]=="--replies":
        with tempfile.TemporaryDirectory() as work: mutation_topology(sys.argv[1],pathlib.Path(work),replies=True)
        print("Verified actual source-scoped reply context, routed reply, external ACK, edited/deleted target")
        sys.exit(0)
    if len(sys.argv)>2 and sys.argv[2]=="--mutations":
        with tempfile.TemporaryDirectory() as work: mutation_topology(sys.argv[1],pathlib.Path(work))
        print("Verified actual authenticated discovery and routed edit/delete with original third-party ACK")
        sys.exit(0)
    if len(sys.argv)>2 and sys.argv[2]=="--long-text":
        os.environ["LONG_TEXT_CAP"]="1"
        with tempfile.TemporaryDirectory() as work:
            chat_history_topology(sys.argv[1],pathlib.Path(work),("chat-sync-long-first","chat-sync-long-delta","chat-sync-long-unchanged","chat-sync-send-stage","chat-sync-send-run","chat-sync-send-replay","chat-sync-send-revoke"))
        print("Verified long text exact bidirectional catch-up and routed send")
        sys.exit(0)
    if len(sys.argv)>2 and sys.argv[2]=="--pins":
        with tempfile.TemporaryDirectory() as work:
            chat_history_topology(sys.argv[1],pathlib.Path(work),("chat-sync-pin-seed","chat-sync-pin-stage",
                "chat-sync-pin-set","chat-sync-pin-unset-stage","chat-sync-pin-unset","chat-sync-pin-replay","chat-sync-pin-revoke"))
        print("Verified account-local pin/unpin, legacy local pins, stale replay and journal deltas")
        sys.exit(0)
    if len(sys.argv)>2 and sys.argv[2]=="--reactions":
        with tempfile.TemporaryDirectory() as work:
            chat_history_topology(sys.argv[1],pathlib.Path(work),("chat-sync-reaction-seed","chat-sync-reaction-stage",
                "chat-sync-reaction-set","chat-sync-reaction-remove-stage","chat-sync-reaction-remove","chat-sync-reaction-replay","chat-sync-reaction-revoke"))
        print("Verified routed reaction set/remove, stale replay, restart and journal deltas")
        sys.exit(0)
    if len(sys.argv)>2 and sys.argv[2]=="--attachments-auto":
        with tempfile.TemporaryDirectory() as work:
            chat_history_topology(sys.argv[1],pathlib.Path(work),("attachment-auto-first","attachment-auto-reconnect",
                "attachment-auto-unchanged","attachment-auto-default-off","attachment-auto-revoked"))
        print("Automatic bidirectional attachment catch-up fixture passed")
        sys.exit(0)
    if len(sys.argv) > 2 and sys.argv[2] == "--attachments-only":
        with tempfile.TemporaryDirectory() as attachment:
            chat_history_topology(sys.argv[1], pathlib.Path(attachment),
                ("attachment-lane-first", "attachment-lane-duplicate", "attachment-lane-default-off",
                 "attachment-lane-missing", "attachment-lane-denied",
                 "attachment-lane-hidden", "attachment-lane-imported", "attachment-lane-bad-evidence", "attachment-lane-conflicting-peer", "attachment-lane-disabled"))
        print("Verified archived chat attachment discovery and transfer, duplicate, default-off, missing, denied, disabled, hidden, imported")
        sys.exit(0)
    with tempfile.TemporaryDirectory() as pair:
        fixture(sys.argv[1], pathlib.Path(pair), "pair")
        fixture(sys.argv[1], pathlib.Path(pair), "tasks")
        fixture(sys.argv[1], pathlib.Path(pair), "tasks-reconnect")
        fixture(sys.argv[1], pathlib.Path(pair), "reload")
    with tempfile.TemporaryDirectory() as chat:
        chat_history_topology(sys.argv[1], pathlib.Path(chat))
    with tempfile.TemporaryDirectory() as send:
        chat_history_topology(sys.argv[1], pathlib.Path(send), ("chat-sync", "chat-sync-send-stage", "chat-sync-send-run", "chat-sync-send-replay", "chat-sync-send-revoke"))
    with tempfile.TemporaryDirectory() as clipboard:
        clipboard_topology(sys.argv[1], pathlib.Path(clipboard))
    with tempfile.TemporaryDirectory() as presenter:
        fixture(sys.argv[1], pathlib.Path(presenter), "presenter-pair")
    for mode in ("cancel", "cancel-pc", "expire"):
        with tempfile.TemporaryDirectory() as cancelled:
            fixture(sys.argv[1], pathlib.Path(cancelled), mode)
            fixture(sys.argv[1], pathlib.Path(cancelled), "unpaired-reload")
    print("Paired, rejected wrong code, automatically reconnected and synced tasks after relaunch, approved storage over the Nearby listener, probed lock status while approval waited, honored decline, denied default shutdown and accepted one explicitly authorized paired request via an OS mock, forgot local pins, and rejected canceled authorization.")
