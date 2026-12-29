"""Use only synthetic paired profiles to verify the real Nearby chat pane."""
import pathlib
import tempfile
import shutil
import subprocess
import sys
import os

from localpairing_smoke import chat_history_topology

with tempfile.TemporaryDirectory(prefix="nearline-unified-ui-") as tmp:
    root = pathlib.Path(tmp)
    fixture = root / "paired"
    fixture.mkdir()
    pins = "--pins" in sys.argv
    long_text = "--long" in sys.argv
    modes = ("chat-sync-pin-seed",) if pins else ("chat-sync", "chat-sync-reconnect")
    chat_history_topology(sys.argv[1], fixture, modes)
    pc = fixture / "pc"
    source = pathlib.Path((fixture / "fixture-pc.data").read_text())
    # The source contains only the synthetic PC identity and its own paired
    # fixture history. It is not the actual user's profile or private data.
    app = root / "app"
    app.mkdir()
    destination = app / "SaeedSamples" / "NearlineChatUnifiedTest"
    destination.parent.mkdir()
    shutil.copytree(source, destination)
    conf = pc / "NearlineFixture" / "NearlineLocalPairingSmoke.conf"
    if conf.exists():
        shutil.copy2(conf, destination.parent / "NearlineChatUnifiedTest.conf")
    env = dict(os.environ, XDG_DATA_HOME=str(app), XDG_CONFIG_HOME=str(app),
               XDG_CACHE_HOME=str(app), QT_QPA_PLATFORM="offscreen")
    command = [sys.argv[2], "--smoke", "--unified-chat-preview"]
    if pins:
        command.append("--unified-pin-preview")
    if long_text:
        command.append("--unified-long-preview")
    subprocess.run(command, env=env, check=True, timeout=15)
    subprocess.run(command + ["--unified-chat-restart"], env=env, check=True, timeout=15)
    if long_text:
        print("Real Nearby long composer, collapse/expand, and exact pending body after restart passed.")
    print("Real Nearby pinned view opens, jumps to original, queues offline unpin, and retains pending state after restart." if pins else "Real Nearby grouped chat opens, shows restored history, sends via original route, and restores exactly one pending message.")
