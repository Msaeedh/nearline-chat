# Pair your own Nearby devices

Pairing does not use a Nearline account server, even when your Wi-Fi has no internet. Leave Nearby on and put the phone and PC on the same local network. Give them the same profile name; this filters the list but never grants access.

1. Install the same preview on both devices. On the phone, keep Nearline in the foreground with **My Devices** open. If the button says **Ready to pair**, tap it. If it says **Stop waiting for a computer**, the phone is already waiting.
2. On the PC, open **My Devices**, select the phone, and type the six digits shown on the phone. Approve on the phone only after entering the displayed code on your PC. Either device can cancel.
3. The other device appears under **Me**. Choose it in **Device Connections** for available actions. On Android, **Use phone as mouse** controls the pointer of a nearby paired Windows PC. The PC must approve each session before it can move the cursor. No extra listener toggle is required.
4. To remove the link, choose **Unpair**. Independent Room internet relay is not an account server; it is unrelated to pairing and remains optional.

Private To-do works on one device without pairing and can synchronize with authenticated paired devices on the same LAN. Existing account files are retained during migration. A paired device cannot silently access screen, audio, input or storage: those still require per-session approval. Device and folder limits from the previous unofficial preview continue to apply.

If the pair button is missing, verify both devices run the compatible version, check the exact display names, keep both apps open, and allow local traffic (some guest Wi-Fi networks isolate clients). Android OS consent, protected screens and folder restrictions remain in effect.

## If the code doesn't appear

Try sending a normal **Nearby** message from the PC to the phone. If it arrives but pairing still fails, report the pairing error code (such as `NL-1112`), whether either prompt appeared, and both app versions. Do not post the six-digit pairing code. Pairing uses the same encrypted Nearby route as messages in v1.6.3; it does not open a second listening port.

For a real-device check, pair the phone and PC, cancel one request, then complete a fresh request and restart both apps. The same device should appear under **Me** without another code. This check is separate from build, emulator startup, and the simulated two-process test.

[Pairing diagnostic codes](local-pairing-internals.md#pairing-diagnostics) · [Other diagnostic codes](error-codes.md)
