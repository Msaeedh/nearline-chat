# Nearline drives in File Explorer: design exploration

**Status: not implemented.** The current fix makes eligible drives open in Nearline’s own Storage screen. It does not add a drive or network share to **This PC**.

## Recommended first iteration

If an Explorer view is enough, start with an explicitly installed **This PC → Nearline Devices** virtual folder. Microsoft’s [Shell namespace extension design](https://learn.microsoft.com/en-us/windows/win32/shell/nse-works) supports virtual file and folder representations; Microsoft documents [placing a namespace junction under My Computer](https://learn.microsoft.com/en-us/windows/win32/shell/nse-junction) and provides an [Explorer data-provider sample](https://learn.microsoft.com/en-us/samples/microsoft/windows-classic-samples/explorerdataprovider/). These sources describe Explorer integration, not compatibility with programs that require an ordinary drive letter.

Keep the extension thin: show only paired-device identities until the owner approves an active storage session in Nearline, then forward operations via a current-user-only connection to the running app. Start with browse and explicit copy-out. Do not expose the existing protocol over a new listening socket, store remote lists on disk, silently reconnect when the owner locks, or let Explorer indexing or previews fetch file contents without a user action. A user must be able to remove the item and all registrations through the normal uninstaller.

## If an actual drive letter is essential

A real drive requires full filesystem semantics, not just Explorer rows. An optional [WinFsp-backed network filesystem](https://winfsp.dev/doc/WinFsp-Service-Architecture/) is one design to evaluate. WinFsp offers a [signed-driver installer](https://winfsp.dev/rel/) but the exact release, license, installer provenance, registration, and compatibility would still need separate testing and an explicit install decision. No driver should be bundled, installed, or required for Nearby storage as part of this fix.

Avoid treating a generic protocol as an automatic solution. Windows offers a [WebDAV redirector](https://learn.microsoft.com/en-us/iis/publish/using-webdav/using-the-webdav-redirector), but that requires a supported endpoint and separate client authentication behavior. The [Cloud Files API](https://learn.microsoft.com/en-us/windows/win32/cfApi/build-a-cloud-file-sync-engine) is built around a registered sync root and file hydration. It is not the first choice while Nearline is required to leave no persistent remote listings.

## Before releasing an Explorer integration

1. On stock Windows 11 under a normal user account, install and remove the Explorer entry without changing startup, drive assignments, or Windows security settings.
2. Open it for an offline, unpaired, or no-longer-approved device and confirm that no names, thumbnails, or cached listings appear.
3. With owner consent, open a nested folder and copy one selected test file to a local destination. Verify that search, thumbnails, preview and indexing do not fetch remote bytes by themselves.
4. Revoke during browsing and during copy; open handles must fail cleanly and the remote list must be removed immediately. Previously saved local copies should remain.
5. Test Explorer restart, re-pairing, and accidental repeated entries. If a later drive-letter design adds writes, first test no-overwrite, partial transfers, cancellation and OS access denial with disposable files.
