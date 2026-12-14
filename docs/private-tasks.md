# Private To-do

Open **Private To-do** in the navigation menu. No online account is needed. The Today view includes overdue work; Tomorrow, This Week, This Month, Later, and Undated are separate views. A due date remains date-only. An optional **Reminder** accepts a local date and 24-hour time, for example `2026-12-20 09:30`. Paired devices that support timed reminders sync the absolute instant and show it in their own local time.

Each device checks its own synced tasks; the other device does not need to be online at the scheduled time. An incomplete, conflict-free reminder is shown once per device under normal conditions. Nearline catches up within one day. Changing, completing or deleting a reminder is synchronized on the next authenticated Nearby connection. An offline device cannot know about an edit it hasn't received. Notification text never includes task details.

- **Android:** enable system alerts and allow notifications. The system can check after a normal reboot once you unlock, but Android controls delivery timing; force-stopping Nearline suppresses its alarms. See [Android task reminders](android-task-reminders.md).
- **Windows:** choose **Enable Windows reminders** in Private To-do to let Windows check once a minute while you're signed into this PC, even after Nearline closes. This creates a current-user scheduled task and Nearline Start menu shortcut, not a service, and does not request administrator privileges or wake a sleeping PC. It uses the same local receipt as the open app and does not start the chat window. **Turn off** disables this option. If you move the portable EXE, re-enable from its new folder. Windows notification settings and Do Not Disturb still apply. The selected Nearby device does not have to remain connected once the reminder has synced.
- **Other desktop platforms:** keep Nearline running for delivery.

### Windows verification before release

On stock Windows 11 under a normal user account, install or extract the matching test version to a stable local folder. With notifications enabled, link the phone and confirm a private test reminder has synced. Enable Windows reminders on the PC, quit Nearline completely, and wait through its scheduled time and at least one check interval. Expect one generic Windows notification without opening the chat window. Reopen Nearline and verify it is not shown again. Repeat after changing, completing and deleting a synced test reminder; only the current incomplete one should alert. Disable Windows reminders, confirm the Nearline scheduled task is gone, and confirm the normal open-app reminder still works. Test notification settings that deny Windows toasts and returning from sleep separately. The automated receipt test does not prove that the Windows shell displayed a notification.

## Paired Windows–Android acceptance check

Use the same candidate on both devices, one trusted local network, and
disposable task titles. When asserting that an **existing synced reminder**
works without a network connection, first confirm the task and its reminder
time appear on both devices.

1. With Android unreachable (turn its Wi-Fi off), add one timed task and
   another with **Remind me** off on Windows. Do not repair or erase the link.
   Rejoin Wi-Fi, then check both tasks arrive once, with the original reminder
   options. Repeat with Windows unreachable and create the tasks on Android.
2. Keep the candidate open or enable Windows background reminders if testing
   with the app closed. On Android enable app notifications and the
   **Private To-do reminders** channel. Pick a fresh deadline comfortably in
   the future and confirm both devices show the timed task before it is due.
3. Switch off Android's display. While the screen stays off, check separately
   whether a new task can sync and whether a **previously synced** reminder
   alerts. A remembered pairing or a task visible only after unlock does not
   prove screen-off synchronization.
4. Repeat with the PC's display off while it remains awake. Test **actual PC
   sleep** separately: OS reminders may wait for resume, and new tasks cannot
   sync with a sleeping host. Android Doze and vendor battery policies can
   defer network access and inexact alarms; force-stop is not screen-off.
5. Check the timed task alerts once on each eligible device and the
   reminder-disabled task never does. After reconnect or app restart, confirm
   no duplicate task or duplicate alert. Record candidate and OS versions,
   actual notification/sync times, and settings; do not capture real task text.

The Linux paired-loopback fixture covers closed-process replay and
deduplication, not the physical network or OS sleep. The Android emulator
reboot smoke check covers an already-saved synthetic local alarm, not a task
arriving from Windows with the phone screen off.
