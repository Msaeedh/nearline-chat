# Shut down a linked Windows PC

Use **Device Connections** on your PC, select your paired Android phone, and explicitly enable **Allow this phone to shut down this PC** in its saved access permissions. This permission starts off, including for previously paired phones.

On the phone, choose the PC in **Device Connections → Shut down PC**. Verify the PC's name in the confirmation and tap **Shut down**. There is no Nearline approval to click on the PC at request time. The request travels over the verified local pairing; it cannot be sent to a different device from an open confirmation, and it never repeats automatically.

Windows may reject the request, or an app with unsaved work may stop shutdown. The acceptance message means Windows accepted the operation, not that power is off. Nearline does not force any app to close, and it runs no administrator helper for this action.

## Verification

- With a stock Windows PC and paired Android phone on the same local network, verify default-off, enabling access for one phone only, canceling the phone confirmation, and revoking the grant.
- Verify receipt for a normal shutdown from a disposable session after saving all files. Repeat with a disposable unsaved document to confirm the app is not force-closed. Verify the Windows permissions and lock-state cases separately; do not infer support from the compile or loopback tests.
