# Linked devices: design proposal

Architecture notes for [issue #5](https://github.com/Msaeedh/nearline-chat/issues/5). The v1.4 account implementation uses an optional trusted HTTPS coordinator, not the LAN-only or end-to-end-encrypted variants discussed here. See [the setup guide](linked-accounts.md) for what the release actually supports.

## What changes

One person can link several phones and several PCs. Contacts see one conversation, profile name and avatar. Device Details shows the verified device list and each device's type, app version, reachability and last seen; an open window is not proof of reachability. Text and voice notes appear on every linked device, with one message ID and reconciled read state. File routing is the recipient's setting, not a sender control.

Today Nearby authenticates and remembers installations by device ID and TLS certificate. Local history is also indexed by device/room scope. The current relay authenticates membership within one Room, not a global person; its current Room sync protocol is not an account registry or durable per-device mailbox. Neither a matching name/avatar nor a Room membership token proves that two installations belong to the same person. Do not copy one installation's private key to another.

## Identity and enrollment

- Distinguish person ID, device ID, and conversation/Room ID. Keep each installation's independent key and transport checks. An account's approved device directory binds public keys and non-reused device IDs to the person; include a monotonically increasing directory revision. Profile changes are versioned account changes, not new identities. Display friendly device names; never expose raw Nearby fingerprints.
- For a first local-only version, bootstrap on trusted LAN from an existing approved device. Start pairing explicitly, show a short-lived single-use code on that device, enter it on the new device, then approve the named new device on the trusted one. Bind the transcript and proof of the new key to the approved enrollment; use a reviewed authenticated pairing implementation (for example a maintained PAKE library for a short code), not a bare exchange of a PIN. Expire invitations, rate-limit guesses and never log codes. Discovery is not an authorization channel.
- Maintain a signed, versioned way to revoke/unlink and refuse revoked credentials. Revocation propagates when peers reconnect; an isolated device cannot know about a revocation it hasn't received. Define who may enroll/revoke devices and what happens if every approved device is lost before implementing; do not silently recover based on profile similarity. Room roles and Shared Files approvals remain independently enforced.
- Migrate historic chats non-destructively. Offer merging only after both installation identities are authenticated as the same person. Preserve original IDs/attachments, deduplicate on stable IDs, and do not resurface local deletions. Legacy clients remain device-scoped and must not be told they are chatting with a verified multi-device identity.

## File routing

The sender selects the person, once. The receiver's authenticated routing policy names an optional primary destination and an ordered fallback of eligible linked phones. The initial primary is the account's first PC by enrollment order, not the most recently active PC. This is stable unless the recipient edits it or revokes the preferred device; consider prompting the recipient to select a replacement rather than silently selecting a different PC. If no PC has ever enrolled, a proposed bootstrap is the first eligible phone, switching to the first PC when it enrolls unless the recipient already chose a primary. When multiple phones are eligible, use the recipient's order; proposed default is enrollment order.

Choose the reachable primary, or an eligible phone when the primary is unreachable; never treat an explicit refusal as an offline signal or bypass it with fallback. The destination device must still honor file size/approval policies. Authenticate before delivering bytes. Distinguish awaiting approval from network timeout and show that difference. Route to **one** device, not one copy per phone. Record a globally stable transfer ID and receiving-device receipt so fallback can safely retry if an ACK is lost. For cross-network delivery, use a durable claim/receipt coordinated by the service; for pure LAN, prevent simultaneous commits by binding a destination before transfer, and reconcile an ambiguous receipt before routing another copy. Never claim immediate exactly-once guarantees across isolated devices.

After the bounded delivery timeout, show a failure notification and keep Retry/Cancel. Retry preserves the transfer ID, re-evaluates the latest recipient policy, and does not create another message or duplicate stored file. Only a verified durable receipt means delivered. Choose final timeout/backoff and cleanup policies when testing physical devices. Sender UI does not offer a device selector.

## Sync and self-transfer

For same-LAN devices, exchange authenticated envelopes over Nearby and reconcile while reachable; when none is reachable, keep the sender's pending queue. A phone and PC on separate networks cannot synchronize just by sharing an account ID. Cross-network sync needs a reachable approved service with durable per-device cursors, idempotent mailboxes/receipts, revocation state, bounded retention and storage, cleanup, and a defined Android wake/reconnect strategy. If a service can read content, document it as transport-protected rather than end-to-end encrypted. Do not reuse the existing Room relay as an account service without a separate design, interoperability and abuse review.

Place **My Devices** above chats. Only in this self-transfer surface may the owner explicitly select one of their own linked devices, identified by friendly name and type. The transfer is private to the account, not published in the Nearby peer list or Shared Files. Route only after checking current membership, and keep transfer status/retry visible. This does not create an exception to sender-side destination controls for sending to someone else.

## Acceptance checks

| Scenario | Expected result |
| --- | --- |
| Pair two PCs and two phones to one account | Only one contact/conversation; four independently authenticated devices; shared profile updates without replacing any credentials |
| Matching name/photo, wrong/expired/replayed code, revoked device | No merge or enrollment; no transfer or history access |
| First PC reaches the sender again after another PC signs in | First PC remains the default; only the recipient can change it |
| Primary PC offline, multiple eligible phones | Exactly one authorized phone chosen by receiver priority; recipient approval still enforced |
| Primary declines or no eligible device before timeout | Decline is respected; timeout produces a notification and Retry/Cancel, not a delivery check mark |
| Device stores file, then ACK is lost | Retry/fallback does not silently store another copy or create a second message |
| Text or voice received on one device while another rejoins | Same message appears once per enrolled device; read state converges |
| Self-transfer to one's own offline PC or phone | Owner can select that device; status shows queued/unavailable, never falls back to another person's device |
| Mixed legacy and linked clients; LAN partition; relay reconnect | No false merges, false delivery, or plaintext downgrade; document reachability limits |


### Linked clipboard on Android and Windows

On Windows, open **Device Connections**, select the phone, and enable its
**Sync text clipboard** permission and the Windows clipboard switch.
On Android, select that PC and open **Clipboard sync** without starting a
screen session, or use **Phone touchpad** or **Remote control** with clipboard
enabled. Update both devices for the new session modes. **Send copied text**
sends a current selection explicitly; supported clipboard-change events sync
new plain text while the session is active. Android must have Nearline in
the foreground to read or apply its clipboard. Android clips marked sensitive,
files, and images are not sent. Stop, device lock, unpairing, or permission
withdrawal ends sync; text received while Android is out of focus stays in
memory only until Nearline regains focus or the session ends.
