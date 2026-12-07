# Android Share and ZIP verification

The Android share list and in-chat file chooser are separate from transport
eligibility. Nearline accepts the OS handoff as a preview; it does not send
anything until the user chooses a destination and presses Send in that chat.
Check on a disposable Android profile and a Windows peer on trusted Wi-Fi.
An Android emulator can validate the granted URI and preview without a second
device: expect a visible no-destination explanation, not a silently lost file.

| Case | Expected |
| --- | --- |
| Share one JPEG from Gallery with Nearline closed | Complete first-run setup if needed. The preview shows the incoming filename, size, destination or no-destination explanation, and profile-photo action. There is no outgoing message until Send. |
| Share a file from Downloads with Nearline open in the background | The same existing Activity receives the share and displays the file; returning Home and reopening the app does not restage it. |
| Share another file from another app while the first preview is still open | The first preview stays unchanged, and the next share appears after dismissing or staging the first. |
| Share an unreadable or inaccessible URI | The preview explains that Nearline could not read the file and suggests sharing again or attaching it from Downloads. |
| Share up to ten images with Android's multi-select, or a plain-text link | Distinct images remain together; text appears in the preview and is staged without sending. |
| Cancel a preview | No outgoing draft appears and private imported files for that preview are removed. |

Separately place ZIP archives of about 1 MB, exactly 50,000,000 bytes, and
52,428,800 bytes (50 MiB) in Downloads. Verify they are listed both in the
Android document chooser launched by Nearline and in the Files app. The in-app
chooser requests all openable MIME types, with no ZIP exclusion or byte filter;
the provider controls which items it displays. Share the same archives from
Files as the external path. Verify all appear in preview and that a streamed
Nearby chat can stage and transfer the archive under the applicable receiving
policy. Inline direct transfers have a total 50,000,000-byte limit applied
after selection, so 50 MiB should yield a size explanation on that route,
not be treated as a chooser failure. Rooms and linked chats may have lower
limits. Record the file size in bytes, chosen route, provider, Android version,
and whether the failure occurs before or after selecting the file.

The portable CTest `nearline-android-share-cache-layout` checks the native
cache boundary for Java's per-file UUID subdirectory. That test does not
exercise Android intent delivery or a phone's document provider.

For an automated handoff check on an emulator or other disposable Android test
device, install the candidate Nearline APK, finish profile setup in English,
unlock the screen, and disconnect Nearby peers. With Android SDK platform and
build tools 35 and a JDK, run `bash tests/android_share_handoff.sh [adb-serial]`.
It installs a separate fixture app with a non-exported provider, grants each
`content://` URI in an Android Share intent, and asserts the resulting
Nearline preview through the accessibility UI. It checks cold startup,
retaining a second share while the first is open, and an actionable warm error.
It does not replace testing the actual Gallery/Downloads picker on a Xiaomi.
