# Nearline Chat changelog

## 1.0.0

First official release line for Windows x64 and Android ARM64. For earlier builds, see the [README release history](README.md#downloads-and-release-history).

- Room invitations keep a complete, scannable QR code and the main copy/share controls in view. Short layouts keep those controls visible with scrolling limited to secondary details.
- Nearby chats and trusted local rooms work without an account. Rooms across separate networks require a compatible HTTPS relay; no public relay is included.
- The release includes the themed message menu, sent and seen indicators, voice-note controls, chat history and scroll restoration, multiple local rooms, and Settings → Quit.
- Windows ships as a portable ZIP. Android’s official APK is tied to the release certificate so later versions signed with the same key can update in place. A differently signed preview cannot be upgraded in place.
- iOS remains a simulator preview, not a physical-device release.
