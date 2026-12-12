# Device Schedules

In this test build, choose **Device Schedules** from the main menu. You can schedule opening **Nearby**, **Rooms**, or **Private To-do**, and can explicitly confirm a lock on supported Windows or Android devices. Add a local time in 24-hour format, and edit or cancel an upcoming schedule from its row.

This prototype is **local to the device where you create it**. It does not publish schedules to linked devices, register platform background alarms, open arbitrary URLs, or execute when Nearline's event loop is not running. It is separate from timed Private To-do reminders, which already sync to paired devices.

- A request to lock uses existing operating-system permissions. “Lock requested” means the OS accepted the request; it is not confirmation from the lock screen.
- A missed lock is never replayed on startup. If Nearline was running but could not act within ten seconds of the scheduled time, the lock is also marked missed. A recorded in-flight action that survives a crash is marked unconfirmed and is not retried.
- On Android, a scheduled page is deferred if the app is in the background. The notification directs the user to the app, where **Open now** can be used; it does not open a background activity or bypass Android background-launch restrictions.
- Upcoming records and results are saved atomically before an action is attempted. Edit/cancel only affects this local schedule store.

## Before linked scheduling

Model each device's authoritative acknowledgment of the latest revision. When a phone is offline after accepting an older version, tell the user that edits and cancellation are pending on that device; the older version still may run. Update only the same action record on reconnection, never execute a missed lock later, and keep platform-specific failure and permission states visible. Use the paired-device acceptance checklist in issue #16 before enabling public release.

### Linked-device work in progress

The receiving-side journal has independent tests and a two-process Nearby transport fixture. It records
the latest revision from an already authenticated peer, rejects stale edits,
accepts an out-of-order cancellation, rechecks permission before execution,
and marks any lock missed while Nearline was stopped. An acknowledgment is
only a receipt for persisted data and must match the selected device, ID and
revision. It does not mean that the device carried out the action.

This journal is not enabled in the app yet. The fixture submits the same plan
while another tool is awaiting approval: first it is denied, then explicitly
authorized and persisted. Before enabling it in the app, connect the journal
to production per-device grants (off by default), persist the sender's pending revisions, and show each
device's acknowledgment and last reported result. If the device is offline,
do not claim a cancellation has arrived. Device grant revocation and unpairing
must discard pending actions from that source.
