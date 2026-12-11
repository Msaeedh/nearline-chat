# Nearline phone drive in Windows File Explorer

This branch is for protocol tests only. It does not expose a drive, install a
driver, or change any released app.

## What this branch implements

The experimental Android storage host accepts path-based metadata, directory
pages, and positioned reads on the existing authenticated linked-device storage
session. It does not follow links to protected app storage, write phone files,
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

## Target implementation

1. Build a user-mode Windows adapter on [WinFsp](https://winfsp.dev/rel/) that mounts a
   temporary drive letter with a label associated with the selected paired phone.
   Use the official signed runtime on stock Windows; verify version, signature,
   and licensing before packaging any dependency. Never modify OS trust policy.
2. Keep the adapter limited to a per-user process, an authenticated Nearline
   session, and a private local channel. Do not bind a new LAN listener or keep
   a disconnected listing. Disconnect, phone lock, or any permission change must
   unmount the drive and invalidate outstanding operations.
3. Add non-caching write operations for ordinary Explorer use. Copy into a
   phone-side temporary file and commit only on success; verify existing
   files/rename targets, interrupted writes, and cleanup. The all-or-nothing
   owner storage setting should not expose a separate read-only permission tier.
4. Stock Windows 11 acceptance test: install approved runtime once, pair a
   real Android phone, see the target in **This PC**, browse and copy both
   directions, create/rename/delete a test folder and file, seek in a large
   file, then revoke access and confirm the drive and any pending writes are
   gone. Also test duplicate names and Wi-Fi loss. A package that compiles or
   launches is not evidence that the drive works.
