# Mobile device verification

The Android emulator launch check installs and opens the actual APK. It does not replace the permission, audio-routing, or LAN checks below. Use two devices on a trusted network, with fixture names, files and invites. Don't share real invite keys or reset a profile containing important local data.

## Android

1. Use a fresh test profile or installation. In **Rooms → Join / Create → Local rooms → Host local room**, open **Private network address**. Verify that the drawn chevron is visible, the address is readable, and the menu opens on a narrow phone. Try both a light and a dark theme. Host on the phone and join from a second device using the private invite.
2. Record a voice note in **Nearby** and in a room with voice notes enabled. Verify the first request opens the system microphone prompt, **Allow** enables recording, and a completed note remains a draft until **Send**.
3. Exercise **Don't allow** and retry. If Android still offers a prompt, the app must let you try again. When Android no longer shows a prompt, the app must offer **Open microphone settings**. Enable access in system Settings, return, and tap the record control again. If the device offers **Only this time**, let that grant expire, then verify the next recording can request access again.
4. Repeat microphone denial on both sides of a direct call and while joining a group call. Confirm denied participants can still listen. Open the microphone settings, allow access, then rejoin and verify speaking, muting, and audio output on the speaker and a headset.
5. On the same trusted Wi‑Fi, send a new Nearby message in both directions between the phone and PC, then repeat with a local room open. Verify the recipient actually displays the message before accepting delivery as fixed. Repeat with the PC minimized and the phone locked, using **Keep receiving in the background** when enabled. Force-stop and vendor battery policies can end background operation.

For signed iPhone builds and acceptance checks, see [iOS setup](../ios/README.md).
