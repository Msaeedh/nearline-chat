#include "temporarymicrophonedefault.h"

#include <cstdlib>
#include <iostream>

using namespace NearlineMic;
constexpr auto C = CaptureRole::Console, M = CaptureRole::Multimedia,
               T = CaptureRole::Communications;
#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr << '\n'; return EXIT_FAILURE; } } while (false)

int main()
{
    TemporaryDefault policy;
    std::array<std::optional<Endpoint>, 3> current{"Laptop", "USB", "Headset"};
    bool fail = false, previousAvailable = true;
    unsigned writes = 0;
    const auto read = [&](CaptureRole role) { return current[static_cast<std::size_t>(role)]; };
    const auto write = [&](CaptureRole role, const Endpoint &id) {
        ++writes;
        if (fail)
            return false;
        current[static_cast<std::size_t>(role)] = id;
        return true;
    };
    const auto active = [&](const Endpoint &) { return previousAvailable; };

    CHECK(!policy.begin("Phone", false, true));
    CHECK(!policy.begin("Phone", true, false));
    CHECK(!policy.begin("", true, true));
    CHECK(policy.acquire(C, read, write) == Acquisition::Skipped && writes == 0);
    CHECK(policy.begin("Phone", true, true));
    CHECK(!policy.begin("Different phone", true, true));
    CHECK(policy.acquire(C, read, write) == Acquisition::Acquired);
    CHECK(policy.acquire(C, read, write) == Acquisition::Skipped);
    CHECK(policy.acquire(M, read, write) == Acquisition::Acquired);
    fail = true;
    CHECK(policy.acquire(T, read, write) == Acquisition::WriteFailed);
    fail = false;
    current[1] = "New USB";
    const auto first = policy.stop(read, active, write);
    CHECK(first[0] == Restoration::Restored && read(C) == "Laptop");
    CHECK(first[1] == Restoration::Unchanged && read(M) == "New USB");
    CHECK(first[2] == Restoration::Unchanged && read(T) == "Headset" && writes == 4);

    CHECK(policy.begin("Phone", true, true));
    CHECK(policy.acquire(C, read, write) == Acquisition::Acquired);
    policy.observedDefault(C, "Manual override");
    CHECK(policy.acquire(C, read, write) == Acquisition::Skipped);
    policy.observedDefault(C, "Phone");
    CHECK(policy.stop(read, active, write)[0] == Restoration::Unchanged && read(C) == "Phone");
    CHECK(policy.begin("Phone", true, true));
    CHECK(policy.acquire(C, read, write) == Acquisition::AlreadyDefault);
    CHECK(policy.acquire(M, read, write) == Acquisition::Acquired);
    CHECK(policy.acquire(T, read, write) == Acquisition::Acquired);
    current[2].reset();
    previousAvailable = false;
    const auto removed = policy.stop(read, active, write);
    CHECK(removed[0] == Restoration::Unchanged);
    CHECK(removed[1] == Restoration::Unavailable && read(M) == "Phone");
    CHECK(removed[2] == Restoration::Unchanged);

    CHECK(policy.begin("Other phone", true, true));
    CHECK(policy.acquire(C, read, write) == Acquisition::Acquired);
    fail = true;
    previousAvailable = true;
    CHECK(policy.stop(read, active, write)[0] == Restoration::WriteFailed);
    CHECK(policy.stop(read, active, write)[0] == Restoration::Unchanged);
    return EXIT_SUCCESS;
}
