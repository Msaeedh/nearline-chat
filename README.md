# Nearline Chat

<img src="docs/nearline-app-icon.svg" width="72" alt="Nearline Chat mint N and radar logo">

**Chat nearby in seconds, or join a private room from another network.**

On the same Wi-Fi, Nearline finds other people automatically. Nobody has to host, sign in, or look up an IP address. Host a room from your PC or phone on trusted Wi-Fi or a private VPN. For people on unrelated networks, use an HTTPS relay room. Nearline is a separate project inspired by [ChatRoom](https://github.com/Msaeedh/Sample-projects/tree/master/ChatRoom), which stays separate and unchanged.

## Nearline 1.0

Nearline connects people on the same trusted Wi-Fi without accounts, or across networks through a compatible HTTPS relay. Use **Nearby** for direct chat, files, and voice notes; use **Rooms** for group chats, voice calls, and QR invitations. Choose Light, Dark or Hacker Dark, and keep chat history on your device.

The 1.0 release candidate adds a room Invite layout that keeps the complete QR code, invite link, and copy/share controls in view at normal window sizes. The official release reuses the tested Windows and Android build. The Android package uses debug signing, so it remains an Android preview even though the GitHub release is marked stable.

| Platform | 1.0 distribution |
| --- | --- |
| Windows x64 | Portable ZIP. Extract the entire folder before running `NearlineChat.exe`. No Windows code-signing certificate is included. |
| Android ARM64, Android 9+ | APK from GitHub Releases. Uses a debug signature. Switching from a differently signed APK may require uninstalling it, which clears local app data. |
| iOS | Simulator preview only; no official iPhone binary. |

## Downloads and release history

**Latest stable release: v1.0.0.** The Windows ZIP is portable. The Android APK uses debug signing, so a differently signed version may need to be uninstalled before upgrading.

- [Download Windows x64 ZIP](https://github.com/Msaeedh/nearline-chat/releases/download/v1.0.0/NearlineChat-v1.0.0-windows-x64.zip)
- [Download Android ARM64 APK](https://github.com/Msaeedh/nearline-chat/releases/download/v1.0.0/NearlineChat-v1.0.0-android-arm64-preview.apk)
- [Release notes and checksums](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.0.0) · [Passing Windows and Android build](https://github.com/Msaeedh/nearline-chat/actions/runs/47518161001)

[Browse older releases](https://github.com/Msaeedh/nearline-chat/releases). Each release page contains version-specific notes and its download checksums.

| Version | Changes |
| --- | --- |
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

On Windows, extract the **x64 ZIP** before opening the executable. On Android, install the **arm64 APK** on a device you control; Android may ask you to allow installation from the app that opened the file. GitHub APKs are sideloaded, not distributed through Google Play. If Android refuses to update a previously installed debug preview, uninstall the old preview and then install the new one. Uninstalling clears Nearline’s local settings.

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
- **Android background delivery:** In **Settings → Alerts**, enable Android system alerts and **Keep receiving in the background**. Nearline shows a persistent stop control while that session runs. An incoming room call can ring and show a lock-screen alert if the phone allows it; otherwise it uses a regular call notification. Android battery, background-network, notification, and full-screen policies still apply. This is not background push and does not work after force-stop or reboot.

Room creation and calls require the relay to be [updated and configured](docs/relay.md). This repository does not run a public relay. Voice is transported over HTTPS to the relay, not end-to-end encrypted.

## What’s in this version

- Automatic discovery with an animated Nearby radar; device-hosted rooms on trusted Wi-Fi or a private VPN, and HTTPS relay rooms for the Internet.
- Text, selected files and voice notes in either mode. Relay file transfers are limited to **50 MB**; Nearby clients running v0.6 stream larger files with explicit approval above **100 MB**. Voice notes stay at **5 MiB**. Incoming files are never opened automatically.
- Desktop split view and phone layout with one pane at a time. The composer takes the on-screen keyboard into account.
- Light, Dark and Hacker themes, three palettes, themed settings and a configurable Enter-to-send preference. Chat history is stored locally.

See the [feature brainstorm and scope decisions](docs/feature-notes.md).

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

The unsigned **v0.6.2 Intel Mac iOS Simulator preview** passed the install and launch test. [GitHub Actions run and artifacts](https://github.com/Msaeedh/nearline-chat/actions/runs/47498171022#artifacts) (temporary download; GitHub sign-in required) · [iOS setup and real-device signing requirements](ios/README.md). This is not installable on a physical iPhone.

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

**LAN:** the app advertises your name and its TCP port, and sends messages directly. LAN traffic is not encrypted or authenticated, so use only a trusted network. Never expose the LAN discovery or chat ports to the Internet.

**Device hosting:** only trusted private IPv4 networks are accepted, and the room key is sent to the host without app-level encryption. Use a private encrypted VPN or a trusted Wi-Fi network. Never port-forward it.

**Internet:** TLS protects traffic between your device and the relay, but this is **not end-to-end encryption**: the relay operator can read messages and attachments. A room key limits access to the room, not what the operator can see. Choose a trusted operator, keep the room key private, and share it separately from public instructions. Saved invites and conversation history stay in the app’s local data. The app does not provide verified identities or background push notifications.


---

<div dir="rtl">

## راهنمای فارسی

**Nearline Chat (نیرلاین)** برنامه‌ای برای گفت‌وگو، ارسال فایل و پیام صوتی است. اگر هر دو دستگاه به یک شبکهٔ محلی وصل باشند، نیرلاین آن‌ها را در بخش **Nearby** پیدا می‌کند. برای گفت‌وگوی مستقیم لازم نیست حساب بسازید، آدرس IP وارد کنید یا خودتان سرور راه بیندازید.

برای گفت‌وگوی گروهی، از بخش **Rooms** استفاده کنید. می‌توانید روی گوشی یا کامپیوتر خودتان یک اتاق محلی میزبانی کنید. اگر اعضا روی شبکه‌های جدا هستند، به یک سرور واسط سازگار با نیرلاین (رلهٔ HTTPS) نیاز دارید. این پروژه نرم‌افزار رله را ارائه می‌دهد، اما رلهٔ عمومی ندارد.

### دانلود و نصب نسخهٔ ۱٫۰٫۰

- **ویندوز ۶۴ بیتی:** [دانلود فایل ZIP](https://github.com/Msaeedh/nearline-chat/releases/download/v1.0.0/NearlineChat-v1.0.0-windows-x64.zip). کل پوشه را از حالت فشرده خارج کنید و بعد فایل `NearlineChat.exe` را اجرا کنید. نصب جداگانه لازم نیست.
- **اندروید ۹ به بالا، پردازندهٔ ARM64:** [دانلود فایل APK](https://github.com/Msaeedh/nearline-chat/releases/download/v1.0.0/NearlineChat-v1.0.0-android-arm64-preview.apk). بسته از گیت‌هاب نصب می‌شود، نه از گوگل‌پلی، و امضای توسعه (Debug) دارد. اگر اندروید به دلیل تفاوت امضا اجازهٔ به‌روزرسانی نداد، ابتدا فایل‌های مهم را خارج از برنامه ذخیره کنید و سپس نسخهٔ قبلی را حذف کنید. حذف برنامه داده‌های محلی نیرلاین را پاک می‌کند.
- **آیفون:** فعلاً فقط نسخهٔ آزمایشی شبیه‌ساز iOS وجود دارد. این نسخه روی آیفون نصب نمی‌شود.

[یادداشت‌های انتشار و هش فایل‌ها](https://github.com/Msaeedh/nearline-chat/releases/tag/v1.0.0) · [پایپ‌لاین ساخت و آزمون ویندوز و اندروید](https://github.com/Msaeedh/nearline-chat/actions/runs/47518161001) · [نسخه‌های قبلی](https://github.com/Msaeedh/nearline-chat/releases)

### شروع گفت‌وگو و ساخت اتاق

1. نیرلاین را روی هر دو دستگاه باز کنید، به یک شبکهٔ وای‌فای یا LAN مورد اعتماد وصل شوید و در اولین اجرا نام نمایشی انتخاب کنید. افزودن عکس اختیاری است؛ اگر آن را ذخیره کنید، افراد نزدیک و اعضای اتاق‌هایی که در آن‌ها عضو هستید می‌توانند آن را ببینند.
2. در **Nearby** یک نفر را انتخاب کنید و متن، فایل یا پیام صوتی بفرستید. ضبط صدا به‌تنهایی چیزی ارسال نمی‌کند؛ بعد از ضبط باید **Send** را بزنید.
3. برای میزبانی، در **Rooms** گزینهٔ **Join / Create** را باز کنید و در بخش **Local rooms** گزینهٔ **Host local room** را بزنید. نام اتاق و شبکهٔ مورد اعتماد را انتخاب کنید. دستگاه میزبان باید روشن و متصل بماند.
4. در اتاق، **Invite** را بزنید و لینک یا QR را فقط برای افراد مورد اعتماد بفرستید. مهمان می‌تواند QR را اسکن کند یا لینک را در فرم **Join room** وارد کند. نسخهٔ ۱٫۰ کد QR کامل و دکمه‌های کپی و اشتراک‌گذاری را در همان صفحه نشان می‌دهد.
5. برای اتاق اینترنتی، در **Internet rooms** گزینهٔ **Join Internet room** یا **Create Internet room** را انتخاب کنید. ساخت اتاق به رله‌ای نیاز دارد که مدیرش این قابلیت را فعال کرده باشد. [راهنمای راه‌اندازی رله](docs/relay.md) · [راهنمای میزبانی محلی](docs/device-hosting.md) · [راهنمای دعوت با QR](docs/invites.md)

### امکانات و نکته‌های کاربردی

- با نگه داشتن انگشت روی پیام در گوشی یا راست‌کلیک در ویندوز، منوی کپی، ذخیرهٔ فایل، واکنش و وضعیت مشاهدهٔ پیام‌های خودتان باز می‌شود. **✓** یعنی ارسال شده و **✓✓** یعنی دیده شده. دکمهٔ **↓** شما را به آخر گفت‌وگو می‌برد.
- **Clear chat** تاریخچه را فقط از دستگاه شما پاک می‌کند، بدون اینکه از اتاق خارج شوید. در **Settings** می‌توانید ظاهر روشن، تاریک یا **Hacker Dark**، پالت رنگ و اندازهٔ متن گفت‌وگو را عوض کنید. **Quit** برنامه، میزبانی و دریافت در پس‌زمینه را متوقف می‌کند.
- در اتاقی که تماس در آن فعال است، می‌توانید تماس صوتی برقرار کنید یا به **Group voice** با حداکثر چهار نفر بپیوندید. دریافت پیام و اعلان تماس در پس‌زمینهٔ اندروید به تنظیمات برنامه و محدودیت‌های گوشی بستگی دارد و پس از توقف اجباری یا راه‌اندازی مجدد دستگاه فعال نمی‌ماند.
- اگر دستگاهی در **Nearby** نمایش داده نمی‌شود، اول مطمئن شوید هر دو برنامه باز هستند و شبکه اجازهٔ ارتباط مستقیم بین دستگاه‌ها را می‌دهد. بعضی شبکه‌های مهمان این ارتباط را مسدود می‌کنند. در صورت درخواست فایروال ویندوز، دسترسی را فقط برای شبکه‌های خصوصی مورد اعتماد فعال کنید.

### شبکه و حریم خصوصی

ارتباط محلی رمزگذاری نمی‌شود. نیرلاین را فقط روی شبکهٔ مورد اعتماد استفاده کنید و پورت‌های میزبانی محلی را روی اینترنت باز نکنید. در اتاق اینترنتی، HTTPS ارتباط بین دستگاه و رله را رمزگذاری می‌کند، اما پیام‌ها رمزگذاری سرتاسری ندارند و مدیر رله می‌تواند محتوای آن‌ها را بخواند. لینک و QR دعوت حاوی کلید اتاق‌اند؛ آن‌ها را عمومی نکنید. تاریخچهٔ گفت‌وگو و دعوت‌های ذخیره‌شده روی خود دستگاه نگه‌داری می‌شوند.

### ساخت از کد منبع

برای ساخت برنامه به **Qt 6.8+**، **CMake 3.21+** و کامپایلر **C++17** نیاز دارید. در Qt Creator فایل `CMakeLists.txt` را با کیت مناسب باز کنید. دستورهای ساخت و آزمون و توضیح پوشه‌های پروژه در [بخش انگلیسی ساخت از کد منبع](#build-from-source) آمده‌اند. برای بسته‌بندی ویندوز و اندروید، [راهنمای انتشار](packaging/README.md) را ببینید.

</div>
