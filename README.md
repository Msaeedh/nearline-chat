# Nearline Chat

**Open it. Pick someone nearby. Start talking.**

Nearline finds other people running the app on the same local network. There’s no room host to set up, no account, and no IP address to look up. It is a new project inspired by [ChatRoom](https://github.com/Msaeedh/Sample-projects/tree/master/ChatRoom), which stays separate and unchanged.

## See it in action

| Desktop · Dark / Aurora | Compact view · Light / Ember |
| --- | --- |
| <img src="docs/nearline-desktop.png" alt="Nearline Chat desktop window with a nearby person and a real local conversation in the dark Aurora theme" width="510"> | <img src="docs/nearline-compact.png" alt="Nearline Chat at phone width, with large touch controls and the light Ember theme" width="245"> |

| Discovery · Dark / Iris | Appearance settings · Light / Ember |
| --- | --- |
| <img src="docs/nearline-discovery.png" alt="The nearby list and radar illustration before a conversation is selected" width="510"> | <img src="docs/nearline-appearance.png" alt="Appearance dialog with Dark and Light modes and three palette choices" width="510"> |

The screenshots are from the running app with messages exchanged over local TCP. The narrow screenshot shows the responsive layout at phone width; it does not claim an Android device capture.

## Get started

1. Download the build for your device from [Releases](https://github.com/Msaeedh/nearline-chat/releases).
2. Open Nearline on two devices connected to the same Wi-Fi or LAN. Pick display names you’ll recognize.
3. Choose a person under **Nearby** and send a message. Open **Settings** to switch between **Dark** and **Light**, or pick **Aurora**, **Ember**, or **Iris**.

On Windows, extract the **x64 ZIP** before opening the executable. On Android, install the **arm64 APK** on a device you control; Android may ask you to allow installation from the app that opened the file. The APK is signed for preview distribution, not distributed through Google Play.

If nobody appears, check that Nearline is open on both devices, that they're on the same trusted private network, and that your network allows devices to see each other. Guest Wi-Fi often blocks this. On Windows, if asked, allow access on **Private networks** only. Reopen or refresh the nearby list after changing networks.

## What’s in this version

- Automatic local discovery and one-to-one messaging. Nobody has to configure a server.
- Nicknames, online/offline indicators, and message status based on an acknowledgment from the receiving app.
- A desktop split view and a phone layout with one pane at a time.
- Three palettes, independently selectable in either light or dark mode. Display name and appearance are saved locally; conversations are held in memory for the session.

See the [feature brainstorm and scope decisions](docs/feature-notes.md).

## Build from source

Use Qt **6.8+** with Quick, Quick Controls, and Network, CMake 3.21+, and a C++17 compiler. Open this folder’s `CMakeLists.txt` in Qt Creator with a desktop or Android kit.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

If CMake can’t locate Qt, set `CMAKE_PREFIX_PATH` to the Qt installation for your compiler. Tests cover local peer discovery, bidirectional messages, delivery acknowledgments, bounds, and a real offscreen Qt Quick window.

| Path | Responsibility |
| --- | --- |
| `src/peerhub.*` | Peer discovery, asynchronous TCP exchange, and conversation state. |
| `qml/` | Layouts, theming, and visible application state. |
| `tests/` | Automated local networking checks. |
| `android/` and `packaging/` | Android setup and distribution inputs. |

## Network and privacy

No external service is contacted. Nearline advertises your display name and its TCP port to other copies on the local network and sends chat text directly over TCP. Messages and names are **not encrypted or authenticated**. Use Nearline on a trusted network, not for private or sensitive messages. Don’t expose its ports to the internet. This release does not support messaging across different networks or background delivery on Android.
