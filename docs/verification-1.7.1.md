# Nearline 1.7.1 Preview verification

Build Windows x64 and Android ARM64 from the same commit, validate the exact APK, and publish those same files only after both CI jobs pass. Stable is unchanged.

## Physical-device checklist

- [ ] Windows: resize the main window to its minimum with Persian selected; check Rooms, Nearby, Join/Create and the Shared Area control. Check English too.
- [ ] Windows and Android: start with new settings (Light is selected), switch themes, verify ordering, restart, and upgrade a previously configured profile without resetting its selected theme.
- [ ] Windows and Android: disconnect a paired peer, open the linked conversation and a locally downloaded file, and confirm remote-only files are clearly unavailable. Reconnect, then verify that Unpair stops automatic reconnection and Forget removes the history entry without deleting chats or downloads.
- [ ] Android to a paired Windows PC: tap, then hold and drag a window title bar; also verify double-click, ordinary scrolling, cancellation and rotation with the keyboard open and closed.
- [ ] Android energy: for short, comparable runs on one physical phone, compare idle foreground and screen-off/background delivery with version 1.7.0, then verify that audio and message reception still work. Stop if unusually warm or if the OS shows a warning. A reduction in periodic work is not a measured temperature or battery result.

See [Android heat #26](https://github.com/Msaeedh/nearline-chat/issues/26), [touchpad #27](https://github.com/Msaeedh/nearline-chat/issues/27), and [UI #28](https://github.com/Msaeedh/nearline-chat/issues/28).
