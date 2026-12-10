#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>

// Policy only. A platform adapter must verify the live audio route, resolve
// active endpoint IDs, serialize events, and surface any failed operation.
namespace NearlineMic {
enum class CaptureRole { Console, Multimedia, Communications, Count };
inline constexpr std::array roles{CaptureRole::Console, CaptureRole::Multimedia,
                                  CaptureRole::Communications};
using Endpoint = std::string;
enum class Acquisition { Skipped, AlreadyDefault, Acquired, WriteFailed };
enum class Restoration { Unchanged, Restored, Unavailable, WriteFailed };

class TemporaryDefault {
public:
    bool begin(Endpoint verifiedEndpoint, bool explicitlySelected, bool routeReady)
    {
        if (endpoint_ || verifiedEndpoint.empty() || !explicitlySelected || !routeReady)
            return false;
        endpoint_ = std::move(verifiedEndpoint);
        return true;
    }

    template<class Read, class Write>
    Acquisition acquire(CaptureRole role, Read readDefault, Write writeDefault)
    {
        const auto i = index(role);
        if (!endpoint_ || i >= leases_.size() || attempted_[i])
            return Acquisition::Skipped;
        attempted_[i] = true;
        const auto before = readDefault(role);
        if (!before || before->empty())
            return Acquisition::Skipped;
        if (*before == *endpoint_)
            return Acquisition::AlreadyDefault;
        if (!writeDefault(role, *endpoint_))
            return Acquisition::WriteFailed;
        leases_[i] = *before;
        return Acquisition::Acquired;
    }

    // OnDefaultDeviceChanged can report a user or policy override. Once
    // observed, do not restore this role, even if it later comes back to ours.
    void observedDefault(CaptureRole role, const Endpoint &current)
    {
        const auto i = index(role);
        if (endpoint_ && i < leases_.size() && current != *endpoint_)
            leases_[i].reset();
    }

    template<class Read, class IsActive, class Write>
    std::array<Restoration, roles.size()> stop(Read readDefault, IsActive isActive, Write writeDefault)
    {
        std::array<Restoration, roles.size()> result{};
        if (!endpoint_)
            return result;
        for (auto role : roles) {
            const auto i = index(role);
            if (!leases_[i])
                continue;
            const auto previous = std::exchange(leases_[i], std::nullopt);
            if (!isActive(*previous)) {
                if (readDefault(role) == endpoint_)
                    result[i] = Restoration::Unavailable;
                continue;
            }
            // Read as late as possible before the platform write. A failed
            // read must never authorize changing the user's setting.
            if (readDefault(role) != endpoint_)
                continue;
            result[i] = writeDefault(role, *previous) ? Restoration::Restored : Restoration::WriteFailed;
        }
        endpoint_.reset();
        attempted_.fill(false);
        return result;
    }

private:
    static constexpr std::size_t index(CaptureRole role) { return static_cast<std::size_t>(role); }
    std::optional<Endpoint> endpoint_;
    std::array<std::optional<Endpoint>, roles.size()> leases_{};
    std::array<bool, roles.size()> attempted_{};
};
} // namespace NearlineMic
