"""Loopback HTTP integration checks for the optional Nearline account API."""
import base64
from http.client import HTTPConnection
import json
from pathlib import Path
import secrets
from tempfile import TemporaryDirectory
from threading import Thread
import unittest
from unittest.mock import patch

from account_service import (AccountServer, AccountService, FILE_TIMEOUT, MAX_BINARY,
                             PAIR_SECONDS, PREFIX, PRESENCE_SECONDS, RETENTION_SECONDS)

DEV = {"device_name": "Laptop", "device_type": "pc", "version": "1.4.0"}


class AccountHTTPTests(unittest.TestCase):
    def setUp(self):
        self.dir = TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.now = 1800000000
        self.path = Path(self.dir.name) / "accounts.sqlite3"
        self.key = secrets.token_urlsafe(32)
        self.start_server()
        self.addCleanup(self.stop_server)

    def start_server(self):
        self.service = AccountService(self.path, clock=lambda: self.now, enrollment_key=self.key)
        self.server = AccountServer(("127.0.0.1", 0), self.service)
        self.thread = Thread(target=self.server.serve_forever, kwargs={"poll_interval": .025})
        self.thread.start()

    def stop_server(self):
        self.server.shutdown()
        self.thread.join(timeout=3)
        self.server.server_close()

    def call(self, endpoint, body=None, actor=None, status=200, *, headers=None, raw=None):
        params = {"Content-Type": "application/json"} | (headers or {})
        if actor is not None:
            params["Authorization"] = "Bearer " + actor["token"]
        data = json.dumps(body or {}, ensure_ascii=False).encode("utf-8") if raw is None else raw
        connection = HTTPConnection("127.0.0.1", self.server.server_port, timeout=5)
        try:
            connection.request("POST", PREFIX + endpoint, data, params)
            response = connection.getresponse()
            result = json.loads(response.read())
            self.assertEqual(status, response.status, result)
            return result
        finally:
            connection.close()

    def create(self, name, kind="pc", label="Laptop", key=None, status=200):
        return self.call("create", {"name": name, "device_type": kind, "device_name": label,
                                   "version": "1.4.0", "enrollment_key": self.key if key is None else key},
                         status=status)

    def pair(self, issuer, kind="phone", label="Phone", checks=False):
        code = self.call("pair/start", actor=issuer)["code"]
        request = self.call("pair/request", {"code": code, "device_name": label,
                                            "device_type": kind, "version": "1.4.0"})
        if checks:
            self.call("pair/claim", request, status=409)
            self.call("pair/claim", request | {"claim_secret": secrets.token_urlsafe(32)}, status=404)
            self.assertEqual(self.call("pair/pending", actor=issuer)["requests"][0]["device_name"], label)
        self.call("pair/approve", {"request_id": request["request_id"]}, issuer)
        device = self.call("pair/claim", request)
        if checks:
            self.call("pair/claim", request, status=404)
            self.assertNotEqual(device["token"], issuer["token"])
            self.assertNotEqual(device["device_id"], issuer["device_id"])
        self.assertEqual(device["account_id"], issuer["account_id"])
        return device

    def send(self, sender, recipient, mid, content="سلام Nearline", kind="text", status=200, **extra):
        data = content if kind == "text" else base64.b64encode(content).decode()
        attachment = {"filename": "پرونده ۱.bin"} if kind == "file" else {"filename": "voice.wav"} if kind == "voice" else {}
        return self.call("send", {"id": mid, "to_account": recipient["account_id"], "kind": kind, "body": data}
                         | attachment | extra, sender, status=status)

    def sync(self, device):
        return self.call("sync", actor=device)

    def ack(self, receiver, mid, sender, direction="incoming", status=200, read=False):
        return self.call("ack", {"id": mid, "from_account": sender["account_id"], "direction": direction,
                                 "read": read}, receiver, status=status)

    def test_lan_identity_credential_binding_private_roster_and_revocation(self):
        pc = self.create("Alice")
        phone = self.pair(pc)
        outsider = self.create("Bob")
        a = "a" * 64
        b = "b" * 64
        self.call("device/lan-identity", {"fingerprint": a}, status=401)
        self.call("device/lan-identity", {"fingerprint": a, "device_id": phone["device_id"]}, pc, status=400)
        self.call("device/lan-identity", {"fingerprint": "bad"}, pc, status=400)
        self.assertEqual(self.call("device/lan-identity", {"fingerprint": a}, pc)["lan_identities"],
                         {pc["device_id"]: a})
        self.call("device/lan-identity", {"fingerprint": a}, pc)  # idempotent
        self.call("device/lan-identity", {"fingerprint": b}, pc, status=409)
        self.call("device/lan-identity", {"fingerprint": a}, phone, status=409)
        self.call("device/lan-identity", {"fingerprint": b}, phone)
        linked = self.call("state", actor=pc)
        self.assertEqual(linked["lan_identities"], {pc["device_id"]: a, phone["device_id"]: b})
        self.assertEqual(self.call("state", actor=outsider)["lan_identities"], {})
        self.assertNotIn("lan_identities", self.call("lookup", {"account_id": pc["account_id"]}, outsider))
        self.call("revoke", {"device_id": phone["device_id"]}, pc)
        self.assertEqual(self.call("state", actor=pc)["lan_identities"], {pc["device_id"]: a})
        self.call("device/lan-identity", {"fingerprint": b}, phone, status=401)

    def test_tasks_are_private_and_revisions_preserve_conflicts(self):
        pc = self.create("Alice")
        phone = self.pair(pc)
        outsider = self.create("Bob")
        task_id = "14eaaaff-acde-4450-8183-c4cc290abc01"
        base = {"id": task_id, "base_revision": 0, "title": "Call back", "due_utc_ms": None,
                "done": False, "deleted": False}
        first = self.call("tasks/put", base, pc)
        self.assertEqual(first["task"]["revision"], 1)
        self.assertEqual(self.call("tasks/put", base, pc), first)
        self.assertEqual(self.call("tasks/list", actor=phone)["tasks"], [first["task"]])
        self.assertEqual(self.call("tasks/list", actor=outsider)["tasks"], [])
        self.call("tasks/put", base | {"base_revision": 1}, outsider, status=409)
        self.call("tasks/put", base | {"account_id": pc["account_id"]}, outsider, status=400)
        edit = self.call("tasks/put", base | {"base_revision": 1, "title": "Call Saeed"}, pc)
        clash = self.call("tasks/put", base | {"base_revision": 1, "title": "Call tomorrow"}, phone)
        self.assertEqual(clash, {"applied": False, "task": edit["task"]})
        deleted = self.call("tasks/put", base | {"base_revision": 2, "deleted": True}, phone)
        self.assertEqual(deleted["task"]["title"], "Call Saeed")
        stale = self.call("tasks/put", base | {"base_revision": 3, "done": True}, pc)
        self.assertEqual(stale, {"applied": False, "task": deleted["task"]})
        restored = self.call("tasks/put", base | {"base_revision": 3, "restore": True}, pc)
        self.assertEqual(restored["task"]["revision"], 4)
        self.assertEqual(self.call("tasks/list", actor=phone)["tasks"], [restored["task"]])

    def test_linked_reply_stays_in_conversation(self):
        alice, bob, cara = (self.create(n) for n in ("Alice", "Bob", "Cara"))
        self.send(alice, bob, "quoted", "Original")
        self.assertTrue(self.sync(alice)["account_reply_supported"])
        self.send(alice, cara, "wrong-chat", "Denied", reply_to="quoted", status=404)
        self.send(cara, bob, "not-a-member", "Denied", reply_to="quoted", status=404)
        self.send(bob, alice, "missing", "Denied", reply_to="missing-original", status=404)
        self.send(bob, alice, "answer", "Reply", reply_to="quoted")
        self.send(bob, alice, "answer", "Reply", reply_to="quoted")  # repeated send is idempotent
        self.send(bob, alice, "answer", "Reply", status=409)  # cannot change the quote on retry
        rows = [r for r in self.sync(alice)["messages"] if r["id"] == "answer"]
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["reply_to"], "quoted")
        self.call("mutate", {"id": "quoted", "operation": "delete", "revision": 0}, alice)
        self.send(bob, alice, "deleted-ref", "Denied", reply_to="quoted", status=404)
        self.send(bob, alice, "answer", "Reply", reply_to="quoted")
        self.assertEqual(self.sync(cara)["messages"], [])

    def test_sender_only_revisioned_mutations_and_retention(self):
        sender = self.create("Sender")
        sender2 = self.pair(sender)
        receiver = self.create("Receiver")
        receiver2 = self.pair(receiver)
        unrelated = self.create("Unrelated")
        msg = "same-message-id"
        original, revised = "Original body", "Corrected body"
        action = {"id": msg, "operation": "edit", "revision": 0, "text": revised}

        def poll(device):
            return self.call("sync", {"mutations": True}, device)

        self.send(sender, receiver, msg, original)
        existing = self.sync(receiver)["messages"][0]
        self.assertEqual(existing["body"], original)
        self.ack(receiver, msg, sender, read=True)
        self.call("mutate", action | {"from_account": sender["account_id"]}, receiver, status=404)
        self.call("mutate", action, unrelated, status=404)
        self.assertEqual(self.call("mutate", action, sender2)["revision"], 1)
        self.call("mutate", action, sender, status=409)
        update = poll(receiver)["mutations"][0]
        self.assertEqual(update["text"], revised)
        self.assertTrue(poll(receiver)["message_mutation_supported"])
        legacy = self.sync(receiver2)
        self.assertEqual(legacy["messages"][0]["body"], revised)
        self.assertEqual(legacy["messages"][0]["created_at"], existing["created_at"])
        self.assertEqual(legacy["messages"][0]["mutation_revision"], 1)
        self.assertEqual(legacy["mutations"], [])
        self.assertEqual(poll(unrelated)["mutations"], [])
        ack = {"items": [{"id": msg, "from_account": sender["account_id"], "revision": 1}]}
        self.call("mutation/ack", ack, unrelated)
        self.assertEqual(poll(receiver)["mutations"], [update])
        self.call("mutation/ack", ack, receiver)
        self.assertEqual(poll(receiver)["mutations"], [])

        delete = {"id": msg, "operation": "delete", "revision": 1}
        self.call("mutate", delete, receiver, status=404)
        dead = self.call("mutate", delete, sender)
        self.assertTrue(dead["deleted"])
        self.assertEqual(dead["revision"], 2)
        self.assertEqual(dead["text"], "")
        self.assertEqual(self.call("mutate", delete, sender2), dead)
        self.call("mutate", action | {"revision": 2}, sender, status=409)
        self.send(sender, receiver, msg, original)  # Idempotent retry cannot resurrect.
        self.assertFalse(any(row["id"] == msg for row in self.sync(receiver2)["messages"]))
        self.assertEqual(poll(receiver)["mutations"], [dead])
        self.assertEqual(poll(receiver2)["mutations"], [dead])
        self.assertEqual(poll(sender2)["mutations"], [dead])
        self.stop_server()
        self.start_server()
        self.assertEqual(poll(receiver2)["mutations"], [dead])
        self.now += RETENTION_SECONDS + 1
        self.assertEqual(poll(receiver2)["mutations"], [])
        self.call("mutate", delete, sender, status=404)

    def test_nearby_pairing_consent_names_expiry_attempts_and_signout(self):
        pc = self.create("سعید")
        other = self.create("سعید")
        existing_phone = self.pair(pc)
        self.call("pair/nearby/start", {"name": "سعید"}, existing_phone, status=422)
        self.call("pair/nearby/start", {"name": "different"}, pc, status=422)
        body = {"device_type": "phone", "device_name": "سعید", "version": "1.5.0", "pin": "012345"}

        def invite():
            return self.call("pair/nearby/start", {"name": "سعید"}, pc)["invite"]

        token = invite()
        self.assertEqual(len(token), 43)
        self.call("pair/nearby/approve", {"pin": "012345"}, pc, status=409)
        self.call("pair/nearby/request", body | {"invite": token, "device_type": "pc"}, status=404)
        self.call("pair/nearby/request", body | {"invite": token, "device_name": "different"}, status=404)
        claim = self.call("pair/nearby/request", body | {"invite": token})
        self.call("pair/nearby/request", body | {"invite": token}, status=404)
        self.call("pair/nearby/claim", claim, status=409)
        self.call("pair/nearby/approve", {"pin": "012345"}, other, status=410)
        self.assertEqual(self.call("pair/pending", actor=pc)["requests"], [])
        self.call("pair/approve", {"request_id": claim["request_id"]}, pc, status=404)
        for _ in range(4):
            self.call("pair/nearby/approve", {"pin": "012346"}, pc, status=422)
        self.call("pair/nearby/approve", {"pin": "012346"}, pc, status=410)
        self.call("pair/nearby/approve", {"pin": "012345"}, pc, status=410)
        self.call("pair/nearby/claim", claim, status=404)

        token = invite()
        claim = self.call("pair/nearby/request", body | {"invite": token})
        self.call("pair/nearby/cancel", {"invite": token}, actor=pc)
        self.call("pair/nearby/claim", claim, status=404)
        token = invite()
        self.now += PAIR_SECONDS
        self.call("pair/nearby/request", body | {"invite": token}, status=404)

        claim = self.call("pair/nearby/request", body | {"invite": invite()})
        self.call("pair/nearby/approve", {"pin": "012345"}, pc)
        self.call("pair/nearby/claim", claim | {"claim_secret": secrets.token_urlsafe(32)}, status=404)
        phone = self.call("pair/nearby/claim", claim)
        self.call("pair/nearby/claim", claim, status=404)
        self.assertEqual(phone["account_id"], pc["account_id"])
        self.assertNotEqual(phone["device_id"], pc["device_id"])
        self.assertNotEqual(phone["token"], pc["token"])
        self.call("signout", actor=phone)
        self.call("state", actor=phone, status=401)
        self.assertEqual(len(self.call("state", actor=pc)["devices"]), 2)
        self.call("state", actor=existing_phone)

    def test_saved_messages_sync_single_copy_to_linked_devices(self):
        pc = self.create("Saved")
        phone = self.pair(pc)
        self.assertEqual(self.send(pc, pc, "mynote", "Remember this")["status"], "delivered")
        file_bytes = b"\x00Nearline saved file\xff"
        self.assertEqual(self.send(pc, pc, "myfile", file_bytes, kind="file")["status"], "delivered")
        for device in (pc, phone):
            messages = self.sync(device)["messages"]
            self.assertEqual(len(messages), 2)
            self.assertTrue(all(m["direction"] == "outgoing" for m in messages))
            self.assertEqual(next(m for m in messages if m["id"] == "mynote")["body"], "Remember this")
            self.assertEqual(base64.b64decode(next(m for m in messages if m["id"] == "myfile")["body"]), file_bytes)
            for message in messages:
                self.ack(device, message["id"], pc, direction="outgoing")
            self.assertEqual(self.sync(device)["messages"], [])

    def test_auth_pairing_scope_presence_and_revoke(self):
        self.create("Rejected", key="wrong", status=403)
        a = self.create("Ali", "phone")
        t = self.create("Unrelated")
        phone2 = self.pair(a, label="Second phone", checks=True)
        request_code = self.call("pair/start", actor=a)["code"]
        request = self.call("pair/request", DEV | {"code": request_code})
        self.call("pair/approve", {"request_id": request["request_id"]}, t, status=404)
        self.now += PAIR_SECONDS
        self.call("pair/approve", {"request_id": request["request_id"]}, a, status=404)
        pc = self.pair(phone2, "pc", "Office PC")
        second = self.pair(a, "pc", "Home PC")
        roster = self.call("state", {"version": "1.4.2"}, pc)
        self.assertEqual(roster["preferred_device"], pc["device_id"])
        self.assertEqual(len(roster["devices"]), 4)
        self.assertIn("1.4.2", [d["version"] for d in roster["devices"]])
        self.assertTrue(all(d["online"] for d in roster["devices"] if d["device_id"] != a["device_id"]))
        public = self.call("lookup", {"account_id": a["account_id"]}, t)
        self.assertNotIn("preferred_device", public)
        self.assertNotIn("token", public["devices"][0])
        self.assertNotIn("device_id", public["devices"][0])
        self.call("route", {"preferred_device": t["device_id"]}, pc, status=400)
        self.call("route", {"preferred_device": second["device_id"]}, pc)
        self.call("revoke", {"device_id": second["device_id"]}, pc)
        self.call("state", actor=second, status=401)
        self.assertEqual(self.call("state", actor=a)["preferred_device"], pc["device_id"])

    def test_messages_and_read_state_across_devices_and_restart(self):
        a, b = self.create("Ali"), self.create("Behnam", "phone")
        b2 = self.pair(b, "pc")
        self.send(a, b, "msg-1")
        self.send(a, b, "voice-1", b"RIFFvoice", "voice")
        self.send(a, b, "msg-1")
        self.send(a, b, "msg-1", "different", status=409)
        self.ack(a, "msg-1", a, status=404)
        first = self.sync(b)
        self.assertEqual([x["id"] for x in first["messages"]], ["msg-1", "voice-1"])
        self.assertEqual(first["messages"][0]["from_name"], "Ali")
        self.assertEqual(first["messages"][0]["direction"], "incoming")
        self.ack(b, "msg-1", a, read=True)
        self.ack(b, "voice-1", a)
        subsequent = self.sync(b)
        self.assertEqual(subsequent["messages"], [])
        self.assertEqual(subsequent["read_receipts"], [{"id": "msg-1", "from_account": a["account_id"]}])
        self.stop_server()
        self.start_server()
        receiver_mirror = self.sync(b2)["messages"]
        self.assertTrue(receiver_mirror[0]["read"])
        sender = self.sync(a)
        self.assertEqual({x["id"]: x["status"] for x in sender["receipts"]},
                         {"msg-1": "seen", "voice-1": "delivered"})
        self.assertTrue(all(x["direction"] == "outgoing" for x in sender["messages"]))
        self.ack(a, "msg-1", a, direction="outgoing")
        self.assertEqual([x["id"] for x in self.sync(a)["messages"]], ["voice-1"])

    def test_recipient_only_prefer_first_pc_and_safe_phone_fallback(self):
        sender, pc = self.create("Sender"), self.create("Receiver")
        pc2 = self.pair(pc, "pc", "Second PC")
        phone = self.pair(pc)
        phone2 = self.pair(pc, label="Second phone")
        payload = b"\x00\x01\xff\x02"
        self.send(sender, pc, "invalid", payload, "file", status=400, target_device=phone["device_id"])
        self.send(sender, pc, "home", payload, "file")
        self.assertEqual(self.sync(phone)["messages"], [])
        self.assertEqual(self.sync(pc2)["messages"], [])
        delivered = self.sync(pc)["messages"]
        self.assertEqual(delivered[0]["bytes"], 4)
        self.assertEqual(base64.b64decode(delivered[0]["body"]), payload)
        self.ack(pc, "home", sender)
        self.assertEqual(self.sync(sender)["receipts"][0]["status"], "delivered")

        self.now += PRESENCE_SECONDS
        self.sync(phone)
        self.send(sender, pc, "fallback", payload, "file")
        self.assertEqual(self.sync(phone2)["messages"], [])
        self.assertEqual(self.sync(phone)["messages"][0]["id"], "fallback")
        # No ACK yet; leave the phone offline. Another device may not claim the same bytes.
        self.now += FILE_TIMEOUT
        self.assertEqual({x["id"]: x["status"] for x in self.sync(sender)["receipts"]}["fallback"], "failed")
        self.call("retry", {"id": "fallback"}, sender)
        self.assertEqual(self.sync(pc)["messages"], [])
        self.ack(phone2, "fallback", sender, status=404)
        self.assertEqual(self.sync(phone)["messages"][0]["id"], "fallback")
        self.ack(phone, "fallback", sender)
        self.assertEqual({x["id"]: x["status"] for x in self.sync(sender)["receipts"]}["fallback"], "delivered")

    def test_self_target_json_binary_quota_and_expiry(self):
        a = self.create("Sender")
        phone = self.pair(a)
        b = self.create("Recipient")
        self.send(a, a, "self", b"x", "file", target_device=phone["device_id"])
        self.assertEqual(self.sync(a)["messages"][0]["body"], "")
        tab = self.sync(phone)["messages"]
        self.assertEqual({x["direction"] for x in tab}, {"incoming", "outgoing"})
        self.ack(phone, "self", a)
        self.send(a, b, "bad", b"x", "file", filename="../unsafe", status=400)
        self.send(a, b, "bad", b"x", "file", filename="COM1.txt", status=400)
        self.send(a, b, "bad", b"x" * (MAX_BINARY + 1), "file", status=413)
        self.call("send", {"id": "bad", "to_account": b["account_id"], "kind": "file",
                           "filename": "x.png", "body": "!bad"}, a, status=400)
        self.call("state", actor=a, raw=b"[]", status=400)
        with patch("account_service.MAX_ACCOUNT_ITEMS", 1):
            self.send(a, b, "full", "pending", status=429)
        self.now += RETENTION_SECONDS + 1
        self.service.expire()
        self.assertEqual(self.sync(a)["messages"], [])
        self.assertEqual(self.sync(a)["receipts"], [])


if __name__ == "__main__":
    unittest.main()
