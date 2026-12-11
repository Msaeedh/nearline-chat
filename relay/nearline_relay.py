#!/usr/bin/env python3
"""Invite-only, bounded in-memory HTTP relay; run behind a local HTTPS proxy."""
import argparse
from array import array
import base64
import binascii
from collections import deque
from dataclasses import dataclass, field
import hashlib
import hmac
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
import secrets
import socket
import sys
import threading
import time
import unicodedata
from uuid import uuid4

MAX_BODY = 8 * 1024 * 1024
MAX_ATTACHMENT = 5 * 1024 * 1024  # legacy inline files and voice notes
MAX_FILE = 50_000_000
FILE_PART = 4_500_000  # divisible by three: concatenating canonical base64 has no interior padding
FILE_PART_TTL = 90
MAX_CURSOR = (1 << 53) - 1
# Includes base64 overhead for a 20 MiB room-file batch. Still per-room bounded.
ROOM_QUEUE_BYTES = 32 * 1024 * 1024
MAX_ROOMS = 8
MAX_PEERS = 16
MAX_OUTBOX = 4
MAX_ROOM_QUEUE = 256
MAX_RECIPIENT_QUEUE = 40
MAX_DEDUP = 1536
MESSAGE_TTL = 10 * 60
MEMBER_TTL = 20 * 60
PRESENCE_TTL = 10
MIN_SYNC_INTERVAL = 0.6
DYNAMIC_ROOM_LIMIT = 8
ROOM_IDLE_TTL = 2 * 60 * 60
ROOM_MAX_TTL = 24 * 60 * 60
ROOM_CREATE_WINDOW = 60
ROOM_CREATE_LIMIT = 6
ROOM_CREATE_SOURCE_LIMIT = 4
MAX_VOICE_PCM = 6400
MAX_VIDEO_JPEG = 24 * 1024
MAX_VOICE_BODY = 80 * 1024
VIDEO_FRAME_TTL = 0.9
MAX_GROUP_PEOPLE = 4
VOICE_POLL_MIN = 0.055
VOICE_OFFER_TTL = 25
VOICE_PRESENCE_TTL = 6
VOICE_FRAME_TTL = 0.65
VOICE_DIAL_INTERVAL = 2
ROOM_RE = re.compile(r"[A-Za-z0-9_-]{1,64}\Z")
TOKEN_RE = re.compile(r"[A-Za-z0-9_-]{32,128}\Z")
VERSION_RE = re.compile(r"[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}(?:[-+][A-Za-z0-9.-]{1,23})?\Z")
ID_RE = re.compile(r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\Z")


class RequestError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status


def digest(secret):
    return hashlib.sha256(secret.encode("ascii")).digest()


def checked(value, regexp):
    return isinstance(value, str) and regexp.fullmatch(value) is not None


def clean(value, maxlen, *, multiline=False):
    return isinstance(value, str) and len(value) <= maxlen and all(
        unicodedata.category(c) not in {"Cc", "Cs"} or (multiline and c in "\n\r\t")
        for c in value
    )


def parse_item(obj, sender):
    if not isinstance(obj, dict):
        raise RequestError(400, "Invalid message")
    mid, to, kind = (obj.get(k) for k in ("id", "to", "kind"))
    msg, label, data = (obj.get(k, "") for k in ("text", "name", "data"))
    if (not checked(mid, ID_RE) or to == sender
            or (to != "@room" if kind in ("room-text", "room-voice", "room-file") else not checked(to, ID_RE))):
        raise RequestError(400, "Invalid message or recipient")
    if kind in ("text", "room-text"):
        if (not clean(msg, 2000, multiline=True) or len(msg.encode("utf-8")) > 3072
                or not msg.strip() or label != "" or data != ""):
            raise RequestError(400, "Invalid text message")
    elif kind in ("file", "voice", "room-voice", "room-file", "file-part"):
        if (msg != "" or not clean(label, 160) or not label.strip() or label in (".", "..")
                or "/" in label or "\\" in label or not isinstance(data, str) or not data):
            raise RequestError(400, "Invalid attachment")
        if kind == "room-voice" and not label.lower().endswith((".wav", ".m4a")):
            raise RequestError(400, "Invalid voice note name")
        limit = MAX_ATTACHMENT
        if kind == "file-part":
            transfer, index, total, size = (obj.get(k) for k in ("transfer", "index", "total", "bytes"))
            if (not checked(transfer, ID_RE) or any(type(value) is not int for value in (index, total, size))
                    or not MAX_ATTACHMENT < size <= MAX_FILE or total != (size + FILE_PART - 1) // FILE_PART
                    or not 0 <= index < total):
                raise RequestError(400, "Invalid file part")
            limit = min(FILE_PART, size - index * FILE_PART)
        if len(data) > (limit + 2) // 3 * 4:
            raise RequestError(413, "Attachment part exceeds its limit")
        try:
            decoded = base64.b64decode(data, validate=True)
        except (ValueError, binascii.Error):
            raise RequestError(400, "Invalid attachment encoding") from None
        if not decoded or len(decoded) > limit:
            raise RequestError(413, "Attachment part exceeds its limit")
        if kind == "file-part" and len(decoded) != limit:
            raise RequestError(400, "File part has the wrong length")
        if base64.b64encode(decoded).decode("ascii") != data:
            raise RequestError(400, "Invalid attachment encoding")
    elif kind == "shared-control":
        action, share = obj.get("action"), obj.get("share")
        if (action not in ("offer", "request", "withdraw", "declined", "sent", "unavailable")
                or not checked(share, ID_RE) or msg != "" or data != ""):
            raise RequestError(400, "Invalid private share control")
        if action == "offer":
            if (not clean(label, 160) or not label.strip() or label in (".", "..")
                    or "/" in label or "\\" in label):
                raise RequestError(400, "Invalid private share filename")
        elif label != "":
            raise RequestError(400, "Unexpected private share filename")
    else:
        raise RequestError(400, "Unsupported message kind")
    item = {"id": mid, "to": to, "from": sender, "kind": kind, "text": msg, "name": label, "data": data}
    if kind in ("text", "room-text") and checked(obj.get("replyTo"), ID_RE) and obj["replyTo"] != mid:
        item["replyTo"] = obj["replyTo"]
    if kind == "shared-control":
        item.update(action=action, share=share)
    if kind == "file-part":
        item.update(transfer=transfer, index=index, total=total, bytes=size)
    return item


@dataclass
class Member:
    key_hash: bytes
    name: str
    seen: float
    file_chunks: bool = False
    photo: str = ""
    external_shares: bool = False
    app_version: str = ""


@dataclass
class Draft:
    value: dict
    added: float
    size: int


@dataclass
class VoiceCall:
    mode: str
    participants: dict
    created: float
    caller: str = ""
    active: bool = False
    audio: dict = field(default_factory=dict)
    video: bool = False
    images: dict = field(default_factory=dict)
    presenter: str = ""
    presentation: str = ""
    presentation_frame: tuple = ()
    offer_id: str = field(default_factory=lambda: str(uuid4()))

    def remove(self, identity):
        self.participants.pop(identity, None)
        self.images.pop(identity, None)
        if identity == self.presenter:
            self.clear_presentation()
        self.audio = {pair: stream for pair, stream in self.audio.items() if identity not in pair}
        if self.mode == "direct":
            self.participants.clear()
            self.audio.clear()
            self.images.clear()

    def clear_presentation(self):
        self.presenter = self.presentation = ""
        self.presentation_frame = ()

    @staticmethod
    def trim_stream(stream, now):
        while stream and now - stream[0][0] >= VOICE_FRAME_TTL:
            stream.popleft()

    def send(self, sender, raw, now):
        for recipient in self.participants:
            if recipient != sender:
                stream = self.audio.setdefault((recipient, sender), deque(maxlen=2))
                self.trim_stream(stream, now)
                stream.append((now, raw))

    def receive(self, recipient, now):
        sources = []
        for sender in self.participants:
            stream = self.audio.get((recipient, sender))
            if not stream:
                continue
            self.trim_stream(stream, now)
            if stream:
                # Bound queued audio delay; consume at most one frame per exchange.
                sources.append(stream.popleft()[1])
        if not sources:
            return ""
        if len(sources) == 1:
            return base64.b64encode(sources[0]).decode("ascii")
        tracks = [array("h", raw) for raw in sources]
        if sys.byteorder != "little":
            for samples in tracks:
                samples.byteswap()
        mixed = array("h", (max(-32768, min(32767, sum(track[i] for track in tracks if i < len(track))))
                             for i in range(max(map(len, tracks)))))
        if sys.byteorder != "little":
            mixed.byteswap()
        return base64.b64encode(mixed.tobytes()).decode("ascii")


# Activity is separate from the delivery cursor: fetching a message never
# marks it seen. Actors/names are derived from authenticated room membership.
ACTIVITY_EMOJI = {"👍", "❤️", "😂", "😮", "😢", "🎉", "🔥", "👎"}
MAX_ACTIVITY_ROWS = 256
MAX_ACTIVITY_WATCH = 32
MAX_ACTIVITY_OPS = 32


@dataclass
class ActivityRow:
    recipient: str
    time: float
    kind: str = ""
    delivered: set = field(default_factory=set)
    seen: dict = field(default_factory=dict)
    reactions: dict = field(default_factory=dict)
    revision: int = 0


def activity_key(item):
    if item["kind"] == "shared-control":
        return None
    if item["kind"] == "file-part":
        if item["index"] + 1 != item["total"]:
            return None
        return item["from"], item["transfer"]
    return item["from"], item["id"]


def sync_activity(room, body, identity, name, room_chat):
    if body.get("messageActivitySupported") is not True:
        return {}
    mutations = body.get("activityOps", [])
    watches = body.get("activityWatch", [])
    if not isinstance(mutations, list) or not isinstance(watches, list):
        return {"messageActivitySupported": True, "messageActivity": []}

    def visible(item):
        if not isinstance(item, dict):
            return None
        author, mid, group = (item.get(k) for k in ("author", "id", "room"))
        if not checked(author, ID_RE) or not checked(mid, ID_RE) or type(group) is not bool:
            return None
        row = room.activity.get((author, mid))
        if (row is None or group != (row.recipient == "@room")
                or (group and not room_chat)
                or (identity != author and identity not in row.delivered)):
            return None
        return row

    for item in mutations[:MAX_ACTIVITY_OPS]:
        row = visible(item)
        if row is None:
            continue
        if (item.get("seen") is True and identity != item["author"]
                and identity not in row.seen and len(row.seen) < MAX_PEERS):
            row.seen[identity] = name
            row.revision += 1
        emoji = item.get("emoji")
        if isinstance(emoji, str) and (emoji in ACTIVITY_EMOJI or emoji == ""):
            previous = row.reactions.get(identity)
            if not emoji and previous is not None:
                del row.reactions[identity]
                row.revision += 1
            elif emoji and previous != (name, emoji) and (previous is not None or len(row.reactions) < MAX_PEERS):
                row.reactions[identity] = (name, emoji)
                row.revision += 1
    result = []
    for item in watches[:MAX_ACTIVITY_WATCH]:
        row = visible(item)
        if row is None or item.get("revision") == row.revision or row.revision == 0:
            continue
        result.append({"author": item["author"], "id": item["id"], "room": item["room"],
                       "revision": row.revision,
                       "peer": "" if item["room"] else (row.recipient if identity == item["author"] else item["author"]),
                       "seenBy": [{"id": user, "name": label} for user, label in row.seen.items()],
                       "reactions": [{"id": user, "name": label, "emoji": emoji}
                                     for user, (label, emoji) in row.reactions.items()]})
    return {"messageActivitySupported": True, "messageActivity": result}


@dataclass
class Room:
    secret_hash: bytes
    seq: int
    members: dict = field(default_factory=dict)
    queue: list = field(default_factory=list)
    recent: dict = field(default_factory=dict)
    queue_size: int = 0
    file_parts: dict = field(default_factory=dict)
    created: float = None
    touched: float = None
    calls: list = field(default_factory=list)
    last_voice_request: dict = field(default_factory=dict)
    video_peers: set = field(default_factory=set)
    last_dial: dict = field(default_factory=dict)
    owner_hash: bytes = b""
    title: str = ""
    description: str = ""
    voice_notes: bool = False
    group_calls: bool = True
    activity: dict = field(default_factory=dict)
    grants: dict = field(default_factory=dict)
    invites: dict = field(default_factory=dict)
    moderators: dict = field(default_factory=dict)
    owners: set = field(default_factory=set)
    kicked: set = field(default_factory=set)
    pins: dict = field(default_factory=dict)
    admin_results: dict = field(default_factory=dict)
    edits: dict = field(default_factory=dict)

    def trim(self, now, member=None, cursor=0):
        self.members = {k: v for k, v in self.members.items() if now - v.seen < MEMBER_TTL}
        self.invites = {key: value for key, value in self.invites.items() if value[1] > now}
        self.admin_results = {key: value for key, value in self.admin_results.items()
                              if now - value[0] < MESSAGE_TTL}
        self.edits = {key: value for key, value in self.edits.items() if now - value[0] < MESSAGE_TTL}
        self.recent = {k: v for k, v in self.recent.items() if now - v[0] < MESSAGE_TTL}
        self.activity = {k: v for k, v in self.activity.items() if now - v.time < MESSAGE_TTL}
        self.queue = [m for m in self.queue if now - m.added < MESSAGE_TTL
                      and not (m.value["to"] == member and m.value["seq"] <= cursor)]
        self.queue_size = sum(m.size for m in self.queue)
        self.file_parts = {r: v for r, v in self.file_parts.items()
                           if r in self.members and v[0] in self.members and now - v[-1] < FILE_PART_TTL}
        self.last_voice_request = {i: t for i, t in self.last_voice_request.items() if i in self.members}
        self.video_peers.intersection_update(self.members)
        self.last_dial = {i: t for i, t in self.last_dial.items() if i in self.members}
        for call in self.calls:
            if not call.active:
                if now - call.created >= VOICE_OFFER_TTL:
                    call.remove(call.caller)
                elif call.caller not in self.members or now - call.participants[call.caller] >= VOICE_PRESENCE_TTL:
                    call.remove(call.caller)
                continue
            for identity, last_seen in list(call.participants.items()):
                if identity not in self.members or now - last_seen >= VOICE_PRESENCE_TTL:
                    call.remove(identity)
            for pair, stream in list(call.audio.items()):
                call.trim_stream(stream, now)
                if not stream:
                    del call.audio[pair]
        self.calls = [call for call in self.calls if call.participants]

    def find_call(self, identity):
        return next((call for call in self.calls if identity in call.participants), None)

    def group_call(self, video=False):
        return next((call for call in self.calls if call.mode == "group" and call.video == video), None)


class Relay:
    def __init__(self, config, clock=time.monotonic, *, allow_room_create=False):
        start = time.time_ns() // 1_000_000 * 1024
        self.rooms = {name: Room(digest(token), start) for name, token in config.items()}
        self.clock = clock
        self.lock = threading.Lock()
        self.unknown = bytes(32)
        self.allow_room_create = allow_room_create
        self.creations = deque()

    def trim_rooms(self, now):
        for name, room in list(self.rooms.items()):
            if room.created is not None and (now - room.created >= ROOM_MAX_TTL or now - room.touched >= ROOM_IDLE_TTL):
                del self.rooms[name]
            else:
                room.trim(now)

    def expire(self):
        with self.lock:
            now = self.clock()
            self.trim_rooms(now)

    def authenticate_room(self, room, token, now, identity, key_hash, allow_join=False):
        r = self.rooms.get(room)
        if r and r.created is not None and (now - r.created >= ROOM_MAX_TTL or now - r.touched >= ROOM_IDLE_TTL):
            del self.rooms[room]
            r = None
        token_hash = digest(token)
        match = hmac.compare_digest(token_hash, r.secret_hash if r else self.unknown)
        proof = (identity, key_hash)
        if not r or proof in r.kicked:
            raise RequestError(403, "Invalid room or invite token")
        if match:
            return r, None
        if token_hash in r.grants.get(proof, ()):
            return r, None
        invite = r.invites.get(token_hash)
        if allow_join and invite and invite[1] > now and (not invite[2] or not invite[3]):
            return r, token_hash
        raise RequestError(403, "Invalid room or invite token")

    @staticmethod
    def administer(r, request, identity, proof, owns_room, now):
        if request is None:
            return {}
        op = request.get("id") if isinstance(request, dict) else None
        if not checked(op, ID_RE):
            return {}
        stamp = (identity, proof, op)
        previous = r.admin_results.get(stamp)
        if previous is not None:
            return previous[1]
        answer = {"id": op, "ok": False}
        if len(r.admin_results) >= 128:
            return answer
        kind = request.get("action")
        member = request.get("member")
        target = r.members.get(member) if checked(member, ID_RE) and member != identity else None
        moderator = hmac.compare_digest(r.moderators.get(identity, b""), proof)
        if kind in ("edit", "delete"):
            message = request.get("message")
            if checked(message, ID_RE):
                label = (identity, message)
                item = r.activity.get(label)
                previous = r.edits.get(label)
                text = request.get("text", "")
                deleting = kind == "delete"
                if (item and (label in r.edits or len(r.edits) < 48) and not (previous and previous[2]["deleted"])
                        and type(request.get("room")) is bool and request["room"] == (item.recipient == "@room")
                        and (deleting or (item.kind in ("room-text", "text") and clean(text, 2000, multiline=True)
                             and bool(text.strip()) and len(text.encode("utf-8")) <= 3072))):
                    r.seq += 1
                    r.edits[label] = (now, item.recipient, {"sender": identity, "message": message,
                        "deleted": deleting, "text": "" if deleting else text.strip(), "revision": r.seq})
                    if deleting:
                        r.pins.pop(label, None)
                        r.queue = [row for row in r.queue if not (row.value["from"] == identity and
                            (row.value["id"] == message or row.value.get("transfer") == message))]
                        r.queue_size = sum(row.size for row in r.queue)
                    else:
                        for row in r.queue:
                            if row.value["from"] == identity and row.value["id"] == message:
                                row.value["text"] = text.strip()
                    answer["ok"] = True
        elif kind == "invite" and owns_room and len(r.invites) < 24:
            minutes, once = request.get("minutes"), request.get("once")
            if type(minutes) is int and 1 <= minutes <= 1440 and type(once) is bool:
                token, invite_id = secrets.token_urlsafe(32), str(uuid4())
                r.invites[digest(token)] = (invite_id, now + minutes * 60, once, False)
                answer.update(ok=True, token=token)
        elif kind == "revoke" and owns_room:
            invite_id = request.get("invite")
            for key, value in tuple(r.invites.items()):
                if value[0] == invite_id:
                    del r.invites[key]
                    answer["ok"] = True
                    break
        elif kind in ("grant", "demote") and owns_room and checked(member, ID_RE):
            if kind == "grant" and target and member not in r.owners and len(r.moderators) < MAX_PEERS:
                r.moderators[member] = target.key_hash
                answer["ok"] = True
            elif kind == "demote" and member in r.moderators:
                del r.moderators[member]
                answer["ok"] = True
        elif kind == "kick" and (owns_room or moderator) and target and member not in r.owners:
            elevated = hmac.compare_digest(r.moderators.get(member, b""), target.key_hash)
            if (owns_room or not elevated) and len(r.kicked) < 256:
                r.kicked.add((member, target.key_hash))
                r.members.pop(member, None)
                r.moderators.pop(member, None)
                r.grants.pop((member, target.key_hash), None)
                r.queue = [row for row in r.queue if row.value["to"] != member]
                r.queue_size = sum(row.size for row in r.queue)
                r.trim(now)
                answer["ok"] = True
        elif kind in ("pin", "unpin") and (owns_room or moderator):
            sender, message = request.get("sender"), request.get("message")
            if checked(sender, ID_RE) and checked(message, ID_RE):
                label = (sender, message)
                item = r.activity.get(label)
                if kind == "pin" and item and item.recipient == "@room" and len(r.pins) < 24:
                    r.pins[label] = now
                    answer["ok"] = True
                elif kind == "unpin" and label in r.pins:
                    del r.pins[label]
                    answer["ok"] = True
        r.admin_results[stamp] = (now, answer)
        return answer

    def create_room(self, body, source):
        if not self.allow_room_create:
            raise RequestError(403, "This relay does not allow room creation")
        if not isinstance(body, dict) or body:
            raise RequestError(400, "Expected an empty JSON object")
        with self.lock:
            now = self.clock()
            while self.creations and now - self.creations[0][0] >= ROOM_CREATE_WINDOW:
                self.creations.popleft()
            if (len(self.creations) >= ROOM_CREATE_LIMIT
                    or sum(previous == source for _, previous in self.creations) >= ROOM_CREATE_SOURCE_LIMIT):
                raise RequestError(429, "Too many new rooms. Try again shortly.")
            self.trim_rooms(now)
            if sum(r.created is not None for r in self.rooms.values()) >= DYNAMIC_ROOM_LIMIT:
                raise RequestError(503, "This relay has reached its temporary room limit")
            room = "room-" + secrets.token_urlsafe(12)
            while room in self.rooms:
                room = "room-" + secrets.token_urlsafe(12)
            token = secrets.token_urlsafe(32)
            owner = secrets.token_urlsafe(32)
            start = time.time_ns() // 1_000_000 * 1024
            self.rooms[room] = Room(digest(token), start, created=now, touched=now, owner_hash=digest(owner))
            self.creations.append((now, source))
            return {"room": room, "token": token, "owner": owner}

    def voice(self, body):
        if not isinstance(body, dict):
            raise RequestError(400, "Expected a JSON object")
        room, token, identity, key, action = (body.get(k) for k in ("room", "token", "id", "key", "action"))
        target = body.get("to", "")
        audio = body.get("pcm", "")
        supports_video = body.get("videoCapable", False)
        image = body.get("image", "")
        camera_on = body.get("cameraOn", False)
        supports_presentation = body.get("presentationCapable", False)
        presentation = body.get("presentation", "")
        slides = body.get("slides", "")
        dial = action in ("dial", "dial-video")
        if (not checked(room, ROOM_RE) or not checked(token, TOKEN_RE)
                or not checked(identity, ID_RE) or not checked(key, TOKEN_RE)
                or action not in ("poll", "dial", "dial-video", "accept", "decline", "join-group", "join-group-video", "leave")
                or type(supports_video) is not bool or type(camera_on) is not bool
                or not isinstance(image, str) or len(image) > MAX_VIDEO_JPEG * 4 // 3
                or (image and (action != "poll" or not supports_video or not camera_on))
                or (camera_on and not supports_video)
                or type(supports_presentation) is not bool
                or (supports_presentation and not supports_video)
                or presentation not in ("", "live", "paused")
                or (presentation and (not supports_presentation or action != "poll"))
                or not isinstance(slides, str) or len(slides) > MAX_VIDEO_JPEG * 4 // 3
                or (slides and presentation != "live")
                or (action in ("dial-video", "join-group-video") and not supports_video)
                or not isinstance(audio, str) or len(audio) > ((MAX_VOICE_PCM + 2) // 3) * 4
                or (dial and (not checked(target, ID_RE) or target == identity))
                or (not dial and target != "")
                or (action != "poll" and audio)):
            raise RequestError(400, "Invalid voice request")
        try:
            raw = base64.b64decode(audio, validate=True)
            jpeg = base64.b64decode(image, validate=True)
            slideshow_jpeg = base64.b64decode(slides, validate=True)
        except (ValueError, binascii.Error):
            raise RequestError(400, "Invalid voice frame") from None
        if len(raw) % 2 or len(raw) > MAX_VOICE_PCM or base64.b64encode(raw).decode("ascii") != audio:
            raise RequestError(400, "Invalid voice frame")
        # Relay never decompresses images. Client enforces the JPEG pixel budget before decoding.
        for encoded, frame in ((image, jpeg), (slides, slideshow_jpeg)):
            if encoded and (not 4 <= len(frame) <= MAX_VIDEO_JPEG or not frame.startswith(b"\xff\xd8")
                            or not frame.endswith(b"\xff\xd9") or base64.b64encode(frame).decode("ascii") != encoded):
                raise RequestError(400, "Invalid video frame")
        with self.lock:
            now = self.clock()
            r, _ = self.authenticate_room(room, token, now, identity, digest(key))
            r.trim(now)
            member = r.members.get(identity)
            if (not member or now - member.seen >= PRESENCE_TTL
                    or not hmac.compare_digest(digest(key), member.key_hash)):
                raise RequestError(403, "Join the room before using voice")
            if now - r.last_voice_request.get(identity, float("-inf")) < VOICE_POLL_MIN:
                raise RequestError(429, "Voice requests are too frequent")
            r.last_voice_request[identity] = now
            call = r.find_call(identity)
            if supports_video:
                r.video_peers.add(identity)
            else:
                r.video_peers.discard(identity)
                if call and call.video:
                    # An older/UI-less client must neither accept nor receive video-call media.
                    raise RequestError(409, "Update Nearline to join this video call")
            if dial:
                video = action == "dial-video"
                peer = r.members.get(target)
                if not peer or now - peer.seen >= PRESENCE_TTL:
                    raise RequestError(409, "That person is offline")
                if call or r.find_call(target):
                    raise RequestError(409, "Someone is already in a call")
                if now - r.last_dial.get(identity, float("-inf")) < VOICE_DIAL_INTERVAL:
                    raise RequestError(429, "Wait a moment before calling again")
                if video and target not in r.video_peers:
                    raise RequestError(409, "That person is not available for video")
                r.last_dial[identity] = now
                call = VoiceCall("direct", {identity: now, target: now}, now, caller=identity, video=video)
                r.calls.append(call)
            elif action in ("accept", "decline"):
                if not call or call.mode != "direct" or call.active or call.caller == identity:
                    raise RequestError(409, "This invitation is no longer available")
                if action == "accept":
                    call.active = True
                    call.participants = dict.fromkeys(call.participants, now)
                else:
                    call.remove(identity)
                    r.calls.remove(call)
                    call = None
            elif action in ("join-group", "join-group-video"):
                video = action == "join-group-video"
                if not r.group_calls:
                    raise RequestError(403, "The room creator disabled group calls")
                if call and (call.mode != "group" or call.video != video):
                    raise RequestError(409, "Leave the direct call before joining group voice")
                if not call:
                    call = r.group_call(video)
                    if not call:
                        call = VoiceCall("group", {}, now, active=True, video=video)
                        r.calls.append(call)
                    if len(call.participants) >= MAX_GROUP_PEOPLE:
                        raise RequestError(409, "Group voice is full")
                    call.participants[identity] = now
            elif action == "leave":
                if call:
                    call.remove(identity)
                    if not call.participants:
                        r.calls.remove(call)
                    call = None
            pcm = ""
            frames = []
            presentation_result = {}
            if not call:
                state = "idle"
                mode = ""
                others = []
            else:
                call.participants[identity] = now
                mode = call.mode
                state = ("active" if call.active else "outgoing" if identity == call.caller else "incoming")
                others = [{"id": i, "name": r.members[i].name} for i in call.participants
                          if i != identity and i in r.members]
                if call.active:
                    if raw:
                        call.send(identity, raw, now)
                    pcm = call.receive(identity, now)
                    if call.video:
                        if not camera_on:
                            call.images.pop(identity, None)
                        elif jpeg:
                            call.images[identity] = (now, image, set())
                        # One fresh frame per sender, at most once per recipient.
                        for sender, (timestamp, encoded, viewers) in list(call.images.items()):
                            if now - timestamp >= VIDEO_FRAME_TTL:
                                del call.images[sender]
                            elif sender != identity:
                                if identity not in viewers:
                                    frames.append({"id": sender, "jpeg": encoded})
                                    viewers.add(identity)
                        for peer in others:
                            peer["cameraOn"] = peer["id"] in call.images
                        if call.mode == "group":
                            if presentation and (not call.presenter or call.presenter == identity):
                                call.presenter = identity
                                call.presentation = presentation
                                if presentation == "paused":
                                    call.presentation_frame = ()
                                elif slides:
                                    call.presentation_frame = (now, slides, set())
                                elif call.presentation_frame:
                                    timestamp, encoded, viewers = call.presentation_frame
                                    if now - timestamp < VIDEO_FRAME_TTL:
                                        # Some native window backends only deliver frames on changes.
                                        # Keep a static slide while the verified presenter still polls.
                                        call.presentation_frame = (now, encoded, viewers)
                                    else:
                                        call.presentation_frame = ()
                            elif call.presenter == identity:
                                # Stop is also the fail-closed default if the presenter restarts or downgrades.
                                call.clear_presentation()
                            if supports_presentation and call.presenter:
                                presentation_result = {"state": call.presentation, "id": call.presenter,
                                                       "name": r.members[call.presenter].name}
                                if call.presentation_frame:
                                    timestamp, encoded, viewers = call.presentation_frame
                                    if now - timestamp >= VIDEO_FRAME_TTL:
                                        call.presentation_frame = ()
                                    elif identity != call.presenter and identity not in viewers:
                                        presentation_result["jpeg"] = encoded
                                        viewers.add(identity)
                                    if call.presentation_frame:
                                        presentation_result["hasFrame"] = True
            return {"state": state, "mode": mode, "peerName": (others[0]["name"] if others and mode == "direct" else ""),
                    "participants": others, "groupActive": r.group_call() is not None, "pcm": pcm,
                    "videoSupported": True, "video": bool(call and call.video),
                    "groupVideoActive": r.group_call(True) is not None, "frames": frames,
                    "presentationSupported": True, "presentation": presentation_result}

    def sync(self, body):
        if not isinstance(body, dict):
            raise RequestError(400, "Expected a JSON object")
        room, token, identity, key, name, cursor, outgoing = (
            body.get(k) for k in ("room", "token", "id", "key", "name", "cursor", "outbox")
        )
        if (not checked(room, ROOM_RE) or not checked(token, TOKEN_RE)
                or not checked(identity, ID_RE) or not checked(key, TOKEN_RE)
                or not clean(name, 48) or not name.strip()
                or type(cursor) is not int or not 0 <= cursor <= MAX_CURSOR
                or not isinstance(outgoing, list) or len(outgoing) > MAX_OUTBOX):
            raise RequestError(400, "Invalid sync request")
        chunks = body.get("fileChunks", False)
        if not isinstance(chunks, bool):
            raise RequestError(400, "Invalid client capability")
        external_shares = body.get("externalShares", False)
        if type(external_shares) is not bool:
            raise RequestError(400, "Invalid client capability")
        app_version = body.get("appVersion", "")
        if not checked(app_version, VERSION_RE):
            app_version = ""
        photo = body.get("photo", "")
        if not isinstance(photo, str) or len(photo) > 16 * 1024:
            raise RequestError(400, "Invalid profile photo")
        if photo:
            try:
                raw_photo = base64.b64decode(photo, validate=True)
            except (ValueError, binascii.Error):
                raise RequestError(400, "Invalid profile photo") from None
            if (not raw_photo.startswith(b"\xff\xd8\xff") or not raw_photo.endswith(b"\xff\xd9")
                    or base64.b64encode(raw_photo).decode("ascii") != photo):
                raise RequestError(400, "Invalid profile photo")
        room_chat = body.get("roomChat", False)
        room_files = body.get("roomFiles", False)
        owner = body.get("roomOwner", "")
        options = body.get("roomOptions")
        if (not isinstance(room_chat, bool) or type(room_files) is not bool
                or (owner != "" and not checked(owner, TOKEN_RE))
                or (options is not None and (not isinstance(options, dict)
                    or not clean(options.get("title"), 64) or not clean(options.get("description"), 250)
                    or ("voiceNotes" in options and type(options["voiceNotes"]) is not bool)
                    or ("groupCalls" in options and type(options["groupCalls"]) is not bool)))):
            raise RequestError(400, "Invalid room options")
        # Reject unauthenticated participants before decoding large attachments.
        # Do not keep the lock during this potentially expensive validation.
        key_hash = digest(key)
        with self.lock:
            self.authenticate_room(room, token, self.clock(), identity, key_hash, allow_join=True)
        out = [parse_item(msg, identity) for msg in outgoing]
        if len({msg["id"] for msg in out}) != len(out):
            raise RequestError(400, "Duplicate message in request")

        with self.lock:
            now = self.clock()
            r, invite_hash = self.authenticate_room(room, token, now, identity, key_hash, allow_join=True)
            # A process restart can invalidate an old cursor. An ahead-of-server
            # cursor must never delete queued data or skip everyone else's sync.
            reset = cursor > r.seq
            cursor = 0 if reset else cursor
            r.trim(now)
            member = r.members.get(identity)
            if member:
                if not hmac.compare_digest(key_hash, member.key_hash):
                    raise RequestError(409, "Device identity is already in use")
                if now - member.seen < MIN_SYNC_INTERVAL:
                    raise RequestError(429, "Sync too frequent")
            elif len(r.members) == MAX_PEERS:
                raise RequestError(503, "This room has reached its device limit")
            owns_room = bool(owner and r.owner_hash and hmac.compare_digest(digest(owner), r.owner_hash))
            if options is not None:
                if not owns_room:
                    raise RequestError(403, "Room owner authorization required")
                r.title = options["title"].strip()
                r.description = options["description"].strip()
                r.voice_notes = options.get("voiceNotes", r.voice_notes)
                r.group_calls = options.get("groupCalls", r.group_calls)
                if not r.group_calls:
                    r.calls = [call for call in r.calls if call.mode != "group"]
            r.trim(now, identity, cursor)
            if invite_hash is not None:
                proof = (identity, key_hash)
                if len(r.grants) >= 256 or len(r.grants.get(proof, ())) >= 16:
                    raise RequestError(503, "This room has reached its invitation limit")
                r.grants.setdefault(proof, set()).add(invite_hash)
                label, expires, once, _ = r.invites[invite_hash]
                if once:
                    r.invites[invite_hash] = (label, expires, once, True)
            r.members[identity] = Member(key_hash, name.strip(), now, chunks, photo, external_shares, app_version)
            if owns_room:
                if len(r.owners) < 32:
                    r.owners.add(identity)
            admin = self.administer(r, body.get("roomAdmin"), identity, key_hash, owns_room, now)
            if r.created is not None:
                r.touched = now
            accepted, rejected = [], []
            for item in out:
                rid = item["to"]
                dedup = (identity, item["id"])
                prior = r.recent.get(dedup)
                if prior:
                    if prior[1] == rid:
                        accepted.append(item["id"])
                    else:
                        rejected.append(item["id"])
                    continue
                size = len(item["data"]) + 8192
                if ((rid not in r.members and (rid != "@room" or not room_chat))
                        or (item["kind"] == "room-voice" and not r.voice_notes)
                        or (item["kind"] == "room-file" and not room_files)):
                    rejected.append(item["id"])
                    continue
                if item["kind"] == "shared-control" and (
                        not external_shares or not r.members[rid].external_shares
                        or now - r.members[rid].seen >= PRESENCE_TTL):
                    rejected.append(item["id"])
                    continue
                if rid == "@room":
                    group_indices = [i for i, draft in enumerate(r.queue) if draft.value["to"] == "@room"]
                    if len(group_indices) >= MAX_RECIPIENT_QUEUE:
                        r.queue_size -= r.queue.pop(group_indices[0]).size
                if (len(r.queue) >= MAX_ROOM_QUEUE
                        or len(r.recent) >= MAX_DEDUP or r.queue_size + size > ROOM_QUEUE_BYTES
                        or sum(m.value["to"] == rid for m in r.queue) >= MAX_RECIPIENT_QUEUE):
                    continue
                if item["kind"] == "file-part":
                    if not r.members[rid].file_chunks:
                        rejected.append(item["id"])
                        continue
                    signature = (identity, item["transfer"], item["name"], item["bytes"])
                    active = r.file_parts.get(rid)
                    if active is not None and active[:-2] != signature:
                        # Keep streams ordered so the receiver only needs one assembly buffer.
                        continue
                    if item["index"] != (active[-2] if active else 0):
                        rejected.append(item["id"])
                        continue
                    if item["index"] + 1 == item["total"]:
                        r.file_parts.pop(rid, None)
                    else:
                        r.file_parts[rid] = (*signature, item["index"] + 1, now)
                r.seq += 1
                item["seq"] = r.seq
                r.queue.append(Draft(item, now, size))
                r.queue_size += size
                r.recent[dedup] = (now, rid)
                topic = activity_key(item)
                if topic is not None:
                    if len(r.activity) >= MAX_ACTIVITY_ROWS:
                        r.activity.pop(next(iter(r.activity)))
                    r.activity.setdefault(topic, ActivityRow(rid, now, item["kind"]))
                accepted.append(item["id"])
            pending = []
            size = 0
            through = r.seq
            for m in r.queue:
                receiver = m.value["to"]
                if ((receiver == identity or (receiver == "@room" and room_chat and m.value["from"] != identity
                        and (m.value["kind"] != "room-file" or room_files)))
                        and m.value["seq"] > cursor):
                    if size + m.size > MAX_BODY - 384 * 1024 or len(pending) >= 24:
                        through = pending[-1]["seq"]
                        break
                    size += m.size
                    pending.append({k: v for k, v in m.value.items() if k != "to"})
                    topic = activity_key(m.value)
                    activity = r.activity.get(topic)
                    if activity is not None and len(activity.delivered) < MAX_PEERS:
                        activity.delivered.add(identity)
            peers = [({"id": peerid, "name": peer.name, "online": now - peer.seen < PRESENCE_TTL}
                      | ({"fileChunks": True} if peer.file_chunks else {})
                      | ({"photo": peer.photo} if peer.photo else {})
                      | ({"externalShares": True} if peer.external_shares else {})
                      | ({"appVersion": peer.app_version} if peer.app_version else {})
                      | ({"roomModerator": True} if hmac.compare_digest(r.moderators.get(peerid, b""), peer.key_hash) else {})
                      | ({"roomCreator": True} if peerid in r.owners else {})
                      | ({"lastSeenAgoMs": max(0, int((now - peer.seen) * 1000))}
                         if peer.app_version or body.get("presenceDetails") is True else {}))
                     for peerid, peer in r.members.items() if peerid != identity]
            call = r.find_call(identity)
            inbound = call and call.mode == "direct" and not call.active and call.caller != identity
            voice = {"incoming": call.offer_id if inbound else "",
                     "peerName": r.members[call.caller].name if inbound else "",
                     "groupActive": r.group_call() is not None}
            activity = sync_activity(r, body, identity, r.members[identity].name, room_chat)
            return {"peers": peers, "messages": pending, "cursor": through, "cursorReset": reset,
                    **activity,
                    "accepted": accepted, "rejected": rejected, "voice": voice, "externalShares": True,
                    "roomChat": True, "roomFiles": True, "roomOwner": owns_room, "roomTitle": r.title, "roomDescription": r.description,
                    "roomVoiceNotes": r.voice_notes, "roomGroupCalls": r.group_calls,
                    "roomAdministration": True, "roomModerator": hmac.compare_digest(r.moderators.get(identity, b""), key_hash),
                    "roomAdminResult": admin, "roomMessageMutation": True,
                    "roomEdits": [entry | {"room": target == "@room",
                        "peer": "" if target == "@room" else target if entry["sender"] == identity else entry["sender"]}
                        for _, target, entry in r.edits.values()
                        if (room_chat and target == "@room") or identity in (target, entry["sender"])],
                    "roomPins": [{"sender": sender, "message": message} for sender, message in r.pins],
                    "managedInvites": [{"id": item[0], "remaining": max(0, int(item[1]-now)),
                        "once": item[2], "used": item[3]} for item in r.invites.values()] if owns_room else []}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        # Keep invite tokens, request contents and device metadata out of logs.
        pass

    def do_GET(self):
        if self.path == "/healthz":
            self.reply(200, {"ok": True})
        else:
            self.reply(404, {"error": "Not found"})

    def do_POST(self):
        if self.path not in ("/v1/sync", "/v1/rooms", "/v1/voice"):
            self.reply(404, {"error": "Not found"})
            return
        try:
            lengths = self.headers.get_all("Content-Length", [])
            if self.headers.get("Transfer-Encoding") or len(lengths) != 1 or not re.fullmatch(r"[0-9]{1,12}", lengths[0]):
                raise RequestError(400, "Invalid content length")
            length = int(lengths[0])
            limit = MAX_BODY if self.path == "/v1/sync" else MAX_VOICE_BODY if self.path == "/v1/voice" else 1024
            if not 0 < length <= limit:
                raise RequestError(413, "Request exceeds this endpoint's size limit")
            if self.headers.get_content_type() != "application/json":
                raise RequestError(415, "Expected application/json")
            raw = self.rfile.read(length)
            if len(raw) != length:
                raise RequestError(400, "Incomplete body")
            try:
                payload = json.loads(raw.decode("utf-8"))
            except (UnicodeError, ValueError, RecursionError):
                raise RequestError(400, "Invalid JSON") from None
            if self.path == "/v1/voice":
                result = self.server.relay.voice(payload)
            elif self.path == "/v1/rooms":
                # Trust socket metadata only. For loopback proxy deployments, the
                # per-source ceiling is shared, not bypassable with a fake XFF.
                result = self.server.relay.create_room(payload, self.client_address[0])
            else:
                result = self.server.relay.sync(payload)
            self.reply(200, result)
        except RequestError as exc:
            self.reply(exc.status, {"error": str(exc)})
        except (TimeoutError, ConnectionError):
            self.close_connection = True

    def reply(self, status, body):
        encoded = json.dumps(body, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        if len(encoded) > MAX_BODY:
            status = 503
            encoded = b'{"error":"Reply would exceed 8 MiB"}'
        try:
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Content-Length", str(len(encoded)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(encoded)
        except (TimeoutError, ConnectionError):
            pass
        self.close_connection = True


class Server(ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 24

    def __init__(self, address, relay):
        self.relay = relay
        # Bound worker stacks, concurrent uploads and partially sent bodies.
        self.slots = threading.BoundedSemaphore(6)
        self.next_cleanup = time.monotonic() + 15
        super().__init__(address, Handler)

    def service_actions(self):
        if time.monotonic() >= self.next_cleanup:
            self.relay.expire()
            self.next_cleanup = time.monotonic() + 15

    def get_request(self):
        conn, addr = super().get_request()
        conn.settimeout(8)
        return conn, addr

    def process_request(self, request, client_address):
        if not self.slots.acquire(blocking=False):
            try:
                request.settimeout(0.25)
                request.sendall(b"HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n")
            except socket.error:
                pass
            finally:
                self.shutdown_request(request)
            return
        try:
            super().process_request(request, client_address)
        except BaseException:
            self.slots.release()
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()


def load_config(path, allow_empty=False):
    if path.stat().st_size > 8192:
        raise ValueError("configuration exceeds 8 KiB")
    entries = json.loads(path.read_text(encoding="utf-8"))
    if (not isinstance(entries, dict) or not (0 if allow_empty else 1) <= len(entries) <= MAX_ROOMS
            or not all(checked(k, ROOM_RE) and checked(v, TOKEN_RE) for k, v in entries.items())
            or len(set(entries.values())) != len(entries)):
        raise ValueError("provide 1–8 named rooms with distinct 32–128 character URL-safe tokens")
    return entries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True, help="private JSON room-to-token mapping")
    parser.add_argument("--port", type=int, default=8765, help="loopback TCP port (default: 8765)")
    parser.add_argument("--allow-room-create", action="store_true",
                        help="allow anyone on this relay to create a private temporary room")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("port must be 1–65535")
    try:
        config = load_config(args.config, allow_empty=args.allow_room_create)
    except (OSError, ValueError, RecursionError):
        parser.error("cannot read private room config; expected a JSON object of valid room/token pairs")
    with Server(("127.0.0.1", args.port), Relay(config, allow_room_create=args.allow_room_create)) as server:
        print(f"Nearline relay listening on 127.0.0.1:{args.port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
