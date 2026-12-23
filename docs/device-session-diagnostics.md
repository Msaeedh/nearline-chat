# Troubleshoot Device Connections

Install this version on both devices. A saved pairing carries over; do not clear app data or unpair just to update. Connect both devices to the same local network. In **Device Connections**, set and save which tools the paired device may use once, on each device. Once configured, tool requests run directly or are rejected by the saved settings. Pairing alone never grants screen, input, audio, storage, or lock permission. See [trusted device setup](trusted-device-access.md) for when the OS still requires local setup or consent.

The app now opens device requests using the same authenticated and encrypted Nearby listener as messages and pairing. It does not publish a second port that may be missing from discovery or unreachable. Polling passive lock state does not create an approval session or interrupt one already open.

## Connection errors

Starting with 1.7.4, Windows storage failures use NL-1364–1367 instead of the formerly ambiguous NL-1341–1344. Device-session errors below retain their existing numbers, including over the wire. The Connection Health card reports local readiness and selected-device reachability without sending a tool request. A remote grant is only confirmed when the tool is requested.

| Code | Meaning or first check |
| --- | --- |
| NL-1310 | The target isn't advertising that it accepts requests. Open Nearline on it. |
| NL-1318 | There is no usable Nearby route. Check that regular Nearby messages arrive. |
| NL-1319 | The other app version does not support the new transport. Update both devices. |
| NL-1320 | The discovered identity does not match the saved pairing. Select the correct hardware. |
| NL-1321 | Nearline could not open or bind the socket. Retry with both devices on the same local network. |
| NL-1322 | The target stopped accepting requests while the session was starting. Reopen Nearline there. |
| NL-1323 | One device is already handling an interactive request or session. Stop that session first. |
| NL-1324 | The other device closed before approval. Keep it open and retry. |
| NL-1325 | An already approved session was disconnected unexpectedly. |
| NL-1326 | The connection or approval took too long. Retry from Device Connections. |
| NL-1327 | The receiving user declined the request. |
| NL-1328 | Android must be in the foreground to ask for this system permission. |
| NL-1329 | A session response was invalid. Check that both devices run the same release. |
| NL-1330 | The encrypted connection could not be verified. No session was granted. |
| NL-1331 | The app could not send the approval response. |
| NL-1332 | The requested feature isn't available on that device in its current state. |
| NL-1333 | Android lock permission must be granted on the target phone first. |
| NL-1334 | Windows could not find a separate extended display. This feature does not create one. |
| NL-1335 | The pairing was removed or no longer verified during the session. |
| NL-1341 | The receiving device has not saved permissions for this paired device. |
| NL-1342 | The receiving device’s saved permissions don’t allow this tool. |
| NL-1343 | The operating system did not grant required access on the receiving device. |
| NL-1344 | Select an extended display on the PC’s access settings. |
| NL-1350 | Windows did not accept the request. Check whether the logged-in Windows user has permission to shut down the PC. |
| NL-1351 | Nearline received no receipt. The PC may already be shutting down; check before making another request. |

A plain “Device session ended” means the session was stopped normally. If an issue remains, include the code, version on each device, whether ordinary Nearby messaging worked, and the feature selected. Do not include pairing codes or private content.

## Verification coverage

The Linux two-process test runs real Nearby discovery, TLS, local pairing, and the production device-session wire on two isolated app identities. It checks that an authenticated lock-state probe works while a separately requested session is awaiting consent; no storage traffic is accepted before local approval, approved storage request/reply frames work, and an explicit rejection arrives with the correct reason. Platform permission screens and real Android/Windows capture, lock, input, and file operations are separate physical-device checks.
