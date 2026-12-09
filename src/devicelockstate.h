#pragma once

#include <optional>

namespace NearlineDeviceLock {
// Stable protocol values. Unknown is explicit rather than inferred from
// availability, screen darkness, disconnection, or lack of a reply.
enum class State { Unknown = 0, Locked = 1, Unlocked = 2 };

constexpr std::optional<State> decode(int value) {
    switch (value) {
    case 0: return State::Unknown;
    case 1: return State::Locked;
    case 2: return State::Unlocked;
    default: return std::nullopt;
    }
}

constexpr State visibleState(State state, long long ageMs, bool sameRoute) {
    return sameRoute && ageMs >= 0 && ageMs < 12000 ? state : State::Unknown;
}

constexpr bool canRequest(State state, bool available) {
    return available && state == State::Unlocked;
}
}
