# Phone as PC Speaker & Mic

Pair a Windows PC and an Android phone on the same local network. On Windows,
open the paired phone's Device Tools and configure its audio routes. Enable
**Listen to playback audio** and **Accept microphone audio from this phone**.

- For the speaker, choose the Windows playback endpoint used by the calling
  app. It can be a real sound device or a separate virtual cable. Nearline does
  not change the Windows sound defaults or the calling app's configuration.
- For the microphone, open **Device Tools → select the phone → Edit access to
  this device** on Windows. Check **Accept microphone audio from this phone**,
  select the verified **CABLE Input** playback destination and save permissions.
  In your calling app, select **CABLE Output** as the microphone. Changing the
  Windows recording default won't make the playback destination appear.
- If the route is absent, confirm **CABLE Input** is enabled under **Windows
  Settings → System → Sound → Output**, then use **Recheck VB-CABLE playback
  devices**. If the driver is missing, Nearline offers **Download and install
  VB-CABLE** (the vendor's Pack46 package) or **Use local ZIP** on the same
  permissions page. It verifies the archive and signed installer, and Windows
  will ask for approval. Follow the vendor setup and restart if requested.
- **NL-1342** during a phone microphone request means the PC's currently
  saved permissions don't allow that tool. Selecting a Windows recording
  input does not save Nearline's separate per-phone permission. If the mic
  route can't be saved yet, playback can still be configured separately.
- The two output routes must be separate. For example, the calling app can
  play to VAC **Line 1** while Nearline feeds phone mic audio into VB-CABLE
  **CABLE Input**. Different names for endpoints on the same cable don't make
  them separate routes. An endpoint change stops the old capture; start again
  after configuring the new path.

On the phone, tap **Phone as PC Speaker & Mic**, then **Enable speaker and
microphone**. Grant Android microphone access if asked. Use the independent
switches to keep just one direction active. The phone microphone stops when you
leave Nearline or lock the phone; the speaker can continue during supported
Android playback service operation. Phone-side echo cancellation is
best-effort and varies by device. Headphones are the reliable fallback for
acoustic echo.

## Verify with two real devices

1. Confirm the mic and playback routes on Windows without changing the Windows
   defaults. Start a test call and ask the other participant whether they hear
   your phone microphone and whether they hear their own audio.
2. Disable each switch independently and confirm only that direction stops.
3. Try two aliases of the same installed VB-CABLE device; Nearline should
   refuse the conflicting direction without stopping the other.
4. Test playback through a distinct virtual output on a speakerless PC.
   Test phone speaker vs headphones, Wi-Fi interruption and Android
   foreground/lock behavior. CI alone cannot establish call quality.

## Microphone continuity checks (candidate)

The microphone lane now uses a small bounded PCM FIFO on Windows, retaining partial
writes and tolerating an underrun. A short packet stall no longer immediately ends
the session; the no-packet watchdog is 12 seconds. Short valid frame bursts discard excess
real-time samples rather than disconnecting; abusive floods remain rejected. Real capture or cable failures
remain visible as dedicated diagnostics on the affected device. A paired-session
stop or revocation still ends capture immediately; no automatic re-enable and no
change to the foreground-only microphone rule. Verify both direction switches,
continuous speech/silence for at least 10 minutes, a brief Wi-Fi interruption,
VB-CABLE disable/unplug, lock and explicit Stop on real devices.


## Live microphone quality validation (next candidate)

The live microphone uses uncompressed 48 kHz mono PCM16, not the voice-note
encoder. Android reads complete samples from a dedicated blocking capture
thread, with a bounded 160 ms frame queue. The receiving PC uses an 80 ms
prebuffer, up to 200 ms of pending samples and a 90 ms hardware queue target.
It boosts ordinary speech approximately 2.3 dB and gently compresses peaks
before duplicating mono into stereo. This is intentionally a small level
adjustment; it cannot repair distortion introduced by phone firmware,
virtual device format settings, or a failing network. Echo cancellation
remains best effort; compare microphone-only with simultaneous speaker and
microphone using headphones.

Acceptance on both matched candidate builds: record CABLE Output in a
Windows recorder for 60 seconds of normal speech, including pauses and
loud/quiet phrases. Compare intelligibility, level, clipping, gaps and
latency with the previous version, then repeat with playback active and
after a brief UI load or Wi-Fi jitter. Check that explicit stop and the
Android foreground restriction end capture immediately, and repeated
start/stop does not leak another microphone session.
