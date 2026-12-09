# Nearline next release: acceptance checklist

This is a release gate, not a feature announcement. Keep issue #8 open and do not describe an unverified feature as shipped.

## Connectivity and current regressions

- Test the exact Android APK with Wi-Fi and cellular both disabled, cellular only, and Wi-Fi with its uplink disconnected. The home screen and saved conversations must remain usable. Re-enable Wi-Fi in the same process and verify Nearby returns.
- Test VPN connected, disconnected, and excluded routes. A VPN notice is advisory. Some Windows clients do not expose an identifiable tunnel, so the absence of a warning is not proof no VPN is active.
- Re-run the Android external-share fixture against the exact APK, then test Android Gallery and Downloads manually where possible (including ZIP selection at 50,000,000 and 52,428,800 bytes).
- Verify every theme applies and persists on the first selection, including in English and Persian.

## Device Connections and full control

1. Only a verified linked device on the same Nearline account may negotiate a local session. Authenticate the peer to its registered, revocable identity, not its name, IP, or the fact that discovery found it.
2. On the controlled device, show the peer and requested capabilities before the user approves. Independent capabilities are view, control, audio, lock and storage; clipboard is tied to approved full control. Grant only the capabilities actually approved. Native Android permissions remain local.
3. For each of Windows controlling Android, Android controlling Android, and Android controlling Windows, exercise screen start/stop, pointer and scroll, appropriate text/key entry, orientation/coordinate mapping, device lock, and disconnect/reconnect. Validate on real platforms before claiming device compatibility. Never send inputs to an OS sign-in, secure desktop or permission prompt.
4. Verify rejection with an unpaired peer, different account, incorrect device identity, stale or replayed session, and requests after lock, Stop, permission revocation, or unlink. Make sure a disconnected session cannot silently resume control.
5. Audio can start independently of screen sharing or control, both ways. Test app playback capture restrictions; audio is not microphone forwarding. Clipboard should sync within a confirmed full-control session only. Test echo prevention and Android focus restrictions.
6. Storage has one permission (read/write or none) over areas allowed by the local OS. On loss of access clear the remote browser, previews, listings, and incomplete files. Explicitly saved files are ordinary local copies. Test permissions before and after revocation, nested paths and link handling, overwrites, and interrupted transfers.
7. Show lock status only while known, and exercise the OS's authorized remote Lock action separately. Wake-on-LAN must not unlock or start sharing.

## Wake-on-LAN and PC lock

- Set up Wake-on-LAN from the controller while the paired Windows PC is awake and connected over Ethernet. Approve sharing that wired adapter on the PC. The address is stored on the controller, scoped to the linked account and devices; it is not broadcast in Nearby discovery. The controller must be on the recorded local subnet and still have a current account roster. Wi-Fi waking, VPN waking, and a powered-off PC without hardware/firmware wake support are not promised. A sent request is not proof of wake; Forget wake setup removes the saved entry from the controller.
- Request PC lock in Device Connections. Windows must approve locally; success requires Windows to report its locked state. No access is given to the login screen and no unlock path is provided. Try denial, expiration, repeated approval, and disconnect without actually locking an unattended user machine.

## Phone touchpad

With a linked Android phone and Windows PC on the same local network, open Device Connections on the PC and enable requests. Select **Touchpad** for the PC on the phone and approve it on the PC. In a normal Windows document or browser, verify finger movement, tap/left click, held finger/right click, and two-finger scroll. Releasing a second finger must not click or move the pointer. Confirm the session cannot share a screen, type, or read files; deny an offer and repeat with PC lock, phone backgrounding, unlink, Stop, and Wi-Fi loss. After any stop, a fresh PC approval is required.

## Real second monitor

Verify Windows sees an additional extended display, move a window entirely onto it, confirm only that display is streamed, then disconnect and make sure windows can be recovered. An ordinary window stream does not satisfy this gate. If a driver is required, require a production-verifiable signed package, explicit user approval, and normal UAC. Do not disable driver signature enforcement or Secure Boot. Validate install, repeat setup, interruption, repair, and uninstall. Test layout recall, quiet mode, and display-scoped shortcuts.

## Delivery

Wait for the exact release commit to pass Windows x64, Android ARM64, and publication. Check both downloads and their digests. Share final pipeline and direct downloads. Identify any genuinely untested real-device paths; never publish an in-progress candidate as the requested finished build.
