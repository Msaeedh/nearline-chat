# Nearline Chat changelog

## v1.7.4 Preview

- Compact Shared Area and themed per-file menus; Downloads is separate and Transfers navigation is removed (transfer handling remains).
- Chat selection/reorder, edge auto-scroll, double-tap reactions and pinned-message navigation; multiline Shift+Enter and expanded long text.
- Nearby text up to 256 KiB with negotiated compatibility, and local history retention improvements.
- Quality-oriented voice drafts without the 30-second cutoff; the local size and per-route transport limits still apply.
- Live microphone buffering, input format and diagnostic improvements; Android warm-resume recovery candidate.
- Experimental, default-off linked-account synchronization with local offline journal and PC-independent plain text prototype. Full account parity and physical device checks remain open.
- See [release notes and limitations](docs/releases/v1.7.4.md).

## v1.7.1 Preview

- Compact icon sidebar, fixes for Persian layout overflow, and consolidated online/offline My Devices.
- Original Light as the fresh-install default, plus a new Daylight Blue theme.
- Android touchpad drag, landscape workspace, and glyph-independent keyboard controls.
- Less periodic work when Android Device Tools is idle.
- See [release notes](docs/releases/v1.7.1.md) and [physical-device verification](docs/verification-1.7.1.md).

## v1.7.0 Preview

- Linked-device tabs, saved names and short IDs, permission presets, and pause/forget controls.
- Explicit linked clipboard sharing, combined phone speaker and mic, and optional on-demand VB-CABLE setup.
- Non-blocking Device Storage, Windows tray and sign-in setup, and separate direct-message and Room-mention alerts.
- Compact file selection, ten-file staging, themed chat menus, Persian layout fixes, and improved scheduled actions.
- See [release and Android migration notes](docs/releases/v1.7.0.md).

## v1.6.13 Preview

- Independent Playback Audio and Phone Microphone sessions, non-blocking controls, and Android background playback.
- Presentation setup now identifies what is still needed on the PC; linked devices have a one-row Unpair action and simpler chat presence.
- See [setup and paired-device checks](docs/releases/v1.6.13.md).

## v1.5.0

- Actual-view unread tracking, jump to first unread, individual and bulk mark-read controls, private follow-up flags, conversation drafts, and full notification previews.
- Per-chat search, replies, pins, message edits and deletion; a Room Mentions view, notification modes, moderators, and managed invites.
- Android system share intake, profile-photo imports, per-conversation download filtering and retry, and attachment cleanup by age or size.
- Nearby same-name phone pairing with a six-digit verification code, Saved Messages for linked accounts, and encrypted account backup and restore.
- Persistent desktop navigation, a Shared Files scrollbar, Nearby pull refresh, temporary in-app notices, and Violet Signal, Midnight Chrome and Ink & Peach themes.
- Read the [release notes and compatibility limits](docs/releases/v1.5.0.md).

## v1.4.0

- Separate Nearby and Rooms Home pages, saved contact photos, activity-sorted previews, unread badges and persistent conversation pins.
- Conversation attachment management, Unicode Save As names, file sizes, compact chat headers and one Send action for voice drafts/recording.
- Trusted device details and background-delivery fixes on Windows and Android, without showing raw Nearby certificate fingerprints.
- Optional HTTPS linked accounts, device approval/revocation, recipient-controlled file routing and self-transfer. See [setup and limits](docs/linked-accounts.md).
- See the [manual release notes](docs/releases/v1.4.0.md) and [physical verification checklist](docs/mobile-testing.md).

## v1.3.0

- Compact conversation layout, inline composer actions, profile photos and reaction chips, plus a left navigation drawer.
- Android can select up to ten chat attachments. Offline private file and voice sends can be queued and canceled.
- Theme-specific chat backgrounds, custom backgrounds, and a Persian right-to-left interface.
- TLS for Nearby and pinned secure local Room invites; Internet Rooms continue to require HTTPS. Update both Nearby devices and get fresh device-hosted Room invites. See the [security model](docs/security.md).
- See the [handwritten release notes](docs/releases/v1.3.0.md) and [mobile verification checklist](docs/mobile-testing.md).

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
