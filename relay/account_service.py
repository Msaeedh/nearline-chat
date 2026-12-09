"""Optional bounded Nearline account API. Serve via the existing TLS reverse proxy only."""
from contextlib import contextmanager
import argparse
import base64
import binascii
import hashlib
import hmac
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import secrets
import socket
import sqlite3
import stat
import threading
import time
import unicodedata
from uuid import uuid4

PREFIX = "/account/v1/"
MAX_BINARY = 4 * 1024 * 1024
MAX_REPLY_BODY = 7 * 1024 * 1024
MAX_ACCOUNT_BYTES = 64 * 1024 * 1024
MAX_GLOBAL_BYTES = 384 * 1024 * 1024
MAX_ACCOUNT_ITEMS = 512
MAX_GLOBAL_ITEMS = 16_384
MAX_ACCOUNTS = 512
MAX_DEVICES = 12
MAX_TASK_ROWS = 1024
MAX_TASK_TITLE = 256
PRESENCE_SECONDS = 30
PAIR_SECONDS = 180
NEARBY_PAIR_ATTEMPTS = 5
FILE_TIMEOUT = 120
RETENTION_SECONDS = 7 * 24 * 3600
ACCOUNT_INACTIVE_SECONDS = 180 * 24 * 3600
TOKEN_RE = re.compile(r"[A-Za-z0-9_-]{43}")
IDENTIFIER_RE = re.compile(r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}")
ITEM_RE = re.compile(r"[A-Za-z0-9_-]{1,80}")
CODE_RE = re.compile(r"[A-HJ-NP-Z2-9]{12}")
PIN_RE = re.compile(r"[0-9]{6}")
FINGERPRINT_RE = re.compile(r"[0-9a-f]{64}")
DEVICE_TYPES = ("pc", "phone")
KINDS = ("text", "voice", "file")
PAIR_CHARS = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"

SCHEMA = """
CREATE TABLE IF NOT EXISTS accounts(
 id TEXT PRIMARY KEY, name TEXT NOT NULL, avatar TEXT NOT NULL DEFAULT '',
 preferred TEXT, revision INTEGER NOT NULL DEFAULT 1, active INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS devices(
 seq INTEGER PRIMARY KEY AUTOINCREMENT, id TEXT UNIQUE NOT NULL, account TEXT NOT NULL
 REFERENCES accounts(id) ON DELETE CASCADE,
 token BLOB UNIQUE NOT NULL, name TEXT NOT NULL, kind TEXT NOT NULL,
 version TEXT NOT NULL, seen INTEGER NOT NULL
);
-- Separate table keeps databases from prior releases compatible. Revoking a
-- device deletes its binding without touching any other account's devices.
CREATE TABLE IF NOT EXISTS device_lan_identity(
 device TEXT PRIMARY KEY REFERENCES devices(id) ON DELETE CASCADE,
 fingerprint TEXT NOT NULL
);
-- Account-private rows; deleted rows are retained so stale clients cannot
-- accidentally recreate them using an old create request.
CREATE TABLE IF NOT EXISTS private_tasks(
 account TEXT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
 id TEXT NOT NULL, revision INTEGER NOT NULL,
 title TEXT NOT NULL, due_utc_ms INTEGER, done INTEGER NOT NULL, deleted INTEGER NOT NULL,
 PRIMARY KEY (account, id)
);
CREATE TABLE IF NOT EXISTS pairing(
 code BLOB PRIMARY KEY, issuer TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
 expires INTEGER NOT NULL, request TEXT UNIQUE, claim BLOB,
 name TEXT, kind TEXT, version TEXT, approved INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE IF NOT EXISTS nearby_pairing(
 issuer TEXT PRIMARY KEY REFERENCES devices(id) ON DELETE CASCADE,
 invite BLOB UNIQUE NOT NULL, expires INTEGER NOT NULL,
 request TEXT UNIQUE, claim BLOB, pin BLOB, phone_name TEXT, phone_version TEXT,
 tries INTEGER NOT NULL DEFAULT 0, approved INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE IF NOT EXISTS messages(
 sender TEXT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
 id TEXT NOT NULL, recipient TEXT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
 kind TEXT NOT NULL, body TEXT NOT NULL, filename TEXT NOT NULL, size INTEGER NOT NULL,
 hash BLOB NOT NULL, explicit_target TEXT, claimed TEXT,
 created INTEGER NOT NULL, deadline INTEGER NOT NULL, expires INTEGER NOT NULL,
 delivered INTEGER NOT NULL DEFAULT 0, seen INTEGER NOT NULL DEFAULT 0,
 PRIMARY KEY(sender,id)
);
CREATE INDEX IF NOT EXISTS outgoing ON messages(sender, created);
CREATE INDEX IF NOT EXISTS inbox ON messages(recipient, created);
CREATE TABLE IF NOT EXISTS acknowledgments(
 sender TEXT NOT NULL, id TEXT NOT NULL, device TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
 direction TEXT NOT NULL, is_read INTEGER NOT NULL DEFAULT 0,
 PRIMARY KEY(sender,id,device,direction),
 FOREIGN KEY(sender,id) REFERENCES messages(sender,id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS message_replies(
 sender TEXT NOT NULL, id TEXT NOT NULL, reply_to TEXT NOT NULL,
 PRIMARY KEY(sender,id), FOREIGN KEY(sender,id) REFERENCES messages(sender,id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS message_mutations(
 sender TEXT NOT NULL, id TEXT NOT NULL, revision INTEGER NOT NULL, deleted INTEGER NOT NULL,
 PRIMARY KEY(sender,id), FOREIGN KEY(sender,id) REFERENCES messages(sender,id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS mutation_acks(
 sender TEXT NOT NULL, id TEXT NOT NULL, device TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
 revision INTEGER NOT NULL, PRIMARY KEY(sender,id,device),
 FOREIGN KEY(sender,id) REFERENCES message_mutations(sender,id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS admission(
 bucket TEXT PRIMARY KEY, count INTEGER NOT NULL, expires INTEGER NOT NULL
);
"""


class AccountError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status


def _digest(value):
    return hashlib.sha256(value.encode("ascii")).digest()


def _match(value, pattern):
    return isinstance(value, str) and pattern.fullmatch(value) is not None


def _string(value, size, label, *, multiline=False, empty=False):
    if (not isinstance(value, str) or not (empty or value.strip())
            or len(value) > size
            or any(unicodedata.category(char) in ("Cc", "Cs")
                   and not (multiline and char in "\n\r\t") for char in value)
            or len(value.encode("utf-8")) > size):
        raise AccountError(400, "Invalid " + label)
    return value


def _identity_fields(body):
    name = _string(body.get("device_name"), 160, "device name")
    kind = body.get("device_type")
    if kind not in DEVICE_TYPES:
        raise AccountError(400, "Invalid device type")
    version = _string(body.get("version", ""), 48, "app version", empty=True)
    return name, kind, version


