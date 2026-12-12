#include "device_session_policy.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
using P = NearlineDeviceSession::Policy;

int main() {
    const auto now = P::Clock::now();
    P::Identity peer{"account", "his-phone", "tls-id"}, wrong{"other", "his-phone", "tls-id"},
        duplicate{"account", "his-phone", "other-tls-id"};
    P control("account", "this-pc");
    assert(!control.offer(wrong, P::Screen, now));
    assert(!control.offer(peer, P::Clipboard | P::Screen, now));
    P clipboard("account", "this-pc");
    assert(!clipboard.offer(wrong, P::Clipboard, now));
    assert(clipboard.offer(peer, P::Clipboard, now));
    assert(!clipboard.approve(duplicate, P::Clipboard, now));
    assert(clipboard.approve(peer, P::Clipboard, now));
    assert(!clipboard.authorize(peer, P::Control, 1, now));
    assert(clipboard.authorize(peer, P::Clipboard, 1, now));
    clipboard.stop();
    assert(!clipboard.authorize(peer, P::Clipboard, 2, now));
    assert(!control.offer(peer, P::Control, now));
    assert(control.offer(peer, P::Screen | P::Control | P::Clipboard, now));
    assert(!control.authorize(peer, P::Control, 1, now));
    assert(!control.approve(duplicate, P::Screen, now));
    assert(!control.approve(peer, P::Audio, now));
    assert(control.approve(peer, P::Screen | P::Control, now));
    assert(!control.authorize(duplicate, P::Control, 1, now));
    assert(!control.authorize(peer, P::Clipboard, 1, now));
    assert(control.authorize(peer, P::Control, 1, now));
    assert(!control.authorize(peer, P::Control, 1, now));
    control.stop();
    assert(!control.authorize(peer, P::Control, 2, now));
    assert(!control.offer(peer, P::Screen, now));
    P audio("account", "this-pc");
    assert(audio.offer(peer, P::Audio, now));
    assert(audio.approve(peer, P::Audio, now));
    assert(audio.authorize(peer, P::Audio, 1, now));
    assert(!audio.authorize(peer, P::Screen, 2, now));
    assert(!audio.authorize(peer, P::Audio, 2, now + std::chrono::hours(2)));
    P lock("account", "this-pc");
    assert(lock.offer(peer, P::Lock, now));
    assert(!lock.authorize(peer, P::Lock, 1, now));
    assert(!lock.approve(peer, P::Lock | P::Screen, now));
    assert(!lock.approve(duplicate, P::Lock, now));
    assert(lock.approve(peer, P::Lock, now));
    assert(!lock.authorize(peer, P::Screen, 1, now));
    assert(!lock.authorize(peer, P::Storage, 1, now));
    assert(lock.authorize(peer, P::Lock, 1, now));
    lock.stop();
    assert(!lock.authorize(peer, P::Lock, 2, now));

    P pointer("account", "this-pc");
    assert(!pointer.offer(wrong, P::Pointer, now));
    assert(!pointer.offer(peer, P::Pointer | P::Screen, now));
    assert(pointer.offer(peer, P::Pointer, now));
    assert(!pointer.authorize(peer, P::Pointer, 1, now));
    assert(!pointer.approve(duplicate, P::Pointer, now));
    assert(pointer.approve(peer, P::Pointer, now));
    assert(!pointer.authorize(peer, P::Control, 1, now));
    assert(!pointer.authorize(peer, P::Screen, 1, now));
    assert(pointer.authorize(peer, P::Pointer, 1, now));
    assert(!pointer.authorize(peer, P::Pointer, 1, now));
    pointer.stop();
    assert(!pointer.authorize(peer, P::Pointer, 2, now));

    P pointerClipboard("account", "this-pc");
    assert(pointerClipboard.offer(peer, P::Pointer | P::Clipboard, now));
    assert(pointerClipboard.approve(peer, P::Pointer, now));
    assert(!pointerClipboard.authorize(peer, P::Clipboard, 1, now));
    assert(pointerClipboard.authorize(peer, P::Pointer, 1, now));

    P extended("account", "this-pc");
    assert(!extended.offer(wrong, P::ExtendedDisplay, now));
    assert(!extended.offer(peer, P::ExtendedDisplay | P::Screen, now));
    assert(!extended.offer(peer, P::ExtendedDisplay | P::Control, now));
    assert(extended.offer(peer, P::ExtendedDisplay, now));
    assert(!extended.approve(peer, P::Screen, now));
    assert(!extended.approve(duplicate, P::ExtendedDisplay, now));
    assert(extended.approve(peer, P::ExtendedDisplay, now));
    assert(!extended.authorize(peer, P::Control, 1, now));
    assert(!extended.authorize(peer, P::Pointer, 1, now));
    assert(!extended.authorize(peer, P::Clipboard, 1, now));

    P late("account", "this-pc");
    assert(late.offer(peer, P::Screen, now));
    assert(!late.approve(peer, P::Screen, now + std::chrono::seconds(60)));
}
