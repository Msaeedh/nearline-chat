# Nearline PDF presenter preview

This is a Windows-PDF / linked Android control slice of Issue #15, not the full presentation feature. Application packages must not describe it as tested on real hardware before the checks below pass.

1. Pair the phone and PC through Nearline. Connect a physical audience monitor and set Windows to **Extend**.
2. On the PC, keep Nearline on the primary screen. Open **Device Connections**, select the linked phone, and find **Presentation · Windows PDF preview**. Choose the audience display and cover it before opening a file. This tool deliberately does not choose the primary screen, use Duplicate mode, or create a virtual monitor.
3. On the PC, choose a local PDF (up to 80 MiB and 512 pages) while the audience display is covered. Check the rendered preview in Nearline. Nothing is placed on the audience screen until **Present**.
4. To use the phone, on the PC open **Device Tools**, select the linked phone, then open **Edit access to this device**. Check **Allow this phone to control presentations** and save. This permission is off until you opt in for that phone. As soon as the audience display is covered, choose the PC and **Presentation** on the phone. Revoking the saved permission ends that phone’s remote session without ending the presentation on the PC. The phone receives the current private preview and can navigate by page or browse numbered thumbnails without changing the audience output. Selecting a page returns to controls. Present, Pause/Resume and End remain explicit. To stage a PDF already on your phone, tap **Choose PDF on this phone** while the audience output is covered. This copies only that PDF (up to 80 MiB) into temporary storage on the PC and prepares the private preview; it does not start presenting. The original filename is a label, never a path. You can cancel during transfer; disconnect also discards an incomplete copy. A successfully staged deck stays available if the phone reconnects and is removed when you replace/end it or release the audience display.
5. The audience output stays covered when you pause, stage a new file, or end while keeping it covered. **Return display to Windows** releases it intentionally. The app cover is not a guarantee against OS-owned UI like a Windows lock or consent screen.

The host uses the Windows PDF renderer, and the linked device connection uses the verified Nearby route. On connection loss the output is not advanced; reconnect gets a fresh revision and old commands are not replayed. End/keep-covered clears the deck. Closing the separate output, removing the paired device, or disabling Nearby withdraws phone access.

Still separate: native PowerPoint rendering and notes, queues, laser pointer, talk timer, and live broadcast to a Room/group chat. Local PDF rendering is not system-wide screen control.

## Verification before reporting availability

- Build the Microsoft C++ Windows target and confirm the PDF renderer is present, then build Android. A Linux compile or Android emulator launch does not validate Windows PDF or Windows display behavior.
- On actual PC + extended output + linked Android, use a harmless multi-page local PDF. Confirm cover is visible first, phone preview is private, only the selected display changes, page jumps are exact, and pause/resume returns to the same page. Confirm Cancel, unreadable/password-protected PDFs and loss of the selected display do not publish the primary desktop through Nearline.
- Connect the unselected paired phone and an unpaired phone: neither should see the PDF name or preview. Verify granting/revoking, PC lock, switching Windows to Duplicate, Wi-Fi drop/reconnect, and leaving the phone panel. From the Android system picker stage an on-device PDF and a content-provider PDF, cancel mid-copy, then try disconnecting mid-copy. Confirm no partial file remains or appears on the audience screen. Reconnect must not move the page.

### Additional presentation files

Choose a PDF, JPEG, PNG, WebP, MP4, WebM, WAV, MP3, M4A, Ogg audio, or FLAC on
the PC or upload it from the paired phone (up to 80 MiB for phone uploads).
A photo previews privately before **Present**. Video and audio show a private
placeholder: playback starts only after **Present**, and **Pause** mutes the PC
output and covers the audience display. Audio uses the Windows audio output;
the presentation tool does not stream it to the phone. **End and keep covered**
stops playback and releases the temporary upload. Codec support depends on the
Windows multimedia backend. PPTX still needs PDF export, and websites and local
HTML are not supported by this covered presenter. For a static web page, print
it to PDF in your browser and choose the PDF.
