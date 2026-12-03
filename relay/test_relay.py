"""Loopback HTTP integration tests for the deployment entry point."""
import base64
import hashlib
from http.client import HTTPConnection
import json
from threading import Thread
import unittest
from uuid import uuid4

from nearline_relay import MAX_ATTACHMENT, MAX_BODY, Relay, Server

TOKEN = "room_" + "qZ8a" * 10
KEY_A = "device_A_" + "V4gm" * 10
KEY_B = "device_B_" + "Gf2z" * 10


class RelayHttpTests(unittest.TestCase):
    def setUp(self):
        self.now = 600.0
        self.a, self.b = str(uuid4()), str(uuid4())
        self.relay = Relay({"friends": TOKEN, "other": TOKEN[::-1]}, clock=lambda: self.now)
        self.server = Server(("127.0.0.1", 0), self.relay)
        self.worker = Thread(target=self.server.serve_forever, kwargs={"poll_interval": .025})
        self.worker.start()
        self.addCleanup(self.close_server)

    def close_server(self):
        self.server.shutdown()
        self.worker.join(timeout=3)
        self.server.server_close()

    def request(self, method, path, body=None, headers=None):
        with_connection = HTTPConnection("127.0.0.1", self.server.server_port, timeout=5)
        try:
            if headers is None:
                headers = {"Content-Type": "application/json"}
            msg = json.dumps(body).encode() if body is not None else None
            with_connection.request(method, path, msg, headers)
            reply = with_connection.getresponse()
            data = reply.read()
            self.assertLessEqual(len(data), MAX_BODY)
            return reply.status, json.loads(data)
        finally:
            with_connection.close()

    def sync(self, identity, cursor=0, items=None, *, status=200, tick=True, **extra):
        if tick:
            self.now += .7
        request = {
            "room": "friends", "token": TOKEN, "id": identity, "name": "Saeed" if identity == self.a else "مینا",
            "key": KEY_A if identity == self.a else KEY_B, "cursor": cursor,
            "outbox": [] if items is None else items,
        } | extra
        code, reply = self.request("POST", "/v1/sync", request)
        self.assertEqual(code, status, reply)
        return reply

    def msg(self, to, **fields):
        return {"id": str(uuid4()), "to": to, "kind": "text", "text": "سلام Nearline"} | fields

    def test_health_and_private_room(self):
        self.assertEqual(self.request("GET", "/healthz"), (200, {"ok": True}))
        self.assertEqual(self.request("POST", "/v1/sync?token=redacted", {}), (404, {"error": "Not found"}))
        self.sync(self.a, token="x"*40, status=403)
        self.sync(self.a, room="unconfigured", status=403)
        self.sync(self.a, key="", status=400)
        self.sync(self.a, cursor=True, status=400)
        self.sync(self.a)
        self.assertEqual(self.sync(self.b, room="other", token=TOKEN[::-1])["peers"], [])
        self.sync(self.a, key=KEY_B, status=409)
        self.sync(self.a)
        self.sync(self.a, tick=False, status=429)

    def test_delivery_lost_http_response_and_peer_reconnect(self):
        a0 = self.sync(self.a)
        self.assertEqual(a0["peers"], [])
        b0 = self.sync(self.b)
        self.assertEqual(b0["peers"], [{"id": self.a, "name": "Saeed", "online": True}])
        msg = self.msg(self.b)
        confirm = self.sync(self.a, a0["cursor"], [msg])
        self.assertEqual(confirm["accepted"], [msg["id"]])
        self.now += 12
        self.assertFalse(self.sync(self.a)["peers"][0]["online"])
        first = self.sync(self.b, b0["cursor"])
        self.assertEqual(first["messages"][0]["text"], "سلام Nearline")
        self.assertEqual(first["messages"][0]["from"], self.a)
        replay = self.sync(self.b, b0["cursor"])
        self.assertEqual(first["messages"], replay["messages"])
        self.assertEqual(self.sync(self.b, first["cursor"])["messages"], [])
        retry = self.sync(self.a, items=[msg])
        self.assertEqual(retry["accepted"], [msg["id"]])
        self.assertEqual(self.sync(self.b, first["cursor"])["messages"], [])
        self.assertTrue(retry["peers"][0]["online"])

    def test_binary_attachment_and_paged_cursor(self):
        self.sync(self.a)
        initial = self.sync(self.b)
        payload = b"abc" * (MAX_ATTACHMENT // 3) + b"x" * (MAX_ATTACHMENT % 3)
        encoded = base64.b64encode(payload).decode("ascii")
        sent = [self.msg(self.b, kind=kind, text="", name=filename, data=encoded) for kind, filename in
                (("file", "test.bin"), ("voice", "note.m4a"))]
        for msg in sent:
            self.assertEqual(self.sync(self.a, items=[msg])["accepted"], [msg["id"]])
        results = []
        cursor = initial["cursor"]
        for _ in sent:
            current = self.sync(self.b, cursor)
            self.assertEqual(len(current["messages"]), 1)
            result = current["messages"][0]
            self.assertEqual(hashlib.sha256(base64.b64decode(result["data"])).digest(),
                             hashlib.sha256(payload).digest())
            results.append((result["kind"], result["name"]))
            cursor = current["cursor"]
        self.assertEqual(results, [("file", "test.bin"), ("voice", "note.m4a")])
        self.assertEqual(self.sync(self.b, cursor)["messages"], [])

    def test_bad_attachments_capacity_and_expiry(self):
        self.sync(self.a)
        self.sync(self.b)
        self.sync(self.a, items=[self.msg(self.b, kind="file", text="", name="../unsafe", data="YQ==")], status=400)
        self.sync(self.a, items=[self.msg(self.b, kind="file", text="", name="file", data="***")], status=400)
        self.sync(self.a, items=[self.msg(self.b, kind="file", text="", name="file", data="YQ== "*1500000)], status=413)
        unknown = self.msg(str(uuid4()))
        self.assertEqual(self.sync(self.a, items=[unknown])["rejected"], [unknown["id"]])
        sent = self.msg(self.b)
        self.assertEqual(self.sync(self.a, items=[sent])["accepted"], [sent["id"]])
        self.now += 601
        self.assertEqual(self.sync(self.b)["messages"], [])
        self.now += 1201
        self.relay.expire()
        self.assertEqual(self.sync(self.b)["peers"], [])

    def test_ahead_cursor_does_not_skip_messages(self):
        self.sync(self.a)
        self.sync(self.b)
        sent = self.msg(self.b)
        self.sync(self.a, items=[sent])
        reset = self.sync(self.b, (1 << 53) - 1)
        self.assertTrue(reset["cursorReset"])
        self.assertEqual([x["id"] for x in reset["messages"]], [sent["id"]])


if __name__ == "__main__":
    unittest.main()
