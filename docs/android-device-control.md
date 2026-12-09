# Verify approved Android control

Use Android 14 or newer on the device being controlled, an upgraded Nearline
client on both ends, and a trusted private LAN. Android 13 and older can still
use the separate view-only session; the expanded input mode requires the
platform's per-window secure-surface check.

1. Pair the devices in My Devices. On the target, open **Device Connections →
   Open Android accessibility settings**, read the service description, and
   enable Nearline only if you intend to use these controls.
2. On the controller, request control. On the target approve the screen-share
   prompt for the entire display, then select **Review phone control request**
   and independently allow input. Deny either prompt on a separate attempt and
   confirm that no input is possible. Selecting one app for screen sharing
   must not enable control.
3. On the controller, tap and drag inside normal apps and try **Back**,
   **Home**, and **Recents**. Open a second ordinary app and verify no new
   application selection is needed. Enter text into a supported field at the
   middle of its existing text. Verify the surrounding text is unchanged and
   that no input is sent through the clipboard. Android may decline commands
   where there is not a suitable active app window, an editable node, or a
   sufficiently recent window probe.
4. Open an Android-protected window or password field. No input should be
   injected into it and no protected pixels should be visible. Verify an OS
   permission prompt cannot be approved remotely. Turn off the display, change
   display orientation, or revoke projection/accessibility and check that
   capture/control ends. Repeat with the notification's **Stop sharing** action,
   LAN disconnect, revocation of the trusted pair, and work beyond the
   five-minute grant. Confirm no request is replayed after reconnect.
5. On Windows and Android controllers, verify light/dark layouts and a swipe
   including across changing frame updates. Verify this feature does not alter
   Windows keyboard input, Android audio sharing, or the independent nearline
   Android Remote Lock capability.

The focused desktop fixture is `nearline-qml-android-control`. It drives the
actual Device Connections controls with a fake bridge and checks tap, swipe,
navigation, and inactive-state suppression. Compiling against Android API 35
checks the target Java bindings; neither check establishes device/OS behavior.
