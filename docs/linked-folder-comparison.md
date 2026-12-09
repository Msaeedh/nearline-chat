# Compare a folder with a linked device

1. On a paired Windows or Android device, use **My Devices** to ask the other device for its linked folder. The other person must approve the folder for this session.
2. In the linked-folder browser, open the exact remote subfolder you want to compare. Choose **Compare folders** and select a local folder (read-only metadata via the Android system picker where applicable).
3. Review the rows: names only on one side, files with different sizes, name collisions between a file and a folder, and same-size files. Same size does not establish identical content. Subfolders are not scanned recursively. Missing size information is marked unknown, and an incomplete listing replaces affected “Only…” labels with “Not shown…”.
4. Back to files clears the view. Navigation, refresh and ending the linked-device session also discard the comparison. The app does not open file contents, persist the comparison, send the local folder listing to the peer, or copy, overwrite or delete anything through this view.

The comparison uses exact displayed names, entry type and size from a single snapshot. Each directory is capped at 120 scanned entries; platform/provider visibility rules can also limit what is listed. Refresh the linked folder and compare again after external changes. Keep normal uploads/downloads separate and explicit.
