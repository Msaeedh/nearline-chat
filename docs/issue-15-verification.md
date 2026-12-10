# Nearline Issue #15: qualification checklist

Scope is [Issue #15](https://github.com/Msaeedh/nearline-chat/issues/15). A test build creates Windows x64 and Android ARM64 artifacts only. It does not publish a release or change the stable download. Run these checks on both platforms using the *same* candidate from a specific commit. List any unsupported or untested items separately; a successful compile is not acceptance.

| Area | Acceptance on real devices |
| --- | --- |
| Video calls | Try one-to-one and a group with at least three devices. Verify incoming answer/decline, joining/leaving independently, mic and camera controls, front/rear flip, continuing audio with camera off, and recovery after a network interruption. No camera before consent. |
| Live/hybrid presentation | Show a selected audience screen or window in both a Room and a group chat. Test local and online output together, linked and independent Pause/Resume, online playback-audio switch, and Stop. Never expose private speaker notes or the source picker. |
| Presenter Remote | Start covered; choose a PowerPoint and a PDF stored on the phone and verify the host-rendered private preview. Check notes, Previous/Next, numbered jumps, timer, laser and switching the queue without exposing the desktop. Test reconnect without replaying commands and that Duplicate and Extend are described accurately. |
| Windows → Android | Pair and try ordinary tap, swipe, navigation and typing on a physical supported Android phone. Permission denial, lock and protected surfaces must not yield control. |
| Phone microphone | Select the connected phone as a Windows recording input, receive real audio in a separate app, then disconnect and verify the previous available default returns only if Nearline still owns the choice. Validate no recording before Start and a visible indicator until Stop. |
| True second monitor | Verify the exact driver on stock Windows 11 x64 first. On a paired phone, move a window to a distinct extended desktop. The primary desktop must not stream as fallback. Test Stop, network loss and revocation without removing unrelated displays. Do not confuse capture of an existing monitor with creation. |
| PC shutdown | Use the simulated action for automated tests, not the actual runner power state. On an authorized disposable host, verify opt-in, cancel on the phone, button availability, no PC approval at run time, denial for untrusted devices and normal handling of unsaved work. |
| Phone screen off | Send a test Nearby message with the screen on. Let the screen stay off for 60 seconds; record the Windows online badge and send another at 30 seconds. Distinguish stale presence from actual missed delivery. Record Android version and background delivery setting. |

Before publication: verify both CI artifact hashes, handwrite English and Persian release notes from the tested code, and do not claim that Windows or Android real hardware passed based on a hosted build or an emulator. Driver packages require their own verification and are not release assets by default.
