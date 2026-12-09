# View a separate Windows display on a paired phone

This is view-only access to a **separate Windows extended desktop**, not a copy of the primary screen. It does not create a virtual monitor: Windows must already see a second independent display (a connected monitor, display emulator, or separately installed compatible display provider). Android alone does not provide that Windows display. Nearline does not install a driver.

1. In Windows Display settings, choose **Extend these displays**. Identify the secondary display and, if helpful, move an app window onto it with the PC's mouse.
2. On the paired Android phone, open **Device Connections** for the PC and tap **View extended display**.
3. On the PC, select the correct extended display in the request and approve. The PC shares only that display over the existing authenticated encrypted LAN session. The phone cannot send mouse input, keys or clipboard through this action.
4. Either device can stop the session. A disconnect, pairing revocation, lock, or loss of the selected display ends sharing; it never falls back to the primary screen.

For a physical check, put a window entirely on the secondary display and verify the phone sees that window but not the primary display. Test multiple extended targets, a display located to the left of the primary display, mixed DPI, unplugging the selected target, Duplicate instead of Extend, locking the PC, and stopping from either endpoint. Emulator and policy checks alone do not verify physical capture or driver compatibility.
