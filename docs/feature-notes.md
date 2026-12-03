# Nearline Chat: feature decisions

Nearline is for the moment when two people on the same local network want to send a quick message. Both open the app, choose a name, and choose a person from Nearby. No room owner, sign-up, or address entry is needed.

| Idea | Decision | Why |
| --- | --- | --- |
| Discover nearby people automatically | Build now | Finding a person should be easier than finding an IP address. |
| Direct conversations | Build now | Start with one clear interaction instead of adding rooms and membership. |
| Names, presence and rediscovery | Build now | People need to know who's nearby and what to do if they don't see anyone. |
| Day and night modes with accent palettes | Build now | Let users tune contrast and color without changing how the app works. |
| Split view on desktop, one view at a time on phones | Build now | Side-by-side controls work on wide screens; small screens need room for the conversation and keyboard. |
| Shared history, file drops and groups | Later | These require storage, limits and more decisions about what is shared. |
| Cross-network messaging, encrypted identities and QR pairing | Later | Internet messaging needs an explicit trust and routing design. Nearline does not claim chat privacy on an untrusted network. |

The first run should take three steps: open the app on two devices connected to the same Wi-Fi or LAN, choose a display name, and tap the other person. Guest Wi-Fi often isolates devices. Use a trusted network; the app does not contact an external service.
