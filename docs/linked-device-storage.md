# Browse a linked device’s storage

Pair both devices in Nearline and keep them on the same local network. In **Device Connections**, select the device and request **Browse device storage**. On the device sharing its files, confirm **Allow read/write storage access**. This gives that linked device both read and write access to the eligible local volumes for that session; you no longer approve one folder at a time.

- **Android 11 and newer:** If prompted, switch on Nearline’s all-files access in Android Settings and return to Nearline. This Android permission is for local shared storage, including accessible mounted cards, not the phone’s entire OS. App-private data, other apps’ restricted `Android/data` and `Android/obb` paths, and protected paths are excluded. You can turn the OS permission off in Settings; Nearline still asks before each new remote session.
- **Windows:** Run Nearline normally, not as administrator. The browser lists eligible physical local drive letters only, not mapped shares, UNC paths, aliases or junctions. System and protected entries are excluded. Your Windows account permissions still apply, so a drive or folder can be visible even when Windows does not permit writing to it.
- Select a volume, then browse, upload a new file, make a folder, download, or delete an item you can access. Delete removes an item from the owner’s device and asks the browser for confirmation; nonempty directories are not removed. Uploads do not overwrite existing files. Downloads you explicitly save are retained on the receiving device. Transfers stream in bounded chunks without a fixed Nearline file-size cap; operating-system, filesystem and free-space limits still apply. The browser shows up to 120 entries per folder.
- **Compare folders** still compares one real directory at a time by name, type, and size. Equal sizes do not prove equal contents.
- **Stop device session** revokes the Nearline session. Losing the connection, losing permission, locking the sharing device, or reaching the inactivity limit also ends access. Active file transfers renew the storage-session timer. The browser clears its live listing and comparison; it does not save a copy of the other device’s storage index.

### If Windows shows a drive but won’t open it

Try opening the same drive on the sharing PC in File Explorer while signed in as the same user. Do not run Nearline as administrator. If the drive was disconnected or changed, reconnect it and refresh the volume list.

- **NL-1341:** The drive is no longer available. Reconnect or unlock the drive on the PC, then refresh.
- **NL-1342:** Windows denied access. Check what File Explorer permits for the signed-in user.
- **NL-1343:** Nearline could not verify the selected local mount. Use an eligible local drive, not a mapped share or redirection.
- **NL-1344:** Windows could not list that folder. Try opening the same location on the PC; if it works there, include the code and the drive’s filesystem when reporting the issue.

[Explorer / This PC integration design (not shipped)](windows-explorer-storage-design.md)

## Physical-device acceptance checks

1. On Android 11+, deny all-files permission on the first attempt and confirm no lists open. Try again, grant it, and verify internal storage and any mounted removable volume appear without a folder picker. Confirm other apps’ private and restricted directories are absent or inaccessible.
2. On unelevated Windows, verify a local drive opens and a mapped drive or junction cannot be opened through Nearline. Confirm normal read/write access in a disposable local folder but no access beyond the OS token.
3. From each platform, create a folder, upload a new file, download it and verify its contents, and delete an empty directory. Attempt to upload over an existing file and confirm the original stays intact. Compare a folder without writing.
4. Lock the owner device or stop the session during an upload. Confirm the browser clears on the other device and a new access attempt requires local approval. Confirm that completed explicit downloads remain available. On Android, a partial new upload may remain if permission was removed or the volume ejected before the app could clean it up.


### Transfer feedback (development build)

The Device Storage browser shows the file name, direction and byte counts while a copy runs. Upload progress counts only acknowledged bytes; Nearline waits for the destination to finish saving before reporting completion. **Cancel** ends the linked storage session, not just the current copy. **Retry** is offered if the linked device rejected the initial request and the same folder is still open; retry starts again, it does not resume a partial copy. After a disconnect, reconnect and check the destination before trying again. Existing files are never replaced by a retry.


On desktop, drag and drop up to 32 regular files onto the current linked folder. Nearline checks the entire selection first, then copies files in order to that same folder, never moving or replacing files. The progress card identifies the current file's position in the batch. If a copy fails, pending files are not started; completed files stay where they were copied.


Use **Rename** from an item's More menu in a linked folder. Rename stays within that folder, never replaces an existing item, and does not apply to a drive or protected location. Windows uses a same-directory handle-based operation. Android uses the no-replace capability provided by the platform and refuses when the filesystem does not support it. Update both devices to use rename; previous versions do not advertise the action. Physical-filesystem support must still be verified.


### Windows drag-out prototype

In the in-app browser, choose **Prepare Explorer drag…** from a file's More menu. Nearline reads that one file into a temporary copy only after this explicit request. When ready, drag the preparation handle into a Windows Explorer folder or onto the desktop. Nearline offers a native copy drop only using [Qt drag-and-drop](https://doc.qt.io/qt-6/qdrag.html); it never moves or deletes the remote original. Explorer owns destination selection and conflict prompts.

Discarding an unused preparation, changing the listed folder, closing the storage session, or canceling the drag clears the pending copy. An unused preparation expires after two minutes. After Windows accepts a drop, Nearline keeps the source briefly (up to five minutes while the app runs) to let Explorer read it; the final move/copy result belongs to Explorer. Check the destination. This is a two-step prototype, not a one-gesture virtual file. It is not a substitute for testing large files, cancel, and actual Explorer drop on Windows 11. If the Nearline process is unexpectedly killed, its temporary directory may remain in the current user's temp folder.

### Android: opt in to keeping an open session when the display turns off

For an already paired device, open **Device Tools → Edit access to this device** on
the Android host. Grant **Read and change local files**, then explicitly opt in to
**Keep this device’s file access when the phone screen is off** and save. Enable
**Background delivery** and allow its Nearline notification. Start a storage session
while the phone is awake and unlocked. The option is off by default and applies
only to the selected paired peer.

The active session can continue with the display off, including when Android shows
keyguard on wake. It can only read and change shared files Android makes available
to Nearline under the existing all-files permission, and only after the current
Android user has unlocked since boot. It cannot reach protected OS or other apps'
private files, unlock the phone, or start a fresh session when the phone is dark
or locked. Waking to the lock screen ends access. Revoking the grant, unpairing,
stopping the session, losing the required background notification while dark,
force-stop, or lost network can also end access. Nearline does not override
Android's encryption, Doze, or file access policy. Windows already permits a dark
display as long as it stays awake and the Windows session stays unlocked.

To verify on a phone and PC, start with a disposable file and leave the phone's
existing lock policy unchanged. With the opt-in off, screen-off should end access.
With it on, verify a folder listing and transfer while the screen is dark, including
with immediate ordinary keyguard enabled. Wake to the lock screen and verify the
session ends and a fresh request is refused until the phone is unlocked. Repeat
with the background notification stopped and with the paired grant revoked.


### Android screen-off connection check

With Background delivery enabled and notifications allowed, open Nearline and
wait for its ongoing background-delivery notification **before** switching off
the display. Test that the PC can still see the paired phone and send a Nearby
message while the screen is dark. Repeat after going Home before switching off
the display. Check each path again after opening and closing Android
notification settings. Then turn Background delivery off and verify the
ongoing notice goes away and does not restart when Nearline regains focus.

This check is for connection and message delivery. The optional paired storage
session still follows the separate screen-off grant described above, and
Android or the device manufacturer can still restrict background networking.
