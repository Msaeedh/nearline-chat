# Linked-device lock state and Android lock requests

Open **Device Connections** on either member of a verified pair. On supported, reachable peers, Nearline fetches Locked or Unlocked over short mutually authenticated TLS requests on the same local subnet. A peer can report Unknown, and Nearline also shows Unknown after a status expires, a peer goes away, a route changes, or an older peer does not support queries. Discovery carries only the capability flag, never the state itself. A poll does not permit any action on the peer.

On the phone, use **Enable Android lock permission** and approve Android’s Device Admin prompt. Nearline asks only for Force Lock, not device ownership, passwords, or other administrator policies. **Disable Android lock permission** removes this grant. When a linked phone is confirmed unlocked and reachable, the controller can choose **Request phone lock**. The phone operator must still choose **Lock this phone now** for each request. Nearline never unlocks a device. Success is shown only when the target OS confirms a lock; sleep or loss of the connection is not confirmation.

## Release verification on real hardware

1. Pair Windows and Android on trusted local Wi-Fi. On both, open Device Connections. Check Unlocked, wake/lock transitions, and how disconnect or loss of freshness shows Unknown. Check that the Android Lock action is not shown for Locked, Unknown, or unreachable.
2. On Android, decline the local OS permission once, enable it, then reject one incoming request. Neither denial should lock the phone. Remove permission and verify an incoming request cannot lock it after revocation.
3. Re-enable, request again from Windows, and explicitly approve on the phone. Check that the phone really reaches Android's lock screen and that Windows shows confirmed status only when the OS reply was received. If the phone is suspended before confirmation, the controller should report unconfirmed.
4. Repeat with the PC as the remote target. Unlink and verify lock queries and lock actions cannot use stale trust. An unrelated nearby device must never be shown real lock state.

The two-process TLS regression uses simulated lock states and cannot validate the Android administrator experience, hardware sleep behavior, or Windows session APIs.
