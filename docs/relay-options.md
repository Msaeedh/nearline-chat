# Choosing a Nearline Internet relay

**No ready-to-use free Nearline relay could be verified, including one reachable from Iran.** Nearline therefore does not ship a preset or send room traffic to an unverified operator. Use an HTTPS address provided by someone you trust, or [run the relay yourself](relay.md).

A hosting provider rents infrastructure; it is not itself a Nearline relay. The endpoint must speak Nearline's room, sync and voice protocol. An HTTP proxy, STUN/TURN server, or file host cannot replace it. HTTPS protects the device-to-relay connection, but the relay operator can read messages, attachments and voice traffic.

## Hosting options to evaluate

Provider documentation reviewed December 2026. These are deployment candidates, not tested Nearline endpoints, availability guarantees or price quotes.

| Option | What the provider documents | Nearline considerations |
| --- | --- | --- |
| Your current Linux VPS or always-on machine | You supply the host and a publicly reachable HTTPS endpoint. | Best starting point if you already control a suitable server. Run one relay process behind a TLS reverse proxy. Check whether your ISP permits inbound connections if hosting at home. |
| Liara in Iran | [Liara pricing](https://liara.ir/pricing/) lists domestic cloud servers and usage charges; [its Docker documentation](https://docs.liara.ir/paas/docker/getting-started/) covers deploying your own container. | A Linux VPS can use the standard Nearline setup. A container deployment would need its own proxy configuration. Trial credit, promotional free hours, or a free TLS certificate do not make a hosted relay free to operate. Check public IPv4 and traffic costs before committing. |
| ArvanCloud in Iran | [ArvanCloud's cloud server page](https://www.arvancloud.ir/fa/products/cloud-server) lists Linux VMs in Iran and usage-based pricing. | Another Linux VPS candidate, not a preconfigured or verified Nearline relay. Check public addressing, access from the intended client networks, charges, and provider terms. |
| Render Free | [Render's free service limits](https://render.com/docs/free) include spin-down after 15 idle minutes, a cold start of about a minute, and an ephemeral filesystem. [Its web service documentation](https://render.com/docs/web-services) requires the ingress process to listen on `0.0.0.0` on the chosen service port. | Disposable experiments only. The stock Nearline relay listens on loopback; a container would need a frontend on the platform port, with the relay staying on loopback. Scale-down or restarts lose in-memory room state. |
| Oracle Cloud Always Free compute | [Oracle's Always Free documentation](https://docs.oracle.com/en-us/iaas/Content/FreeTier/freetier_topic-Always_Free_Resources.htm) limits Always Free compute to the account's home region and says idle instances may be reclaimed. | A candidate for self-hosting only if the operator is eligible and can obtain capacity. Check the provider's country, account and service terms. Do not assume Iranian reachability or continuous availability. |

Nearline's relay keeps room and message state in RAM. Keep all clients for a given deployment on **one running relay instance**; a load balancer that distributes requests across independent copies does not share state. Plan for interrupted calls, expired temporary rooms and lost pending messages when that process restarts. On a VPS, expose the HTTPS reverse proxy, not the Python relay's internal port. See the [operator guide](relay.md) for the supported setup, limits and privacy considerations.

## Verify from the networks you intend to use

1. Deploy under an operator-controlled domain. From each intended client network, open the operator's `https://your-relay.example/healthz` URL and confirm a valid TLS certificate and the expected healthy response. For Iran, check separately on the fixed-line and mobile connections the participants actually use, and without a VPN if that is the required setup. A successful cloud-side probe or a domestic hosting address does not establish client reachability.
2. With two current Nearline installations on different intended networks, join a disposable private room. Send a message and a small dummy attachment in both directions. If voice matters, test a call. Disconnect and reconnect one client; for a service that sleeps, repeat after its advertised idle period. A green health check alone does not establish protocol compatibility or acceptable latency.
3. Before inviting others, check quotas, uptime expectations, operator trust and the provider's terms. Keep the invite key private, use HTTPS only, and keep the custom relay option available. If everyone is on the same trusted local network, **Nearby** or a **Local room** avoids using a public relay entirely.
