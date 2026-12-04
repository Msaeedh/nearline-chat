# Choosing a Nearline Internet relay

The app does not ship with a public relay. A server must implement Nearline's room, sync and voice protocol; a generic HTTP proxy, STUN/TURN server, or file host will not work. The endpoint must use HTTPS. Use a relay you or someone you trust operates: the operator can read messages, attachments and voice traffic.

| Option | Suitable for | Limits to verify |
| --- | --- | --- |
| Your current Linux VPS or always-on home machine | A small group that can manage its own service | Public access with a working TLS endpoint and stable reachability; a home ISP may block incoming traffic. |
| An Iranian Linux hosting provider | Users mostly in Iran who want to test access without a VPN | Verify public HTTPS, bandwidth, UDP/TCP policy as applicable, and actual reachability from the intended ISPs. Provider hosting is not a Nearline relay until the software is deployed. |
| A free Python hosting tier | Experiments only | Check idle shutdown, traffic quotas, and ephemeral storage. For example, [Render's free tier](https://render.com/docs/free) can spin down and has no persistent disk. Its compatibility and reachability from Iran were not verified. |

No independently verified, ready-to-use free Nearline relay was identified, so the app does not silently send room traffic to a third-party preset. [Set up a relay](relay.md) or use the HTTPS address supplied by your room operator.
