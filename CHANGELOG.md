# Nearline Chat changelog

## v1.2.0

- Multi-file drag-and-drop and attachment picking in private chats and room feeds.
- Nearby and Shared Files transfer rows in chat, remaining-time estimates, and negotiated pause/resume.
- A selectable download folder, individual Save as, and opening common attachments with the system viewer.
- File and voice-note upload feedback for private chats and room voice notes.
- Nearby device badges and live details, plus a Shared Files shortcut beside the profile.
- Explicit Internet file offers with owner approval and an opt-in auto-approval policy.
- Persistent, default-on Android background receiving; simulator-only iOS CI removed.

## 1.1.0

- Desktop file drop stages a local file in a private conversation; it never sends or replaces an existing draft on its own. Use Ctrl+O to open the file picker with the keyboard.
- Shared Files can remove an advertised entry without deleting its original. Download requests for vanished files return a useful message and remove the obsolete entry.
- Nearby rechecks recent verified routes after gaps in presence. Room voice notes can take users to microphone settings, and Android permission resets are recoverable.
- See the [release notes](docs/releases/v1.1.0.md) and [physical-device verification checklist](docs/nearby-checklist.md).

## 1.0.0

First official release line for Windows x64 and Android ARM64. For earlier builds, see the [README release history](README.md#downloads-and-release-history).

- Room invitations keep a complete, scannable QR code and the main copy/share controls in view. Short layouts keep those controls visible with scrolling limited to secondary details.
- Nearby chats and trusted local rooms work without an account. Rooms across separate networks require a compatible HTTPS relay; no public relay is included.
- The release includes the themed message menu, sent and seen indicators, voice-note controls, chat history and scroll restoration, multiple local rooms, and Settings → Quit.
- Windows ships as a portable ZIP. The Android APK uses debug signing. Installing over a differently signed build requires uninstalling it first.
- iOS remains a simulator preview, not a physical-device release.