def _binary(value, maximum, label):
    if not isinstance(value, str) or not 1 <= len(value) <= 4 * ((maximum + 2) // 3):
        raise AccountError(413, label + " exceeds the account size limit")
    try:
        raw = base64.b64decode(value, validate=True)
        if len(raw) > maximum:
            raise AccountError(413, label + " exceeds the account size limit")
        if not raw or base64.b64encode(raw).decode() != value:
            raise ValueError()
        return raw
    except (ValueError, binascii.Error):
        raise AccountError(400, "Invalid " + label) from None


def _filename(value):
    name = _string(value, 200, "filename")
    reserved = {"CON", "PRN", "AUX", "NUL"} | {f"{p}{i}" for p in ("COM", "LPT") for i in range(1, 10)}
    if (name in (".", "..") or name[-1] in ". " or name[0] == " "
            or any(c in name for c in '/\\:<>|?*"')
            or name.split(".", 1)[0].upper() in reserved
            or any(c in "\u202a\u202b\u202c\u202d\u202e\u2066\u2067\u2068\u2069" for c in name)):
        raise AccountError(400, "Invalid filename")
    return name


def _avatar_size(data):
    if data.startswith(b"\x89PNG\r\n\x1a\n") and len(data) >= 33 and data[8:16] == b"\x00\x00\x00\x0dIHDR":
        return int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big")
    if data.startswith(b"\xff\xd8"):
        pos = 2
        # Find a JPEG start-of-frame before any scan, refusing corrupt segment lengths.
        while pos + 4 <= len(data) and data[pos] == 255:
            while pos < len(data) and data[pos] == 255:
                pos += 1
            if pos + 2 >= len(data) or data[pos] in (0xDA, 0xD9):
                break
            marker = data[pos]
            pos += 1
            length = int.from_bytes(data[pos:pos+2], "big")
            if length < 2 or pos + length > len(data):
                break
            if marker in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9,
                          0xCA, 0xCB, 0xCD, 0xCE, 0xCF) and length >= 8:
                return int.from_bytes(data[pos+5:pos+7], "big"), int.from_bytes(data[pos+3:pos+5], "big")
            pos += length
    return 0, 0


