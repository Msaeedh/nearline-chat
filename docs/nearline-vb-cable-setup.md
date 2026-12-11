# Nearline Windows microphone driver setup

Windows x64 only. Nearline does not ship a vendor driver. Open **Device Connections → Windows driver setup**, use **Get official VB-CABLE** to read the vendor's instructions and obtain Pack46, then **Install from ZIP**. After you confirm, Nearline accepts only the reviewed Pack46 ZIP SHA-256, extracts it privately, validates the vendor setup executable using Windows Authenticode, and opens VB-Audio's own installer using the ordinary Windows administrator prompt. It does not change Windows trust, install silently, reboot, or set a default microphone on its own. If the hash or signature fails, nothing is launched. If the vendor replaces the archive, a new review is required. Do not select any certificate, test signing or signature enforcement workaround.

After setup closes, verify both **CABLE Input** (playback) and **CABLE Output** (recording) exist, and follow the vendor's restart prompt if present. To test a working Nearline microphone session, select **CABLE Output** within Sound settings or the app that should receive it. Test capture and Stop with a disposable recording in OBS or another recorder. An installer closing successfully does not, by itself, prove driver or audio operation. [Vendor licensing](https://vb-audio.com/Services/licensing.htm).

## فارسی

در ویندوز x64 به **Device Connections → Windows driver setup** برو. با **Get official VB-CABLE** بستهٔ رسمی Pack46 را از سایت سازنده بگیر. بعد ZIP را با **Install from ZIP** انتخاب کن. Nearline اثرانگشت بسته و امضای برنامهٔ نصب را بررسی می‌کند. اگر هر دو معتبر باشند، نصب‌کنندهٔ خود VB-Audio با پنجرهٔ عادی تأیید مدیر ویندوز باز می‌شود. درایور همراه Nearline نیست؛ نصب مخفی انجام نمی‌شود و تنظیمات امنیت یا میکروفون پیش‌فرض به‌طور خودکار تغییر نمی‌کند.

بعد از پایان نصب، در Sound settings وجود **CABLE Input** و **CABLE Output** را بررسی کن. برای دریافت صدا در برنامه‌ای مثل OBS، ورودی **CABLE Output** را انتخاب کن. اگر نصب‌کننده Restart خواست، خودت در زمان مناسب انجامش بده. بستهٔ دیگر یا امضای نامعتبر اجرا نمی‌شود.
