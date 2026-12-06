# Nearline connection security

Nearline uses TLS 1.2 or newer for content in transit. It does not negotiate a plaintext fallback with older clients. Upgrade every device you want to use together.

| Path | Protected in transit | Who can see content |
| --- | --- | --- |
| Nearby direct chats, voice notes, profile photos and transfers (including Shared Files and pause/resume) | Both devices present a certificate. On the first successful Nearby proof, Nearline pins the other device’s SHA-256 certificate fingerprint to that device ID. Subsequent requests must match the pinned identity. | The two devices. The first conversation is **trust on first use**, not a verified identity: confirm the fingerprint independently before sharing sensitive material. |
| Device-hosted Rooms, including chat, attachments and room calls | The private invite contains a pin for the hosting device’s certificate. The client checks that pin before transmitting the room credential and then authenticates as a member inside TLS. | The host device processes the room traffic. This is **not** end-to-end encryption between guests. |
| Internet Rooms, including chat, files, voice notes and calls | HTTPS with normal certificate and hostname verification. A reverse proxy can terminate TLS; protect the proxy-to-relay connection separately if it leaves the same trusted host. | The relay operator and any proxy terminating HTTPS. This is **not** end-to-end encryption. |

## Nearby first use and compatibility

- Nearby discovery is intentionally visible on the local network: device names, network addresses, type, IDs, ports and public certificate fingerprints can be observed. Disclosure of these fields does not decrypt the content connection. A beacon alone does not establish a trusted identity or prove delivery.
- A malicious device or network could misrepresent a new identity before the first trusted connection. Compare the peer fingerprint shown in Nearline against the fingerprint on that person's own device using a separate trusted channel. A later identity mismatch is not accepted automatically. It can be a changed installation, misleading discovery, or attempted impersonation.
- An older Nearby client can appear in the discovered list but cannot exchange chat or files with an updated client. Update both devices. A missing TLS backend or missing local key blocks encrypted hosting and Nearby instead of re-enabling plaintext.
- Old device-hosted `http://` invites no longer work. Start the Room on the updated host and share its new invite by a trusted route. An older client cannot join a newly secured local Room. The upgrade does not expose old invites, guarantee migration of existing room history into the new membership, or delete files users separately saved.

## Data on the device

A local private key is generated for the installation and stored in app-private local data. Do not copy or share the identity file. Share the public fingerprint for verification or a private invite with its intended members only. TLS protects transport; it does not encrypt local chat history, queued material, saved downloads, backups, or the relay's stored data.

## Technical background

- [Qt 6.8 QSslSocket](https://doc.qt.io/qt-6.8/qsslsocket.html) provides the secure sockets used by Nearby and device-hosted Rooms.
- [Qt 6.8 QNetworkReply](https://doc.qt.io/qt-6.8/qnetworkreply.html#encrypted) documents the pre-payload certificate check used for pinned Room requests.
