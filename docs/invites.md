# Invite someone to a Nearline room

A private invite is a key to the room. Send its link or QR image privately, not in a public post.

## Share a room

1. Open a room under **Internet** and choose **Invite**.
2. Choose **Copy invite link** to send the link as text, or **Share QR code** to send the actual PNG with your phone's share menu. Desktop builds can save the PNG to share in another app.
3. Only invite people you trust. Someone with the link or QR can forward it to others.

## Join a room

1. Open **Rooms → Join / Create**, then select **Join local room** or **Join Internet room** based on how it was hosted.
2. Choose **Scan QR code** and start the camera, or choose a saved PNG/JPEG image of the QR. For a link, copy it first and tap **Paste invite from clipboard**. A complete invite link or the three individual fields can also be entered manually.
3. Review the server and room, then tap **Join room**. Opening, scanning, or pasting an invite never joins automatically.

QR generation and scanning happen on the device. The QR image and invite link both contain the host address, room ID, and secret invite key. Device-hosted invites also encode the host's public certificate fingerprint, which Nearline checks before sending the key. These invites require the same trusted Wi-Fi or private VPN; replace old local HTTP invites. Internet Rooms require a trusted, compatible HTTPS relay. Room traffic is not end-to-end encrypted between participants: the host or relay operator can see call and message content. See [connection security](security.md).
