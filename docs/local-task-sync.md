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