class AccountService:
    def __init__(self, path, clock=time.time, *, enrollment_key=None):
        self.path = Path(path)
        self.clock = clock
        self.enrollment = _digest(enrollment_key) if enrollment_key else None
        parent = self.path.parent
        if not parent.is_dir() or (os.name == "posix" and
                (parent.stat().st_uid != os.getuid() or parent.stat().st_mode & 0o077)):
            raise ValueError("account database needs a private service-owned directory")
        flags = os.O_WRONLY | os.O_CREAT | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
        fd = os.open(self.path, flags, 0o600)
        try:
            info = os.fstat(fd)
            if not stat.S_ISREG(info.st_mode) or (os.name == "posix" and
                    (info.st_uid != os.getuid() or info.st_mode & 0o077)):
                raise ValueError("account database is not private")
        finally:
            os.close(fd)
        with self._connect() as db:
            db.execute("PRAGMA auto_vacuum=INCREMENTAL")
            db.executescript(SCHEMA)

    @contextmanager
    def _connect(self):
        db = sqlite3.connect(self.path, timeout=5)
        try:
            db.row_factory = sqlite3.Row
            db.execute("PRAGMA foreign_keys=ON")
            # An extra limit below the disk budget, independent of application quota calculations.
            page_size = db.execute("PRAGMA page_size").fetchone()[0]
            db.execute(f"PRAGMA max_page_count={512 * 1024 * 1024 // page_size}")
            yield db
        finally:
            db.close()

    def expire(self):
        now = int(self.clock())
        with self._connect() as db, db:
            db.execute("BEGIN IMMEDIATE")
            db.execute("DELETE FROM pairing WHERE expires<=?", (now,))
            db.execute("DELETE FROM nearby_pairing WHERE expires<=?", (now,))
            db.execute("DELETE FROM admission WHERE expires<=?", (now,))
            db.execute("DELETE FROM messages WHERE expires<=?", (now,))
            db.execute("DELETE FROM accounts WHERE active<=?", (now - ACCOUNT_INACTIVE_SECONDS,))
            db.execute("PRAGMA incremental_vacuum(32)")

    @staticmethod
    def _admit(db, source, op, now, cap, window):
        # Trust socket metadata only; deployments may share a proxy-wide quota.
        period = now // window
        key = f"{op}:{source}:{period}"
        db.execute("DELETE FROM admission WHERE expires<=?", (now,))
        if db.execute("SELECT COUNT(*) FROM admission").fetchone()[0] >= 2048:
            raise AccountError(429, "Account service is busy; try again later")
        db.execute("""INSERT INTO admission VALUES(?,1,?) ON CONFLICT(bucket)
                      DO UPDATE SET count=count+1""", (key, (period + 1) * window))
        if db.execute("SELECT count FROM admission WHERE bucket=?", (key,)).fetchone()[0] > cap:
            raise AccountError(429, "Too many account requests; try again later")

    def dispatch(self, op, body, auth="", source="local"):
        if not isinstance(body, dict):
            raise AccountError(400, "Expected a JSON object")
        if op not in {"create", "pair/start", "pair/request", "pair/pending", "pair/approve",
                      "pair/claim", "pair/nearby/start", "pair/nearby/request", "pair/nearby/approve",
                      "pair/nearby/claim", "pair/nearby/cancel", "signout", "state", "profile", "route", "revoke", "lookup",
                      "send", "sync", "ack", "retry", "heartbeat", "cancel", "mutate", "mutation/ack",
                      "device/lan-identity", "tasks/list", "tasks/put"}:
            raise AccountError(404, "Account endpoint not found")
        now = int(self.clock())
        try:
            with self._connect() as db, db:
                db.execute("BEGIN IMMEDIATE")
                # Commit admission before validating credentials/code, so invalid requests count.
                if op in ("create", "pair/request", "pair/claim", "pair/nearby/request", "pair/nearby/claim"):
                    cap, interval = (16, 3600) if op == "create" else (80, 60)
                    self._admit(db, source, op, now, cap, interval)
                    db.commit()
                    db.execute("BEGIN IMMEDIATE")
                    if op == "create":
                        return self._create(db, body, now)
                    if op == "pair/request":
                        return self._request(db, body, now)
                    if op == "pair/nearby/request":
                        return self._nearby_request(db, body, now)
                    if op == "pair/nearby/claim":
                        return self._nearby_claim(db, body, now)
                    return self._claim(db, body, now)
                actor = self._authenticate(db, auth, now, body.get("version") if op in ("state", "heartbeat", "sync") else None)
                if op == "state" or op == "heartbeat":
                    return self._state(db, actor["account"], now, private=True)
                if op == "device/lan-identity":
                    return self._bind_lan_identity(db, body, actor, now)
                if op == "tasks/list":
                    return self._tasks(db, actor["account"])
                if op == "tasks/put":
                    return self._put_task(db, body, actor["account"])
                if op == "lookup":
                    aid = body.get("account_id")
                    if not _match(aid, IDENTIFIER_RE):
                        raise AccountError(404, "Contact not found")
                    return self._state(db, aid, now)
                if op == "profile":
                    return self._profile(db, body, actor, now)
                if op == "route":
                    return self._route(db, body, actor, now)
                if op == "revoke":
                    return self._revoke(db, body, actor, now)
                if op == "signout":
                    self._remove_device(db, actor["account"], actor["id"])
                    return {"ok": True}
                if op == "pair/nearby/start":
                    return self._nearby_start(db, body, actor, now)
                if op == "pair/nearby/approve":
                    return self._nearby_approve(db, body, actor, now)
                if op == "pair/nearby/cancel":
                    invite = body.get("invite")
                    if not _match(invite, TOKEN_RE):
                        raise AccountError(400, "Invalid Nearby invitation")
                    db.execute("DELETE FROM nearby_pairing WHERE issuer=? AND invite=?",
                               (actor["id"], _digest(invite)))
                    return {"ok": True}
                if op == "pair/start":
                    return self._start(db, actor, now)
                if op == "pair/pending":
                    return self._pending(db, actor, now)
                if op == "pair/approve":
                    return self._approve(db, body, actor, now)
                if op == "send":
                    return self._send(db, body, actor, now)
                if op == "sync":
                    return self._sync(db, actor, now, body.get("mutations") is True)
                if op == "ack":
                    return self._ack(db, body, actor, now)
                if op == "mutate":
                    return self._mutate(db, body, actor, now)
                if op == "mutation/ack":
                    return self._mutation_ack(db, body, actor, now)
                if op == "retry":
                    return self._retry(db, body, actor, now)
                return self._cancel(db, body, actor)
        except sqlite3.Error:
            raise AccountError(503, "Account storage temporarily unavailable") from None

    @staticmethod
    def _authenticate(db, auth, now, version=None):
        match = re.fullmatch(r"Bearer ([A-Za-z0-9_-]{43})", auth or "")
        if not match:
            raise AccountError(401, "Device authentication required")
        row = db.execute("SELECT * FROM devices WHERE token=?", (_digest(match[1]),)).fetchone()
        if row is None:
            raise AccountError(401, "Device authentication required")
        if version is not None:
            _string(version, 48, "app version", empty=True)
        changed = version is not None and version != row["version"]
        if changed or now - row["seen"] >= 2:
            db.execute("UPDATE devices SET seen=?,version=? WHERE id=?",
                       (now, version if changed else row["version"], row["id"]))
            db.execute("UPDATE accounts SET active=?,revision=revision+? WHERE id=?",
                       (now, int(changed), row["account"]))
        return row

    @staticmethod
    def _enroll(db, account, fields, now):
        if db.execute("SELECT COUNT(*) FROM devices WHERE account=?", (account,)).fetchone()[0] >= MAX_DEVICES:
            raise AccountError(409, "Device limit reached; remove an unused device first")
        device, token = str(uuid4()), secrets.token_urlsafe(32)
        db.execute("""INSERT INTO devices(id,account,token,name,kind,version,seen)
                      VALUES(?,?,?,?,?,?,?)""", (device, account, _digest(token), *fields, now))
        db.execute("UPDATE accounts SET revision=revision+1,active=? WHERE id=?", (now, account))
        return {"account_id": account, "device_id": device, "token": token}

    def _create(self, db, body, now):
        key = body.get("enrollment_key")
        if self.enrollment and (not _match(key, TOKEN_RE) or
                not hmac.compare_digest(self.enrollment, _digest(key))):
            raise AccountError(403, "This account service requires an enrollment key")
        name = _string(body.get("name"), 160, "profile name")
        fields = _identity_fields(body)
        if db.execute("SELECT COUNT(*) FROM accounts").fetchone()[0] >= MAX_ACCOUNTS:
            raise AccountError(503, "This account service has reached capacity")
        aid = str(uuid4())
        db.execute("INSERT INTO accounts(id,name,active) VALUES(?,?,?)", (aid, name, now))
        return self._enroll(db, aid, fields, now)

    @staticmethod
    def _start(db, actor, now):
        code = "".join(secrets.choice(PAIR_CHARS) for _ in range(12))
        # One outstanding code per trusted device. A new code invalidates its previous request.
        db.execute("DELETE FROM pairing WHERE issuer=?", (actor["id"],))
        db.execute("INSERT INTO pairing(code,issuer,expires) VALUES(?,?,?)",
                   (_digest(code), actor["id"], now + PAIR_SECONDS))
        return {"code": code, "expires_in": PAIR_SECONDS}

    @staticmethod
    def _request(db, body, now):
        code = body.get("code")
        fields = _identity_fields(body)
        if not _match(code, CODE_RE):
            raise AccountError(404, "Pairing code expired or unavailable")
        req, claim = str(uuid4()), secrets.token_urlsafe(32)
        changed = db.execute("""UPDATE pairing SET request=?,claim=?,name=?,kind=?,version=?
                              WHERE code=? AND expires>? AND request IS NULL""",
                             (req, _digest(claim), *fields, _digest(code), now)).rowcount
        if not changed:
            raise AccountError(404, "Pairing code expired or unavailable")
        return {"request_id": req, "claim_secret": claim}

    @staticmethod
    def _pending(db, actor, now):
        rows = db.execute("""SELECT request as request_id,name as device_name,kind as device_type,
                             version,expires FROM pairing WHERE issuer=? AND request IS NOT NULL
                             AND approved=0 AND expires>?""", (actor["id"], now))
        return {"requests": [dict(row) for row in rows]}

    @staticmethod
    def _approve(db, body, actor, now):
        req = body.get("request_id")
        if not _match(req, IDENTIFIER_RE) or not db.execute(
            "UPDATE pairing SET approved=1 WHERE issuer=? AND request=? AND expires>?",
            (actor["id"], req, now)
        ).rowcount:
            raise AccountError(404, "Pairing request unavailable")
        return {"ok": True}

    def _claim(self, db, body, now):
        req, claim = body.get("request_id"), body.get("claim_secret")
        row = None
        if _match(req, IDENTIFIER_RE) and _match(claim, TOKEN_RE):
            row = db.execute("""SELECT p.*,d.account FROM pairing p JOIN devices d ON d.id=p.issuer
                               WHERE p.request=? AND p.expires>?""", (req, now)).fetchone()
        if row is None or not hmac.compare_digest(row["claim"], _digest(claim)):
            raise AccountError(404, "Pairing request unavailable")
        if not row["approved"]:
            raise AccountError(409, "Waiting for approval from the linked device")
        result = self._enroll(db, row["account"], (row["name"], row["kind"], row["version"]), now)
        db.execute("DELETE FROM pairing WHERE request=?", (req,))
        return result

    @staticmethod
    def _nearby_start(db, body, actor, now):
        name = _string(body.get("name"), 160, "profile name")
        account_name = db.execute("SELECT name FROM accounts WHERE id=?", (actor["account"],)).fetchone()[0]
        if actor["kind"] != "pc" or name != account_name:
            raise AccountError(422, "The computer's account and Nearby names must match")
        invite = secrets.token_urlsafe(32)
        db.execute("DELETE FROM nearby_pairing WHERE issuer=?", (actor["id"],))
        db.execute("INSERT INTO nearby_pairing(issuer,invite,expires) VALUES(?,?,?)",
                   (actor["id"], _digest(invite), now + PAIR_SECONDS))
        return {"invite": invite, "expires_in": PAIR_SECONDS}

    @staticmethod
    def _nearby_request(db, body, now):
        invite, pin = body.get("invite"), body.get("pin")
        name, kind, version = _identity_fields(body)
        if not _match(invite, TOKEN_RE) or not _match(pin, PIN_RE) or kind != "phone":
            raise AccountError(404, "Nearby invitation is unavailable")
        req, claim = str(uuid4()), secrets.token_urlsafe(32)
        changed = db.execute("""UPDATE nearby_pairing SET request=?,claim=?,pin=?,phone_name=?,phone_version=?
                               WHERE invite=? AND expires>? AND request IS NULL
                                 AND issuer IN (SELECT d.id FROM devices d JOIN accounts a ON a.id=d.account
                                                WHERE d.kind='pc' AND a.name=?)""",
                             (req, _digest(claim), _digest(req + pin), name, version,
                              _digest(invite), now, name)).rowcount
        if not changed:
            raise AccountError(404, "Nearby invitation expired, is in use, or profile names do not match")
        return {"request_id": req, "claim_secret": claim}

    @staticmethod
    def _nearby_approve(db, body, actor, now):
        pin = body.get("pin")
        if not _match(pin, PIN_RE):
            raise AccountError(400, "Enter exactly six digits")
        row = db.execute("""SELECT p.*,a.name FROM nearby_pairing p JOIN devices d ON d.id=p.issuer
                            JOIN accounts a ON a.id=d.account
                            WHERE p.issuer=? AND p.expires>?""", (actor["id"], now)).fetchone()
        if row is None or row["tries"] >= NEARBY_PAIR_ATTEMPTS or row["phone_name"] not in (None, row["name"]):
            raise AccountError(410, "Nearby pairing expired or is locked")
        if row["request"] is None:
            raise AccountError(409, "Waiting for the phone to accept the invitation")
        if not hmac.compare_digest(row["pin"], _digest(row["request"] + pin)):
            db.execute("UPDATE nearby_pairing SET tries=tries+1 WHERE issuer=?", (actor["id"],))
            # Make the failed attempt durable before raising the public error.
            db.commit()
            raise AccountError(422 if row["tries"] + 1 < NEARBY_PAIR_ATTEMPTS else 410,
                               "Incorrect code" if row["tries"] + 1 < NEARBY_PAIR_ATTEMPTS else "Nearby pairing is locked")
        db.execute("UPDATE nearby_pairing SET approved=1 WHERE issuer=?", (actor["id"],))
        return {"ok": True}

    def _nearby_claim(self, db, body, now):
        req, claim = body.get("request_id"), body.get("claim_secret")
        row = None
        if _match(req, IDENTIFIER_RE) and _match(claim, TOKEN_RE):
            row = db.execute("""SELECT p.*,d.account,a.name FROM nearby_pairing p JOIN devices d ON d.id=p.issuer
                               JOIN accounts a ON a.id=d.account WHERE p.request=? AND p.expires>?""",
                             (req, now)).fetchone()
        if (row is None or row["phone_name"] != row["name"] or row["tries"] >= NEARBY_PAIR_ATTEMPTS
                or not hmac.compare_digest(row["claim"], _digest(claim))):
            raise AccountError(404, "Nearby pairing request unavailable")
        if not row["approved"]:
            raise AccountError(409, "Waiting for the computer to confirm the code")
        result = self._enroll(db, row["account"], (row["phone_name"], "phone", row["phone_version"]), now)
        db.execute("DELETE FROM nearby_pairing WHERE request=?", (req,))
        return result

    @staticmethod
    def _primary(account, devices):
        explicit = account["preferred"]
        return (next((d for d in devices if d["id"] == explicit), None)
                or next((d for d in devices if d["kind"] == "pc"), None)
                or next((d for d in devices if d["kind"] == "phone"), None))

    def _state(self, db, aid, now, private=False):
        a = db.execute("SELECT * FROM accounts WHERE id=?", (aid,)).fetchone()
        if not a:
            raise AccountError(404, "Contact not found")
        devices = db.execute("SELECT * FROM devices WHERE account=? ORDER BY seq", (aid,)).fetchall()
        primary = self._primary(a, devices)
        result = {"account_id": aid, "profile": {"name": a["name"], "avatar": a["avatar"]},
                  "revision": a["revision"],
                  "devices": [({"device_id": d["id"], "device_name": d["name"]} if private else {})
                              | {"device_type": d["kind"], "version": d["version"],
                                 "online": now - d["seen"] < PRESENCE_SECONDS,
                                 "last_seen": d["seen"]} for d in devices]}
        if private:
            identities = db.execute("""SELECT i.device,i.fingerprint FROM device_lan_identity AS i
                JOIN devices AS d ON i.device=d.id WHERE d.account=?""", (aid,)).fetchall()
            result["lan_identities"] = {row["device"]: row["fingerprint"] for row in identities}
            result["preferred_device"] = primary["id"] if primary else ""
            result["preferred_explicit"] = bool(a["preferred"])
        return result

    def _bind_lan_identity(self, db, body, actor, now):
        fingerprint = body.get("fingerprint")
        # Never accept an account ID or a target device ID in this request;
        # the authenticated credential can only register its own binding.
        if set(body) != {"fingerprint"} or not _match(fingerprint, FINGERPRINT_RE):
            raise AccountError(400, "Invalid local device identity")
        old = db.execute("SELECT fingerprint FROM device_lan_identity WHERE device=?",
                         (actor["id"],)).fetchone()
        if old is not None and old["fingerprint"] != fingerprint:
            raise AccountError(409, "Local identity changed; revoke and re-link this device")
        if old is None:
            duplicate = db.execute("""SELECT 1 FROM device_lan_identity AS i
                JOIN devices AS d ON i.device=d.id WHERE d.account=? AND i.fingerprint=?""",
                (actor["account"], fingerprint)).fetchone()
            if duplicate:
                raise AccountError(409, "Local identity already belongs to another device")
            db.execute("INSERT INTO device_lan_identity(device,fingerprint) VALUES(?,?)",
                       (actor["id"], fingerprint))
            db.execute("UPDATE accounts SET revision=revision+1 WHERE id=?", (actor["account"],))
        return self._state(db, actor["account"], now, private=True)

    @staticmethod
    def _task_row(row):
        return {"id": row["id"], "revision": row["revision"], "title": row["title"],
                "due_utc_ms": row["due_utc_ms"], "done": bool(row["done"]),
                "deleted": bool(row["deleted"])}

    def _tasks(self, db, aid):
        rows = db.execute("SELECT * FROM private_tasks WHERE account=? ORDER BY id", (aid,))
        return {"tasks": [self._task_row(row) for row in rows]}

    def _put_task(self, db, body, aid):
        required = {"id", "base_revision", "title", "due_utc_ms", "done", "deleted"}
        if not required <= body.keys() or body.keys() - (required | {"restore"}):
            raise AccountError(400, "Invalid task request")
        task_id = body["id"]
        base = body["base_revision"]
        due = body["due_utc_ms"]
        done, deleted = body["done"], body["deleted"]
        restore = body.get("restore", False)
        if (not _match(task_id, IDENTIFIER_RE) or type(base) is not int or not 0 <= base <= 2147483647
                or type(done) is not bool or type(deleted) is not bool or type(restore) is not bool
                or (due is not None and (type(due) is not int or not -62135596800000 <= due <= 253402214400000
                                         or due % 86400000))):
            raise AccountError(400, "Invalid task identity, revision or due date")
        title = _string(body["title"], MAX_TASK_TITLE, "task title")
        fields = {"title": title, "due_utc_ms": due, "done": done, "deleted": deleted}
        row = db.execute("SELECT * FROM private_tasks WHERE account=? AND id=?", (aid, task_id)).fetchone()
        if row is None:
            if base or deleted or restore:
                raise AccountError(409, "Task does not exist in this account")
            count = db.execute("SELECT COUNT(*) FROM private_tasks WHERE account=?", (aid,)).fetchone()[0]
            if count >= MAX_TASK_ROWS:
                raise AccountError(409, "This account has reached its task history limit")
            revision = 1
            db.execute("INSERT INTO private_tasks VALUES (?, ?, ?, ?, ?, ?, ?)",
                       (aid, task_id, revision, title, due, done, deleted))
        else:
            current = self._task_row(row)
            # Treat a repeated identical request as a success without making a
            # second revision, including when a previous reply was lost.
            if base <= current["revision"] and all(current[k] == v for k, v in fields.items()):
                return {"applied": True, "task": current}
            if base != current["revision"] or (current["deleted"] and not restore):
                return {"applied": False, "task": current}
            if restore and (not current["deleted"] or deleted):
                raise AccountError(400, "Explicit restore requires the current deleted revision")
            if deleted:
                fields.update(title=current["title"], due_utc_ms=current["due_utc_ms"], done=current["done"])
            revision = current["revision"] + 1
            if revision > 2147483647:
                raise AccountError(409, "Task revision limit reached")
            db.execute("""UPDATE private_tasks SET revision=?,title=?,due_utc_ms=?,done=?,deleted=?
                          WHERE account=? AND id=?""",
                       (revision, fields["title"], fields["due_utc_ms"], fields["done"], deleted, aid, task_id))
        return {"applied": True, "task": {"id": task_id, "revision": revision} | fields}

    def _profile(self, db, body, actor, now):
        name = _string(body.get("name"), 160, "profile name")
        aid = actor["account"]
        if "avatar" in body:
            avatar = body["avatar"]
            if avatar != "":
                raw = _binary(avatar, 128 * 1024, "avatar")
                w, h = _avatar_size(raw)
                if not (1 <= w <= 1024 and 1 <= h <= 1024):
                    raise AccountError(400, "Avatar must be a PNG or JPEG up to 1024 pixels per side")
            db.execute("UPDATE accounts SET name=?,avatar=?,revision=revision+1 WHERE id=?", (name, avatar, aid))
        else:
            db.execute("UPDATE accounts SET name=?,revision=revision+1 WHERE id=?", (name, aid))
        return self._state(db, aid, now, private=True)

    def _route(self, db, body, actor, now):
        preferred = body.get("preferred_device")
        aid = actor["account"]
        if preferred != "" and (not _match(preferred, IDENTIFIER_RE)
                or db.execute("SELECT 1 FROM devices WHERE id=? AND account=?", (preferred, aid)).fetchone() is None):
            raise AccountError(400, "Preferred device must belong to this account")
        db.execute("UPDATE accounts SET preferred=?,revision=revision+1 WHERE id=?", (preferred or None, aid))
        return self._state(db, aid, now, private=True)

    def _revoke(self, db, body, actor, now):
        dev = body.get("device_id")
        aid = actor["account"]
        if not _match(dev, IDENTIFIER_RE) or dev == actor["id"]:
            raise AccountError(400, "Select another linked device to revoke")
        self._remove_device(db, aid, dev)
        return self._state(db, aid, now, private=True)

    @staticmethod
    def _remove_device(db, aid, dev):
        if not db.execute("DELETE FROM devices WHERE id=? AND account=?", (dev, aid)).rowcount:
            raise AccountError(404, "Linked device not found")
        db.execute("""UPDATE accounts SET preferred=CASE WHEN preferred=? THEN NULL ELSE preferred END,
                      revision=revision+1 WHERE id=?""", (dev, aid))

    @staticmethod
    def _status(message, now):
        if message["seen"]:
            return "seen"
        if message["delivered"]:
            return "delivered"
        if message["kind"] == "file" and now >= message["deadline"]:
            return "failed"
        return "queued"

    def _send(self, db, body, actor, now):
        sender = actor["account"]
        recipient, item, kind = body.get("to_account"), body.get("id"), body.get("kind")
        if not _match(recipient, IDENTIFIER_RE) or not _match(item, ITEM_RE) or kind not in KINDS:
            raise AccountError(400, "Invalid recipient, message ID, or message type")
        if db.execute("SELECT 1 FROM accounts WHERE id=?", (recipient,)).fetchone() is None:
            raise AccountError(404, "Contact not found")
        target = body.get("target_device", "")
        if target != "" and (sender != recipient or kind != "file" or not _match(target, IDENTIFIER_RE)
            or db.execute("SELECT 1 FROM devices WHERE id=? AND account=?", (target, sender)).fetchone() is None):
            raise AccountError(400, "A device target is allowed only for a file to your own linked device")
        data = body.get("body")
        if kind == "text":
            _string(data, 16384, "message", multiline=True)
            filename = ""
        else:
            filename = _filename(body.get("filename"))
            raw = _binary(data, MAX_BINARY, "attachment")
            if kind == "voice" and not filename.lower().endswith((".wav", ".m4a", ".ogg", ".opus", ".aac", ".mp3")):
                raise AccountError(400, "Invalid voice-note filename")
            if not raw:
                raise AccountError(400, "Attachment is empty")
        reply = body.get("reply_to", "")
        if reply != "" and (kind != "text" or not _match(reply, ITEM_RE) or reply == item):
            raise AccountError(400, "Invalid reply reference")
        size = len(data.encode("utf-8"))
        identity = [recipient, kind, data, filename, target]
        # Keep legacy unquoted sends byte-for-byte compatible.
        if reply:
            identity.append(reply)
        digest = hashlib.sha256(json.dumps(identity,
                                          ensure_ascii=False).encode("utf-8")).digest()
        old = db.execute("SELECT * FROM messages WHERE sender=? AND id=?", (sender, item)).fetchone()
        if old is not None:
            if not hmac.compare_digest(old["hash"], digest):
                raise AccountError(409, "Message ID already used for a different payload")
            return {"status": self._status(old, now)}
        if reply:
            options = db.execute("""SELECT m.sender FROM messages m
                         LEFT JOIN message_mutations x ON x.sender=m.sender AND x.id=m.id
                         WHERE m.id=? AND m.expires>? AND coalesce(x.deleted,0)=0
                           AND m.explicit_target IS NULL
                           AND ((m.sender=? AND m.recipient=?) OR (m.sender=? AND m.recipient=?))
                         LIMIT 2""", (reply, now, sender, recipient, recipient, sender)).fetchall()
            if len(options) != 1:
                raise AccountError(404, "Quoted message is unavailable in this conversation")
        for sql, args, max_items, max_bytes in (
            ("SELECT COUNT(*),COALESCE(SUM(size),0) FROM messages", (), MAX_GLOBAL_ITEMS, MAX_GLOBAL_BYTES),
            ("SELECT COUNT(*),COALESCE(SUM(size),0) FROM messages WHERE sender=?", (sender,), MAX_ACCOUNT_ITEMS, MAX_ACCOUNT_BYTES),
            ("SELECT COUNT(*),COALESCE(SUM(size),0) FROM messages WHERE recipient=?", (recipient,), MAX_ACCOUNT_ITEMS, MAX_ACCOUNT_BYTES)):
            count, total = tuple(db.execute(sql, args).fetchone())
            if count >= max_items or total + size > max_bytes:
                raise AccountError(429, "Account mailbox quota reached")
        db.execute("""INSERT INTO messages(sender,id,recipient,kind,body,filename,size,hash,explicit_target,
                      created,deadline,expires,delivered) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)""",
                   (sender, item, recipient, kind, data, filename, size, digest, target or None,
                    now, now + FILE_TIMEOUT, now + RETENTION_SECONDS, int(sender == recipient and not target)))
        if reply:
            db.execute("INSERT INTO message_replies VALUES(?,?,?)", (sender, item, reply))
        return {"status": "delivered" if sender == recipient and not target else "queued"}

    def _file_destination(self, db, row, devices, primary, actor, now):
        # Once the body has been exposed to a device, keep that assignment. If it later
        # loses its ACK, retrying this ID on a different device could make a second copy.
        if row["claimed"]:
            return row["claimed"]
        if row["explicit_target"]:
            return row["explicit_target"]
        def online(d):
            return d["id"] == actor["id"] or now - d["seen"] < PRESENCE_SECONDS
        if primary and online(primary):
            return primary["id"]
        return next((d["id"] for d in devices if d["kind"] == "phone" and online(d)), None)

    @staticmethod
    def _mutation_event(row):
        return {"id": row["id"], "from_account": row["sender"], "to_account": row["recipient"],
                "revision": row["revision"], "deleted": bool(row["deleted"]),
                "text": "" if row["deleted"] else row["body"]}

    def _mutate(self, db, body, actor, now):
        sender, item, op = actor["account"], body.get("id"), body.get("operation")
        base = body.get("revision")
        if not _match(item, ITEM_RE) or op not in ("edit", "delete") or type(base) is not int or not 0 <= base <= 1000000:
            raise AccountError(400, "Invalid message change")
        row = db.execute("""SELECT m.*,coalesce(x.revision,0) revision,coalesce(x.deleted,0) deleted
                            FROM messages m LEFT JOIN message_mutations x ON x.sender=m.sender AND x.id=m.id
                            WHERE m.sender=? AND m.id=? AND m.expires>?""", (sender, item, now)).fetchone()
        if row is None:
            raise AccountError(404, "Message not available for editing")
        if row["deleted"]:
            if op == "delete":
                return self._mutation_event(row)
            raise AccountError(409, "Message was already deleted")
        if row["revision"] != base or base >= 1000000:
            raise AccountError(409, "Message changed; sync and try again")
        content = ""
        if op == "edit":
            if row["kind"] != "text":
                raise AccountError(400, "Only text messages can be edited")
            content = _string(body.get("text"), 16384, "message", multiline=True)
        amount = len(content.encode("utf-8"))
        delta = amount - row["size"]
        if delta > 0:
            for sql, args, limit in (
                ("SELECT COALESCE(SUM(size),0) FROM messages", (), MAX_GLOBAL_BYTES),
                ("SELECT COALESCE(SUM(size),0) FROM messages WHERE sender=?", (sender,), MAX_ACCOUNT_BYTES),
                ("SELECT COALESCE(SUM(size),0) FROM messages WHERE recipient=?", (row["recipient"],), MAX_ACCOUNT_BYTES),
            ):
                if db.execute(sql, args).fetchone()[0] + delta > limit:
                    raise AccountError(429, "Account mailbox quota reached")
        # Preserve the original hash for send-retry idempotence; the row is a
        # tombstone until normal retention expires and cannot be re-sent.
        db.execute("UPDATE messages SET body=?,size=? WHERE sender=? AND id=?",
                   (content, amount, sender, item))
        db.execute("""INSERT INTO message_mutations VALUES(?,?,?,?)
                      ON CONFLICT(sender,id) DO UPDATE SET revision=excluded.revision,deleted=excluded.deleted""",
                   (sender, item, base + 1, int(op == "delete")))
        return self._mutation_event(dict(id=item, sender=sender, recipient=row["recipient"],
                                         revision=base + 1, deleted=op == "delete", body=content))

    @staticmethod
    def _mutation_ack(db, body, actor, now):
        items = body.get("items")
        if not isinstance(items, list) or not 1 <= len(items) <= 12:
            raise AccountError(400, "Invalid mutation acknowledgments")
        for item in items:
            if not isinstance(item, dict):
                raise AccountError(400, "Invalid mutation acknowledgment")
            sender, mid, rev = item.get("from_account"), item.get("id"), item.get("revision")
            if not _match(sender, IDENTIFIER_RE) or not _match(mid, ITEM_RE) or type(rev) is not int or not 1 <= rev <= 1000000:
                raise AccountError(400, "Invalid mutation acknowledgment")
            db.execute("""INSERT INTO mutation_acks(sender,id,device,revision)
                          SELECT m.sender,m.id,?,? FROM messages m JOIN message_mutations x
                          ON x.sender=m.sender AND x.id=m.id
                          WHERE m.sender=? AND m.id=? AND m.expires>? AND x.revision>=?
                            AND (m.sender=? OR m.recipient=?)
                          ON CONFLICT(sender,id,device) DO UPDATE SET revision=MAX(revision,excluded.revision)""",
                       (actor["id"], rev, sender, mid, now, rev, actor["account"], actor["account"]))
        return {"ok": True}

    def _sync(self, db, actor, now, include_mutations=False):
        aid, dev = actor["account"], actor["id"]
        acct = db.execute("SELECT * FROM accounts WHERE id=?", (aid,)).fetchone()
        devices = db.execute("SELECT * FROM devices WHERE account=? ORDER BY seq", (aid,)).fetchall()
        primary = self._primary(acct, devices)
        # Separate inbound and outbound scans; acknowledged batches disappear on next call.
        # Allow scans past files targeted to another device so they cannot starve this inbox.
        rows = db.execute("""SELECT m.sender,m.id,m.recipient,m.kind,m.filename,m.size,m.claimed,m.explicit_target,
                             m.created,m.deadline,m.delivered,m.seen,s.name from_name,t.name to_name,
                             coalesce(x.revision,0) revision,p.reply_to,
                             CASE WHEN m.kind='text' THEN 0
                                  WHEN substr(m.body,-2)='==' THEN m.size*3/4-2
                                  WHEN substr(m.body,-1)='=' THEN m.size*3/4-1
                                  ELSE m.size*3/4 END AS file_bytes,
                             a_in.device has_in,a_out.device has_out
                             FROM messages m JOIN accounts s ON s.id=m.sender JOIN accounts t ON t.id=m.recipient
                             LEFT JOIN message_mutations x ON x.sender=m.sender AND x.id=m.id
                             LEFT JOIN message_replies p ON p.sender=m.sender AND p.id=m.id
                             LEFT JOIN acknowledgments a_in ON a_in.sender=m.sender AND a_in.id=m.id
                               AND a_in.device=? AND a_in.direction='incoming'
                             LEFT JOIN acknowledgments a_out ON a_out.sender=m.sender AND a_out.id=m.id
                               AND a_out.device=? AND a_out.direction='outgoing'
                             WHERE (m.recipient=? OR m.sender=?) AND m.expires>? AND coalesce(x.deleted,0)=0
                             ORDER BY m.created,m.sender,m.id""",
                          (dev, dev, aid, aid, now)).fetchall()
        mutations = []
        if include_mutations:
            changes = db.execute("""SELECT m.sender,m.id,m.recipient,m.body,x.revision,x.deleted
                                  FROM message_mutations x JOIN messages m ON m.sender=x.sender AND m.id=x.id
                                  LEFT JOIN mutation_acks a ON a.sender=x.sender AND a.id=x.id AND a.device=?
                                  WHERE (m.sender=? OR m.recipient=?) AND m.expires>? AND coalesce(a.revision,0)<x.revision
                                  ORDER BY m.created,m.sender,m.id LIMIT 12""", (dev, aid, aid, now))
            mutations = [self._mutation_event(row) for row in changes]
        messages, receipts, read_receipts = [], [], []
        approx = 256 * 1024 + len(json.dumps(mutations, ensure_ascii=False).encode("utf-8"))
        for row in rows:
            saved = row["sender"] == row["recipient"] and not row["explicit_target"]
            # Saved Messages is one outgoing item per linked device, not
            # two copies or an unread notification from your own account.
            inbound = not saved and row["recipient"] == aid and not row["has_in"]
            outbound = row["sender"] == aid and not row["has_out"]
            if row["recipient"] == aid and row["seen"]:
                read_receipts.append({"id": row["id"], "from_account": row["sender"]})
            if row["sender"] == aid:
                receipts.append({"id": row["id"], "to_account": row["recipient"], "status": self._status(row, now)})
            if row["kind"] == "file":
                inbound = (inbound and now < row["deadline"] and not row["delivered"]
                           and self._file_destination(db, row, devices, primary, actor, now) == dev)
            for direction, include in (("incoming", inbound), ("outgoing", outbound)):
                if not include:
                    continue
                metadata_only = row["kind"] == "file" and direction == "outgoing" and not saved
                if len(messages) >= 24 or approx + (0 if metadata_only else row["size"]) + 2300 > MAX_REPLY_BODY:
                    continue
                data = "" if metadata_only else db.execute(
                    "SELECT body FROM messages WHERE sender=? AND id=?", (row["sender"], row["id"])).fetchone()[0]
                message = {"id": row["id"], "from_account": row["sender"], "from_name": row["from_name"],
                           "to_account": row["recipient"], "to_name": row["to_name"], "kind": row["kind"],
                           "body": data, "filename": row["filename"], "direction": direction,
                           "bytes": row["file_bytes"], "read": bool(row["seen"]),
                           "created_at": row["created"], "mutation_revision": row["revision"]}
                if row["reply_to"]:
                    message["reply_to"] = row["reply_to"]
                approx += len(json.dumps(message, ensure_ascii=False, separators=(",", ":")).encode("utf-8")) + 1
                if approx > MAX_REPLY_BODY:
                    break
                messages.append(message)
                if row["kind"] == "file" and direction == "incoming":
                    db.execute("UPDATE messages SET claimed=? WHERE sender=? AND id=?",
                               (dev, row["sender"], row["id"]))
        return {"messages": messages, "receipts": receipts, "read_receipts": read_receipts,
                "message_mutation_supported": True, "account_reply_supported": True, "mutations": mutations}

    def _ack(self, db, body, actor, now):
        from_aid, item, direction = body.get("from_account"), body.get("id"), body.get("direction", "incoming")
        read = body.get("read", False)
        if not _match(from_aid, IDENTIFIER_RE) or not _match(item, ITEM_RE) or direction not in ("incoming", "outgoing") or type(read) is not bool:
            raise AccountError(400, "Invalid acknowledgement")
        row = db.execute("SELECT * FROM messages WHERE sender=? AND id=? AND expires>?",
                         (from_aid, item, now)).fetchone()
        dev, aid = actor["id"], actor["account"]
        if (row is None or (direction == "outgoing" and row["sender"] != aid)
            or (direction == "incoming" and (row["recipient"] != aid
                or (row["kind"] == "file" and row["claimed"] != dev)))):
            raise AccountError(404, "Message not available to this device")
        db.execute("""INSERT INTO acknowledgments VALUES(?,?,?,?,?)
                      ON CONFLICT(sender,id,device,direction) DO UPDATE SET is_read=MAX(is_read,excluded.is_read)""",
                   (from_aid, item, dev, direction, int(read and direction == "incoming")))
        if direction == "incoming":
            db.execute("""UPDATE messages SET delivered=1,seen=MAX(seen,?) WHERE sender=? AND id=?""",
                       (int(read), from_aid, item))
        return {"ok": True}

    def _retry(self, db, body, actor, now):
        item = body.get("id")
        row = None
        if _match(item, ITEM_RE):
            row = db.execute("SELECT * FROM messages WHERE sender=? AND id=? AND expires>?",
                             (actor["account"], item, now)).fetchone()
        if row is None or row["kind"] != "file" or db.execute(
            "SELECT 1 FROM message_mutations WHERE sender=? AND id=? AND deleted=1",
            (actor["account"], item)).fetchone():
            raise AccountError(404, "Transfer not found")
        if row["delivered"]:
            return {"status": self._status(row, now)}
        if row["claimed"] and db.execute("SELECT 1 FROM devices WHERE id=?", (row["claimed"],)).fetchone() is None:
            raise AccountError(409, "Receiving device was unlinked after accepting the transfer; send again as a new transfer if appropriate")
        db.execute("UPDATE messages SET deadline=? WHERE sender=? AND id=?",
                   (now + FILE_TIMEOUT, actor["account"], item))
        return {"status": "queued"}

    @staticmethod
    def _cancel(db, body, actor):
        item = body.get("id")
        if not _match(item, ITEM_RE) or not db.execute(
             """DELETE FROM messages WHERE sender=? AND id=? AND claimed IS NULL AND delivered=0
                AND NOT EXISTS(SELECT 1 FROM message_mutations x WHERE x.sender=messages.sender
                               AND x.id=messages.id AND x.deleted=1)""",
             (actor["account"], item)).rowcount:
            raise AccountError(409, "Transfer is no longer cancellable")
        return {"ok": True}


