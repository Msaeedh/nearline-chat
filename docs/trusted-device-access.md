# Set access for a linked device

On **each** device, confirm **Set access to this device** in Device Connections for the other linked device. The checked items suggest permissions, but they do not enable anything until you select **Save permissions** on the device receiving the requests. Old links must similarly save a set once. To turn off access, return here, uncheck the tools and save, or unpair the device. Revoking a permission ends an affected active session.

Each tool opens directly from the selected device. A permission saved on the requesting device cannot authorize actions on the receiving device. Pairing itself authorizes identity, never a tool. Access rules apply only to the local authenticated pairing, not matching names or ordinary Nearby contacts. No repeated Nearline approval is needed after setup. Denied or unconfigured requests are reported to the requesting device without opening Nearline on the other device.

- On Windows, Nearline can serve approved tools while its window is not focused, but it must still be running on the local network in an unlocked user session. Set a specific extended display in access settings if there are multiple eligible displays. Only existing, distinct extended displays qualify.
- Android system permissions still apply. Android's system screen-capture approval remains per capture. The app must be in the foreground when a capture or first-time storage permission needs system UI. Already-authorized shared storage can open while Nearline is not focused when the phone is awake, unlocked, and still reachable. Device-admin permission is required for Android remote lock.
- Storage is limited to eligible OS-permitted files, not private app data. Ending a session clears the view of remote files; explicitly downloaded local copies remain.

| Code | Meaning |
| --- | --- |
| NL-1341 | The receiving device has not saved permissions for this paired device. |
| NL-1342 | The receiving device's saved permissions do not allow this tool. |
| NL-1343 | The operating system did not grant required access on the receiving device. |
| NL-1344 | The requested extended display is not uniquely available or is not selected in the PC's access settings. |
