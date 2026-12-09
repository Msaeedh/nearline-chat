# Nearby pairing backend

The Android user opens **My Devices** in the foreground. While ready, discovery advertises pairing on the same TCP listener and port used for ordinary Nearby messages. The Windows user selects the matching phone. The PC uses the pinned Nearby route and the standard TLS setup, then sends one authenticated Nearby envelope identifying the pairing request. The phone hands that socket to the pairing UI only if it is ready, recognizes the authenticated device and sees a matching profile name. There is no separate pairing listener. Discovery and names are not identity proofs. Both devices need a version with shared-port pairing.

The two endpoints commit to independent random contributions before either reveals. The displayed six-digit comparison code is derived from the ordered live certificates and both contributions. The PC validates the digits locally and never transmits them or a low-entropy proof. The phone operator must then approve, observing that the PC actually accepted the code they typed; a network message claiming that it has been checked does not grant authorization. No code, proof, private key, or pairing record goes to a server. Three incorrect PC entries cancel the exchange. Prompts expire, closing the Android app stops the offer, and Cancel immediately invalidates the connection. For an interrupted exchange, both devices should forget a one-sided pairing before retrying.

After confirmation, each device stores the peer's certificate pin with its stable Nearby device ID in its own local app data. A change to the local identity invalidates the old roster. Subsequent linked-device features must match the pinned certificate, still require appropriate local authorization, and stop on unlink. The app should not substitute the profile name, a discovery record, or an account-service match for an offline pairing pin.

## Isolated test

Compile `tests/localpairing_smoke.cpp`, `src/localpairing.cpp`, and `src/transportsecurity.cpp` as a separate Qt Network/Gui/OpenSSL C++17 target with AUTOMOC and `NEARLINE_PAIRING_LOOPBACK_FIXTURE`. Run `python3 tests/localpairing_smoke.py <fixture-executable>` on Linux. The harness launches two actual Nearby peers with distinct local data homes and device certificates. It checks that pairing uses the phone’s ordinary Nearby port, rejects a bad code with NL-1123, and exercises successful pairing, cancellation, reload, task sync, lock status and unlinking. The compile definition is only for the loopback fixture; do not put it on the production app. Real Windows and Android devices on a common LAN remain a separate verification step.


## Pairing diagnostics

Each displayed pairing error includes a stable Nearline identifier. Report the identifier, message, app versions, and whether an ordinary Nearby message arrives. Do not send the pairing PIN.

| Code | Pairing failure |
| --- | --- |
| NL-1101 | Nearby not available on the phone |
| NL-1102 | Phone not advertising shared-port pairing, or identity/profile eligibility failed |
| NL-1103 | Phone left the foreground |
| NL-1104 | Pairing request expired |
| NL-1105 | Local pairing identity changed |
| NL-1110 | No usable authenticated Nearby route |
| NL-1111 | Could not initialize or bind the encrypted socket |
| NL-1112 | Phone refused the connection |
| NL-1113 | TLS handshake or authenticated identity check on the socket failed |
| NL-1114 | Connection timed out |
| NL-1115 | Host or network unreachable |
| NL-1116 | Other socket error |
| NL-1117 | Other device closed before completion |
| NL-1118 | Established connection failed peer certificate validation |
| NL-1119 | Peer identity did not match |
| NL-1120 | Phone rejected the initial pairing message |
| NL-1121 | Pairing frame was invalid or out of sequence |
| NL-1122 | Too many wrong PIN attempts |
| NL-1123 | PIN did not match |
| NL-1124 | Could not send PIN confirmation to the phone |
| NL-1125 | Could not send phone approval to the PC |
| NL-1126 | Phone not currently waiting for a request |
| NL-1127 | PC could not save the pairing |
| NL-1128 | PC could not send its save confirmation |
| NL-1129 | Phone could not save the pairing |
| NL-1130 | Phone could not send its save confirmation |
| NL-1131 | Could not remove a saved pairing |