class AccountHandler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        # Do not log account identifiers, pairing material, tokens, or request contents.
        pass

    def do_GET(self):
        if self.path == PREFIX + "healthz":
            self.reply(200, {"ok": True})
        else:
            self.reply(404, {"error": "Not found"})

    def do_POST(self):
        if not self.path.startswith(PREFIX):
            self.reply(404, {"error": "Not found"})
            return
        op = self.path[len(PREFIX):]
        public = op in ("create", "pair/request", "pair/claim", "pair/nearby/request", "pair/nearby/claim")
        lengths = self.headers.get_all("Content-Length", [])
        auth = self.headers.get_all("Authorization", [])
        try:
            if len(auth) > 1:
                raise AccountError(400, "Invalid authentication header")
            if not public and (not auth or not re.fullmatch(r"Bearer [A-Za-z0-9_-]{43}", auth[0])):
                raise AccountError(401, "Device authentication required")
            if (self.headers.get("Transfer-Encoding") or len(lengths) != 1
                    or not re.fullmatch(r"[0-9]{1,9}", lengths[0])):
                raise AccountError(400, "Invalid content length")
            count = int(lengths[0])
            limit = (4 * ((MAX_BINARY + 2) // 3) + 32 * 1024 if op == "send" else
                     192 * 1024 if op == "profile" else 8192)
            if not 0 < count <= limit:
                raise AccountError(413, "Request exceeds this endpoint's size limit")
            if self.headers.get_content_type() != "application/json":
                raise AccountError(415, "Expected application/json")
            deadline = time.monotonic() + 15
            raw = bytearray()
            while len(raw) < count:
                if time.monotonic() >= deadline:
                    raise AccountError(408, "Request body timed out")
                chunk = self.rfile.read1(min(65536, count - len(raw)))
                if not chunk:
                    raise AccountError(400, "Incomplete body")
                raw.extend(chunk)
            try:
                payload = json.loads(raw.decode("utf-8"))
            except (UnicodeError, ValueError, RecursionError):
                raise AccountError(400, "Invalid JSON") from None
            self.reply(200, self.server.accounts.dispatch(
                op, payload, auth[0] if auth else "", self.client_address[0]))
        except AccountError as error:
            self.reply(error.status, {"error": str(error)})
        except (TimeoutError, ConnectionError):
            self.close_connection = True

    def reply(self, status, value):
        body = json.dumps(value, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        if len(body) > 8 * 1024 * 1024:
            status, body = 503, b'{"error":"Account reply exceeds the limit"}'
        try:
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
        except (TimeoutError, ConnectionError):
            pass
        self.close_connection = True


class AccountServer(ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 24

    def __init__(self, address, accounts):
        if address[0] != "127.0.0.1":
            raise ValueError("account service must bind to loopback")
        self.accounts = accounts
        self.slots = threading.BoundedSemaphore(6)
        self.next_cleanup = time.monotonic() + 30
        super().__init__(address, AccountHandler)

    def get_request(self):
        conn, address = super().get_request()
        conn.settimeout(8)
        return conn, address

    def process_request(self, request, address):
        if not self.slots.acquire(blocking=False):
            try:
                request.settimeout(.25)
                request.sendall(b"HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\n"
                                b"Content-Length: 0\r\n\r\n")
            except socket.error:
                pass
            finally:
                self.shutdown_request(request)
            return
        try:
            super().process_request(request, address)
        except BaseException:
            self.slots.release()
            raise

    def process_request_thread(self, request, address):
        try:
            super().process_request_thread(request, address)
        finally:
            self.slots.release()

    def service_actions(self):
        if time.monotonic() >= self.next_cleanup:
            self.next_cleanup = time.monotonic() + 30
            try:
                self.accounts.expire()
            except sqlite3.Error:
                # A transient busy disk should not stop the listener.
                pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--database", type=Path, required=True, help="SQLite path inside a private service-owned directory")
    parser.add_argument("--port", type=int, default=8766, help="loopback TCP port (default: 8766)")
    parser.add_argument("--enrollment-key-file", type=Path, help="private file with a URL-safe 32-byte enrollment key")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("port must be 1–65535")
    key = None
    if args.enrollment_key_file is not None:
        try:
            info = args.enrollment_key_file.stat()
            if (not stat.S_ISREG(info.st_mode) or info.st_size > 64
                    or (os.name == "posix" and info.st_mode & 0o007)):
                raise ValueError()
            key = args.enrollment_key_file.read_text(encoding="ascii").strip()
            if not _match(key, TOKEN_RE):
                raise ValueError()
        except (OSError, ValueError):
            parser.error("cannot read private enrollment key; expected a 43-character URL-safe key")
    try:
        accounts = AccountService(args.database, enrollment_key=key)
    except (OSError, ValueError, sqlite3.Error):
        parser.error("cannot open account database in a private service-owned directory")
    with AccountServer(("127.0.0.1", args.port), accounts) as server:
        print(f"Nearline account service listening on 127.0.0.1:{args.port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
