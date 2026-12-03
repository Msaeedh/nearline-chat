# Run Nearline Chat over the internet

Nearline's **Nearby** mode still works without a server. **Internet** mode lets two devices on different networks meet in the same private room. Neither chat participant hosts anything, enters the other person's IP address, or opens a firewall port. The app periodically syncs with one relay over HTTPS; the relay keeps track of who is reachable, buffers incoming messages briefly, and lets the app reconnect after a temporary network change.

**Recommendation:** use a small Linux VPS with about **1 GB RAM**, Python 3.10+ and Caddy, plus a subdomain you control. No database or paid relay service is required. This is a recommended starting point for a small private room, not a capacity claim or provider quote. The repository does not run a public relay. You can also use an always-on server you already manage if it has a public route, DNS, and a valid TLS certificate.

## Set up the relay once

These commands assume a Debian/Ubuntu-style server with Python 3, systemd, and Caddy installed via its [official installation guide](https://caddyserver.com/docs/install). Run them from the extracted Nearline repository.

1. Point a DNS A record such as `chat.example.com` at the VPS's public IPv4 address. Add an AAAA record only if IPv6 actually reaches the VPS. Allow inbound **80/TCP and 443/TCP** for Caddy and keep your usual restricted SSH access. Do **not** expose port 8765. See [Caddy's HTTPS quick-start](https://caddyserver.com/docs/quick-starts/reverse-proxy).
2. Create an unprivileged user and install the relay and systemd service:

   ```sh
   sudo useradd --system --user-group --no-create-home --shell /usr/sbin/nologin nearline
   sudo install -d -m 0755 /opt/nearline
   sudo install -d -m 0750 -o root -g nearline /etc/nearline
   sudo install -m 0644 relay/nearline_relay.py /opt/nearline/nearline_relay.py
   sudo install -m 0644 relay/nearline-relay.service /etc/systemd/system/
   sudo install -m 0640 -o root -g nearline /dev/null /etc/nearline/rooms.json
   sudo python3 -c 'import json,secrets; print(json.dumps({"friends": secrets.token_urlsafe(32)}))' \
     | sudo tee /etc/nearline/rooms.json >/dev/null
   sudo systemctl daemon-reload
   sudo systemctl enable --now nearline-relay
   curl --fail http://127.0.0.1:8765/healthz
   ```

   The two commands generating `rooms.json` are **first install only**. Do not rerun them unless you want to rotate the invite and disconnect old clients; edit the existing file instead. Read the token locally with `sudo cat /etc/nearline/rooms.json`, then share it privately with the intended participants. A relay accepts only explicitly configured rooms; use names of up to 64 ASCII letters, numbers, underscores, or hyphens and a different random token for each. Restart the relay after changing the config.

3. Replace `chat.example.com` in [the Caddy example](../relay/Caddyfile.example). Add that site block to `/etc/caddy/Caddyfile` (preserve any existing sites). Then run:

   ```sh
   sudo caddy validate --config /etc/caddy/Caddyfile
   sudo systemctl reload caddy
   curl --fail https://chat.example.com/healthz
   ```

   A healthy relay replies `{"ok":true}`. If you already terminate HTTPS with another proxy, keep the relay accessible only on loopback and forward `/v1/sync` and `/healthz` to it. Do not send room tokens over public plaintext HTTP.

## Connect the apps

Open Internet mode and enter the relay URL, room name, and invite token once. For the example above those are `https://chat.example.com`, `friends`, and the generated token. Give the same values to the intended participants over a trusted private channel. After setup, users see names instead of addresses and can reconnect without retyping the endpoint. Keep the app open when you want to be reachable, especially on Android.

If both devices are connected but cannot see each other, check that they use the same room and server, the exact invite token, and that both are in Internet mode. If HTTPS fails, check the domain's DNS/certificate and `/healthz` from the client network. Guest Wi-Fi isolation affects Nearby mode, not the hosted relay.

## Privacy and limits

- HTTPS protects the device-to-relay connection. This is **not end-to-end encryption**: the server operator can inspect message content, files and voice notes. Do not share the invite in public or use the preview for sensitive conversations.
- The room token grants room access, not an individual account. Remove unknown participants by rotating the invite and sharing its replacement privately. Relay identity is local to the running app and doesn't provide a durable account.
- The relay writes no chat history to disk. Unfetched messages expire after about ten minutes or on server restart. A successfully synced cursor lets the relay remove earlier fetched messages. After sufficiently long backgrounding or an app restart, delivery is not guaranteed. There are no push notifications; presence is approximate.
- Small private groups only: eight configured rooms, sixteen remembered devices per room, a 5 MiB limit per attachment and explicit queue/request limits. A server-accepted message is not a read receipt. If a recipient is unknown or a room is saturated, a message is not accepted. Max size, expiry and rate limits protect server resources.

## Local verification and operator notes

Run `python3 -m unittest discover -s relay -p 'test_*.py' -v` from the repository root. Tests exercise the actual HTTP service on a loopback socket. For manual relay development, write a private JSON config and run `python3 relay/nearline_relay.py --config /path/to/rooms.json`; this only binds to 127.0.0.1 by design. Port 8765 is configurable for development.

The relay intentionally avoids request logging and sends no application data in URLs. A hosting provider or TLS proxy can still see connection metadata. For a larger rollout, add monitoring, durable encrypted storage or end-to-end encryption, account/rate-abuse controls, and a separate production operational review before opening it to strangers.
