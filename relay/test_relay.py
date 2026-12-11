"""Loopback HTTP integration tests for the deployment entry point."""
import base64
import hashlib
from http.client import HTTPConnection
import json
import struct
from threading import Thread
import unittest
from uuid import uuid4

from nearline_relay import DYNAMIC_ROOM_LIMIT, FILE_PART, MAX_ATTACHMENT, MAX_BODY, MAX_FILE, Relay, Server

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

    def voice(self, identity, action="poll", *, status=200, tick=True, **extra):
        if tick:
            self.now += .15
        request = {"room": "friends", "token": TOKEN, "id": identity,
                   "key": KEY_A if identity == self.a else KEY_B, "action": action} | extra
        code, reply = self.request("POST", "/v1/voice", request)
        self.assertEqual(code, status, reply)
        return reply

    @staticmethod
    def tone(sample, count=1920):
        return base64.b64encode(struct.pack("<h", sample) * count).decode("ascii")

    def test_version_and_last_seen(self):
        self.sync(self.a, appVersion="1.4.0")
        peer = self.sync(self.b, presenceDetails=True)["peers"][0]
        self.assertEqual(peer["appVersion"], "1.4.0")
        self.assertTrue(peer["online"])
        self.assertGreater(peer["lastSeenAgoMs"], 0)
        self.now += 20
        peer = self.sync(self.b, presenceDetails=True)["peers"][0]
        self.assertFalse(peer["online"])
        self.assertGreaterEqual(peer["lastSeenAgoMs"], 20_000)
        self.sync(self.a, appVersion="<b>spoof</b>")
        self.assertNotIn("appVersion", self.sync(self.b, presenceDetails=True)["peers"][0])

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

    def test_large_file_parts_through_http_and_size_boundary(self):
        self.sync(self.a, fileChunks=True)
        cursor = self.sync(self.b, fileChunks=True)["cursor"]
        transfer = str(uuid4())
        total = (MAX_FILE + FILE_PART - 1) // FILE_PART
        sent_digest, recv_digest = hashlib.sha256(), hashlib.sha256()
        for index in range(total):
            size = min(FILE_PART, MAX_FILE - index * FILE_PART)
            raw = bytes([index]) * size
            sent_digest.update(raw)
            item = self.msg(self.b, kind="file-part", text="", name="large.bin",
                            transfer=transfer, bytes=MAX_FILE, total=total, index=index,
                            data=base64.b64encode(raw).decode("ascii"))
            if index == 0:
                self.sync(self.a, items=[item | {"bytes": MAX_FILE + 1}], status=400, fileChunks=True)
                bad = item | {"index": total}
                self.sync(self.a, items=[bad], status=400, fileChunks=True)
            out = self.sync(self.a, items=[item], fileChunks=True)
            self.assertEqual(out["accepted"], [item["id"]])
            inbox = self.sync(self.b, cursor, fileChunks=True)
            self.assertEqual(len(inbox["messages"]), 1)
            part = inbox["messages"][0]
            self.assertEqual((part["transfer"], part["index"], part["total"], part["bytes"]),
                             (transfer, index, total, MAX_FILE))
            recv_digest.update(base64.b64decode(part["data"], validate=True))
            cursor = inbox["cursor"]
        self.assertEqual(sent_digest.digest(), recv_digest.digest())
        self.assertEqual(self.sync(self.b, cursor, fileChunks=True)["messages"], [])

    def test_large_file_recipient_slot_serializes_transfers(self):
        self.sync(self.a, fileChunks=True)
        self.sync(self.b, fileChunks=True)
        third = str(uuid4())
        self.sync(third, fileChunks=True)
        size = MAX_ATTACHMENT + 1
        data = base64.b64encode(b"a" * FILE_PART).decode("ascii")
        item = self.msg(self.b, kind="file-part", text="", name="large.bin",
                        transfer=str(uuid4()), bytes=size, total=2, index=0, data=data)
        self.assertEqual(self.sync(self.a, items=[item], fileChunks=True)["accepted"], [item["id"]])
        self.assertEqual(self.sync(self.a, items=[item], fileChunks=True)["accepted"], [item["id"]])
        competing = item | {"id": str(uuid4()), "transfer": str(uuid4())}
        result = self.sync(third, items=[competing], fileChunks=True)
        self.assertEqual((result["accepted"], result["rejected"]), ([], []))
        last = item | {"id": str(uuid4()), "index": 1,
                       "data": base64.b64encode(b"b" * (size - FILE_PART)).decode("ascii")}
        self.assertEqual(self.sync(self.a, items=[last], fileChunks=True)["accepted"], [last["id"]])
        self.assertEqual(self.sync(third, items=[competing], fileChunks=True)["accepted"], [competing["id"]])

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

    def test_managed_invites_and_moderator_permissions(self):
        self.relay.allow_room_create = True
        status, created = self.request("POST", "/v1/rooms", {})
        self.assertEqual(status, 200)
        room, token, owner = (created[k] for k in ("room", "token", "owner"))
        other = str(uuid4())
        def send(action, **fields):
            return {"id": str(uuid4()), "action": action, **fields}
        def sync(person, **fields):
            return self.sync(person, **({"room": room, "token": token, "roomChat": True} | fields))
        sync(self.a, roomOwner=owner)
        self.assertFalse(sync(self.b, roomAdmin=send("invite", minutes=10, once=True))["roomAdminResult"]["ok"])
        operation = send("invite", minutes=1, once=True)
        data = sync(self.a, roomOwner=owner, roomAdmin=operation)
        limited = data["roomAdminResult"]["token"]
        self.assertEqual(sync(self.a, roomOwner=owner, roomAdmin=operation)["roomAdminResult"]["token"], limited)
        invite_id = data["managedInvites"][0]["id"]
        sync(self.b, token=limited)
        sync(other, token=limited, status=403)
        self.assertTrue(sync(self.a, roomOwner=owner, roomAdmin=send("revoke", invite=invite_id))["roomAdminResult"]["ok"])
        self.assertTrue(sync(self.b, token=limited)["roomAdministration"])
        expiring = sync(self.a, roomOwner=owner, roomAdmin=send("invite", minutes=1, once=False))["roomAdminResult"]["token"]
        self.now += 61
        sync(other, token=expiring, status=403)
        sync(other)
        self.assertTrue(sync(self.a, roomOwner=owner, roomAdmin=send("grant", member=self.b))["roomAdminResult"]["ok"])
        self.assertTrue(sync(self.b, token=limited)["roomModerator"])
        self.assertFalse(sync(self.b, token=limited, roomAdmin=send("grant", member=other))["roomAdminResult"]["ok"])
        self.assertFalse(sync(self.b, token=limited, roomAdmin=send("kick", member=self.a))["roomAdminResult"]["ok"])
        item = self.msg("@room", kind="room-text")
        self.assertIn(item["id"], sync(self.a, items=[item])["accepted"])
        answer = sync(self.b, token=limited, roomAdmin=send("pin", sender=self.a, message=item["id"]))
        self.assertTrue(answer["roomAdminResult"]["ok"])
        self.assertEqual(sync(other)["roomPins"], [{"sender": self.a, "message": item["id"]}])
        self.assertTrue(sync(self.b, token=limited, roomAdmin=send("kick", member=other))["roomAdminResult"]["ok"])
        sync(other, status=403)
        self.assertTrue(sync(self.a, roomOwner=owner, roomAdmin=send("demote", member=self.b))["roomAdminResult"]["ok"])
        self.assertFalse(sync(self.b, token=limited)["roomModerator"])

    def test_room_creation_opt_in_and_expiry(self):
        self.assertEqual(self.request("POST", "/v1/rooms", {})[0], 403)
        self.relay.allow_room_create = True
        self.assertEqual(self.request("POST", "/v1/rooms", {"room": "friends"})[0], 400)
        rooms = set()
        for i in range(DYNAMIC_ROOM_LIMIT):
            if i == 4:
                # The reverse proxy's loopback source shares the small creation budget.
                self.assertEqual(self.request("POST", "/v1/rooms", {}, {"Content-Type": "application/json",
                                  "X-Forwarded-For": "192.0.2.4"})[0], 429)
                self.now += 61
            code, info = self.request("POST", "/v1/rooms", {})
            self.assertEqual(code, 200, info)
            self.assertNotIn(info["room"], rooms)
            rooms.add(info["room"])
            self.assertEqual(len(info["token"]), 43)
            self.assertEqual(self.sync(self.a, room=info["room"], token=info["token"])["peers"], [])
        self.now += 61
        self.assertEqual(self.request("POST", "/v1/rooms", {})[0], 503)
        self.now += 7201
        self.relay.expire()
        self.sync(self.a, room=info["room"], token=info["token"], status=403)
        self.assertEqual(self.request("POST", "/v1/rooms", {})[0], 200)
        self.assertEqual(self.sync(self.a)["peers"], [])

    def test_room_chat_metadata_and_owner_proof(self):
        self.relay.allow_room_create = True
        status, invite = self.request("POST", "/v1/rooms", {})
        self.assertEqual(status, 200)
        room = {"room": invite["room"], "token": invite["token"]}
        owner = invite["owner"]
        self.assertNotEqual(owner, invite["token"])
        options = {"title": "Project meeting", "description": "Bring a notebook"}
        self.sync(self.a, **room, roomOwner=invite["token"], roomOptions=options, status=403)
        ack = self.sync(self.a, **room, roomChat=True, roomOwner=owner, roomOptions=options)
        self.assertTrue(ack["roomOwner"])
        self.assertNotIn("owner", ack)
        who = self.sync(self.b, **room, roomChat=True)
        self.assertEqual(who["roomTitle"], options["title"])
        self.assertFalse(who["roomOwner"])
        item = self.msg("@room", kind="room-text")
        self.assertEqual(self.sync(self.a, items=[item], **room, roomChat=True)["accepted"], [item["id"]])
        self.assertEqual(self.sync(self.b, **room)["messages"], [])  # legacy client
        received = self.sync(self.b, **room, roomChat=True)["messages"]
        self.assertEqual([msg["id"] for msg in received], [item["id"]])
        self.assertEqual(self.sync(self.b, **room, roomChat=True, cursor=received[-1]["seq"])["messages"], [])
        self.assertEqual(self.sync(self.b, **room, roomChat=True, items=[self.msg("@room")], status=400)["error"],
                         "Invalid message or recipient")
        self.assertEqual(self.sync(self.b, room="other", token=TOKEN[::-1], roomChat=True)["messages"], [])

    def test_creator_controls_and_stale_direct_recipient(self):
        self.relay.allow_room_create = True
        status, invite = self.request("POST", "/v1/rooms", {})
        self.assertEqual(status, 200)
        room = {"room": invite["room"], "token": invite["token"]}
        owner = invite["owner"]
        self.sync(self.a, **room, roomChat=True)
        self.sync(self.b, **room, roomChat=True)
        room_note = self.msg("@room", kind="room-voice", text="", name="sample.wav", data="YQ==")
        self.assertEqual(self.sync(self.b, **room, roomChat=True, items=[room_note])["rejected"], [room_note["id"]])
        self.assertEqual(self.voice(self.b, "join-group", **room)["mode"], "group")
        options = {"title": "Project meeting", "description": "Notes only", "voiceNotes": True, "groupCalls": False}
        self.sync(self.b, **room, roomOwner=invite["token"], roomOptions=options, status=403)
        ack = self.sync(self.a, **room, roomChat=True, roomOwner=owner, roomOptions=options)
        self.assertTrue(ack["roomVoiceNotes"])
        self.assertFalse(ack["roomGroupCalls"])
        self.assertEqual(self.voice(self.b, "poll", **room)["state"], "idle")
        self.voice(self.b, "join-group", **room, status=403)
        self.assertEqual(self.sync(self.b, **room, roomChat=True, items=[room_note])["accepted"], [room_note["id"]])
        group = self.sync(self.a, **room, roomChat=True)
        self.assertEqual(group["messages"][0]["kind"], "room-voice")
        self.now += 11
        direct = self.msg(self.a)
        sent = self.sync(self.b, **room, roomChat=True, items=[direct])
        self.assertEqual(sent["accepted"], [direct["id"]])
        self.assertFalse(sent["peers"][0]["online"])
        received = self.sync(self.a, group["cursor"], **room, roomChat=True)
        self.assertEqual([x["id"] for x in received["messages"]], [direct["id"]])

    def test_message_activity_explicit_and_scoped(self):
        c = str(uuid4())
        feature = {"messageActivitySupported": True, "roomChat": True}
        for device in (self.a, self.b, c):
            self.sync(device, **feature)
        dm = self.msg(self.b)
        group = self.msg("@room", kind="room-text")
        self.sync(self.a, items=[dm, group], **feature)
        offered = self.sync(self.b, **feature)
        self.assertEqual(len(offered["messages"]), 2)
        watch_dm = {"author": self.a, "id": dm["id"], "room": False}
        watch_room = {"author": self.a, "id": group["id"], "room": True}
        self.assertEqual(self.sync(self.a, activityWatch=[watch_dm, watch_room], **feature)["messageActivity"], [])
        self.sync(c, activityOps=[watch_dm | {"seen": True, "emoji": "🔥"}], **feature)
        self.assertEqual(self.sync(c, activityWatch=[watch_dm], **feature)["messageActivity"], [])
        self.sync(self.a, activityOps=[watch_dm | {"seen": True}], **feature)
        actions = [watch_dm | {"seen": True, "emoji": "👍", "name": "Forged"},
                   watch_room | {"seen": True, "emoji": "❤️"}]
        accepted = self.sync(self.b, offered["cursor"], activityOps=actions, activityWatch=[watch_dm], **feature)
        self.assertEqual(accepted["messageActivity"][0]["reactions"],
                         [{"id": self.b, "name": "مینا", "emoji": "👍"}])
        self.sync(c, activityOps=[watch_room | {"seen": True, "emoji": "🎉"}], **feature)
        updates = self.sync(self.a, activityWatch=[watch_dm, watch_room], **feature)["messageActivity"]
        self.assertEqual(updates[0]["peer"], self.b)
        self.assertEqual(updates[0]["seenBy"], [{"id": self.b, "name": "مینا"}])
        self.assertEqual({row["id"] for row in updates[1]["seenBy"]}, {self.b, c})
        self.assertEqual(len(updates[1]["reactions"]), 2)
        unchanged = self.sync(self.a, activityWatch=[watch_dm | {"revision": updates[0]["revision"]}], **feature)
        self.assertEqual(unchanged["messageActivity"], [])
        self.sync(self.b, activityOps=[watch_dm | {"emoji": ""}], **feature)
        cleared = self.sync(self.a, activityWatch=[watch_dm], **feature)["messageActivity"]
        self.assertEqual(cleared[0]["reactions"], [])
        self.assertEqual(len(cleared[0]["seenBy"]), 1)
        self.assertNotIn("messageActivitySupported", self.sync(self.b))
        self.now += 601
        self.assertEqual(self.sync(self.a, activityWatch=[watch_dm, watch_room], **feature)["messageActivity"], [])

    def test_room_files_are_opted_in_room_messages(self):
        self.assertTrue(self.sync(self.a)["roomFiles"])
        self.sync(self.b, roomChat=True)
        packet = self.msg("@room", kind="room-file", text="", name="release.txt", data="YQ==")
        self.assertEqual(self.sync(self.a, items=[packet], roomChat=True)["rejected"], [packet["id"]])
        self.assertEqual(self.sync(self.a, items=[packet], roomChat=True, roomFiles=True)["accepted"], [packet["id"]])
        self.assertEqual(self.sync(self.b, roomChat=True)["messages"], [])
        item = self.sync(self.b, roomChat=True, roomFiles=True)["messages"][0]
        self.assertEqual((item["kind"], item["data"]), ("room-file", "YQ=="))
        self.assertEqual(self.sync(self.a, roomChat=True, roomFiles=True)["messages"], [])
        invalid_dest = packet | {"id": str(uuid4()), "to": self.b}
        self.sync(self.a, items=[invalid_dest], roomChat=True, roomFiles=True, status=400)
        too_big = packet | {"id": str(uuid4()), "data": base64.b64encode(b"a" * (MAX_ATTACHMENT + 1)).decode()}
        self.sync(self.a, items=[too_big], roomChat=True, roomFiles=True, status=413)

    def test_external_share_control_is_private_and_authenticated(self):
        stranger = str(uuid4())
        self.sync(self.a, externalShares=True)
        self.sync(self.b, externalShares=True)
        self.sync(stranger)
        share = str(uuid4())
        offer = {"id": str(uuid4()), "to": self.b, "kind": "shared-control",
                 "share": share, "action": "offer", "name": "personal.txt"}
        self.assertTrue(self.sync(self.a, externalShares=True)["externalShares"])
        self.assertEqual(self.sync(self.a, items=[offer], externalShares=True)["accepted"], [offer["id"]])
        self.assertEqual(self.sync(stranger)["messages"], [])
        received = self.sync(self.b, externalShares=True)["messages"]
        self.assertEqual(len(received), 1)
        self.assertEqual((received[0]["share"], received[0]["from"]), (share, self.a))
        room_wide = offer | {"id": str(uuid4()), "to": "@room"}
        self.sync(self.a, items=[room_wide], externalShares=True, status=400)
        bad_file = offer | {"id": str(uuid4()), "name": "../private.txt"}
        self.sync(self.a, items=[bad_file], externalShares=True, status=400)
        with_data = offer | {"id": str(uuid4()), "data": "SGVsbG8K"}
        self.sync(self.a, items=[with_data], externalShares=True, status=400)
        legacy = offer | {"id": str(uuid4()), "to": stranger}
        self.assertEqual(self.sync(self.a, items=[legacy], externalShares=True)["rejected"], [legacy["id"]])
        spoof = offer | {"id": str(uuid4()), "from": stranger, "action": "request", "name": "", "to": self.a}
        self.sync(self.b, items=[spoof], key=KEY_A, externalShares=True, status=409)
        self.assertEqual(self.sync(self.b, items=[spoof], externalShares=True)["accepted"], [spoof["id"]])
        self.assertEqual(self.sync(self.a, externalShares=True)["messages"][0]["from"], self.b)

    def test_direct_voice_consent_auth_and_disconnect(self):
        self.voice(self.a, status=403)
        self.sync(self.a)
        self.sync(self.b, room="other", token=TOKEN[::-1])
        self.voice(self.b, status=403)
        self.voice(self.a, "dial", to=self.b, status=409)
        self.sync(self.b)
        self.voice(self.b, key=KEY_A, status=403)
        dialed = self.voice(self.a, "dial", to=self.b)
        self.assertEqual((dialed["state"], dialed["peerName"]), ("outgoing", "مینا"))
        self.assertEqual(self.voice(self.a, pcm=self.tone(1000))["pcm"], "")
        self.assertEqual(self.voice(self.b)["state"], "incoming")
        self.assertEqual(self.voice(self.b, "accept")["pcm"], "")
        self.assertEqual(self.voice(self.a)["state"], "active")
        self.voice(self.a, pcm=self.tone(900))
        self.assertEqual(self.voice(self.b, pcm=self.tone(-700))["pcm"], self.tone(900))
        self.assertEqual(self.voice(self.a)["pcm"], self.tone(-700))
        self.assertEqual(self.voice(self.b, "leave")["state"], "idle")
        self.assertEqual(self.voice(self.a)["state"], "idle")
        self.voice(self.b, "accept", status=409)

    def test_video_only_after_accept_and_only_to_call_members(self):
        image = base64.b64encode(b"\xff\xd8camera-frame\xff\xd9").decode("ascii")
        outsider = str(uuid4())
        for person in (self.a, self.b, outsider):
            self.sync(person)
        self.assertTrue(self.voice(self.a, videoCapable=True)["videoSupported"])
        self.voice(self.a, "dial-video", to=self.b, videoCapable=True, status=409)
        self.voice(self.b, videoCapable=True)
        self.assertEqual(self.voice(self.a, "dial-video", to=self.b, videoCapable=True)["state"], "outgoing")
        self.voice(self.a, videoCapable=True, image=image, cameraOn=True)
        invite = self.voice(self.b, videoCapable=True)
        self.assertEqual((invite["state"], invite["video"], invite["frames"]), ("incoming", True, []))
        self.voice(self.b, "accept", status=409)
        accepted = self.voice(self.b, "accept", videoCapable=True)
        self.assertEqual((accepted["state"], accepted["frames"]), ("active", []))
        self.voice(self.a, videoCapable=True, image=image, cameraOn=True)
        self.assertEqual(self.voice(outsider, videoCapable=True)["frames"], [])
        self.assertEqual(self.voice(self.b, videoCapable=True)["frames"], [{"id": self.a, "jpeg": image}])
        self.assertEqual(self.voice(self.b, videoCapable=True)["frames"], [])
        self.voice(self.a, videoCapable=True)
        self.assertFalse(self.voice(self.b, videoCapable=True)["participants"][0]["cameraOn"])
        self.voice(self.b, "leave", videoCapable=True)
        self.assertEqual(self.voice(self.a, videoCapable=True)["state"], "idle")

    def test_video_group_independent_and_bounded(self):
        observer, fourth = str(uuid4()), str(uuid4())
        for person in (self.a, self.b, observer, fourth):
            self.sync(person)
        self.voice(self.a, "join-group-video", status=400)
        self.voice(self.a, "join-group-video", videoCapable=True)
        self.voice(self.b, "join-group-video", videoCapable=True)
        self.voice(observer, "join-group-video", videoCapable=True)
        self.voice(fourth, "join-group")
        self.assertFalse(self.voice(fourth)["video"])
        invalid = base64.b64encode(b"not jpeg").decode("ascii")
        overflow = base64.b64encode(b"\xff\xd8" + b"x"*24577 + b"\xff\xd9").decode("ascii")
        for value in (invalid, overflow):
            self.voice(self.a, videoCapable=True, image=value, cameraOn=True, status=400)
        frame = base64.b64encode(b"\xff\xd8camera-frame\xff\xd9").decode("ascii")
        self.voice(self.a, videoCapable=True, image=frame, cameraOn=True)
        self.voice(self.b, videoCapable=True, image=frame, cameraOn=True)
        self.assertEqual({row["id"] for row in self.voice(observer, videoCapable=True)["frames"]},
                         {self.a, self.b})
        self.assertEqual(self.voice(fourth)["frames"], [])
        self.voice(self.b, "leave", videoCapable=True)
        self.assertEqual(self.voice(observer, videoCapable=True)["state"], "active")

    def test_room_presentation_is_member_only_pause_clears_and_stop_releases(self):
        frame = base64.b64encode(b"\xff\xd8presentation-frame\xff\xd9").decode("ascii")
        watcher = str(uuid4())
        for person in (self.a, self.b, watcher):
            self.sync(person)
        caps = {"videoCapable": True, "presentationCapable": True}
        for person in (self.a, self.b):
            self.voice(person, "join-group-video", **caps)
        self.assertTrue(self.voice(self.a, **caps)["presentationSupported"])
        self.assertEqual(self.voice(self.a, presentation="off", status=400, **caps)["error"],
                         "Invalid voice request")
        self.voice(self.a, slides=frame, status=400, **caps)
        self.voice(self.a, presentation="paused", slides=frame, status=400, **caps)
        self.assertEqual(self.voice(self.b, **caps)["presentation"], {})
        self.voice(self.a, presentation="live", slides=frame, **caps)
        self.assertEqual(self.voice(watcher, **caps)["presentation"], {})
        self.assertEqual(self.voice(self.b, videoCapable=True)["presentation"], {})
        received = self.voice(self.b, **caps)["presentation"]
        self.assertEqual((received["id"], received["state"], received["jpeg"]), (self.a, "live", frame))
        self.assertNotIn("jpeg", self.voice(self.b, presentation="live", slides=frame, **caps)["presentation"])
        self.assertEqual(self.voice(self.b, **caps)["presentation"]["id"], self.a)
        # Native capture may emit no new frame on a static slide; an active heartbeat retains it.
        self.voice(self.a, presentation="live", slides=frame, **caps)
        self.now += .4
        self.voice(self.a, presentation="live", **caps)
        self.now += .25
        self.assertTrue(self.voice(self.b, **caps)["presentation"]["hasFrame"])
        # If heartbeats stop, viewers lose the cached image independently of the call timeout.
        self.now += 1
        self.assertNotIn("hasFrame", self.voice(self.b, **caps)["presentation"])
        self.voice(self.a, presentation="paused", **caps)
        paused = self.voice(self.b, **caps)["presentation"]
        self.assertEqual((paused["state"], "jpeg" in paused, "hasFrame" in paused), ("paused", False, False))
        self.voice(self.a, presentation="live", slides=frame, **caps)
        self.assertEqual(self.voice(self.b, **caps)["presentation"]["jpeg"], frame)
        self.voice(self.a, **caps)  # Stop before leaving the call.
        self.assertEqual(self.voice(self.b, **caps)["presentation"], {})
        # Another member can now present, and leaving releases their lease.
        self.voice(self.b, presentation="live", slides=frame, **caps)
        self.assertEqual(self.voice(self.a, **caps)["presentation"]["id"], self.b)
        self.voice(self.b, "leave", **caps)
        self.assertEqual(self.voice(self.a, **caps)["presentation"], {})

    def test_group_voice_scoping_mixing_expiry_and_limit(self):
        others = [str(uuid4()) for _ in range(3)]
        for i in (self.a, self.b, *others):
            self.sync(i)
        started = self.voice(self.a, "join-group")
        self.assertEqual((started["state"], started["mode"], started["participants"]), ("active", "group", []))
        present = self.voice(self.b)
        self.assertEqual((present["state"], present["groupActive"]), ("idle", True))
        self.assertEqual(self.voice(self.b, "join-group")["state"], "active")
        for i in others[:2]:
            self.voice(i, "join-group")
        self.voice(others[-1], "join-group", status=409)
        self.voice(self.a, pcm=self.tone(18000))
        self.voice(self.b, pcm=self.tone(18000))
        self.assertEqual(self.voice(others[0])["pcm"], self.tone(32767))
        self.assertEqual(self.voice(others[-1])["pcm"], "")
        self.voice(self.a, pcm=self.tone(1000, 3201), status=400)
        self.voice(self.a, pcm="YQ==", status=400)
        self.voice(self.b, pcm=self.tone(200), tick=False)
        self.voice(self.b, tick=False, status=429)
        self.now += 1
        self.assertEqual(self.voice(others[1])["pcm"], "")
        self.now += 7
        self.relay.expire()
        self.sync(others[-1])
        self.assertFalse(self.voice(others[-1])["groupActive"])

    def test_sync_voice_alerts_are_targeted_and_clear(self):
        idle = {"incoming": "", "peerName": "", "groupActive": False}
        observer = str(uuid4())
        self.assertEqual(self.sync(self.a)["voice"], idle)
        self.sync(self.b)
        self.sync(observer)
        self.voice(self.a, "dial", to=self.b)
        expected = self.sync(self.b)["voice"]
        self.assertRegex(expected["incoming"], r"^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$")
        self.assertNotEqual(expected["incoming"], self.a)
        self.assertEqual((expected["peerName"], expected["groupActive"]), ("Saeed", False))
        self.assertEqual(self.sync(self.b)["voice"], expected)
        self.assertEqual(self.sync(self.a)["voice"], idle)
        self.assertEqual(self.sync(observer)["voice"], idle)
        self.assertEqual(self.sync(self.b, room="other", token=TOKEN[::-1])["voice"], idle)
        self.voice(self.b, "accept")
        self.assertEqual(self.sync(self.b)["voice"], idle)
        self.voice(self.b, "leave")
        self.now += 3
        self.voice(self.a, "dial", to=self.b)
        self.assertNotEqual(self.sync(self.b)["voice"]["incoming"], expected["incoming"])
        self.voice(self.b, "decline")
        self.voice(observer, "join-group")
        self.assertEqual(self.sync(self.b)["voice"], idle | {"groupActive": True})
        self.now += 7
        self.assertEqual(self.sync(self.b)["voice"], idle)


if __name__ == "__main__":
    unittest.main()
