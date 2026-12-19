# Nearline 1.7.0 Preview verification

Use disposable data and the same candidate on Windows x64 and Android ARM64. Record the exact commit, APK and ZIP checksums, Windows/Android versions, which checks ran on physical devices, and any Nearline error code. A clean emulator install does not prove an over-the-air upgrade, a driver install, or a call on real hardware.

| Check | Expected outcome |
| --- | --- |
| Android update and recovery | A compatible in-place update retains name, photo, chat history and the authenticated device link. If the older APK uses a different signer, save a password-protected backup outside Nearline first, restore to a fresh profile, then explicitly re-pair. Do not remove the only copy of user data. |
| First pairing and presets | Pair from Windows, choose a device name, verify the original name and distinct four-digit label. Try Minimum, a saved Custom template, and Maximum available with a dependency missing. Check the actual grants, not just the checkbox labels. |
| Device tabs and removal | Switch between two linked devices. Temporarily disable a device and confirm access ends, then re-enable without pairing. Unpair/Forget removes the remembered entry and the returning device must pair from scratch. |
| Clipboard | Send text and a small image in both directions. On Android use the focused notification shortcut. Verify only same-account enabled devices receive the item and that the Copy fallback works when immediate paste is not permitted. Turn the grant off and confirm no further transfers. |
| Phone as PC Speaker & Mic | With separate Windows routes, talk and listen in one real call; mute/stop each stream independently. Try a virtual playback output on a speakerless PC. Briefly stress the Wi-Fi and check for fewer audible gaps without persistent call delay. Confirm the remote party hears the mic and not their own audio. Test conflicting routes and unavailable driver; no default should change silently. |
| Background and concurrency | Test a direct message and a Room mention after signing in on Windows, closing the window, and selecting a different tool. Verify independent notification choices and explicit Quit. While a linked device browses storage or plays audio, both users should still be able to navigate other screens. |
| Chat, files, schedules and RTL | Stage ten files and review/remove individual entries. Test All, Cancel and Delete/Remove with mouse and touch. Check English and Persian overflow, page labels, scrollbars, menu contrast and schedule dialogs. Exercise a due schedule with an offline target. |

## Publication checklist

- Windows and Android test jobs pass on one exact candidate. Keep logs for hardware-only gaps explicit.
- Use the exact verified ZIP and APK, hand-written release notes, and a fresh v1.7.0 prerelease tag. Do not move an existing tag or replace the stable release.
- Verify direct downloads and provide exact test and publication pipeline links.
