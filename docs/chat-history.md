# Chat history and attachments

Nearline keeps chats on each device. Nearby conversations are associated with a stable device ID on the trusted local network. Internet conversation history is scoped to the relay, room and invite; joining a different room or using a different invite does not disclose another room's history. Rejoin using the same invite to reopen the previous conversation. The invite is still needed to join; the chat history does not save it for you.

Attachments received or sent through regular chat are stored separately from message metadata. Nearline reads an archived attachment only when you play it or save a copy. The app keeps a recent window of messages per chat and up to 1 GiB of private attachment cache across chats. Older cached attachments may become unavailable even when their message remains. Streamed Nearby downloads have their own storage and are not cleared by the chat cache limit.

Use the conversation menu → **Delete chat** to clear that device's history and its private chat copies. This does not unsend messages, change anyone else's history, or delete an attachment you saved outside of chat or kept in Downloads. Remove those copies separately if you no longer want them.

Nearby direct text queued offline is kept on the sending device across restarts. It retries when the peer becomes reachable again; both apps must be running and able to connect. An acknowledgement marks the message delivered to the peer app, not read. Deleting the chat cancels any queued sends. An online person can still appear in the live room roster even after their local chat is deleted.

Use **Cancel send** to remove a file queued in an Internet conversation before it starts uploading. A file already transmitted to the relay cannot be recalled. Internet outbox items interrupted by an application restart are not silently resent.
