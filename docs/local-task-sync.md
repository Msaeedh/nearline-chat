# Private To-do: LAN task transport

Private tasks are stored locally without pairing. Once two devices are paired,
each may exchange task changes **only** on a direct same-subnet private IPv4
Wi-Fi or Ethernet session. The account service is not used. Pairing grants task
sync, not general remote access, which still needs feature-specific approval.
Unpairing immediately stops authorizing task frames. Turning Nearby off closes
the listener and any active connection.

Task sync advertises its own ephemeral port in Nearby discovery. Discovery
is only a route hint: an established TLS peer must present the exact pinned
certificate in the local pairing roster. No task bytes are exposed to
unpaired, impersonating, or Internet peers. Each connection is limited to one
device, 25 seconds, 64 KiB JSON frames and 1024 pages per direction, with three
rows per page. The lower certificate hash initiates, while both replicas'
records sync. Up-to-date peers exchange digests only. An interrupted or
concurrently modified snapshot is reconciled on the next poll; duplicate
imports are idempotent and conflicts stay visible in Private To-do.

Implementation wiring: construct LocalTaskSync with TaskStore and LocalPairing,
advertise port() after portChanged(), pass current trusted-interface discovery
routes with `setRoutes` (address, port, raw 32-byte fingerprint), and call
`setEnabled` whenever the Nearby discovery lifecycle changes.


## Reminder compatibility

An optional fifth conflict-tracked field carries the reminder as milliseconds since the Unix epoch (zero explicitly clears it). The feature is negotiated in the authenticated session after direct discovery. Sessions with older peers still use the original four fields and digest, sync non-reminder task edits, and do not send reminder data. An older local binary cannot open a newer timed task row and leaves the task store unchanged; upgrade again to read it. Notification delivery bookkeeping is device-local and is excluded from all sync payloads and digests.

Current clients can also negotiate notification-status exchange inside the
authenticated task handshake. The discovery bit announces protocol support
only, never notification settings or task data. Private To-do reports Ready
only after a recent matching reminder-capable digest and positive remote
notification configuration. Older clients without status exchange show
Unknown when reachable. Offline paired devices wait for the next local sync;
merging the same records again does not duplicate tasks or alerts.

The authenticated Nearby probe advertises the same direct endpoint without the
512-byte UDP cap. This lets paired sync discover the task port when optional
UDP fields no longer fit, for example with profile photos and longer names.
