# Pair your own Nearby devices

Pairing does not use a Nearline account server, even when your Wi-Fi has no internet. Leave Nearby on and put the phone and PC on the same local network. The devices can have different profile names.

1. Install the same preview on both devices. On the phone, keep Nearline in the foreground with **My Devices** open and tap **Turn on pairing for two minutes**. Leaving the page or backgrounding Nearline closes the pairing window.
2. On the PC, open **My Devices** and choose the phone from the devices waiting to pair. Check the name, type and local address, then choose **Send pairing request**.
3. On the phone, check the requesting PC’s profile name. Enter the six-digit code on the PC, choose what the phone can do on that PC, and select **Save permissions and pair**. On the phone, choose what the PC can do on that phone and select **Save permissions and approve**. Leaving every permission off is allowed; either device can cancel before completing pairing. A wrong code does not establish a link. Update both devices before creating a new pairing.
4. The other device appears under **Me**, with a label such as `Saeed [PC 2341]`. The saved device identity, not this label or the displayed name, verifies later connections.
5. Select a reachable device in **My Devices** to open Device Tools, or select it under **Connected Devices** on the main page to open its chat. To remove a nearby link, choose **Unpair** in My Devices. To remove a device that is out of range, open **Connected Devices** from the sidebar and forget the saved pairing. The optional Internet Room relay is unrelated to pairing.

Private To-do works on one device without pairing and can synchronize with authenticated paired devices on the same LAN. Existing account files are retained during migration. Only the tools granted by the other device are available. Advanced tools can be configured later in Device Tools. Operating-system permissions and tool-specific approval prompts still apply.

If the pair button is missing, verify both devices run the compatible version, check that pairing is turned on and both apps are open, and allow local traffic (some guest Wi-Fi networks isolate clients). Android OS consent, protected screens and folder restrictions remain in effect.

## If the code doesn't appear

Try sending a normal **Nearby** message from the PC to the phone. If it arrives but pairing still fails, report the pairing error code (such as `NL-1112`), whether either prompt appeared, and both app versions. Do not post the six-digit pairing code. Pairing uses the same encrypted Nearby route as messages; it does not open a second listening port.

For a real-device check, pair the phone and PC, cancel one request, then complete a fresh request and restart both apps. The same device should reappear under **Connected Devices** when nearby without another code. This check is separate from build, emulator startup, and the simulated two-process test.

[Pairing diagnostic codes](local-pairing-internals.md#pairing-diagnostics) · [Other diagnostic codes](error-codes.md)
