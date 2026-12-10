# Nearline Issue #14: candidate verification

This branch builds test packages only. Both paired devices should use the same test version. Use a disposable profile and files, keep the devices on the same local network, and do not post PINs or private filenames.

| Area | Expected result |
| --- | --- |
| First pairing | With different names, the PC only lists phones actively waiting on the pairing page. Cancel from each step; a wrong PIN or expired request does not link. The phone identifies the requesting PC and asks for final confirmation. Reconnect after name changes using the saved identity. |
| Temporary profile | The phone labels the PC's verified name and photo as temporary while connected. The original phone profile is separate and returns on disconnect. An independent Nearby peer should see the active profile change. |
| Tool setup | New and existing unconfigured links cannot open protected tools until owner setup is saved. An enabled tool starts directly, a disabled one returns a code, and revocation ends affected access. Android capture and system permissions still use the OS prompts. |
| Android context menus | Open pages and tap over message bubbles and input normally; no menu should appear. Hold deliberately to show the appropriate menu, then dismiss on navigation. |
| Background | With delivery enabled, verify host/requester can use another page or application for supported tools. Check connection after the phone screen is off for at least 60 seconds and after it wakes. Record Android power settings and don't report emulator startup as a screen-off pass. |
| Touchpad/viewer | Move an actual Windows window with Hold left and tap-and-drag, type into the focused field, test scroll and supported multi-finger gestures, and exit the pad while holding a button. Repeat controls over an authorized Windows screen-control session. Compare latency on the same network. |
| Windows storage | Open an eligible local drive as a standard Windows user, browse while the host stays on another page, refresh, go back and enter again. Try a denied or removed drive; capture its code. Explorer mounting is a design, not an installed drive. |
| Navigation/themes | Check mouse Back and Forward, outside dismissal of the sidebar, self-chat placement, and dropdowns in light/dark themes. |

[Issue #14](https://github.com/Msaeedh/nearline-chat/issues/14) · [Explorer storage design](windows-explorer-storage-design.md)
