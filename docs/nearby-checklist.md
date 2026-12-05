# Nearline connection and file-sharing checks

These checks use two devices and made-up chat data. Run them on a trusted network; don't expose local ports to the Internet or disable the firewall. Keep the two devices on the same release. The Windows ZIP should be extracted in full before opening it.

## Direct messages and presence

1. Open both copies and give the devices different labels, such as **PC** and **Phone**. Confirm that each device appears in the other's **Nearby** list.
2. Open the direct conversation. Send a new text in each direction and check the receiving screen. A sent check is not a read receipt. If the recipient is unreachable, the sender should not claim successful delivery.
3. Repeat with a local room open on the PC. The direct conversation from the phone is separate from the room conversation.
4. Minimize Windows and repeat. On Android, check behavior with **Settings → Alerts → Keep receiving in the background** enabled, then with the phone locked. OS limits may suspend or stop Nearline; the peer should not remain falsely reachable when the connection is gone.
5. Turn Wi-Fi off and back on on the phone. Once both devices are reachable, the app should resume discovery and retry queued direct texts. Note whether the network allows devices to reach one another; guest Wi-Fi can prevent this outright.

## Local room and file sharing

1. On Windows, host a local room using the active private network. On Android, check that the network dropdown chevron draws correctly, then join the room using a fresh invite. Try a text both ways.
2. Drop a small local file into the private chat on the PC. Check the recipient and staged filename; confirm that it doesn't send until **Send** is clicked. Try another drop while a draft is already staged: it should not replace that draft. Keep sender and receiver approval steps for large transfers.
3. Share a disposable file from your PC, open the PC's Shared Files on your phone, and remove the original outside Nearline. Request its download from the phone. Confirm that the phone gets an unavailable message and both views remove the listing. Separately, remove a different entry with **Remove from sharing** and verify its original is still on the PC.
4. With an Android installation you can reset safely, try denying microphone access, opening system settings, granting it, and returning. Try a voice note, direct room call, and group voice when permitted. Also try an Android one-time grant and perform the checks again after Android resets it.

The automated suite exercises simulated network routes and permission states. It cannot certify every physical device, router, OS power policy, or public relay. Record the app version on both devices, network type, and exact visible status when opening an issue. Do not share real invite links, room keys, private addresses, or personal conversations in public issues.
