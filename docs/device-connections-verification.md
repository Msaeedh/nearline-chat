# Verify Device Connections on Windows and Android

Use the same Nearline preview on both devices, pair them on a trusted local network, and use disposable files. Verify the release on actual devices as well as running CI. A package that launches does not prove that the devices can talk to each other or that Android granted permissions.

| Check | What to verify |
| --- | --- |
| Start and retry | Open Device Connections from My Devices. Request a tool in each direction and verify the other device shows the correct prompt. Cancel, decline, turn off Nearby, then retry after reconnecting. A failed start must show a useful code rather than a generic session-ended message. |
| Layout | On a phone and a resized PC window, scroll to the last tool. Check Back and keyboard navigation. The clipboard setting should only appear on PC. Confirm incoming prompts are still visible when starting from another part of the app. |
| Storage grant | Request storage and decline once. Then grant it and browse multiple locations without choosing a new folder for each location. Scope is limited to local locations the operating system lets Nearline read and write. Create a test folder, upload a disposable file, download it, compare bytes, rename if provided, then delete the test file. |
| End storage access | Leave an open listing, then stop access on the owner or disconnect. The remote listing should clear; an explicit local download should remain. Revoke the Android all-files permission externally and verify access stops. |
| Other tools | Test Windows touchpad, Android view and control with Android prompts, audio without screen sharing, and lock status. Verify Stop with the session active. Check extended display only when Windows already has a distinct extended display. |
| Record a failure | Report both OS and app versions, the device that initiated the action, the feature, whether the other device saw a prompt, and the error code. Do not share PINs or private filenames. |

See the [app diagnostic codes](error-codes.md). Verify both package checksums against the corresponding GitHub release before running an unofficial preview.
