# Nearline linked accounts

A linked account lets multiple phones and PCs use the same profile and account conversations across networks. Ordinary Nearby chats and Rooms still work without it. It does not merge old conversations just because two installations have the same name or photo.

## Send files on the same Wi-Fi, without a server

Open **My Devices** and choose **Send to a nearby device instead** if you are signed in. Open Nearline on both devices with the same profile name, then verify the device details and choose it to open the existing Nearby conversation. Attach the file from that chat. A matching name is a discovery filter, not proof of ownership. This shortcut does not pair accounts, merge histories, or sync across networks.

## Set up optional online sync

Nearline does not provide a hosted account service. Use a server you control or trust, with a publicly trusted HTTPS certificate (or an organizational CA already trusted by every device). The account service is separate from the Room relay; it can share the same public HTTPS hostname without sharing private data or credentials. A Room invite is not an account enrollment key.

1. Copy `relay/account_service.py` from this release to `/opt/nearline/account_service.py` on a Linux server with Python 3 and SQLite. Create the dedicated unprivileged user/group `nearline-accounts`. Make code root-owned and not writable by the service user.
2. Generate an enrollment key with `python3 -c 'import secrets; print(secrets.token_urlsafe(32))'`. Put only the key in `/etc/nearline/account-enrollment.key`, readable by the service user and not by other non-admin accounts (for example `root:nearline-accounts`, mode `0640`). Give the key only to people allowed to create accounts. Existing accounts pair devices with their own temporary codes, not this enrollment key.
3. Install and start [the optional systemd service](../relay/nearline-accounts.service). It creates a private database directory. Keep both services bound to loopback; **do not** forward ports 8765 or 8766 directly to the Internet. Back up the database securely and consistently using SQLite's backup API rather than copying the live DB file alone.
4. Add the account route shown in [the Caddy example](../relay/Caddyfile.accounts.example) to your HTTPS reverse proxy. Keep TLS certificate/hostname verification enabled. Open Nearline on two updated devices and enter the same HTTPS server address (for example `https://chat.example.com`) in **Linked chats**. Do not send enrollment keys, pairing secrets or credentials to public issue trackers or enable request-body logging.

## Use it

- Start by creating an account on one device. On a device you already linked, start pairing. Use the temporary code on the new device and approve only the named device you recognize. Each installation keeps an independent credential. Revoke a lost device in **My Devices**.
- For same-network pairing, open **Your profile → Add a device** on an already linked computer. The phone must be open in Nearline, discoverable and securely reachable; use exactly the same profile name on both devices and on the computer’s linked account. Select your phone and verify its name, address and version. On the phone, confirm the computer and trusted HTTPS service, then enter the six-digit code shown on the phone into the computer. The invitation expires after three minutes and locks after five wrong codes. Both apps and the account service must support this flow; the existing longer-code pairing remains available.
- Use **Your profile → Devices** to review and revoke access for a linked phone. Signing out of a phone removes that device from the account without signing out other linked devices. Keep at least one linked device if you need to pair again.
- **Saved messages** in Linked chats or My Devices syncs notes and small attachments to your own linked devices without creating a separate incoming copy. To send a file to only one device, use the device-specific transfer in My Devices. Server retention and attachment limits still apply.
- Use the same HTTPS service on both ends. Share your contact identifier directly with the intended person to start an account conversation. Account chats have their own history; they are not a replacement for existing Nearby or Room chats.
- In **My Devices**, the recipient controls the preferred file destination. The first linked PC is the default unless the recipient selects a different destination; if that PC cannot be reached, an eligible phone can receive the file. Other people select the recipient, not their device. If a transfer expires, the sender can retry from the conversation. **My Devices** also offers explicit self-transfer to one of your own devices.
- An updated account service supports **Edit** for your sent text and **Delete for everyone** for your own messages. These changes keep the original position and sync to compatible clients while the message is retained by the server (up to seven days). A device that stays offline past retention, or an older client, may still have its previous local copy. **Delete for me** and message pins affect only the current installation. Copies exported outside Nearline are not affected.
- The service coordinates online status, waiting messages and receipts. Delivery and alerts still depend on the app being allowed to run, a working network, and a reachable server. An explicit Quit or Android force-stop is not the same as minimizing.

## Privacy and limits

