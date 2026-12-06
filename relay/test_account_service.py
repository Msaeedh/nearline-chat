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
