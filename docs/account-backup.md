# Back up and restore your Nearline data

On an existing installation, open **Settings → Profile → Backup and restore → Save backup**. Choose a new file, set a password, and keep the password somewhere separate and safe. Nearline cannot recover it. The portable `.nearlinebackup` file is encrypted and authenticated; the backup is written only on your request, not uploaded.

On a **fresh** installation, use **Restore from backup** on the profile setup screen. Choose the file, unlock it, review the profile and item counts, then confirm. Quit and reopen Nearline to apply the restore. A configured installation rejects the restore rather than replacing or quietly merging its data. You can cancel a pending restore before reopening. Prefer testing with a spare profile or device; do not uninstall a phone copy that contains the only copy of your history.

## What is included

- Display name, profile photo, supported appearance and chat preferences, local drafts and flags, and chat wallpaper overrides.
- Stored Nearby and Room history and available app-managed chat attachments. This cannot recover files previously cleaned up, removed, or unavailable; a separately exported file is not tracked by the archive.
- Saved Room names and service addresses. You need a valid invitation to rejoin. Room history is stored under the original Room scope and can reopen when rejoining the same endpoint, Room and access scope. Changing the host or key can leave the archived history separate.
- Available linked-account journal data. Reauthenticate to the same account on the same HTTPS service before Nearline can adopt the archive. It does not replace an already existing journal.

The backup excludes **Shared Area listings and files**, credentials, active sessions, private keys, Room access and ownership secrets, and live transfers. It never replays old queued sends. Old membership or ownership rights are not recovered by importing a file. The archive is limited to 1.5 GiB and requires free private storage for a verified restore preview.

## Moving from an older debug Preview on Android

Android only installs an update over the same package if the signing identity is compatible. Older Nearline previews used temporary debug keys, so a newer APK may report an incompatible package even when the version number and package name are correct. A stored Nearline device ID cannot change Android’s installer decision.

If Android rejects the update, keep the current app installed until you have saved a password-protected backup **outside** Nearline’s private storage and confirmed you can locate the file. On a clean install, restore the backup before entering a new profile name. Re-pair with your PC after restoring: the archive deliberately excludes pairing private keys and per-device access grants. If there is no verified backup, do not uninstall the copy that holds your data. An in-place compatible update normally keeps these files and does not require this migration.
