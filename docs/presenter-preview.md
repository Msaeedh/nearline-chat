# Nearline PDF presenter preview

This is a Windows-PDF / linked Android control slice of Issue #15, not the full presentation feature. Application packages must not describe it as tested on real hardware before the checks below pass.

1. Pair the phone and PC through Nearline. Connect a physical audience monitor and set Windows to **Extend**.
2. On the PC, keep Nearline on the primary screen. Open **Device Connections**, select the linked phone, and find **Presentation · Windows PDF preview**. Choose the audience display and cover it before opening a file. This tool deliberately does not choose the primary screen, use Duplicate mode, or create a virtual monitor.
3. On the PC, choose a local PDF (up to 80 MiB and 512 pages) while the audience display is covered. Check the rendered preview in Nearline. Nothing is placed on the audience screen until **Present**.
4. To use the phone, click **Enable selected phone for this presentation** on the PC, then choose the PC and **Presentation remote · PDF preview** in Device Connections on the phone. The pairing is required and the PC must explicitly arm that phone for the current output. The phone receives the current private preview and can navigate by page or browse numbered thumbnails without changing the audience output. Selecting a page returns to controls. Present, Pause/Resume and End remain explicit. To stage a PDF already on your phone, tap **Choose PDF on this phone** while the audience output is covered. This copies only that PDF (up to 80 MiB) into temporary storage on the PC and prepares the private preview; it does not start presenting. The original filename is a label, never a path. You can cancel during transfer; disconnect also discards an incomplete copy. A successfully staged deck stays available if the phone reconnects and is removed when you replace/end it or release the audience display.
5. The audience output stays covered when you pause, stage a new file, or end while keeping it covered. **Return display to Windows** releases it intentionally. The app cover is not a guarantee against OS-owned UI like a Windows lock or consent screen.

The host uses the Windows PDF renderer, and the linked device connection uses the verified Nearby route. On connection loss the output is not advanced; reconnect gets a fresh revision and old commands are not replayed. End/keep-covered clears the deck. Closing the separate output, removing the paired device, or disabling Nearby withdraws phone access.

Still separate: native PowerPoint rendering and notes, queues, laser pointer, talk timer, and live broadcast to a Room/group chat. Local PDF rendering is not system-wide screen control.

## Verification before reporting availability

- Build the Microsoft C++ Windows target and confirm the PDF renderer is present, then build Android. A Linux compile or Android emulator launch does not validate Windows PDF or Windows display behavior.
- On actual PC + extended output + linked Android, use a harmless multi-page local PDF. Confirm cover is visible first, phone preview is private, only the selected display changes, page jumps are exact, and pause/resume returns to the same page. Confirm Cancel, unreadable/password-protected PDFs and loss of the selected display do not publish the primary desktop through Nearline.
- Connect the unselected paired phone and an unpaired phone: neither should see the PDF name or preview. Verify granting/revoking, PC lock, switching Windows to Duplicate, Wi-Fi drop/reconnect, and leaving the phone panel. From the Android system picker stage an on-device PDF and a content-provider PDF, cancel mid-copy, then try disconnecting mid-copy. Confirm no partial file remains or appears on the audience screen. Reconnect must not move the page.
