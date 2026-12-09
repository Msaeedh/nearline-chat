# Private To-do

This feature is scoped to the currently signed-in Nearline account. Open **Private To-do** in the navigation menu. The Today view includes overdue work; Tomorrow, This Week, This Month, Later, and Undated are separate views. Due dates are calendar dates, not reminders or time-of-day alarms.

Edits are saved locally first. Linked clients synchronize through an updated trusted Nearline account service. Devices running an older app do not show the list. An old account service does not erase the local list; Nearline tells you it needs an update and retries. The account service stores and serves tasks only to linked devices in that same account. It is not end-to-end encrypted; use a service you control or trust.

Different field edits merge automatically. If two devices change the same field differently, or a deletion collides with an edit, the list preserves both versions until the user chooses. Retrying an identical completed update does not produce a duplicate or a new revision. Deleted tasks retain a small tombstone to prevent old devices restoring them accidentally. Tasks, including tombstones, are capped at 1,024 per account in this implementation. Threads, Rooms, Shared Area, and the existing chat backup are separate.

Tests: `nearline-task-merge`, `nearline-private-tasks-over-https`, `nearline-account-service`, and the QML window smoke. The HTTPS fixture exercises separate linked devices, offline disjoint edits, local reload, same-field conflict, deletion versus an offline edit, explicit restore after a conflict, and no access from an unrelated account. Test physical Android/Windows views, revoked-device behavior, and whether a deployment of the updated service is available before treating this as fully validated for end users.
