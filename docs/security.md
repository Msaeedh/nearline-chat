# Nearline connection security

Nearline uses TLS 1.2 or newer for content in transit. It does not negotiate a plaintext fallback with older clients. Upgrade every device you want to use together.

| Path | Protected in transit | Who can see content |
| --- | --- | --- |
| Nearby direct chats, voice notes, profile photos and transfers (including Shared Files and pause/resume) | Both devices present a certificate. On the first successful Nearby proof, Nearline pins the other device’s SHA-256 certificate fingerprint to that device ID. Subsequent requests must match the pinned identity. | The two devices. The first conversation is **trust on first use**, not proof of who owns the device. Use Nearby only on a trusted network; if you need independently verified identity, do not rely on first-contact trust for sensitive material. |
| Device-hosted Rooms, including chat, attachments and room calls | The private invite contains a pin for the hosting device’s certificate. The client checks that pin before transmitting the room credential and then authenticates as a member inside TLS. | The host device processes the room traffic. This is **not** end-to-end encryption between guests. |
| Internet Rooms, including chat, files, voice notes and calls | HTTPS with normal certificate and hostname verification. A reverse proxy can terminate TLS; protect the proxy-to-relay connection separately if it leaves the same trusted host. | The relay operator and any proxy terminating HTTPS. This is **not** end-to-end encryption. |

## Optional linked accounts

Linked-account devices use independent, revocable credentials issued after explicit approval and a time-limited pairing code. HTTPS certificate and hostname verification is mandatory. The account-service operator can read messages, files, profile information and routing data stored by that service. Linked accounts are not end-to-end encrypted and do not alter Nearby or Room identities. See [deployment and privacy limits](linked-accounts.md).

## Nearby first use and compatibility

- Nearby discovery is intentionally visible on the local network: device names, network addresses, type, IDs, ports and public certificate fingerprints can be observed. Disclosure of these fields does not decrypt the content connection. A beacon alone does not establish a trusted identity or prove delivery.
- A malicious device or network could misrepresent a new identity before the first trusted connection. Fingerprints are checked internally and are not displayed in Nearby. If a previously known device presents a different identity, Nearline blocks the connection and displays a device-verification warning. It does not silently trust the new identity. It can be a changed installation, misleading discovery, or attempted impersonation.
- An older Nearby client can appear in the discovered list but cannot exchange chat or files with an updated client. Update both devices. A missing TLS backend or missing local key blocks encrypted hosting and Nearby instead of re-enabling plaintext.
- Old device-hosted `http://` invites no longer work. Start the Room on the updated host and share its new invite by a trusted route. An older client cannot join a newly secured local Room. The upgrade does not expose old invites, guarantee migration of existing room history into the new membership, or delete files users separately saved.

## Data on the device

A local private key is generated for the installation and stored in app-private local data. Do not copy or share the identity file. Share a private Room invite only with its intended members. Room invites still carry the host certificate pin for automatic verification. TLS protects transport; it does not encrypt local chat history, queued material, saved downloads, backups, or the relay's stored data.

## Technical background

- [Qt 6.8 QSslSocket](https://doc.qt.io/qt-6.8/qsslsocket.html) provides the secure sockets used by Nearby and device-hosted Rooms.
- [Qt 6.8 QNetworkReply](https://doc.qt.io/qt-6.8/qnetworkreply.html#encrypted) documents the pre-payload certificate check used for pinned Room requests.
