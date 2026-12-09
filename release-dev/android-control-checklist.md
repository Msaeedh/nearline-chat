# Android target input preview: two-device acceptance

Build and install matching Nearline clients. Do not mark any of the following checked without observing it on a device. Use a disposable third-party test app, never a real login, financial or personal app. A linked account, verified LAN device identity and common network are required.

1. With Android's Nearline accessibility service disabled, request input remotely. The target must not offer approval for input. A separately accepted view-only request must still require Android's capture prompt and must not accept touches.
2. On the Android target use **Device Connections → Open Android input permission settings**. Manually enable Nearline's service and return. A new request must show the requesting device and allow a local choice between view-only and input.
3. Choose input. Decline Android screen capture: no media or input session must start. Repeat, approve capture, then cancel the local app chooser or confirmation: no media or input should reach the controller.
4. Repeat and approve a non-system app locally in the second dialog. Open that app on Android manually. Tap within its safe interior from the controller. Check portrait/landscape positions. Only taps are exposed; keyboard content, gestures, lock and system navigation are not exposed by this UI.
5. Without starting a new session, switch to another app, start typing in a password field, show a system permission prompt, and rotate the phone. Taps must not operate these surfaces; especially verify with an overlapping permission prompt and IME. If screen coordinates change, start a new session.
6. Stop from the Android screen-sharing notification, controller, or Device Connections. Repeat with the screen locked, the service disabled, the connection severed, and a five-minute expiry. Capture/input must end and a new local approval must be required.
7. Only Windows and Android have supported Device Connections targets in this preview. A Windows controller uses the same restricted tap mode for Android targets. Other desktop platforms must not claim support.

Platform behavior varies, including system policy and restricted settings for sideloaded services. Do not bypass these settings or claim physical-device coverage from Java compilation or generic Android shell smoke.
