# Troubleshoot Device Connections

Install this version on both devices. A saved pairing carries over; do not clear app data or unpair just to update. Connect both devices to the same local network and keep Nearline open on the device receiving a request. In **Device Connections**, select the feature, then approve it on the receiving device. Being paired does not grant screen, input, audio, folder, Wake-on-LAN, or lock permission automatically.

The app now opens device requests using the same authenticated and encrypted Nearby listener as messages and pairing. It does not publish a second port that may be missing from discovery or unreachable. Polling passive lock state does not create an approval session or interrupt one already open.

## Connection errors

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
| NL-1328 | Nearline was not the active app on the receiving device when the request arrived. |
| NL-1329 | A session response was invalid. Check that both devices run the same release. |
| NL-1330 | The encrypted connection could not be verified. No session was granted. |
| NL-1331 | The app could not send the approval response. |
| NL-1332 | The requested feature isn't available on that device in its current state. |
| NL-1333 | Android lock permission must be granted on the target phone first. |
| NL-1334 | Windows could not find a separate extended display. This feature does not create one. |
| NL-1335 | The pairing was removed or no longer verified during the session. |

A plain “Device session ended” means the session was stopped normally. If an issue remains, include the code, version on each device, whether ordinary Nearby messaging worked, and the feature selected. Do not include pairing codes or private content.

## Verification coverage

The Linux two-process test runs real Nearby discovery, TLS, local pairing, and the production device-session wire on two isolated app identities. It checks that an authenticated lock-state probe works while a separately requested session is awaiting consent; no storage traffic is accepted before local approval, approved storage request/reply frames work, and an explicit rejection arrives with the correct reason. Platform permission screens and real Android/Windows capture, lock, input, and file operations are separate physical-device checks.
