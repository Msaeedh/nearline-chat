# Nearline phone drive in Windows File Explorer

This branch is for tests only. The optional Windows lab can mount a
test drive with an independently installed WinFsp runtime. No public release,
automatic driver installation, general write access, or on-device validation is implied.

## What this branch implements

The experimental Android storage host accepts path-based metadata, directory
pages, and positioned reads on the existing authenticated linked-device storage
session. It does not follow links to protected app storage,
publish a network share, or cache any on-disk phone files. Old clients retain
their ordinary navigation/download protocol. The new JNI entry point is compiled
into the Android package, but command dispatch is off unless the dedicated test
build opts in.

| Storage request | Parameters | Reply on success |
| --- | --- | --- |
| `explorer-stat` | `path` | Name, size, and directory flag |
| `explorer-list` | `path`, integer `offset` | Up to 48 direct children, next offset or -1 |
| `explorer-read` | `path`, integer byte `offset`, integer `count` | Base64 bytes (20 KiB per request; empty at EOF) |

Paths are slash-delimited relative paths rooted at the virtual volume list; the
root is an empty string. Resolve fresh on the phone and reject traversal,
disconnected storage, absent scope, and unsupported operations. A directory can
change between pages. The adapter will need to report that sensibly rather than
promise a persistent snapshot. Windows DOS-reserved or case-colliding names
must be skipped or mapped without aliasing the wrong file.

## Testing the Explorer lab

1. Use both Windows and Android packages from the test-only GitHub Actions run.
   Use [the official WinFsp runtime](https://winfsp.dev/rel/) on a test PC; it is
   not bundled. Do not change any Windows security policy.
2. Pair the two test devices and grant the Windows PC storage access on Android.
   On Windows, open **Device Connections**, select the phone, and choose
   **Phone drive in File Explorer**. Keep the Device Connections workspace
   open until done. The selected temporary drive letter is shown after mounting.
3. Browse a folder in **This PC**, copy a file to a normal Windows folder, and
   close the workspace to disconnect. Then test Wi-Fi loss and lock/revocation.
   On an updated Android test build, also copy a new file to a phone folder and
   verify it. Existing files are not writable; do not expect rename/delete or batch uploads.
4. The automated Windows lab uses synthetic data to exercise the actual drive
   and confirms it vanishes after the parent process closes the pipe. It does
   not verify a real paired Android phone.

## Target implementation

1. Build a user-mode Windows adapter on [WinFsp](https://winfsp.dev/rel/) that mounts a
   temporary drive letter with a label associated with the selected paired phone.
   Use the official signed runtime on stock Windows; verify version, signature,
   and licensing before packaging any dependency. Never modify OS trust policy.
2. Keep the adapter limited to a per-user process, an authenticated Nearline
   session, and a private local channel. Do not bind a new LAN listener or keep
   a disconnected listing. Disconnect, phone lock, or any permission change must
   unmount the drive and invalidate outstanding operations.
3. Extend the new-file-only lab to full write operations. Use a phone-side
   temporary file when replacing files, and commit only on success; verify existing
   files/rename targets, interrupted writes, and cleanup. The all-or-nothing
   owner storage setting should not expose a separate read-only permission tier.
4. Stock Windows 11 acceptance test: install approved runtime once, pair a
   real Android phone, see the target in **This PC**, browse and copy both
   directions, create/rename/delete a test folder and file, seek in a large
   file, then revoke access and confirm the drive and any pending writes are
   gone. Also test duplicate names and Wi-Fi loss. A package that compiles or
   launches is not evidence that the drive works.
