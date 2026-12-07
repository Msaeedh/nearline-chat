# Internet rooms

Open **Rooms** to see local and Internet rooms, their connection states, and unread counts. Tap a room to enter it. **Chat** sends a text message to the room, **People** opens private conversations, and **Group voice** starts or joins room audio when the host is online. Attachments and direct calls are available in individual conversations. An older relay can still serve direct messages; room-wide chat needs the v0.6 relay protocol.

Share from **Invite** with people you trust. A room invite lets someone enter the room, but it does not grant creator rights. When a host or relay creates a new room it issues a separate proof for the creator. Only that proof authorizes changes to the room's display name and description in **More**. Keep the creator's Nearline app data to retain those rights for a live relay room; reinstalling can remove them. Preset rooms configured by a relay operator do not expose this creator option inside the app. A device-hosted room retains its creator settings when restarted with the same room ID.

Room messages are kept on your device for later viewing. **More → Clear chat** clears history on this device while retaining the room and membership; **Delete chat and leave** also removes it from your room list. Neither removes other members’ copies. The relay buffers only a bounded window of recent room text in memory and is not an authoritative chat archive. Keep device-hosted rooms within trusted networks. For Internet connections without a shared VPN, use a configured HTTPS relay, see [relay setup](relay.md).

## Find, reply, and manage messages

Use **More → Search chat** to search the locally available history by message text, attachment name, date, or media type. Right-click a message on Windows or long-press it on Android to reply to it, pin it locally, or remove it from your own view. Pinning a conversation in Home is separate. **More → Pinned messages** jumps to a pinned item that is still in this device's history.

With an updated host/relay, the original sender can edit their own recently sent text or delete their own recently sent message for everyone. The Room server retains mutation state in memory for up to 10 minutes, so an offline client must reconnect within that delivery window; the Room cannot erase files another person saved independently. A locally stored deletion stays deleted after reconnect. Older servers and clients do not support synchronized changes. For maintenance, upgrade the included HTTPS relay and all participating clients, or update the device hosting a private local Room.

## Mentions and moderation

A standalone mention such as `@Saeed` matches the current profile display name. **Rooms → Mentions** lists matching messages in the local histories of Rooms you can still access. In **More**, choose **All messages**, **Mentions only**, or **Muted** for each Room's public chat. This does not mute its separate private conversations.

A Room creator can open **More → Room administration** to generate expiring invitations, optionally for one new device, revoke a managed invite, and grant or remove moderator permissions. Moderators can remove ordinary connected members and share or remove Room-wide pins, but cannot create invitations, assign roles, or remove the creator or another moderator. Expiry and revocation prevent new joins using that managed invitation; existing authorized devices remain joined. Removing a member revokes access for that device identity; it is not a permanent ban on a person who still holds a separate valid invitation.

Managed invitations, grants, moderator roles and shared pins are held in memory by the running Room host or relay. Restarting it clears these controls. Reissue managed invitations after a restart. The underlying creator/ordinary invitation remains separate and can still be used by people who already hold it, so do not pass an unrestricted invite to someone who should receive only a limited one.
