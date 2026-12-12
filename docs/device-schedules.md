# Device Schedules

In this test build, choose **Device Schedules** from the main menu. You can schedule opening **Nearby**, **Rooms**, or **Private To-do**, and can explicitly confirm a lock on supported Windows or Android devices. Add a local time in 24-hour format, and edit or cancel an upcoming schedule from its row.

The first screen is **local to the device where you create it**. Use **Linked
devices** there to schedule one action for multiple devices. Device actions
do not register platform background alarms, open arbitrary URLs, or execute
when Nearline's event loop is not running. Timed Private To-do reminders are
separate and sync to paired devices.

- A request to lock uses existing operating-system permissions. “Lock requested” means the OS accepted the request; it is not confirmation from the lock screen.
- A missed lock is never replayed on startup. If Nearline was running but could not act within ten seconds of the scheduled time, the lock is also marked missed. A recorded in-flight action that survives a crash is marked unconfirmed and is not retried.
- On Android, a scheduled page is deferred if the app is in the background. The notification directs the user to the app, where **Open now** can be used; it does not open a background activity or bypass Android background-launch restrictions.
- Upcoming records and results are saved atomically before an action is attempted. Edit/cancel only affects this local schedule store.

## Schedule across your devices

1. Pair the devices in Nearline and keep Nearby active on the same local network.
2. On each receiving device, open **Device Schedules → Linked devices →
   Permissions** and allow the device that will send schedules. This is off
   by default. This grant allows both Nearline page actions and locks; locks
   still require the local operating system to permit Nearline to lock.
3. On the sender, tap **Add** in **Linked Schedules**, choose an action and
   local time, and select each target, including **This device** if desired.
4. **Sent** tracks each device separately. “Saved on device” confirms the
   request was stored, not that it ran. **On this device** shows local
   results and offers **Open now** for a page deferred by Android.

An offline device that already accepted a schedule may still follow its
previous version until it acknowledges the new time or cancellation. A
missed lock does not run later. Turning off access marks that sender's
pending actions blocked on the receiving device. When a device is unpaired
on the sender alone, an earlier action on the other device is **not**
guaranteed canceled.

Automated tests cover local scheduling through the screen and two paired
processes sending receipts. Real Windows and Android devices still need
end-to-end testing, including Android deferred pages, lock permissions, and
an offline edit and cancellation.
