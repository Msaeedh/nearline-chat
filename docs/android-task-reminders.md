# Android Private To-do reminder validation

Android can post a generic Private To-do reminder after the app UI closes, once the device has received the To-do and its reminder time. The notification does not contain the task title. Nearline alerts, Nearline’s Android system-alert setting, and Android notifications must be enabled for an alert outside the app. Switching off system alerts keeps the in-app reminder when Nearline is running.

When Nearline is running, its timer asks the same Android delivery path to check due reminders. When it is not running, Android's inexact alarm can deliver later than the selected time, particularly in Doze or under manufacturer battery restrictions. A force-stop differs from closing the UI: Android can suppress delivery until you reopen the app. No exact-alarm permission is requested. Windows still needs the Nearline process for this candidate.

The disposable Android CI emulator also checks that the receiver can post a synthetic due reminder after reboot without launching the Nearline window. This does not replace checking the real paired edit and lock-screen flows below.

## Paired check

1. On Windows, set a harmless task's reminder two minutes ahead. Open Private To-do on the paired Android phone and verify it received the same time. Allow Nearline notifications.
2. On the phone, go Home, swipe Nearline out of Recents, disable Wi-Fi or disconnect Windows, and lock the phone. Do **not** force-stop the app. Verify that one generic notification arrives. Record the time and device battery state; allow for Android's inexact alarm.
3. Reopen Nearline with Wi-Fi off, then reconnect. Verify that the reminder is not delivered again.
4. Repeat with a second task and then mark it done or change its deadline on Windows. Verify the change reaches the phone before leaving the app. The previous time must not trigger. A revision not yet synced to the phone cannot cancel or update its local alarm.
5. For reboot validation, set a future reminder, reboot Android and unlock it once. Keep Nearline closed. Verify the upcoming reminder remains scheduled. Check again with Nearline alerts disabled: no reminder should appear.
