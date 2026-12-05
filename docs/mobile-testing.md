# Mobile device verification

The Android emulator launch check installs and opens the actual APK. It does not replace the permission, audio-routing, or LAN checks below. Use two devices on a trusted network, with fixture names, files and invites. Don't share real invite keys or reset a profile containing important local data.

## Android

1. Use a fresh test profile or installation. In **Rooms → Join / Create → Local rooms → Host local room**, open **Private network address**. Verify that the drawn chevron is visible, the address is readable, and the menu opens on a narrow phone. Try both a light and a dark theme. Host on the phone and join from a second device using the private invite.
2. Record a voice note in **Nearby** and in a room with voice notes enabled. Verify the first request opens the system microphone prompt, **Allow** enables recording, and a completed note remains a draft until **Send**.
3. Exercise **Don't allow** and retry. If Android still offers a prompt, the app must let you try again. When Android no longer shows a prompt, the app must offer **Open microphone settings**. Enable access in system Settings, return, and tap the record control again. If the device offers **Only this time**, let that grant expire, then verify the next recording can request access again.
4. Repeat microphone denial on both sides of a direct call and while joining a group call. Confirm denied participants can still listen. Open the microphone settings, allow access, then rejoin and verify speaking, muting, and audio output on the speaker and a headset.
5. On the same trusted Wi‑Fi, send a new Nearby message in both directions between the phone and PC, then repeat with a local room open. Verify the recipient actually displays the message before accepting delivery as fixed. Repeat with the PC minimized and the phone locked, using **Keep receiving in the background** when enabled. Force-stop and vendor battery policies can end background operation.
6. Check a fresh Android profile: **Settings → Alerts → Keep receiving in the background** starts on, but no service starts until the profile is set and Android notifications are allowed. Allow notifications using the option in Alerts, then check for one persistent control. Turn delivery off and reopen Nearline; the switch should remain off. Turn it back on and use **Quit Nearline**; the service should stop, but it should start again the next time Nearline opens. Finally tap **Stop delivery** from the notification and check that reopening leaves it off.

7. In **Settings → Chat**, choose a writable subfolder using the Android system picker, then restart Nearline. Download a Shared Area file and confirm the external copy matches the app’s private download. Repeat with the same filename and check that the existing file was not overwritten. Cancel the picker and verify the selection did not change. Remove the selected directory or revoke its access, then download another file; the private copy should remain available in Nearline even if the external copy fails.

8. Receive a known PNG and PDF, open each from a completed chat attachment and from Shared Area downloads, and verify Android shows compatible viewers. Choose one and confirm it displays the expected file. Cancel another chooser and confirm Nearline keeps the file. Try a harmless fixture named with an unsupported or executable extension, and verify Nearline offers **Save as** rather than starting a viewer.

For signed iPhone builds and acceptance checks, see [iOS setup](../ios/README.md).