The linked-account connection uses HTTPS. The trusted administrator can access server-stored account content; linked chats are not end-to-end encrypted. Do not share the database, client credentials or pairing codes. The account service accepts up to **4 MiB** per voice note or file, and retains server messages for up to **7 days**. Capacity and retention limits apply independently of Nearby's local transfer limit. Legacy Nearby, device-hosted Rooms, and the Internet Room relay retain their separate identities and security rules.

## راهنمای فارسی

برای انتقال فایل روی وای‌فای مشترک، از **My Devices** دستگاه نزدیک را انتخاب کنید و فایل را در چت Nearby بفرستید. این روش به حساب و سرور نیاز ندارد و چت‌ها را همگام نمی‌کند.

با **Linked chats** می‌توانید چند گوشی و کامپیوتر را به یک حساب وصل کنید. این قابلیت به نشانی HTTPS یک سرور مورداعتماد نیاز دارد؛ خود برنامه سرور عمومی ارائه نمی‌دهد. برای نصب روی سرور خودتان از سرویس اختیاری و نمونهٔ Caddy بالا استفاده کنید. **Nearby** و **Room**‌های قبلی همچنان جدا کار می‌کنند و با تشابه اسم یا عکس با حساب جدید ادغام نمی‌شوند.

نشانی یکسان سرور را روی دستگاه‌ها وارد کنید. حساب را روی دستگاه اول بسازید؛ برای دستگاه بعدی کد موقت بگیرید و همان دستگاه را روی دستگاه مورداعتماد تأیید کنید. در **My Devices** می‌توانید دستگاه گمشده را جدا کنید، مقصد فایل‌های دریافتی را تعیین کنید یا به دستگاه دیگری از خودتان فایل بفرستید. فرستنده فقط مخاطب را انتخاب می‌کند. گیرنده به‌طور پیش‌فرض فایل را روی اولین کامپیوتر متصل دریافت می‌کند؛ اگر در دسترس نباشد، گوشی واجد شرایط می‌تواند جایگزین شود. در صورت اتمام مهلت تحویل، امکان تلاش دوباره وجود دارد.

برای اتصال گوشی نزدیک، روی کامپیوتر متصل به حساب از **Your profile → Add a device** استفاده کنید. برنامهٔ گوشی باید باز باشد و نام پروفایل هر دو دستگاه و نام حساب کامپیوتر یکسان باشد. دستگاه و سرور را بررسی و درخواست را روی گوشی تأیید کنید؛ کد شش‌رقمی نمایش‌داده‌شده در گوشی را روی کامپیوتر وارد کنید. درخواست بعد از سه دقیقه منقضی و پس از پنج ورود اشتباه قفل می‌شود. در **Devices** می‌توانید اتصال گوشی را لغو کنید. خروج از حساب روی گوشی فقط همان دستگاه را جدا می‌کند. در **Saved messages** می‌توانید نوشته و فایل‌های کوچک خودتان را بین دستگاه‌ها همگام کنید.

HTTPS از ارتباط محافظت می‌کند، ولی مدیر مورداعتماد سرور می‌تواند دادهٔ ذخیره‌شده را بخواند. این قابلیت رمزنگاری سرتاسری ندارد. سقف فایل یا پیام صوتی در چت حساب ۴ MiB است و سرور پیام‌ها را حداکثر هفت روز نگه می‌دارد. کد ورود، کد اتصال دستگاه و نسخهٔ پشتیبان حساب را عمومی نکنید.

## Remembering a Nearby link after an update

Nearby uses the same saved per-installation identity and authenticated pairing across compatible in-place updates. The PC-assigned name and four-digit display label distinguish devices in the UI; neither grants access. The phone's Android firmware build ID is not a device identity.

Keep the existing installation and install a higher-version APK with the same Android package and signing identity. Do not uninstall just to resolve an update error: that can erase the profile, history, and pairing keys. If your installation cannot be upgraded in place, keep your data until you have a recoverable copy. Restoring to a different signing identity is not silent; use the local pairing confirmation again.

In **Settings → Connection → Linked Device Settings**, use the linked-device tabs to set a nickname, disable or reactivate a device, edit its permissions, or unpair. Disabling preserves its saved permissions but revokes linked tools until reactivated. Unpairing removes the saved link and its local access. If the other device still remembers a stale link, forget it there before starting the six-digit pairing again.

Set **Settings → Connection → Custom pairing permissions** once to save a template for future pairings. Minimum grants chat and only supported playback and lock, plus clipboard if selected. Maximum available lists what can be granted now. Routes requiring further setup, such as a PC microphone endpoint or an extended display, can be finished in Device Settings after pairing.
