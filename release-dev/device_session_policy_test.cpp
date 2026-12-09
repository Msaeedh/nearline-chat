#include "device_session_policy.h"
#include <cassert>
using P = NearlineDeviceSession::Policy;

int main() {
    const auto now = P::Clock::now();
    P::Identity peer{"account", "his-phone", "tls-id"}, wrong{"other", "his-phone", "tls-id"},
        duplicate{"account", "his-phone", "other-tls-id"};
    P control("account", "this-pc");
    assert(!control.offer(wrong, P::Screen, now));
    assert(!control.offer(peer, P::Clipboard, now));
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
    P late("account", "this-pc");
    assert(late.offer(peer, P::Screen, now));
    assert(!late.approve(peer, P::Screen, now + std::chrono::seconds(60)));
}
