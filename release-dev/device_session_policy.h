#pragma once

#include <chrono>
#include <cstdint>
#include <string>

namespace NearlineDeviceSession {
// Session gate for an already authenticated LAN transport. Only the transport
// can supply a verified account/device binding; payloads are not credentials.
class Policy {
public:
    using Clock = std::chrono::steady_clock;
    enum Capability : std::uint32_t { Screen = 1, Control = 2, Clipboard = 4, Audio = 8, Lock = 16, Storage = 32, Pointer = 64, WakeSetup = 128,
                                      ExtendedDisplay = 512, Shutdown = 1024, SystemMic = 2048 };
    static constexpr std::uint32_t All = Screen | Control | Clipboard | Audio | Lock | Storage | Pointer | WakeSetup | ExtendedDisplay | Shutdown | SystemMic;
    struct Identity {
        std::string account;
        std::string device;
        std::string transport;
        bool operator==(const Identity &o) const {
            return account == o.account && device == o.device && transport == o.transport;
        }
    };
    explicit Policy(std::string account, std::string self) : account_(account), self_(self) {}

    bool offer(const Identity &peer, std::uint32_t requested, Clock::time_point now) {
        if (state_ != Idle || account_.empty() || self_.empty() || peer.account != account_
            || peer.device.empty() || peer.device == self_ || peer.transport.empty()
            || !valid(requested)) return false;
        peer_ = peer;
        requested_ = requested;
        until_ = now + std::chrono::seconds(60);
        state_ = Pending;
        return true;
    }

    // Only the target app's local approval UI calls this method.
    bool approve(const Identity &peer, std::uint32_t allowed, Clock::time_point now) {
        if (state_ != Pending || !(peer == peer_) || now >= until_ || !valid(allowed)
            || (allowed & requested_) != allowed) return false;
        allowed_ = allowed;
        until_ = now + std::chrono::hours(2);
        state_ = Active;
        return true;
    }

    bool authorize(const Identity &peer, Capability action, std::uint64_t sequence,
                   Clock::time_point now) {
        if (state_ != Active || !(peer == peer_) || now >= until_ || sequence <= lastSeq_
            || !single(action) || (allowed_ & action) == 0) return false;
        lastSeq_ = sequence;
        return true;
    }

    // A disconnected, locked or revoked transport never resumes its session.
    void stop() { state_ = Closed; requested_ = allowed_ = 0; }

private:
    static bool single(std::uint32_t n) { return n && !(n & (n - 1)); }
    static bool valid(std::uint32_t caps) {
        if (!caps || (caps & ~All) || ((caps & Pointer) && caps != Pointer) || ((caps & Lock) && caps != Lock) || ((caps & WakeSetup) && caps != WakeSetup) || ((caps & Audio) && caps != Audio) || ((caps & Storage) && caps != Storage)) return false;
        if (((caps & ExtendedDisplay) && caps != ExtendedDisplay) || ((caps & Shutdown) && caps != Shutdown) || ((caps & SystemMic) && caps != SystemMic)) return false;
        if ((caps & Control) && !(caps & Screen)) return false;
        if ((caps & Clipboard) && !(caps & Control)) return false;
        return true;
    }
    enum State { Idle, Pending, Active, Closed };
    const std::string account_, self_;
    Identity peer_{};
    State state_ = Idle;
    Clock::time_point until_{};
    std::uint32_t requested_ = 0, allowed_ = 0;
    std::uint64_t lastSeq_ = 0;
};
}
