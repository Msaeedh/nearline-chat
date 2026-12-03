# Nearline Chat: feature decisions

Keep the common case small: open Nearline, choose someone, send. Settings progressively reveal network and input options without putting infrastructure into the composer.

| Idea | Decision | Why |
| --- | --- | --- |
| Automatic LAN discovery and one-to-one chat | Keep | Same-network users should not need accounts, a host, or manual addresses. |
| Pull chat input above the mobile keyboard | Build | Seeing the current draft and send action matters more than decorative space. |
| Manual files and recorded voice notes | Build | Useful without building a media gallery. Keep previews explicit, transfers bounded and saves opt-in. |
| Private Internet relay | Build | One outbound HTTPS connection path per client works across typical NATs without user port forwarding. Keep the relay operator and trust trade-off explicit. |
| Reconnect and short offline grace | Build | A switched or dropped network should recover while the app is open. Do not equate server acceptance with a read receipt. |
| Theme, palette, reduced motion, and Enter behavior | Build | Personal control without changing the app's basic flow. |
| Background notifications and permanent inbox | Later | Android needs a foreground or push delivery strategy and a real retention model. Polling while open is not background delivery. |
| End-to-end encryption and verified contacts | Later | Requires authenticated identity, recovery and key management. TLS to a relay does not provide it. |
| Invite links/QR, group chat, and voice calls | Later | Valuable after getting one-to-one text, media and owner-operated rooms right. |

The primary trust boundary is the choice between a trusted local network and a trusted relay operator. Do not auto-discover public rooms or upload incoming files automatically.
