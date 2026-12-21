# Forwarding in Nearline

Open a message's action menu, choose **Forward…**, and choose **Include original
sender** or **Send without sender name**. Select a destination and press
**Forward**. The first choice does not send anything until the destination is
confirmed. It uses only the display name for attribution, not an account or
device ID.

- **Text:** A named forward adds a “Forwarded from …” first line. A copy sends
  only the source message text. There is no old reply or message ID on either.
- **Files and voice notes:** The attachment is sent as a fresh message. A named
  forward also queues a separate note labeled with the sender and filename,
  after the attachment is accepted into the outgoing queue. The note and file
  can appear in either order depending on transfer timing. If only the file
  could be queued, the chooser tells you instead of submitting it again.
- **Privacy:** Copies do not add sender attribution or forward Nearline
  metadata. They do not redact existing text, filenames or file contents,
  including names or metadata already stored within a file.

Destinations are known Nearby chats, connected Rooms with the required features,
and contacts/Saved messages on a configured online account. Nearby can forward
locally available streamed files; otherwise regular message attachment limits
apply. Unavailable attachments need to be downloaded before they can be
forwarded. Room-member direct chats can be sources; the existing destination
chooser does not currently list them as separate destination entries.
