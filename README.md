# Nearline Chat

<img src="docs/nearline-app-icon.svg" width="72" alt="Nearline Chat mint N and radar logo">

**Chat nearby in seconds, or join a private room from another network.**

On the same Wi-Fi, Nearline finds other people automatically. Nobody has to host, sign in, or look up an IP address. For people on different networks, connect to the same optional HTTPS relay room. Nearline is a separate project inspired by [ChatRoom](https://github.com/Msaeedh/Sample-projects/tree/master/ChatRoom), which stays separate and unchanged.

## Downloads and release history

**Recommended: v0.3.1 preview.** This is the build with the Android startup fix. The released APK was installed and opened in CI on an Android 15 emulator.

- [Download Android ARM64 APK](https://github.com/Msaeedh/nearline-chat/releases/download/v0.3.1/NearlineChat-v0.3.1-android-arm64-preview.apk)
- [Download Windows x64 portable ZIP](https://github.com/Msaeedh/nearline-chat/releases/download/v0.3.1/NearlineChat-v0.3.1-windows-x64.zip)
- [Release notes and checksums](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.3.1) · [Build pipeline](https://github.com/Msaeedh/nearline-chat/actions/runs/47371213362)

[Browse older releases](https://github.com/Msaeedh/nearline-chat/releases). GitHub’s “Latest” label excludes previews, so use the links above for this fix.

| Version | Changes |
| --- | --- |
| [**v0.3.1 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.3.1) | Corrects the native-library layout in the Android APK; CI verified the released APK installs and opens on an Android 15 emulator. |
| [**v0.3.0 preview**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.3.0) | Custom Nearline launcher icon for Android and Windows. This Android preview uses debug signing, not a permanent key. |
| [**v0.2.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.2.0) | Voice notes and file sharing, invite-only Internet rooms with reconnect, an Android keyboard-aware composer, and expanded connection, appearance, and chat settings. [Server setup](docs/relay.md). |
| [**v0.1.1**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.1.1) | Android patch to reserve space for the system status and navigation bars. |
| [**v0.1.0**](https://github.com/Msaeedh/nearline-chat/releases/tag/v0.1.0) | First release: automatic LAN discovery, direct text chat, light and dark modes, and three palettes. |

## See it in action

| Compact chat · Files and voice | Compact settings · Appearance |
| --- | --- |
| <img src="docs/nearline-v020-chat.png" alt="Nearline Chat at phone width, with file and voice buttons in the composer" width="275"> | <img src="docs/nearline-v020-settings.png" alt="Nearline settings at phone width with Appearance, Connection and Chat pages" width="275"> |

Captured from the running app with a real local conversation at phone width. These are Linux Qt layout captures, not Android device screenshots. [See the original desktop view](docs/nearline-desktop.png).

## Get started

1. Download the build for your device from [Downloads and release history](#downloads-and-release-history).
2. Open Nearline on two devices connected to the same Wi-Fi or LAN. Pick display names you’ll recognize.
3. Choose a person and send a text, attach a file, or record a voice note. Voice notes are drafts until you send them. Open **Settings** to customize appearance, motion, and the keyboard.

On Windows, extract the **x64 ZIP** before opening the executable. On Android, install the **arm64 APK** on a device you control; Android may ask you to allow installation from the app that opened the file. GitHub APKs are sideloaded, not distributed through Google Play. If Android refuses to update a previously installed debug preview, uninstall the old preview and then install the new one. Uninstalling clears Nearline’s local settings.

If nobody appears, check that Nearline is open on both devices, that they're on the same trusted private network, and that your network allows devices to see each other. Guest Wi-Fi often blocks this. On Windows, if asked, allow access on **Private networks** only. Reopen or refresh the nearby list after changing networks.

## Chat across different networks

In **Settings**, choose **Internet** and use the same HTTPS relay address, room, and private room key on both devices. A friend can join from another Wi-Fi network or mobile data. An administrator sets up the relay once; chat participants don't configure addresses, port forwarding, or firewalls.

The client reconnects with backoff while open. A relay acceptance means the server has accepted the message, not that the recipient has read it. This is not a permanent mailbox: relay messages are kept temporarily in memory, and Android background delivery is not supported. See [server setup and troubleshooting](docs/relay.md). This repository includes the relay software; it does not operate a public relay.

## What’s in this version

- Automatic discovery and direct messages on a trusted LAN; optional private HTTPS relay rooms for Internet chat.
- Text, selected files and voice notes in either mode. A file or voice note may be up to **5 MiB**. Incoming files aren’t opened or written to a chosen folder automatically.
- Desktop split view and phone layout with one pane at a time. The composer takes the on-screen keyboard into account.
- Light/dark, three palettes, reduced motion and a configurable Enter-to-send preference. Chat history is held in memory for the session.

See the [feature brainstorm and scope decisions](docs/feature-notes.md).

## Build from source

Use Qt **6.8+** with Quick, Quick Controls, Quick Dialogs, Network, and Multimedia, CMake 3.21+, and a C++17 compiler. Open this folder’s `CMakeLists.txt` in Qt Creator with a desktop or Android kit.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

If CMake can’t locate Qt, set `CMAKE_PREFIX_PATH` to the Qt installation for your compiler. Tests cover local peer discovery, bidirectional messages, delivery acknowledgments, bounds, and a real offscreen Qt Quick window.

| Path | Responsibility |
| --- | --- |
| `src/peerhub.*` | Peer discovery, asynchronous TCP exchange, and conversation state. |
| `src/relayclient.*` | HTTPS room presence, sync, and reconnect. |
| `src/attachments.*` | File selection, voice recording/playback, and explicit saves. |
| `relay/` | Optional self-hosted Internet relay. |
| `qml/` | Layouts, theming, and visible application state. |
| `tests/` | Automated local networking checks. |
| `android/` and `packaging/` | Android setup and distribution inputs. |

## Network and privacy

**LAN:** the app advertises your name and its TCP port, and sends messages directly. LAN traffic is not encrypted or authenticated, so use only a trusted network. Never expose the LAN discovery or chat ports to the Internet.

**Internet:** TLS protects traffic between your device and the relay, but this is **not end-to-end encryption**: the relay operator can read messages and attachments. A room key limits access to the room, not what the operator can see. Choose a trusted operator, keep the room key private, and share it separately from public instructions. Neither mode provides permanent history, verified identities, read receipts, or background push notifications.
