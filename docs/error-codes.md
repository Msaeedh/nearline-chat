# Nearline diagnostic codes

Nearline appends short support codes, such as **[NL-1211]**, to selected errors. The wording can be translated; the code stays the same on Windows and Android. A code identifies the failure path, not necessarily every underlying cause.

When reporting a problem, include the code, Nearline version on both devices, and what you were doing. Do not include pairing PINs, invite keys, or the contents of your files.

## Code ranges

- **NL-1101–1199:** Nearby device pairing.
- **NL-1201–1299:** Nearby and Shared Area file transfers.
- **NL-1301–1399:** linked-device features.
- **NL-1401–1499:** joining or creating a Room.

This catalog is incremental; an error without a code may still occur. Success, ordinary progress, and deliberate cancellation do not need codes. Do not recycle an assigned number or depend on translated error text in new code.

## Transfers

| Code | Meaning |
| --- | --- |
| NL-1201 | That file could not be opened. |
| NL-1202 | The Nearby offline outbox is full or unavailable. It can hold up to 12 files and 512 MiB. |
| NL-1203 | Could not save an offline copy. Check available storage and file access. |
| NL-1204 | The queued copy is no longer available. |
| NL-1205 | Choose an existing folder you can write to. |
| NL-1206 | Nearline cannot write to that folder. |
| NL-1207 | Could not save access to that folder. |
| NL-1208 | Saved in Nearline. Could not copy to your selected folder; check its availability and permissions. |
| NL-1209 | Could not save a copy; the original download was kept. |
| NL-1210 | Could not delete the downloaded file. |
| NL-1211 | Transfer timed out |
| NL-1212 | Connection ended |
| NL-1213 | Could not reach the other device |
| NL-1214 | This peer is offline, needs an update, or there are too many transfers. |
| NL-1215 | Could not verify the other device’s encrypted file route. |
| NL-1216 | Could not start transfer |
| NL-1217 | Could not update this transfer. |
| NL-1218 | Not enough storage or could not open destination |
| NL-1219 | The other device is not reachable. |
| NL-1220 | The other device did not confirm the transfer control. |
| NL-1221 | The original file changed or transfer was interrupted |
| NL-1222 | Data arrived before approval |
| NL-1223 | Invalid transfer request |
| NL-1224 | Invalid transfer message |
| NL-1225 | Recipient could not save the file |
| NL-1226 | The original file is no longer available or changed size |
| NL-1227 | Unknown Nearby transfer |
| NL-1228 | Could not save this file |
| NL-1229 | File data could not be saved |
| NL-1230 | Could not open a pending offer to start its file transfer. |
| NL-1231 | Could not start sending a Shared Area download. |

## Linked devices

In 1.7.4 the four Windows storage-access codes moved to NL-1364–1367; older releases also used NL-1341–1344 for these storage errors. The device-session protocol and permission codes are unchanged. See [session diagnostics](device-session-diagnostics.md).

| Code | Meaning |
| --- | --- |
| NL-1301 | To accept phone lock requests, first enable Android lock permission locally. |
| NL-1302 | No separate extended display was found. In Windows Display settings, choose Extend, not Duplicate. |
| NL-1303 | Could not save an eligible wired adapter. |
| NL-1304 | The device did not confirm the lock. |
| NL-1305 | Lock was not confirmed. The request ended. |
| NL-1306 | Pair a device in My Devices first. No online account is needed. |
| NL-1307 | The selected extended display could not be shared. Check Windows Display settings. |
| NL-1308 | Wake-on-LAN requires a saved and still-verified linked PC. |
| NL-1309 | Join the saved local network to send the wake request. |
| NL-1310 | The linked device isn't accepting requests on this network. |
| NL-1311 | Playback capture requires Android 10 or later and local consent. |
| NL-1312 | The device did not accept the lock request. |
| NL-1313 | The selected extended display is no longer available. Sharing stopped. |
| NL-1314 | This audio output does not support the sender’s playback format. |
| NL-1315 | This folder is unavailable. On Windows choose a private subfolder in Desktop, Documents, or Downloads on a fixed NTFS drive. |
| NL-1316 | Transfer stopped because the shared folder became unavailable. |
| NL-1317 | Download not saved. An existing file was not overwritten. |
| NL-1336 | Sharing device storage requires Android 11 or later. |
| NL-1337 | Could not open Android storage permission. |
| NL-1338 | Android storage permission was not granted before the request ended. |
| NL-1339 | The opted-in device could not open or share local storage. |
| NL-1340 | The linked device could not complete the requested file or folder operation. |
| NL-1364 | The selected Windows drive was removed, is not ready, or is no longer eligible. |
| NL-1365 | Windows denied access to the selected drive or directory. |
| NL-1366 | Nearline could not verify the Windows mount as the selected local volume. |
| NL-1367 | Windows could not enumerate the selected directory. |
| NL-1368 | Phone microphone capture was interrupted or returned an invalid frame. |
| NL-1369 | Windows virtual microphone output failed or disappeared. |
| NL-1370 | Windows received no microphone audio for 12 seconds. |
| NL-1371 | The PC locked during a microphone session. |
| NL-1345 | The source file could not be opened or read. |
| NL-1346 | The file size was missing or invalid. |
| NL-1347 | The download could not be written locally; check free space and folder access. |
| NL-1348 | The linked device stopped responding during the storage operation. |
| NL-1349 | The drop was not copied: choose at most 32 regular local files with distinct names. |
| NL-1354 | The requested rename name is invalid or the source is no longer listed. |
| NL-1355 | The rename target already exists; it was not replaced. |
| NL-1356 | This filesystem does not support a no-overwrite rename. |
| NL-1357 | The linked filesystem could not rename the source. |
| NL-1358 | Windows playback sharing requires an unlocked PC session. |
| NL-1359 | No default Windows playback output was found. Select working speakers or headphones in Windows Sound settings. |
| NL-1360 | Windows could not start capturing the selected playback output. Verify the output works and try again. |

## Rooms

| Code | Meaning |
| --- | --- |
| NL-1401 | Enter the secure local address, room ID and current invite key supplied by the host. |
| NL-1402 | That invite key does not match your existing room. |
| NL-1403 | You already have this room, but its host is not reachable yet. Check the room list for status. |
| NL-1404 | Enter a valid server address, room ID, and invite key. |
| NL-1405 | You already joined this room with another key. Leave it before using a new invite. |
| NL-1406 | You can be joined to six rooms at once. Leave one before adding another. |
| NL-1407 | This server did not confirm a local room. |
| NL-1408 | The host did not accept this room or invite key. |
| NL-1409 | Could not reach the local room host. Check that it is online and on the same network. |
| NL-1410 | The local host did not answer in time. Check the address and the host’s connection. |
| NL-1411 | Enter the HTTPS address of a relay that supports room creation. |
| NL-1412 | You can be joined to six rooms at once. Leave one before creating another. |
| NL-1413 | The relay returned an oversized room response. |
| NL-1414 | Room creation is unavailable on this relay. Ask the operator to enable it. |
| NL-1415 | The relay has reached its room or request limit. Try again later. |
| NL-1416 | The relay redirected the request. Enter its final HTTPS address. |
| NL-1417 | The relay’s HTTPS certificate could not be verified. |
| NL-1418 | Could not create the room. Check the relay address and connection. |
| NL-1419 | The relay returned an invalid room invite. |
| NL-1420 | This local Room no longer exists on that host. |

[Pairing-specific codes](local-pairing-internals.md#pairing-diagnostics) are listed in the pairing guide.
