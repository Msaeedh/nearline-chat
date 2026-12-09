# Android linked storage helper (not yet wired)

The Android target must approve the particular paired-device session and use Android's folder picker. One read/write access toggle, no read-only mode. This is **not full handset storage**: Android manages which folders a user may choose and denies access to app-private data, protected folders, and restricted system paths; a provider can decline write/rename/delete even when the tree result has both grants. No all-files permission, path bypass, persistent grant, or local browse cache. The target must remain unlocked. One tree is selected per authorization, for up to 10 minutes.

## Native contract

Class `com/saeed/nearlinechat/NearlineLinkedStorage`. Caller must use a locally monotonic positive session ID, bound to an explicitly paired near peer authenticated as the same Nearline account. Never derive the ID from untrusted input or reuse it after disconnect.

| API | JNI signature | Result |
| --- | --- | --- |
| `request(Activity, long)` | `(Landroid/app/Activity;J)Z` | On main thread after affirmative local approval, opens the OS picker. |
| `handleResult(Activity, int, int, Intent)` | `(Landroid/app/Activity;IILandroid/content/Intent;)Z` | Route result on main thread before other handlers; consumes request codes `0x7800–0x7fff`. |
| `state(long)` | `(J)I` | 0 absent/ended; 1 waiting for picker (≤60 s); 2 active with both picker grants. |
| `list(long, String, int)` | `(JLjava/lang/String;I)[B` | UTF-8 JSON with `entries` and `nextOffset` (-1 at end); root handle is literal `root`. Entry fields: `handle`, `name`, `mime`, `directory`, `size` (-1 if unknown), `modified` (Unix ms or -1). Null on failure. |
| `create(long, String, String, boolean)` | `(JLjava/lang/String;Ljava/lang/String;Z)Ljava/lang/String;` | Create file/folder in parent handle; returns new handle, or null. Refresh to see the provider-assigned name. |
| `rename(long, String, String)` | `(JLjava/lang/String;Ljava/lang/String;)Ljava/lang/String;` | Returns replacement handle or null. |
| `delete(long, String)` | `(JLjava/lang/String;)Z` | Delete through provider; cannot delete root. Both rename/delete invalidate other issued handles, so refresh afterward. |
| `openTransfer(long, String, boolean)` | `(JLjava/lang/String;Z)Z` | Open one file stream. Write truncates an existing file; require separate confirmation for replace/delete and do not assume undo or atomic writes. |
| `readChunk(long)` | `(J)[B` | Up to 64 KiB, empty EOF, null on error. |
| `writeChunk(long, byte[])` | `(J[B)Z` | Write one nonempty chunk up to 64 KiB. |
| `endTransfer(long)` | `(J)Z` | Close the stream, check status before reporting success. |
| `revoke(long)` | `(J)V` | Invalidate session and clear handle table before canceling provider I/O and closing the transfer. |

Use serialized background I/O, not Activity, JNI UI, or socket event-loop threads. There is one live session and one transfer; request batches cap at 200 provider entries and issue at most 2,048 handles. The registry stores only session-local URI handles, not returned listing contents or file bytes. Never reuse stale handles, display cached listings after revocation, log a storage URI, or back up this data. Downloads explicitly requested by the recipient are separate and must not be deleted on revoke. Abort immediately at disconnect, unpair, network change, sign-out, session timeout, or local stop. Poll `state` during an active authenticated session, and revoke from lifecycle/session teardown. Revocation invalidates access synchronously; provider cancellation/stream close run separately so a stuck provider does not block the UI. A new approval must wait for cleanup to finish. Use a generation check at every transport response and operation completion; provider operations in flight may finish or leave partial files after revocation and cannot be rolled back reliably.

Still required: Activity result dispatch, JNI/C++ glue, verified same-account LAN transport and request/response validation, UI for folder grant and remote browser, and device acceptance for different providers/OEMs. No build, tests, or publication undertaken.

Reference: [Android Storage Access Framework](https://developer.android.com/training/data-storage/shared/documents-files#grant-access-directory).
