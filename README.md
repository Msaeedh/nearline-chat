# Nearline Chat

<img src="docs/nearline-app-icon.svg" width="72" alt="Nearline Chat mint N and radar logo">

**Chat nearby in seconds, or join a private room from another network.**

Nearline’s own code is licensed under [GNU GPL version 3](LICENSE). Third-party dependencies retain their original licenses; see [third-party notices](packaging/ThirdPartyNotices.txt).

On the same Wi-Fi, Nearline finds other people automatically. Nobody has to host, sign in, or look up an IP address. Host a room from your PC or phone on trusted Wi-Fi or a private VPN. For people on unrelated networks, use an HTTPS relay room. Nearline is a separate project inspired by [ChatRoom](https://github.com/Msaeedh/Sample-projects/tree/master/ChatRoom), which stays separate and unchanged.

## Table of Contents

**[Persian documentation (راهنمای فارسی)](#persian)** · **[سناریوهای استفاده در خانه، محل کار و سفر](#fa-use-cases)**

- [Nearline 1.0](#nearline-10)
- [Downloads and release history](#downloads-and-release-history)
- [Screenshots](#see-it-in-action)
- [Get started](#get-started)
- [Local hosting](#host-a-room-from-your-phone-or-pc)
- [Chat across different networks](#chat-across-different-networks)
- [Features and version notes](#whats-in-this-version)
- [Build from source](#build-from-source)
- [Network and privacy](#network-and-privacy)

## Nearline 1.0

Nearline connects people on the same trusted Wi-Fi without accounts, or across networks through a compatible HTTPS relay. Use **Nearby** for direct chat, files, and voice notes; use **Rooms** for group chats, voice calls, and QR invitations. Choose Light, Dark or Hacker Dark, and keep chat history on your device.

The 1.0 release candidate adds a room Invite layout that keeps the complete QR code, invite link, and copy/share controls in view at normal window sizes. The official release reuses the tested Windows and Android build. The Android package uses debug signing, so it remains an Android preview even though the GitHub release is marked stable.

| Platform | 1.0 distribution |
| --- | --- |
| Windows x64 | Portable ZIP. Extract the entire folder before running `NearlineChat.exe`. No Windows code-signing certificate is included. |
| Android ARM64, Android 9+ | APK from GitHub Releases. Stable 1.5.1 and older previews use debug signing; compatible 1.7.0+ Previews use the dedicated Preview signer. Differently signed APKs cannot be installed in place. Keep the old installation until a verified backup exists outside Nearline. |
| iPhone | No installable iPhone release. |

## Downloads and release history

**Current Preview: [v1.7.4](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.4).**
Compact Shared Area menus, separate Downloads, chat selection and reordering, double-tap reactions, pin navigation, multiline composition, longer voice recordings, live microphone and Android resume repairs, and Connection Health. Experimental account synchronization is disabled by default; full account and Rooms parity, website/HTML presentation and physical paired-device acceptance remain open in [Issue #31](https://github.com/Msaeedh/nearline-chat/issues/31). This Preview does not replace Stable.

- [Preview Windows x64 ZIP](https://github.com/Msaeedh/nearline-chat/releases/download/v1.7.4/NearlineChat-v1.7.4-windows-x64.zip)
- [Preview Android ARM64 APK](https://github.com/Msaeedh/nearline-chat/releases/download/v1.7.4/NearlineChat-v1.7.4-android-arm64-preview.apk)
- [Preview test CI](https://github.com/Msaeedh/nearline-chat/actions/runs/52611640167) · [Publication CI](https://github.com/Msaeedh/nearline-chat/actions/runs/52617938534) · [Issue and release audit](docs/issue-release-audit-2026-12-22.md)

The preceding [v1.7.1 Preview](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.1) introduced Daylight Blue, a compact sidebar, offline paired devices in My Devices, touchpad improvements, and less idle Android work.

**Latest stable release: v1.5.1.** The Windows ZIP is portable. The stable Android APK uses debug signing. A differently signed APK cannot update it in place; back up data outside Nearline before considering uninstallation.

- [Download Windows x64 ZIP](https://github.com/Msaeedh/nearline-chat/releases/download/v1.5.1/NearlineChat-v1.5.1-windows-x64.zip)
- [Download Android ARM64 APK](https://github.com/Msaeedh/nearline-chat/releases/download/v1.5.1/NearlineChat-v1.5.1-android-arm64-preview.apk)
- [Release notes and checksums](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.5.1) · [Passing Windows and Android build](https://github.com/Msaeedh/nearline-chat/actions/runs/47918103393)

[Browse older releases](https://github.com/Msaeedh/nearline-chat/releases). Each release page contains version-specific notes and its download checksums.

| Version | Changes |
| --- | --- |
| [**v1.7.4 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.4) | Shared Area and Downloads UX, chat ordering and reactions, multiline input, voice/mic and Android resume repairs, Connection Health; experimental account sync remains default-off. |
| [**v1.7.3 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.3) | Compact Device Tools, stacked and grouped Device Settings, offline paired-device history, and verified-target Windows Quit cleanup. Real-device checks remain in Issue #31. |
| [**v1.7.2 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.2) | Pinned-message styling, Open with, optional attribution on forwarding, media Presenter, improved mic routes and notices; partial Quit cleanup. |
| [**v1.7.1 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.1) | Compact sidebar, RTL containment, offline My Devices, Daylight Blue, touchpad and reduced idle work. |
| [**v1.7.0 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.0) | Per-device tabs and permissions, manual clipboard sharing, Phone as PC Speaker & Mic, buffered playback, background delivery and file UX. |
| [**v1.6.13 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.13) | Presenter reconnect and independent audio/tool improvements; paired checks pending. |
| [**v1.6.12 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.12) | Reciprocal linked Nearby contact grouping; shared chat history not yet unified. |
| [**v1.6.11 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.11) | Playback diagnostics, viewer landscape/live keyboard, composer, screenshot paste and file review. |
| [**v1.6.10 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.10) | Preview; see version-specific release notes. |
| [**v1.6.9 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.9) | Opt-in continuation of authorized Android device storage while the display is off. |
| [**v1.6.8 Preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.8) | Compact Device Tools and Explorer-style storage, paired-device navigation, Room mentions and To-do reminders. |
| [**v1.6.7-preview.2**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.7-preview.2) | Combined storage/Explorer, chat navigation and linked schedules candidate; physical acceptance pending. |
| [**v1.6.7-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.7-preview.1) | Experimental WinFsp native Explorer storage integration; GPLv3 project licensing. |
| [**v1.6.6-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.6-preview.1) | Phone microphone and presentation work; signed phone-only display driver still unqualified. |
| [**v1.6.5-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.5-preview.1) | Linked-device UX, pairing permissions and device tools; platform checks pending. |
| [**v1.6.4-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.4-preview.1) | Full-page Device Connections, session diagnostics and OS-permitted linked storage. |
| [**v1.6.3-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.3-preview.1) | Local pairing route and diagnostic codes. |
| [**v1.6.2-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.2-preview.1) | Lock status, folder comparison and supported Android control; existing extended-display streaming. |
| [**v1.6.1-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.1-preview.1) | Server-free local pairing, remembered reconnect, local-first To-do and theme/keyboard fixes. |
| [**v1.6.0-preview.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.0-preview.1) | Initial linked-device tools, chat/appearance and private To-do Preview; full runtime tests were skipped. |
| [**v1.5.1**](docs/releases/v1.5.1.md) | Android Share handoff, stable Nearby avatars and alerts, bulk message deletion, and server-free local device transfers. |
| [**v1.5.0**](docs/releases/v1.5.0.md) | Unread navigation, chat and Room controls, Android sharing, paired devices, account backup, and three new themes. |
| [**v1.4.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.4.0) | Swipeable Nearby and Rooms, chat pins and unread badges, received-file management, one-tap voice send, and optional linked accounts with recipient-controlled file routing. |
| [**v1.3.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.3.0) | Compact chat and navigation, up to 10 Android attachments, offline file and voice queues, Persian RTL, chat backgrounds, and mandatory TLS. |
| [**v1.2.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.2.0) | Multi-file drops in private chats and room feeds, transfer progress in chat, download tools, Nearby details, and Internet Shared Files approvals. |
| [**v1.1.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.1.0) | File drop for private chats, Shared Files cleanup, Nearby recovery, and Android microphone fixes. |
| [**v1.0.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.0.0) | First official 1.0 release; complete QR and sharing controls in the Invite dialog. Android still uses debug signing. |
| [**v0.6.5 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.5) | Message and voice controls, scroll restoration, Clear chat, multiple local rooms, verified local joins, Windows relaunch, and Settings → Quit. |
| [**v0.6.4 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.4) | Fallback ports for local hosting, a stable reaction picker, and safer Nearby delivery acknowledgements. |
| [**v0.6.3 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.3) | Nearby discovery recovery on asymmetric LANs; Android keyboard Send fix for direct and room chats; new Shared Files icon. |
| [**v0.6.2 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.2) | Separate Nearby and Rooms areas; guest-to-host private replies; remembered rooms, stable invite IDs and updated titles; text reactions and receipts; Android opt-in background delivery. |
| [**v0.6.1 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.1) | Improved Nearby reachability, offline text queue, chat deletion, middle-click scrolling, voice seek controls, matching Shared Files and Hacker Dark. |
| [**v0.6.0 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.0) | Room-first chat, themes and profile settings, QR and clipboard invites, chat history, Shared Files and Downloads, and recipient approval for Nearby transfers over 100 MB. |
| [**v0.5.0 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.5.0) | Device-hosted rooms and reconnect alerts, redesigned settings and Nearby radar, required display-name setup, optional profile photos, and 50 MB file transfers. |
| [**v0.4.0 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.4.0) | Private room creation, six joined rooms, QR invites, direct and group Internet voice, and a notification center. |
| [**v0.3.1 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.3.1) | Corrects the native-library layout in the Android APK; CI verified the released APK installs and opens on an Android 15 emulator. |
| [**v0.3.0 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.3.0) | Custom Nearline launcher icon for Android and Windows. This Android preview uses debug signing, not a permanent key. |
| [**v0.2.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.2.0) | Voice notes and file sharing, invite-only Internet rooms with reconnect, an Android keyboard-aware composer, and expanded connection, appearance, and chat settings. [Server setup](docs/relay.md). |
| [**v0.1.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.1.1) | Android patch to reserve space for the system status and navigation bars. |
| [**v0.1.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.1.0) | First release: automatic LAN discovery, direct text chat, light and dark modes, and three palettes. |

## See it in action

| Room invite on desktop | Room invite at phone width |
| --- | --- |
| <img src="docs/nearline-v100-invite.png" alt="The full QR code, private link, and copy and share buttons in the desktop Invite screen" width="510"> | <img src="docs/nearline-v100-invite-compact.png" alt="The Invite screen at phone width in Hacker Dark, with the QR and main buttons visible" width="180"> |

Captured in the running Qt app with demo data; the displayed invite is not for a real room.


| Nearby and Rooms on desktop | Room on a phone-width layout |
| --- | --- |
| <img src="docs/nearline-v062-sidebar.png" alt="Nearby and Rooms together beside an open conversation" width="370"> | <img src="docs/nearline-v062-room.png" alt="A local room with compact chat, people and voice controls" width="220"> |

| Shared Files in Hacker Dark | Shared Files in Light mode |
| --- | --- |
| <img src="docs/nearline-v063-shared-area.png" alt="Shared Area folder icon and two sample files in Hacker Dark" width="370"> | <img src="docs/nearline-v061-shared-files-light.png" alt="Shared Files with two sample entries, using the Light theme" width="370"> |

| Room workspace | Light settings |
| --- | --- |
| <img src="docs/nearline-v060-room-chat.png" alt="Nearline room workspace with group chat, people and voice actions" width="275"> | <img src="docs/nearline-v060-settings-light.png" alt="Nearline settings matching the Light theme" width="275"> |


| Nearby radar | Categorized settings |
| --- | --- |
| <img src="docs/nearline-v050-radar.png" alt="Nearby radar sweep and one discovered device" width="275"> | <img src="docs/nearline-v050-settings.png" alt="Nearline settings: Appearance, Connection, Chat, Alerts and Profile" width="275"> |

| Joined Internet rooms | Notification center |
| --- | --- |
| <img src="docs/nearline-v040-rooms.png" alt="Two joined Nearline rooms with Open, Invite, and Leave controls" width="275"> | <img src="docs/nearline-v040-alerts.png" alt="Nearline notification center with connection, incoming call, and message events" width="275"> |

| Compact chat · Files and voice | Compact settings · Appearance |
| --- | --- |
| <img src="docs/nearline-v020-chat.png" alt="Nearline Chat at phone width, with file and voice buttons in the composer" width="275"> | <img src="docs/nearline-v020-settings.png" alt="Nearline settings at phone width with Appearance, Connection and Chat pages" width="275"> |

Captured from the running app at phone width with demo rooms, alerts, and a real local conversation. These are Linux Qt layout captures, not Android device screenshots. [See the original desktop view](docs/nearline-desktop.png).

## Get started

1. Download the build for your device from [Downloads and release history](#downloads-and-release-history).
2. Open Nearline on two devices connected to the same Wi-Fi or LAN. Each person chooses a display name on first launch. Profile photos are optional; saving a chosen photo shares it with people in Nearby and joined rooms.
3. Choose a person and send a text, attach a file, or record a voice note. Voice notes are drafts until you send them. Open **Settings** to customize appearance, chat font size, and the keyboard.

On Windows, extract the **x64 ZIP** before opening the executable. On Android, install the **arm64 APK** on a device you control; Android may ask you to allow installation from the app that opened the file. GitHub APKs are sideloaded, not distributed through Google Play. If Android refuses an in-place update because the older APK has another signer, **do not uninstall first**. Make and verify a backup outside Nearline’s app storage, save important files separately, then follow the [current Preview backup guide](https://github.com/Msaeedh/nearline-chat/blob/v1.7.4/docs/account-backup.md). Uninstalling erases the app's local data; old pairing credentials may need to be established again.

If nobody appears, check that Nearline is open on both devices, that they're on the same trusted private network, and that your network allows devices to see each other. Guest Wi-Fi often blocks this. On Windows, if asked, allow access on **Private networks** only. Reopen or refresh the nearby list after changing networks.

## Host a room from your phone or PC

Open **Rooms → Join / Create → Local rooms → Host local room**, choose a trusted Wi-Fi or private VPN address, name the room, and tap **Create room**. Share the private link or QR code instead of asking anyone to type the address and invite key. Android can keep *hosting* while you use other apps; Windows can keep hosting in the tray. Your device still needs power and network access. Other members see **Host offline** if the room becomes unreachable, and can opt into a return alert while Nearline is running. See [device hosting and its network limits](docs/device-hosting.md).

## Chat across different networks

Open **Rooms → Join / Create → Internet rooms → Join Internet room** and use the same HTTPS relay address, room, and private room key on both devices. A friend can join from another Wi-Fi network or mobile data. An administrator sets up the relay once; chat participants don't configure addresses, port forwarding, or firewalls.

The client reconnects with backoff. A relay acceptance means the server has accepted the message, not that the recipient has read it. This is not a permanent mailbox: relay messages are kept temporarily in memory. See [server setup and troubleshooting](docs/relay.md). This repository includes the relay software; it does not operate a public relay.

### Rooms, calls, and invites

- **Create a room:** In **Rooms → Join / Create → Internet rooms → Create Internet room**, enter an updated relay's HTTPS address and choose **Create room**. Everyone can create invite-only rooms once the relay operator enables self-service. The relay does not list private rooms publicly.
- **Join and switch:** Join with the server, room ID, and key, or paste a private invite. Nearline remembers up to **six** joined rooms on this device and reconnects when it opens. Use **Rooms** to switch, share, or leave. A room still needs its host or relay to be reachable.
- **Share:** Open the selected room's invite to show its QR code or copy the invite link. If your phone's camera opens Nearline, review the relay and tap **Join room**. If it only shows the text, copy it into the invite field. The QR contains the key, so share it privately. See [QR invite tips](docs/invites.md).
- **Call:** Inside a room, call an online member or join **Group voice** (up to **four** participants) if enabled. Only one live call can run at a time. Calls use the microphone after you choose to join or accept and grant permission. On Android, the microphone is not kept active when the app is hidden. Headphones are recommended.
- **Android background delivery:** In **Settings → Alerts**, **Keep receiving in the background** is on by default and remembers your choice. Android must allow Nearline notifications to start that session. Nearline shows a persistent stop control while that session runs. An incoming room call can ring and show a lock-screen alert if the phone allows it; otherwise it uses a regular call notification. Android battery, background-network, notification, and full-screen policies still apply. This is not background push and does not work after force-stop or reboot.

Room creation and calls require the relay to be [updated and configured](docs/relay.md). This repository does not run a public relay. Voice is transported over HTTPS to the relay, not end-to-end encrypted.

## What’s in this version

- Automatic discovery with an animated Nearby radar; device-hosted rooms on trusted Wi-Fi or a private VPN, and HTTPS relay rooms for the Internet.
- Text, selected files and voice notes in either mode. Relay file transfers are limited to **50 MB**; Nearby clients running v0.6 stream larger files with explicit approval above **100 MB**. Voice notes stay at **5 MiB**. Incoming files are never opened automatically.
- Desktop split view and phone layout with one pane at a time. The composer takes the on-screen keyboard into account.
- Light, Dark and Hacker themes, three palettes, themed settings and a configurable Enter-to-send preference. Chat history is stored locally.

See the [feature brainstorm and scope decisions](docs/feature-notes.md).

## v1.5.0: Unread controls, sharing, and account backup

- Open a conversation at the first unread message. Mark one, selected, or all conversations as read, or flag a conversation as unread just for yourself without reversing read receipts. Saved drafts stay with their conversations.
- Use chat search, replies and pinned messages. The **Mentions** view gathers recent `@name` mentions from joined Rooms; use the Room's notification menu to receive all messages, only mentions, or none.
- On Android, choose Nearline from the system Share menu to preview supported text, links or attachments and choose an eligible destination. Nothing is sent until you confirm in chat. You can apply one shared photo to the profile instead.
- From the conversation's **Received files** view, filter completed or failed downloads. Retry supported Nearby downloads from the list or message, and clean up selected app-managed copies by age or size. Separately saved files and Shared Area originals aren't removed.
- In Windows Profile, use **Add a device** to choose a same-name Nearby phone, confirm the phone, and enter its six-digit code. Pairing and **Saved Messages** require a compatible [trusted HTTPS account service](docs/linked-accounts.md). There is no included public service.
- Use [encrypted account backup and restore](docs/account-backup.md) to move recoverable data to a clean installation. Shared Area, live sign-ins, and Room access keys aren't copied. Check the [physical-device verification steps](docs/issue6-verification.md) for what to try on a phone and PC.

## v1.4.0: Chat inbox, file management, and linked accounts

- Switch between **Nearby** and **Rooms** with the segmented control or a swipe. Tap a conversation to open it. Unread badges, last-message previews, and saved profile photos appear on the list; pin and reorder conversations above recent activity. Global Settings is in the left drawer, and tapping a direct-chat header opens its profile.
- Use **Received files** from a conversation to see and manage its incoming attachments. Clear the app-managed files without deleting messages or separately saved copies. **Save As** proposes the original name and extension. Shared Files lets you select several entries and unshare them without deleting the original files.
- Tap normal **Send** while recording to finish and send a voice note. Contact details show last seen and app version when known. Nearby still checks peer certificates internally, while compatible Android devices and the Windows tray can keep receiving when the window is hidden.
- **Linked chats** and **My Devices** work with an optional [trusted HTTPS account service](docs/linked-accounts.md). Pair multiple phones or PCs with temporary codes and approval, use one profile, and move files to your own devices or receive them according to your preferred destination. Linked attachments are limited to **4 MiB** each. No hosted account service is included; existing Nearby and Room histories are not merged or deleted.

## v1.3.0: Compact chat, offline attachments, and Persian

- Use the top-left menu button or a left-edge swipe on the main screen. The drawer has shortcuts to Nearby, Local and Internet Rooms, Shared Files, Downloads, profile, Settings and help. Inside a chat, attach files or record a voice note from the composer. The chat header shows the profile photo and reactions stay inside their message bubbles.
- On Android, choose up to ten files in one selection, review the attachments, then tap **Send**. This changes the number of files you can select, not the existing file-size limits. In a direct chat with an offline recipient, Nearline keeps supported file and voice sends in its local queue. You can cancel unsent items. Delivery needs the sending device to be running and able to reconnect.
- In **Settings → Appearance**, change the chat background or reset to the current theme's default. Choose **فارسی** from the language setting for a right-to-left interface.
- Content connections require TLS. Upgrade both Nearby devices and ask the host for a new invite for a device-hosted Room. In v1.3.0, Nearby showed certificate fingerprints for comparison through a separate trusted channel. Room hosts and Internet relay operators can read Room content. See [connection security](docs/security.md).

## v1.2.0: Transfers and Nearby details

- On Windows, drop up to five files into a Nearby chat, a room direct message, or the room-wide conversation, then review and send. On Android, select multiple files with the attachment picker. Room-wide attachments use a 5 MiB per-file and 20 MiB per-batch limit; the Internet room needs an updated HTTPS relay. Your files reach the room members when you choose to send, not when you drop them.
- Open **Transfers** or look below a private chat for Nearby file progress, an estimated time remaining, and ⏸ / ▶ controls on supported transfers. The same controls work for Shared Files uploads and downloads. Both Nearby devices must be updated to pause and resume. Voice notes and relay uploads show their progress; a network failure can still end a transfer, and inline uploads do not pause.
- Nearby direct attachments and Shared Files transfers stay in the conversation history. In **Shared Files → Downloads**, **Choose folder** sets the location for new Nearby downloads and **Save as…** makes a separate copy. On Android, a chosen folder gets a copy while Nearline keeps its private copy. Open common documents and media in the Windows default app or Android's app chooser from the chat or Downloads.
- In **Nearby**, click or tap the device badge to view the name, device type, local address observed by Nearline, online duration and connection status. The folder icon beside **Your profile** opens your Shared Files directly.
- In an Internet room, open a **private** conversation and use the Shared Files icon to offer a file to that person. The owner approves or declines requests by default. **Settings → Chat** can auto-approve requests on new offers. Both clients and the HTTPS relay must be updated. Your Nearby file list stays private to Nearby; the relay operator can see files transferred through the relay.

## v1.1.0: File drop and shared-file cleanup

- **Drop to attach on Windows.** Open a private conversation in Nearby or from a room's People tab, drop one local file into the chat, check the filename and recipient, then select **Send**. Nothing is sent or replaced on drop. You can also use **Ctrl+O** on Windows to choose a file. On Android, use the attachment button. Room-wide chat is not a file-drop target.
- **Remove a shared listing.** In your Shared Files list, choose **Remove from sharing** to stop offering a file. The original file and copies already downloaded by others stay untouched. If a reader tries to download a file that has been moved or deleted, Nearline reports it and removes the unavailable listing. Temporary access errors are not treated as deletions.
- **Connection and microphone recovery.** Nearby can recheck previously verified links after wake. Android can request microphone access after permission is reset, and room voice notes can take users to the device's microphone settings.

[Run the Nearby, room and file-sharing checks on two devices](docs/nearby-checklist.md) · [Internet relay options and limitations](docs/relay-options.md)

## v0.6.5: Chat controls and room setup

- **Message actions:** Long-press on mobile or right-click on desktop for Copy, Save file, reactions, and your message’s read receipts. A single check means sent; a double check means seen. Voice notes have compact play/pause and stop/reset controls, plus a ⋮ menu.
- **Reading chats:** Chats keep your position when messages or receipts arrive. When you’re already at the bottom, new messages stay in view. Use ↓ to jump to the latest message.
- **Rooms:** Join or create from themed Connection cards for Local and Internet rooms. You can host multiple local rooms on the same adapter; each has a separate invite and room settings. Local invites are checked with the host before a new room appears in your room list.
- **History:** Clear chat removes local history without removing the conversation or leaving the room, or affecting anyone else’s copy.
- **App lifecycle:** Reopening Nearline on Windows brings the existing window forward. Settings → Quit stops hosting and background activity.

## v0.6.4: Local rooms, reactions and Nearby delivery

- **Local room hosting:** the selected private network can use a backup port if the default is occupied. Nearline remembers the working endpoint for the last room. If the endpoint changes, share a fresh invite. Guests should update Nearline before opening an invite that uses a backup port.
- **Reactions:** use the visible **React** control on a text message. The picker stays open when the chat refreshes, and closes when you change conversations. The same choice removes your reaction.
- **Nearby delivery:** the desktop app protects its chat profile from concurrent portable copies. On Windows, quit older copies, including any in the tray, before opening the new one. Updated peers confirm delivery against the current running app, not just its saved identity. Legacy peers still work with their original protocol.

## v0.6.3: Nearby messaging and Shared Files

- **Nearby discovery:** Nearline can confirm the direct connection when discovery packets arrive in only one direction. For the best results, update both devices. A network that blocks devices from reaching each other still cannot carry local messages.
- **Typing on phones:** Send stays available while the keyboard is composing the message, without sending only the already-committed part.
- **Shared Files:** the file-sharing screen and profile shortcuts now have a matching folder icon that follows the active palette.

## v0.6.2: Nearby and rooms side by side

- **Nearby is the starting view.** The sidebar keeps Nearby people and Rooms visible together, and deleting a local conversation no longer hides a device that is still online. On desktop, **Alt+Left** or a mouse Back button steps back, and the window keeps space for the sidebar and conversation.
- **Room settings and invites.** Room creators control group calls and voice notes separately. An invitation can show the current display title while keeping the original room ID and key, so a title change does not invalidate older invitations.
- **Message activity.** Upgraded peers and compatible room servers can share reactions and read receipts for text. Seeing a message in an open, visible conversation can send a receipt; mere delivery does not. Select **Seen by** to see names.
- **Saved rooms.** Nearline remembers room connection details on this device to reconnect when reopened. Leave a room to forget its saved invite. Without a running local host or reachable relay, conversations cannot reconnect. A local host must explicitly start hosting again after quitting the app; choosing the same room preserves its invite.

## v0.6.1: Nearby reliability and desktop controls

- **Offline messages:** Nearby direct text stays on your device as **Queued** when your peer is unreachable. Nearline retries when both apps are reachable on the same trusted network. **Delivered** means the peer app acknowledged it, not that anyone read it.
- **Presence:** Nearby discovery continues while you use Internet rooms or the window is out of focus, unless you explicitly pause it. Android and iOS may still suspend the app in the background. A device that is genuinely offline cannot receive direct messages until it returns.
- **Chat history:** Middle-click the message area on desktop and move above or below the anchor to scroll. Move farther to scroll faster; click again or press Esc to stop. Use the chat menu to delete the local direct conversation, its cached attachments and pending texts. A new incoming message can start a new conversation.
- **Voice and appearance:** Voice notes have play, pause, stop and a seek bar. Hacker Dark uses near-black backgrounds and electric-green accents. Shared Files follows the active theme and accepts multiple selections.
- **Profile photos:** Photos remain optional. Saving a profile with a photo shares it with nearby peers and in joined rooms. Previously private photos stay private until you choose to save the profile under the new sharing behavior.

## v0.6.0 preview: what changed

- **Internet rooms:** open Internet to see joined rooms, their connection status and unread counts. Enter a room for group chat, calls, and its member list. Choose a person for a direct conversation.
- **Invites:** scan or import a room QR code, paste an invite, or enter its details manually. Review the server and room before joining. Keep QR codes and links private: they contain the room key.
- **Nearby files:** choose individual files in your profile's Shared Files area to list their originals on trusted Wi-Fi. Other Nearby users can browse the list and download directly from your device while you are online. Files sent directly over the local network above 100 MB wait for an explicit approval, then start automatically. Decline or cancel to stop a pending transfer. Relay attachment limits are unchanged.
- **Downloads and chat history:** received Nearby files can be managed inside the app. Removing a history entry is distinct from deleting a downloaded copy. Your device retains conversations and attachments locally, and lets you delete local chat history.
- **Appearance:** choose Light, Dark or Hacker, keep the color palette of your choice, and adjust chat text size independently. Profile photo sharing is off until you enable it. Tap a peer's avatar to open their profile.
- **Help:** tap the Nearline launcher logo for setup, joining, room creation, troubleshooting, and contact information.

Use the v0.6 relay for room-wide chat and owner controls. Older relays remain usable for the direct conversations they already supported. See [relay options](docs/relay-options.md) before choosing an Internet relay. No public Nearline relay is included.

[iOS source setup and real-device signing requirements](ios/README.md). No iPhone download is available.

## Build from source

Use Qt **6.8+** with Quick, Quick Controls, Quick Dialogs, Network, and Multimedia (plus Widgets on Windows), CMake 3.21+, and a C++17 compiler. Open this folder’s `CMakeLists.txt` in Qt Creator with a desktop or Android kit.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

If CMake can’t locate Qt, set `CMAKE_PREFIX_PATH` to the Qt installation for your compiler. Tests cover LAN messages, delivery acknowledgments, relay reconnect, simultaneous rooms, voice call state, QR encoding/decoding, streamed LAN transfers, history recovery, and an offscreen Qt Quick window. Android preview CI additionally installs and opens the exact ARM64 APK on an Android 15 emulator.

| Path | Responsibility |
| --- | --- |
| `src/peerhub.*` | Peer discovery, asynchronous TCP exchange, and conversation state. |
| `src/relayclient.*` | Room presence, sync, and reconnect for both host types. |
| `src/devicehost.*`, `src/deviceprotocol.*` | In-app private-network room server and bounded message/voice routing. |
| `src/attachments.*` | File selection, voice recording/playback, and explicit saves. |
| `relay/` | Optional self-hosted Internet relay. |
| `qml/` | Layouts, theming, and visible application state. |
| `tests/` | Automated local networking checks. |
| `android/` and `packaging/` | Android setup and distribution inputs. |

## Network and privacy

**Nearby:** devices exchange messages and files over mutually authenticated TLS. Nearline pins a peer’s certificate after the first successful connection; compare fingerprints outside Nearline before sharing sensitive material. Discovery still exposes names and network metadata to the LAN. Use trusted Wi-Fi and do not expose Nearby ports to the Internet.

**Device hosting:** only trusted private IPv4 networks are supported. A new Room invite pins the host’s certificate, and the room key is sent inside TLS. Hosts can read Room content. Keep the invite private and do not port-forward the host.

**Internet:** TLS protects traffic between your device and the relay, but this is **not end-to-end encryption**: the relay operator can read messages and attachments. A room key limits access to the room, not what the operator can see. Choose a trusted operator, keep the room key private, and share it separately from public instructions. Saved invites and conversation history stay in the app’s local data. The app does not provide verified identities or background push notifications.



---

<div dir="rtl">

<a name="persian"></a>

## راهنمای فارسی

<img src="docs/nearline-app-icon.svg" width="72" alt="نشان Nearline Chat">

**در شبکهٔ محلی مستقیم پیام بدهید یا از شبکه‌ای دیگر وارد یک room خصوصی شوید.**

اگر دستگاه‌ها به یک وای‌فای یا شبکهٔ محلی مشترک وصل باشند، Nearline آن‌ها را خودکار پیدا می‌کند. برای گفت‌وگوی مستقیم لازم نیست حساب بسازید، میزبان تعیین کنید یا آدرس IP را بدانید. می‌توانید از گوشی یا کامپیوتر خود در یک شبکهٔ مورد اعتماد یا VPN خصوصی، یک room میزبانی کنید. برای اعضایی که در شبکه‌های جدا هستند، از room متصل به رلهٔ HTTPS استفاده کنید. Nearline از [ChatRoom](https://github.com/Msaeedh/Sample-projects/tree/master/ChatRoom) الهام گرفته، اما پروژه‌ای جداست و جای آن را نمی‌گیرد.

### فهرست راهنمای فارسی

- [معرفی نسخهٔ ۱٫۰](#fa-overview)
- [دانلود و تاریخچهٔ نسخه‌ها](#fa-downloads)
- [تصاویر برنامه](#fa-screenshots)
- [شروع کار](#fa-quick-start)
- [سناریوهای استفاده](#fa-use-cases)
- [میزبانی room در شبکهٔ محلی](#fa-local-hosting)
- [گفت‌وگو بین شبکه‌های جدا](#fa-internet-rooms)
- [امکانات و تغییرات نسخه‌ها](#fa-features)
- [ساخت از کد منبع](#fa-build)
- [شبکه و حریم خصوصی](#fa-privacy)

<a name="fa-overview"></a>

### معرفی نسخهٔ ۱٫۰

بخش **Nearby** برای پیام خصوصی، ارسال فایل و پیام صوتی است. بخش **Rooms** برای گفت‌وگوی گروهی، تماس صوتی و دعوت با QR است. می‌توانید حالت روشن، تاریک یا **Hacker Dark** را انتخاب کنید. تاریخچهٔ گفت‌وگو روی دستگاه شما نگه‌داری می‌شود.

در نسخهٔ **v1.0.0**، صفحهٔ **Invite** در اندازه‌های معمول پنجره، QR کامل، لینک و دکمه‌های کپی و اشتراک‌گذاری را بدون پیمایش نشان می‌دهد. در صفحه‌های کوتاه، اطلاعات فرعی می‌توانند پیمایش شوند، اما کنترل‌های اصلی در دسترس می‌مانند. انتشار رسمی از همان بسته‌های آزموده‌شده استفاده می‌کند. APK اندروید امضای توسعه (**Debug**) دارد و بستهٔ اندروید همچنان پیش‌نمایش است.

| پلتفرم | بستهٔ نسخهٔ ۱٫۰ |
| --- | --- |
| ویندوز x64 | فایل ZIP قابل‌حمل. کل پوشه را استخراج کنید و سپس `NearlineChat.exe` را اجرا کنید. فایل اجرایی امضای Authenticode ندارد. |
| اندروید ARM64، نسخهٔ ۹ به بالا | نسخهٔ پایدار 1.5.1 و پیش‌نمایش‌های قدیمی امضای Debug دارند؛ پیش‌نمایش‌های سازگار از 1.7.0 به بعد از امضای اختصاصی Preview استفاده می‌کنند. در صورت تفاوت امضا، تا تهیهٔ پشتیبان بررسی‌شده خارج از Nearline، نسخهٔ قبلی را حذف نکنید. |
| iPhone | نسخهٔ قابل نصب برای آیفون منتشر نشده است. |

<a name="fa-downloads"></a>

### دانلود و تاریخچهٔ نسخه‌ها

**پیش‌نمایش فعلی: [v1.7.4](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.4).**
منوهای جمع‌وجور فایل‌های اشتراکی، صفحهٔ مستقل دانلودها، انتخاب و جابه‌جایی گفت‌وگوها، واکنش با دوبار لمس، دسترسی به پیام‌های سنجاق‌شده، نوشتن چندخطی، ضبط طولانی‌تر پیام صوتی، اصلاحات میکروفون و بازگشت به برنامه در اندروید و بررسی سلامت اتصال. همگام‌سازی حساب همچنان آزمایشی و به‌طور پیش‌فرض خاموش است؛ تکمیل همگام‌سازی، ارائهٔ زندهٔ وب و آزمون دستگاه‌های واقعی در [Issue #31](https://github.com/Msaeedh/nearline-chat/issues/31) باقی مانده‌اند. این نسخه جای نسخهٔ پایدار را نمی‌گیرد.

- [دانلود پیش‌نمایش Windows x64 ZIP](https://github.com/Msaeedh/nearline-chat/releases/download/v1.7.4/NearlineChat-v1.7.4-windows-x64.zip)
- [دانلود پیش‌نمایش Android ARM64 APK](https://github.com/Msaeedh/nearline-chat/releases/download/v1.7.4/NearlineChat-v1.7.4-android-arm64-preview.apk)
- [پایپ‌لاین آزمون](https://github.com/Msaeedh/nearline-chat/actions/runs/52611640167) · [پایپ‌لاین انتشار](https://github.com/Msaeedh/nearline-chat/actions/runs/52617938534) · [گزارش بررسی Issueها و انتشارها](docs/issue-release-audit-2026-12-22.md)

در [پیش‌نمایش v1.7.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.1)، پوستهٔ Daylight Blue، نوار کناری کوچک‌تر، نمایش دستگاه‌های قطع‌شده در My Devices، بهبود تاچ‌پد و کاهش کار اضافی اندروید اضافه شدند.

**آخرین انتشار پایدار گیت‌هاب: v1.5.1**

- [دانلود ZIP ویندوز x64](https://github.com/Msaeedh/nearline-chat/releases/download/v1.5.1/NearlineChat-v1.5.1-windows-x64.zip)
- [دانلود APK اندروید ARM64](https://github.com/Msaeedh/nearline-chat/releases/download/v1.5.1/NearlineChat-v1.5.1-android-arm64-preview.apk)
- [یادداشت انتشار و هش‌های SHA-256](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.5.1) · [پایپ‌لاین موفق ویندوز و اندروید](https://github.com/Msaeedh/nearline-chat/actions/runs/47918103393) · [همهٔ انتشارها](https://github.com/Msaeedh/nearline-chat/releases)

| نسخه | تغییرات |
| --- | --- |
| [v1.7.4](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.4) | بهبود فایل‌های اشتراکی، دانلودها، ترتیب گفت‌وگوها، واکنش‌ها، نوشتن چندخطی، صدا، میکروفون و بازگشت به برنامه در اندروید؛ همگام‌سازی آزمایشی به‌طور پیش‌فرض خاموش است. |
| [v1.7.3](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.3) | ابزارهای دستگاه جمع‌وجور، صفحهٔ مستقل تنظیمات و دسته‌بندی دسترسی‌ها، سابقهٔ گفت‌وگوی دستگاه‌های جفت‌شده در حالت آفلاین و بهبود خروج کامل ویندوز. بررسی دستگاه واقعی در Issue #31 باقی مانده است. |
| [v1.7.2](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.2) | نمایش متمایز پیام سنجاق‌شده، بازکردن فایل با برنامهٔ دلخواه، فوروارد، ارائهٔ رسانه، بهبود مسیر میکروفون و اعلان و بخشی از خروج. |
| [v1.7.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.1) | نوار کناری جمع‌وجور، چیدمان فارسی، دستگاه‌های آفلاین، پوستهٔ Daylight Blue، تاچ‌پد و کاهش کار اضافی. |
| [v1.7.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.7.0) | تب و مجوز هر دستگاه، اشتراک دستی کلیپ‌بورد، بلندگو و میکروفون گوشی برای PC، بافر صدا، دریافت پس‌زمینه و مدیریت فایل. |
| [v1.6.13](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.13) | بهبود اتصال Presenter و استفادهٔ هم‌زمان از ابزارها و صدا؛ آزمون دستگاه واقعی باقی مانده است. |
| [v1.6.12](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.12) | گروه‌بندی مخاطب دستگاه‌های متصل و تأییدشده؛ تاریخچهٔ گفت‌وگو هنوز یکپارچه نیست. |
| [v1.6.11](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.11) | تشخیص خطای پخش صدا، نمایش افقی و صفحه‌کلید زنده، کادر تایپ، چسباندن عکس و بررسی فایل‌ها. |
| [v1.6.10](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.10) | پیش‌نمایش؛ جزئیات در یادداشت همان انتشار. |
| [v1.6.9](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.9) | ادامهٔ اختیاری دسترسی مجاز حافظهٔ اندروید هنگام خاموش بودن صفحه. |
| [v1.6.8](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.8) | ابزارهای جمع‌وجور، حافظه با ظاهر Explorer، پیمایش دستگاه‌ها، اشاره‌های Room و یادآوری کارها. |
| [v1.6.7-preview.2](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.7-preview.2) | پیش‌نمایش ترکیبی حافظه و Explorer، پیمایش گفتگو و زمان‌بندی دستگاه؛ آزمون عملی باقی مانده است. |
| [v1.6.7-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.7-preview.1) | آزمایش اتصال حافظه به Explorer با WinFsp؛ مجوز GPLv3 پروژه. |
| [v1.6.6-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.6-preview.1) | قابلیت میکروفون گوشی و ارائه؛ درایور نمایشگر مستقل هنوز تأیید نشده است. |
| [v1.6.5-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.5-preview.1) | رابط دستگاه‌های متصل، مجوزها و ابزارها؛ آزمون عملی باقی مانده است. |
| [v1.6.4-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.4-preview.1) | صفحهٔ کامل اتصال دستگاه‌ها، کدهای خطا و حافظهٔ مجاز طبق سیستم‌عامل. |
| [v1.6.3-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.3-preview.1) | مسیر اتصال محلی و کدهای خطای مشخص. |
| [v1.6.2-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.2-preview.1) | وضعیت قفل، مقایسهٔ پوشه، کنترل مجاز اندروید و نمایش نمایشگر دوم موجود. |
| [v1.6.1-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.1-preview.1) | جفت‌سازی محلی بدون سرور، اتصال مجدد، کارهای شخصی و اصلاح پوسته و صفحه‌کلید. |
| [v1.6.0-preview.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.6.0-preview.1) | پیش‌نمایش اولیهٔ ابزارهای پیوند دستگاه، ظاهر و چت و کارهای شخصی؛ آزمون کامل اجرا نشد. |
| [v1.5.1](docs/releases/v1.5.1.md) | رفع اشکال اشتراک‌گذاری اندروید، پایداری عکس و اعلان‌های Nearby، حذف گروهی پیام و انتقال فایل محلی بدون سرور. |
| [v1.5.0](docs/releases/v1.5.0.md) | پیمایش پیام‌های خوانده‌نشده، امکانات چت و Room، اشتراک‌گذاری اندروید، پیوند دستگاه، پشتیبان حساب و سه پوستهٔ جدید. |
| [v1.4.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.4.0) | نمای جداگانهٔ Nearby و Rooms، پین و نشان پیام خوانده‌نشده، مدیریت فایل دریافتی، ارسال ویس با یک دکمه و حساب چنددستگاهی با انتخاب مقصد توسط گیرنده. |
| [v1.3.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.3.0) | چت جمع‌وجور، منوی کناری، انتخاب تا ۱۰ فایل در اندروید، صف آفلاین فایل و ویس، فارسی راست‌به‌چپ، پس‌زمینهٔ چت و TLS اجباری. |
| [v1.2.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.2.0) | کشیدن چند فایل در گفت‌وگو، وضعیت انتقال در تاریخچه، ابزارهای دانلود، جزئیات Nearby و تأیید اشتراک فایل روی اینترنت. |
| [v1.1.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.1.0) | کشیدن فایل در گفت‌وگوی خصوصی، پاک‌سازی Shared Files، بازیابی ارتباط Nearby و اصلاح مجوز میکروفون اندروید. |
| [v1.0.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.0.0) | اولین انتشار رسمی ۱٫۰؛ QR کامل و کنترل‌های اشتراک‌گذاری در **Invite**. بستهٔ اندروید با امضای Debug. |
| [v0.6.5](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.5) | منوی پیام، کنترل پخش پیام صوتی، حفظ جای پیمایش، **Clear chat**، میزبانی چند room، اعتبارسنجی ورود، بازیابی پنجره در ویندوز و **Quit**. |
| [v0.6.4](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.4) | پورت جایگزین برای میزبانی محلی، پایداری منوی واکنش و کنترل دقیق‌تر تأیید تحویل پیام در **Nearby**. |
| [v0.6.3](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.3) | بهبود شناسایی در شبکه‌هایی با کشف یک‌طرفه، رفع مشکل **Send** هنگام تایپ در اندروید و نشان تازهٔ **Shared Files**. |
| [v0.6.2](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.2) | بخش‌های مستقل **Nearby** و **Rooms**، پاسخ خصوصی مهمان به میزبان، بازیابی عضویت‌ها، شناسهٔ پایدار دعوت و عنوان به‌روز، واکنش، رسید مشاهده و دریافت اختیاری در پس‌زمینهٔ اندروید. |
| [v0.6.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.1) | ارتباط محلی پایدارتر، صف پیام آفلاین، حذف گفت‌وگو، پیمایش با دکمهٔ وسط ماوس، جابه‌جایی زمان پخش صوت، و ظاهر هماهنگ **Shared Files** و **Hacker Dark**. |
| [v0.6.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.6.0) | رابط گفت‌وگوی مبتنی بر room، تنظیمات ظاهر و پروفایل، دعوت با QR و کلیپ‌بورد، تاریخچه، **Shared Files** و **Downloads**، و تأیید گیرنده برای انتقال محلی فایل بزرگ‌تر از ۱۰۰ مگابایت. |
| [v0.5.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.5.0) | میزبانی از دستگاه، اعلان بازگشت میزبان، تنظیمات و رادار تازه، نام نمایشی اجباری، عکس اختیاری و انتقال فایل تا ۵۰ مگابایت. |
| [v0.4.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.4.0) | ساخت room خصوصی، عضویت هم‌زمان در شش room، دعوت QR، تماس مستقیم و گروهی اینترنتی، و مرکز اعلان‌ها. |
| [v0.3.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.3.1) | اصلاح چیدمان کتابخانه‌های بومی APK؛ نصب و اجرای همان APK در شبیه‌ساز اندروید ۱۵ آزموده شد. |
| [v0.3.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.3.0) | نشان اختصاصی برنامه در اندروید و ویندوز. APK آزمایشی با امضای Debug، نه کلید دائمی. |
| [v0.2.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.2.0) | پیام صوتی و اشتراک فایل، room اینترنتی با دعوت و اتصال مجدد، سازگاری ورودی با صفحه‌کلید اندروید و تنظیمات بیشتر. [راهنمای رله](docs/relay.md). |
| [v0.1.1](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.1.1) | اصلاح فاصلهٔ رابط اندروید از نوار وضعیت و نوار ناوبری. |
| [v0.1.0](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.1.0) | نسخهٔ اولیه با شناسایی خودکار در LAN، پیام متنی مستقیم، ظاهر روشن و تاریک و سه پالت رنگ. |

<a name="fa-screenshots"></a>

### تصاویر برنامه

| نمای دسکتاپ | نمای مکمل |
| --- | --- |
| <img src="docs/nearline-v100-invite.png" width="490" alt="صفحهٔ دعوت در دسکتاپ با QR کامل و دکمه‌های کپی و اشتراک‌گذاری"> | <img src="docs/nearline-v100-invite-compact.png" width="180" alt="صفحهٔ دعوت در عرض گوشی با حالت Hacker Dark"> |
| <img src="docs/nearline-v062-sidebar.png" width="370" alt="بخش‌های Nearby و Rooms در کنار گفت‌وگوی باز"> | <img src="docs/nearline-v062-room.png" width="220" alt="نمای فشردهٔ room محلی با کنترل پیام و تماس"> |
| <img src="docs/nearline-v063-shared-area.png" width="370" alt="Shared Files در Hacker Dark"> | <img src="docs/nearline-v061-shared-files-light.png" width="370" alt="Shared Files در حالت روشن"> |
| <img src="docs/nearline-v060-room-chat.png" width="275" alt="نمای گفت‌وگوی گروهی و تماس"> | <img src="docs/nearline-v060-settings-light.png" width="275" alt="تنظیمات در حالت روشن"> |
| <img src="docs/nearline-v050-radar.png" width="275" alt="رادار Nearby و یک دستگاه شناسایی‌شده"> | <img src="docs/nearline-v050-settings.png" width="275" alt="دسته‌بندی تنظیمات Nearline"> |
| <img src="docs/nearline-v040-rooms.png" width="275" alt="فهرست roomهای اینترنتی"> | <img src="docs/nearline-v040-alerts.png" width="275" alt="مرکز اعلان‌ها و رویدادهای اتصال"> |
| <img src="docs/nearline-v020-chat.png" width="275" alt="نمای فشردهٔ چت با دکمه‌های فایل و صدا"> | <img src="docs/nearline-v020-settings.png" width="275" alt="نمای فشردهٔ تنظیمات ظاهر، اتصال و پیام"> |

تصاویر از اجرای واقعی رابط Qt روی لینوکس گرفته شده‌اند؛ نماهای باریک، تصویر گوشی واقعی اندرویدی نیستند. داده‌های نمونه و QR نمایشی به room واقعی تعلق ندارند. [نمای اصلی دسکتاپ](docs/nearline-desktop.png)

<a name="fa-quick-start"></a>

### شروع کار

1. روی هر دستگاه بستهٔ مناسب را نصب یا استخراج کنید. هر دو نسخه را هم‌زمان به‌روز کنید تا در آزمایش ارتباط، تفاوت نسخه‌ها دخالت نکند.
2. Nearline را روی هر دو دستگاه باز کنید و برای هر دستگاه یک نام مشخص مثل «گوشی» و «لپ‌تاپ» بگذارید. عکس پروفایل اختیاری است؛ با ذخیرهٔ آن، افراد نزدیک و اعضای roomهایی که در آن‌ها عضو هستید می‌توانند عکس را ببینند.
3. اگر هر دو دستگاه در یک شبکه‌اند، در **Nearby** نفر مورد نظر را انتخاب کنید. ابتدا یک پیام کوتاه در هر دو جهت بفرستید. بعد می‌توانید فایل یا پیام صوتی بفرستید. پیام صوتی تا وقتی **Send** را نزنید فرستاده نمی‌شود.
4. روی ویندوز، کل ZIP را استخراج کنید. در اندروید، ممکن است لازم باشد به برنامه‌ای که فایل APK را باز می‌کند اجازهٔ نصب بدهید. اگر نصب به دلیل تفاوت امضا رد شد، پیش از حذف نسخهٔ قدیمی فایل‌های مهم را خارج از Nearline ذخیره کنید.

<a name="fa-use-cases"></a>

### سناریوهای استفاده

| موقعیت | روش پیشنهادی |
| --- | --- |
| **ارسال فایل یا یادداشت بین گوشی و کامپیوتر شخصی** | گوشی را به وای‌فای خانه وصل کنید. کامپیوتر می‌تواند با وای‌فای یا کابل به همان روتر وصل باشد، به شرطی که دو دستگاه در همان شبکهٔ محلی به هم دسترسی داشته باشند. در **Nearby** دستگاه دیگر را انتخاب کنید؛ میزبانی لازم نیست. |
| **گفت‌وگوی خانوادگی، بازی یا همکاری در خانه** | برای مکالمهٔ دونفره از **Nearby** استفاده کنید. اگر چند نفر باید پیام‌ها را در یک جای مشترک ببینند، گوشی یا کامپیوترِ همیشه روشنِ یکی از اعضا یک **Local room** بسازد و QR دعوت را خصوصی بفرستد. |
| **کار شخصی بدون اینترنت عمومی** | اگر دستگاه‌ها هنوز در همان شبکهٔ محلی به هم دسترسی دارند، **Nearby** و **Local room** به اینترنت عمومی نیاز ندارند. برای مثال، در قطعی اینترنتِ خانه ممکن است وای‌فای و ارتباط محلی هنوز کار کنند. |
| **هات‌اسپات گوشی یا سفر** | دستگاه‌ها را به یک هات‌اسپات مورد اعتماد وصل کنید و اول یک پیام در هر دو جهت امتحان کنید. بعضی هات‌اسپات‌ها یا وای‌فای هتل ارتباط بین دستگاه‌ها را مسدود می‌کنند. در شبکهٔ عمومی از ارتباط محلیِ رمزگذاری‌نشده برای دادهٔ خصوصی استفاده نکنید. |
| **دفتر، کارگاه، کلاس یا تیم حضوری** | فقط با اجازهٔ مجموعه و در شبکهٔ خصوصی مجاز استفاده کنید. برای فرستادن یک فایل یا پیام به همکار از **Nearby** و برای هماهنگی چندنفره از **Local room** استفاده کنید. برای اسناد محرمانه یا داده‌های کاری حساس از ابزار مورد تأیید سازمان استفاده کنید. |
| **شبکهٔ مهمان، چند VLAN یا کامپیوتر پشت محدودیت سازمانی** | نام یکسان وای‌فای الزاماً به معنی امکان ارتباط نیست. اگر سیاست شبکه دسترسی مستقیم را مسدود کرده، محدودیت‌ها را دور نزنید؛ از مدیر شبکه دربارهٔ روش مجاز بپرسید. فایروال را خاموش نکنید. |
| **خانه و محل کار، سفر یا دو اینترنت جدا** | **Nearby** را برای دستگاه‌های روی شبکه‌های جدا در نظر نگیرید. اگر همه از قبل در یک VPN خصوصی مجاز به هم دسترسی دارند، می‌توان از **Local room** استفاده کرد؛ در غیر این صورت از **Internet room** روی یک رلهٔ HTTPS مورد اعتماد استفاده کنید. باز کردن پورت میزبانی محلی روی اینترنت راه‌حل نیست. |
| **ارسال فایل بزرگ در همان شبکه** | انتقال مستقیم در **Nearby** مناسب‌تر است. برای فایل بزرگ‌تر از ۱۰۰ مگابایت تأیید گیرنده لازم است. انتقال از طریق رله محدودیت ۵۰ مگابایتی دارد. |
| **میزبانی طولانی‌مدت یا دریافت هنگام خاموش بودن صفحه** | برای گروه محلی، یک کامپیوتر روشن و متصل میزبان پایدارتری است. برای دریافت در پس‌زمینهٔ اندروید، تنظیم اعلان‌ها را فعال کنید، اما رفتار گوشی را همان‌جا آزمایش کنید. **Quit**، توقف اجباری برنامه یا قطع شبکه دسترسی پیوسته را تضمین نمی‌کند. |

<a name="fa-local-hosting"></a>

### میزبانی room در شبکهٔ محلی

در برنامه به **Rooms → Join / Create → Local rooms → Host local room** بروید. نام و شبکهٔ خصوصی مورد اعتماد را انتخاب کنید و **Create room** را بزنید. سپس از **Invite** لینک خصوصی یا QR را بفرستید. مهمان بعد از اتصال به همان شبکه، **Join local room** را انتخاب و دعوت را وارد می‌کند. اگر دعوت معتبر باشد، نیازی به وارد کردن دستی IP یا کلید نیست.

آدرس محلی را روی اینترنت منتشر نکنید و برای آن Port Forwarding نسازید. میزبان باید روشن و متصل بماند. ویندوز می‌تواند میزبانی را در system tray ادامه دهد و اندروید هنگام میزبانی از اعلان سرویس پس‌زمینه استفاده می‌کند، با این حال سیستم‌عامل ممکن است اجرای برنامه را محدود کند. اگر میزبان در دسترس نباشد، اعضا **Host offline** را می‌بینند. در **Settings → Alerts** می‌توانند برای بازگشت میزبان اعلان بگیرند؛ این قابلیت جای اعلان پوش بعد از بستن برنامه را نمی‌گیرد. [راهنمای میزبانی محلی](docs/device-hosting.md)

<a name="fa-internet-rooms"></a>

### گفت‌وگو بین شبکه‌های جدا

به **Rooms → Join / Create → Internet rooms → Join Internet room** بروید و دعوت خصوصی رلهٔ HTTPS را وارد کنید. اعضا باید از همان رله، شناسهٔ room و کلید دعوت استفاده کنند. راه‌اندازی رله بر عهدهٔ مدیر آن است؛ شرکت‌کننده‌ها لازم نیست برای پیوستن پورت باز کنند.

برنامه پس از قطع اتصال، با فاصله‌های افزایشی برای اتصال مجدد تلاش می‌کند. پذیرش پیام توسط رله به معنی دیده‌شدن آن نیست. رله فقط موقتاً پیام‌ها را در حافظه نگه می‌دارد و صندوق پیام دائمی نیست. [راه‌اندازی و عیب‌یابی رله](docs/relay.md) · [گزینه‌های میزبانی رله](docs/relay-options.md)

#### ساخت، دعوت و تماس

- **ساخت:** در **Internet rooms** گزینهٔ **Create Internet room** را بزنید و آدرس HTTPS را وارد کنید. مدیر رله باید ساخت room را فعال کرده باشد. رله فهرست roomهای خصوصی را عمومی نمی‌کند.
- **عضویت و جابه‌جایی:** دستگاه حداکثر شش عضویت را به یاد می‌سپارد و هنگام اجرای بعدی برای اتصال مجدد تلاش می‌کند. از **Rooms** برای جابه‌جایی، دعوت یا خروج استفاده کنید. میزبانی محلی پس از خروج از برنامه باید دوباره شروع شود.
- **دعوت:** QR را اسکن کنید یا لینک را در فرم دعوت بچسبانید. قبل از **Join room** آدرس و نام را بررسی کنید. QR حاوی کلید است؛ فقط برای افراد مورد اعتماد بفرستید. [راهنمای دعوت با QR](docs/invites.md)
- **تماس:** در یک room، به یک عضو آنلاین زنگ بزنید یا، اگر فعال است، به **Group voice** با حداکثر چهار نفر بپیوندید. در هر لحظه فقط یک تماس زنده فعال است. میکروفون پس از پذیرش یا پیوستن و اعطای مجوز استفاده می‌شود. در اندروید، برنامه هنگام پنهان بودن میکروفون را فعال نگه نمی‌دارد. استفاده از هدفون توصیه می‌شود.
- **دریافت پس‌زمینه در اندروید:** در **Settings → Alerts**، گزینهٔ **Keep receiving in the background** به‌صورت پیش‌فرض روشن است و انتخاب شما ذخیره می‌شود. برای شروع این نشست، اندروید باید مجوز اعلان Nearline را بدهد. در صورت اجازهٔ گوشی، تماس می‌تواند زنگ و اعلان صفحهٔ قفل داشته باشد؛ در غیر این صورت اعلان عادی نمایش داده می‌شود. پس از توقف اجباری یا راه‌اندازی مجدد دستگاه، دریافت پس‌زمینه ادامه پیدا نمی‌کند. این قابلیت اعلان پوش عمومی نیست.

<a name="fa-features"></a>

### امکانات نسخهٔ فعلی

- کشف خودکار **Nearby** با رادار متحرک، میزبانی محلی در شبکهٔ مورد اعتماد و اتصال اینترنتی از طریق رلهٔ HTTPS.
- پیام متنی، فایل و پیام صوتی. انتقال از رله تا **۵۰ مگابایت**، فایل‌های بزرگ‌تر از **۱۰۰ مگابایت** در **Nearby** با تأیید گیرنده، و پیام صوتی تا **۵ مِبی‌بایت**. فایل ورودی خودکار باز نمی‌شود.
- چیدمان دوپنجره‌ای در دسکتاپ و نمای تک‌پنجره‌ای در گوشی؛ ورودی پیام با صفحه‌کلید روی صفحه سازگار است.
- سه حالت **Light**، **Dark** و **Hacker Dark**، سه پالت رنگ، اندازهٔ متن و تنظیم ارسال با Enter. تاریخچه روی دستگاه ذخیره می‌شود.

[ایده‌ها و تصمیم‌های طراحی](docs/feature-notes.md)

#### v1.5.0: پیام‌های خوانده‌نشده، اشتراک‌گذاری و پشتیبان حساب

- گفتگو از اولین پیام خوانده‌نشده باز می‌شود. می‌توانید یک گفتگو، موارد انتخاب‌شده یا همه را خوانده‌شده علامت بزنید؛ یا گفتگویی را فقط برای پیگیری خودتان خوانده‌نشده کنید، بدون اینکه رسید قبلی تغییر کند. پیش‌نویس هر گفتگو جدا ذخیره می‌شود.
- در گفتگو جست‌وجو کنید، به پیام مشخصی پاسخ بدهید یا آن را سنجاق کنید. صفحهٔ **اشاره‌ها** موارد اخیرِ اشاره به `@نام` را در Roomهای عضو‌شده نشان می‌دهد. از منوی اعلان هر Room، همهٔ پیام‌ها، فقط اشاره‌ها یا بی‌صدا را انتخاب کنید.
- در منوی اشتراک‌گذاری اندروید، Nearline را انتخاب کنید تا متن، لینک یا پیوست پشتیبانی‌شده را ببینید و مقصد را مشخص کنید. تا ارسال را در گفتگو تأیید نکنید، چیزی فرستاده نمی‌شود. به‌جای ارسال، می‌توانید یک عکس اشتراکی را به‌عنوان عکس پروفایل انتخاب کنید.
- در **فایل‌های دریافتی** هر گفتگو، دانلودهای کامل یا ناموفق را فیلتر کنید. دانلودهای پشتیبانی‌شدهٔ Nearby را از همان پیام یا فهرست دوباره امتحان کنید. نسخه‌های داخل برنامه را بر اساس تاریخ یا حجم پاک کنید؛ فایل‌های جداگانه ذخیره‌شده و اصل فایل‌های Shared Area دست‌نخورده می‌مانند.
- در پروفایل ویندوز، **افزودن دستگاه** را بزنید و گوشی نزدیک با همان نام را انتخاب کنید. بعد از تأیید گوشی، کد شش‌رقمی آن را وارد کنید. پیوند دستگاه و **پیام‌های ذخیره‌شده** به [سرور HTTPS مورداعتماد](docs/linked-accounts.md) نیاز دارند؛ سرور عمومی همراه برنامه نیست.
- برای انتقال داده‌های قابل بازیابی به نصب تازه از [پشتیبان رمزگذاری‌شده](docs/account-backup.md) استفاده کنید. Shared Area، نشست‌های فعال و کلیدهای دسترسی Room در پشتیبان نیستند. [مراحل بررسی روی گوشی و کامپیوتر واقعی](docs/issue6-verification.md) را هم ببینید.

#### v1.4.0: فهرست چت‌ها، مدیریت فایل و حساب چنددستگاهی

- با زدن کنترل بالای صفحه یا کشیدن صفحه، بین **Nearby** و **Rooms** جابه‌جا شوید. پیش‌نمایش پیام، تعداد پیام‌های خوانده‌نشده و عکس ذخیره‌شدهٔ مخاطب در فهرست دیده می‌شوند. چت‌های پین‌شده را می‌توانید جابه‌جا کنید؛ بقیه بر اساس آخرین فعالیت مرتب می‌شوند. تنظیمات عمومی در منوی کناری است و با زدن نوار بالای چت خصوصی، پروفایل مخاطب باز می‌شود.
- از **فایل‌های دریافتی** در هر چت می‌توانید پیوست‌ها را جدا ببینید و نسخه‌های داخل برنامه را پاک کنید، بدون حذف پیام‌ها یا فایل‌هایی که جداگانه ذخیره کرده‌اید. **ذخیره با نام دیگر** نام و پسوند اصلی را پیشنهاد می‌دهد. در **Shared Files** حذف گروهی از فهرست به فایل اصلی دست نمی‌زند.
- هنگام ضبط ویس، با همان دکمهٔ **ارسال** ضبط را تمام و پیام را ارسال کنید. آخرین حضور و نسخهٔ برنامه، در صورت مشخص‌بودن، در جزئیات دیده می‌شوند. کنترل گواهی دستگاه‌های **Nearby** برقرار است؛ دریافت در پس‌زمینه به شرایط اندروید یا اجرای برنامه در سینی ویندوز بستگی دارد.
- **چت‌های حساب** و **دستگاه‌های من** به [سرور HTTPS مورداعتماد](docs/linked-accounts.md) نیاز دارند. بعد از اتصال چند گوشی یا کامپیوتر با کد موقت و تأیید، از یک پروفایل استفاده کنید، به دستگاه‌های خودتان فایل بفرستید یا مقصد فایل‌های دریافتی را تنظیم کنید. سقف هر پیوست حساب **۴ MiB** است. سرور عمومی ارائه نمی‌شود و تاریخچهٔ قبلی **Nearby** و **Room** ادغام یا حذف نمی‌شود.

#### v1.3.0: چت جمع‌وجور، پیوست آفلاین و زبان فارسی

- با زدن دکمهٔ بالای سمت چپ یا کشیدن از لبهٔ چپ صفحهٔ اصلی، منوی کناری باز می‌شود. از آنجا به **Nearby**، **Room**‌های محلی و اینترنتی، فایل‌های اشتراکی، دانلودها، پروفایل، تنظیمات و راهنما بروید. داخل چت، پیوست و ضبط پیام صوتی کنار ورودی پیام‌اند. عکس پروفایل کنار نام و واکنش‌ها داخل حباب پیام نمایش داده می‌شوند.
- در اندروید تا ده فایل را هم‌زمان انتخاب کنید، فهرست را بررسی کنید و بعد **ارسال** را بزنید. محدودیت اندازهٔ فایل‌ها تغییر نکرده است. اگر مخاطب چت خصوصی آفلاین باشد، Nearline فایل‌ها و پیام‌های صوتیِ قابل پشتیبانی را در صف محلی نگه می‌دارد. موارد ارسال‌نشده را می‌شود لغو کرد. برای تحویل، دستگاهِ فرستنده باید روشن و قادر به اتصال دوباره باشد.
- در بخش **ظاهر** تنظیمات، پس‌زمینهٔ چت را عوض کنید یا به پس‌زمینهٔ پیش‌فرض پوسته برگردید. در تنظیمات زبان، **فارسی** رابط برنامه را راست‌به‌چپ می‌کند.
- ارتباط محتوای چت به TLS نیاز دارد. هر دو دستگاه **Nearby** را به‌روز کنید و برای **Room** محلی از میزبان دعوت تازه بگیرید. نسخهٔ v1.3.0 اثر انگشت گواهی دستگاه‌ها را برای مقایسه از یک راه مطمئن و جداگانه نمایش می‌داد. میزبان **Room** و گردانندهٔ رلهٔ اینترنتی می‌توانند محتوای **Room** را بخوانند. [امنیت اتصال](docs/security.md) را ببینید.

#### v1.2.0: پیشرفت انتقال و جزئیات Nearby

- در ویندوز حداکثر پنج فایل را روی گفت‌وگوی خصوصی **Nearby**، گفت‌وگوی خصوصی room یا گفت‌وگوی عمومی room بکشید، نام‌ها را بررسی کنید و سپس **Send** را بزنید. در اندروید، دکمهٔ پیوست چند فایل را انتخاب می‌کند. در گفت‌وگوی عمومی هر فایل حداکثر ۵ MiB و هر دسته حداکثر ۲۰ MiB است. در room اینترنتی، رلهٔ HTTPS باید به‌روز باشد. کشیدن فایل به‌تنهایی چیزی برای اعضای room نمی‌فرستد.
- درصد و زمان تقریبی باقی‌ماندهٔ انتقال فایل را در **Transfers** یا پایین چت خصوصی ببینید. دکمه‌های ⏸ و ▶ برای مکث و ادامهٔ انتقال‌های پشتیبانی‌شده در **Nearby** (شامل **Shared Files**) هستند و به نسخهٔ جدید در هر دو دستگاه نیاز دارند. پیشرفت ارسال پیام صوتی و ارسال از طریق رله هم نمایش داده می‌شود، اما ارسال یک‌مرحله‌ای را نمی‌توان در میانه متوقف و ادامه داد و قطع ارتباط می‌تواند انتقال را پایان دهد.
- پیوست‌های خصوصی **Nearby** و انتقال‌های **Shared Files** در تاریخچهٔ گفت‌وگو می‌مانند. در **Shared Files → Downloads**، با **Choose folder** مقصد دانلودهای جدید Nearby را انتخاب کنید یا با **Save as…** یک فایل را جداگانه ذخیره کنید. در اندروید یک نسخه در پوشهٔ انتخابی و نسخهٔ خصوصی در Nearline می‌ماند. اسناد و رسانه‌های رایج از چت یا **Downloads** در برنامهٔ پیش‌فرض ویندوز یا انتخاب‌گر برنامهٔ اندروید باز می‌شوند.
- روی نشان گوشی یا کامپیوتر در **Nearby** بزنید تا نام، نوع دستگاه، نشانی محلی که Nearline دیده، مدت آنلاین بودن و وضعیت اتصال را ببینید. نشان پوشه کنار **Your profile** فهرست **Shared Files** شما را باز می‌کند.
- برای اشتراک‌گذاری روی اینترنت، در یک room وارد گفت‌وگوی خصوصی شوید و با نشان **Shared Files** یک فایل را به همان شخص پیشنهاد دهید. درخواست دانلود به‌صورت پیش‌فرض به تأیید مالک نیاز دارد. در **Settings → Chat** می‌توانید تأیید خودکار را برای پیشنهادهای جدید فعال کنید. هر دو برنامه و رلهٔ HTTPS باید به‌روز باشند. فهرست **Nearby** در room منتشر نمی‌شود؛ فایل ارسالی از رله برای گردانندهٔ آن قابل مشاهده است.

#### v1.1.0: کشیدن فایل و پاک‌سازی فهرست اشتراک‌گذاری

- در ویندوز، در **Nearby** یا از بخش **People** یک گفت‌وگوی خصوصی باز کنید و یک فایل محلی را روی چت بکشید. نام فایل و گیرنده را بررسی کنید و **Send** را بزنید. کشیدن فایل به‌تنهایی چیزی نمی‌فرستد و پیش‌نویس قبلی را جایگزین نمی‌کند. برای انتخاب فایل در ویندوز می‌توانید **Ctrl+O** را هم بزنید. در اندروید از دکمهٔ پیوست استفاده کنید. گفت‌وگوی گروهی room مقصد کشیدن فایل نیست.
- برای توقف اشتراک‌گذاری، فایل را از فهرست **Shared Files** حذف کنید. اصل فایل و نسخه‌هایی که افراد قبلاً دریافت کرده‌اند دست‌نخورده می‌مانند. اگر پس از جابه‌جایی یا حذف اصل فایل کسی بخواهد آن را بگیرد، Nearline به درخواست‌کننده اطلاع می‌دهد و مورد ناموجود را از فهرست حذف می‌کند. خطای موقت دسترسی به معنی حذف فایل نیست.
- **Nearby** پس از بازگشت از حالت تعلیق می‌تواند ارتباط‌های محلیِ قبلاً تأییدشده را دوباره بررسی کند. اگر اندروید مجوز میکروفون را بازنشانی کند، برنامه می‌تواند دوباره درخواست مجوز بدهد. برای پیام صوتی room هم میان‌بر تنظیمات میکروفون در دسترس است.

[چک‌لیست آزمون با گوشی و کامپیوتر](docs/nearby-checklist.md) · [گزینه‌های رله و محدودیت‌ها](docs/relay-options.md)

#### v0.6.5: کنترل چت و راه‌اندازی room

- برای کپی، ذخیرهٔ فایل، واکنش و مشاهدهٔ رسید پیام خودتان، در گوشی پیام را نگه دارید یا در ویندوز راست‌کلیک کنید. **✓** یعنی ارسال و **✓✓** یعنی مشاهده. پیام صوتی دکمهٔ پخش، مکث، توقف و منوی **⋮** دارد.
- رسیدها و پیام‌های جدید جای خواندن شما را تغییر نمی‌دهند. اگر پایین چت باشید، پیام‌های جدید در دید می‌مانند. دکمهٔ **↓** به آخر گفت‌وگو می‌برد.
- **Connection** گزینه‌های ساخت و ورود را جدا می‌کند. میزبانی چند room روی یک آداپتور ممکن است و اعتبار دعوت محلی پیش از ورود بررسی می‌شود.
- **Clear chat** تاریخچهٔ محلی را بدون خروج یا حذف گفت‌وگو پاک می‌کند. در ویندوز اجرای دوباره، پنجرهٔ فعلی را بالا می‌آورد. **Settings → Quit** اجرای پس‌زمینه را پایان می‌دهد.

#### v0.6.4: میزبانی محلی، واکنش و تحویل پیام

- اگر پورت پیش‌فرض اشغال باشد، میزبان از پورت جایگزین استفاده می‌کند. اگر نشانی عوض شد، دعوت تازه بفرستید؛ مهمان‌ها بهتر است نسخه را به‌روز کنند.
- در این نسخه انتخاب‌گر واکنش هنگام تازه‌شدن چت باز می‌ماند و با تغییر گفت‌وگو بسته می‌شود. انتخاب دوبارهٔ همان واکنش آن را برمی‌دارد.
- دو نسخهٔ هم‌زمان در دسکتاپ نمی‌توانند از یک پروفایل استفاده کنند. قبل از باز کردن نسخهٔ جدید، نسخه‌های قدیمی از جمله پنجره‌های داخل system tray را کامل ببندید. تأیید تحویل میان نسخه‌های به‌روز به نشست فعال مربوط است؛ نسخه‌های قدیمی از سازوکار قبلی استفاده می‌کنند.

#### v0.6.3: کشف دستگاه و Shared Files

- در برخی شبکه‌های دارای کشف یک‌طرفه، برنامه می‌تواند اتصال مستقیم را تأیید کند. شبکه‌ای که اصل ارتباط مستقیم را ببندد همچنان پیام محلی را عبور نمی‌دهد.
- **Send** هنگام تکمیل متن توسط صفحه‌کلید گوشی در دسترس می‌ماند و متن نیمه‌کاره را نمی‌فرستد.
- صفحهٔ **Shared Files** و میان‌برهای پروفایل نشان پوشه‌ای هماهنگ با پالت برنامه دارند.

#### v0.6.2: Nearby و Rooms کنار هم

- **Nearby** نمای آغازین است. حذف تاریخچه، دستگاهی را که هنوز آنلاین است از کشف محلی پنهان نمی‌کند. در دسکتاپ **Alt+Left** یا دکمهٔ Back ماوس به نمای قبلی برمی‌گردد.
- سازنده اجازهٔ پیام صوتی و تماس گروهی را جداگانه تنظیم می‌کند. تغییر عنوان room لزوماً شناسه یا کلید دعوت را تغییر نمی‌دهد.
- میان نسخه‌ها و رله‌های سازگار، نمایش پیام در گفت‌وگوی باز می‌تواند رسید مشاهده بفرستد؛ تحویل به‌تنهایی رسید مشاهده نیست.
- برنامه عضویت‌ها را برای اتصال مجدد ذخیره می‌کند. خروج از یک room دعوت ذخیره‌شده را فراموش می‌کند. میزبان باید پس از خروج از برنامه، میزبانی را دوباره راه‌اندازی کند.

#### v0.6.1: ارتباط محلی و کنترل‌های دسکتاپ

- پیام متنی خصوصی در حالت قطع ارتباط به‌صورت **Queued** روی دستگاه فرستنده می‌ماند و بعد از دسترس‌پذیر شدن طرف مقابل دوباره امتحان می‌شود. **Delivered** به معنی پاسخ برنامهٔ گیرنده است، نه خواندن پیام.
- کشف محلی تا زمانی که دستی متوقف نشود، با رفتن به بخش دیگری از برنامه ادامه دارد. سیستم‌عامل موبایل می‌تواند برنامه را در پس‌زمینه معلق کند.
- در ویندوز با کلیک وسط ماوس و حرکت بالا یا پایین پیمایش کنید؛ با کلیک دوباره یا **Esc** متوقف می‌شود. حذف چت محلی پیام‌های در صف و فایل‌های ذخیره‌شدهٔ همان چت را هم حذف می‌کند.
- پخش صوت، مکث، توقف و نوار جابه‌جایی زمان دارد. **Hacker Dark** پس‌زمینهٔ نزدیک به مشکی و تأکید سبز دارد. **Shared Files** چند فایل را یک‌جا می‌پذیرد. عکس پروفایل انتخابی است و با ذخیرهٔ پروفایل به اشتراک گذاشته می‌شود.

#### v0.6.0: شروع فضای گروهی و اشتراک محلی

- فهرست roomهای اینترنتی وضعیت اتصال و پیام‌های خوانده‌نشده را نشان می‌دهد. درون هر room، پیام گروهی، تماس و فهرست اعضا در دسترس است.
- دعوت از QR، عکس QR، لینک یا ورود دستی پذیرفته می‌شود. آدرس و نام را پیش از تأیید بررسی کنید.
- فهرست **Shared Files** فقط ارجاع به فایل‌های انتخابی است و اصل فایل را در پوشهٔ دیگری کپی نمی‌کند. دیگران تا وقتی آنلاین هستید، روی شبکهٔ مورد اعتماد فایل را مستقیم از دستگاه شما می‌گیرند. ارسال مستقیم فایل بزرگ‌تر از ۱۰۰ مگابایت منتظر تأیید گیرنده می‌ماند.
- **Downloads** برای مدیریت فایل‌های دریافت‌شده است. حذف تاریخچه با حذف نسخهٔ دانلودشده فرق دارد. در این نسخه، اشتراک عکس پروفایل ابتدا خاموش بود؛ رفتار نسخه‌های بعدی در بالا آمده است.
- بخش راهنما با کلیک روی لوگو در دسترس است. از رلهٔ سازگار با v0.6 برای پیام گروهی و کنترل‌های سازنده استفاده کنید.

[راهنمای کد منبع iOS و امضای لازم برای نصب روی آیفون](ios/README.md). در حال حاضر نسخه‌ای برای دانلود و نصب روی آیفون وجود ندارد.

<a name="fa-build"></a>

### ساخت از کد منبع

برای ساخت به **Qt 6.8+** با ماژول‌های **Quick**، **Quick Controls**، **Quick Dialogs**، **Network** و **Multimedia** و در ویندوز به **Widgets** هم نیاز دارید. از **CMake 3.21+** و کامپایلر **C++17** استفاده کنید. در Qt Creator، فایل `CMakeLists.txt` را با کیت دسکتاپ یا اندروید باز کنید.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

اگر CMake نتوانست Qt را پیدا کند، `CMAKE_PREFIX_PATH` را روی مسیر Qt مربوط به کامپایلر خود تنظیم کنید. آزمون‌ها پیام محلی، رسید تحویل، اتصال مجدد رله، چند room، وضعیت تماس، QR، انتقال جریانی فایل، بازیابی تاریخچه و اجرای رابط Qt Quick بدون نمایشگر را پوشش می‌دهند. پایپ‌لاین اندروید همان APK را هم روی شبیه‌ساز اندروید ۱۵ نصب و اجرا می‌کند. [راهنمای بسته‌بندی](packaging/README.md)

| مسیر | مسئولیت |
| --- | --- |
| `src/peerhub.*` | شناسایی دستگاه‌ها، تبادل ناهم‌زمان TCP و وضعیت گفت‌وگو. |
| `src/relayclient.*` | حضور، همگام‌سازی و اتصال مجدد برای میزبانی محلی و رله. |
| `src/devicehost.*` و `src/deviceprotocol.*` | سرور شبکهٔ خصوصی در برنامه و مسیریابی محدود پیام و صدا. |
| `src/attachments.*` | انتخاب فایل، ضبط و پخش صدا و ذخیرهٔ صریح پیوست. |
| `relay/` | رلهٔ اینترنتی اختیاری برای میزبانی شخصی. |
| `qml/` | چیدمان، ظاهر و وضعیت قابل‌مشاهدهٔ برنامه. |
| `tests/` | آزمون‌های خودکار برنامه و ارتباط شبکه. |
| `android/` و `packaging/` | پیکربندی اندروید و ابزارهای توزیع. |

<a name="fa-privacy"></a>

### شبکه و حریم خصوصی

- **Nearby:** پیام و فایل با TLS و احراز هویت دوطرفه بین دستگاه‌ها ردوبدل می‌شوند. Nearline در اولین اتصال موفق، اثر انگشت دستگاه دیگر را ذخیره می‌کند؛ برای اطلاعات حساس، آن را بیرون از Nearline با طرف مقابل تطبیق دهید. نام و اطلاعات شبکه هنگام کشف برای شبکهٔ محلی قابل مشاهده‌اند. از وای‌فای مورد اعتماد استفاده کنید و پورت‌ها را در اینترنت باز نکنید.
- **میزبانی روی دستگاه:** فقط شبکهٔ خصوصی IPv4 مورد اعتماد پشتیبانی می‌شود. دعوت جدید **Room**، گواهی میزبان را مشخص می‌کند و کلید از داخل TLS ارسال می‌شود. میزبان می‌تواند محتوای **Room** را بخواند. دعوت را خصوصی نگه دارید و پورت میزبان را به اینترنت باز نکنید.
- **اینترنت:** TLS مسیر بین دستگاه و رله را محافظت می‌کند، اما پیام **رمزگذاری سرتاسری ندارد**. مدیر رله می‌تواند متن و پیوست‌ها را بخواند. داشتن کلید، دسترسی به **Room** را محدود می‌کند، نه آنچه مدیر رله می‌بیند. دعوت‌ها و تاریخچه روی دستگاه ذخیره می‌شوند؛ برنامه هویت اعضا را تأیید نمی‌کند و بعد از توقف برنامه اعلان پوش ارائه نمی‌دهد.

</div>
