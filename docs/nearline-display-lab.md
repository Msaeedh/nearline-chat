# Nearline second-display lab | آزمون نمایشگر دوم Nearline

**Scope:** an existing extended Windows display streamed to Android. The preview does not install a driver or create an output. A successful driver/cloud build is not a successful physical session.

## English

1. **Baseline.** Use a disposable Windows 11 x64 computer or VM with an interactive local console and a recoverable snapshot. Keep the existing boot and security settings unchanged. Pair the phone and PC in Nearline. Run the read-only probe in a normal local Windows PowerShell window; it emits redacted JSON, without installing anything. Missing fields mean unknown, not pass.

   ```powershell
   .\packaging\windows\DisplayLabProbe.ps1
   ```

2. **Driver only when you choose.** First try a real second monitor as a streaming control. For the separate virtual-display trial, only if you choose to install it in the disposable lab, use the x64 **Driver Only** ZIP from [VirtualDrivers 26.12.3](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/tag/26.12.3). Compute SHA-256 with Windows PowerShell's built-in `Get-FileHash`; the exact approved test pin is below. Use only a normal, explicit Windows installation/UAC path. Stop if Windows rejects it or any setup requires adding trust, changing startup settings, running an unaudited script, or installing an unreviewed prerequisite. No workaround is part of this test. Never test on a VDD installation used by another app. [The test-only signature audit](https://github.com/Msaeedh/nearline-chat/actions/runs/48677023400) passed general Authenticode but failed the kernel-signing chain; it did **not** install the driver.

   ```text
   9238068c6288e05445381e7bfb111d71e1a554d44f5f9293d5156d181c83c066
   ```

3. **Prove Extend and privacy.** In **Settings → System → Display**, identify the dedicated output and select **Extend these displays**. Run the probe again and compare the two redacted reports; geometry is supporting evidence, not proof of Extend. On PC, choose that display for the paired phone in Nearline Device Connections. On Android, open **Extended display**. Move a harmless window labeled `NEARLINE SECONDARY TEST` to the secondary output; leave a different harmless marker on the primary. Only the secondary marker must be visible on the phone. Try Duplicate, lock, losing the selected output and disconnect/reconnect. Sharing must stop or refuse the unsafe mode, never switch to primary. Compare that the physical display settings are unchanged. Revert the disposable snapshot after the lab. Report OS build, security states, Nearline error code and pass/fail for each check; do not share PINs, names, private windows or filenames.
4. **Decision.** Accept VDD only if ordinary stock install and isolated lifecycle are verified. If it cannot install without security changes, selecting the dedicated output is ambiguous, or the required lifecycle would disrupt other outputs, switch to a Nearline-owned UMDF IddCx implementation. The current VDD count change reloads its adapter; do not use that path to operate other applications' displays.

## فارسی

۱. **خط پایه:** روی ویندوز ۱۱ x64 آزمایشی با امکان بازگشت به Snapshot و داخل نشست محلی، گوشی و کامپیوتر رو جفت کن. دستور بالای صفحه رو در Windows PowerShell معمولی اجرا کن؛ فقط گزارش می‌گیره و چیزی نصب یا عوض نمی‌کنه. مقدار ناشناخته یعنی تأیید نشده.

۲. **نصب فقط با انتخاب خودت:** اول با یک مانیتور دوم واقعی مسیر ارسال تصویر رو جدا تست کن. برای آزمون نمایشگر مجازی، فقط در محیط آزمایشی، بستهٔ **Driver Only x64 نسخهٔ 26.12.3** رو از لینک بالا بگیر و SHA-256ـش رو با مقدار بالا تطبیق بده. نصب باید با مسیر عادی ویندوز و تأیید آگاهانهٔ UAC باشه. اگر ویندوز ردش کرد یا نیاز به تغییر اعتماد، تغییر تنظیمات راه‌اندازی یا اجرای اسکریپت بررسی‌نشده داشت، متوقف شو. بررسی قبلی امضا، نصب ویندوز ۱۱ رو تأیید نکرده بود.

۳. **اثبات نمایشگر مستقل:** در تنظیمات Display، خروجی جدا رو پیدا کن و **Extend** رو انتخاب کن. گزارش رو دوباره بگیر. در Device Connections کامپیوتر، فقط همون نمایشگر رو برای گوشی انتخاب کن. روی گوشی **Extended display** رو باز کن. یک پنجرهٔ آزمایشی روی نمایشگر دوم بذار و یک نشانهٔ متفاوت روی اصلی؛ گوشی فقط باید دومی رو ببینه. Duplicate، قفل ویندوز، از دست رفتن خروجی و قطع و وصل رو امتحان کن. برنامه حتی موقع خطا نباید تصویر اصلی رو نشون بده. نتیجه و کد خطا رو بدون اطلاعات خصوصی گزارش کن.

۴. **تصمیم:** VDD فقط وقتی گزینهٔ مناسب انتشار است که نصب عادی و جدا بودن چرخهٔ اتصال نمایشگر تأیید بشن. اگر نه، مسیر بعدی درایور اختصاصی Nearline با IddCx است.

## Future Nearline installer contract (not implemented)

- Keep **Install display driver** disabled or absent while stock Windows 11 qualification is pending. Do not silently download, install, or treat a catalog result as qualification.
- Once qualified, show exact publisher/version and consent text before starting. Pin package and any official dependencies by version, source, digest, and applicable signature policy. Use standard Windows elevation only after an affirmative click; refusal or operating-system rejection ends setup. No trust-store, Boot Configuration Data, or signature-policy modifications.
- Show a verified display only after installation and enumeration succeed; then still require an unambiguous dedicated Extend output and normal owner approval for pairing and sharing. Confirm start/stop, lock, sleep, disconnect, rollback and unrelated-display safety before shipping. The alternative is the same release gate with the [Microsoft IddCx sample](https://learn.microsoft.com/en-us/samples/microsoft/windows-driver-samples/indirect-display-driver-sample/) as a starting point, not an already-signed production driver.
