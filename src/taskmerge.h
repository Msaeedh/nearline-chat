#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <string>

namespace nearline::tasks {

// An authoritative revision is assigned when a mutation is committed. A draft
// carries its original base revision; a conflict can be resubmitted against
// the displayed current revision once the user has selected values.
struct Task {
    std::string id;
    std::uint64_t revision = 0;
    std::string title;
    std::optional<std::int64_t> dueUtcMillis;
    bool complete = false;
    bool deleted = false;
};

enum class Status { Applied, Unchanged, Conflict, Invalid, RevisionExhausted };
enum Field : unsigned { Title = 1u, Due = 2u, Complete = 4u, Delete = 8u };

struct Result {
    Status status = Status::Invalid;
    // On conflict, exercise no partial update. All three snapshots are kept.
    // proposed contains safe automatic choices and a current-side placeholder
    // for unresolved fields; it must not be committed on conflict.
    Task base;
    Task current;
    Task edited;
    Task proposed;
    unsigned conflicts = 0;
};

inline bool sameContent(const Task &lhs, const Task &rhs)
{
    return lhs.title == rhs.title && lhs.dueUtcMillis == rhs.dueUtcMillis
        && lhs.complete == rhs.complete && lhs.deleted == rhs.deleted;
}

inline Result merge(const Task &base, const Task &current, const Task &edited)
{
    Result result{Status::Invalid, base, current, edited, current, 0};
    if (base.id.empty() || current.id != base.id || edited.id != base.id
        || edited.revision != base.revision || current.revision < base.revision
        || (current.revision == base.revision && !sameContent(base, current)))
        return result;

    // Deleted tasks cannot be modified or implicitly resurrected. Resolving
    // a conflict by retaining the edit against an already committed deletion
    // requires an explicit restore/new-item path, not an ordinary stale edit.
    if (base.deleted && (!sameContent(base, edited) || !current.deleted))
        return result;

    if (!base.deleted && current.deleted != edited.deleted) {
        const auto &notDeleting = current.deleted ? edited : current;
        if (!sameContent(notDeleting, base)) {
            result.status = Status::Conflict;
            result.conflicts = Delete;
            return result;
        }
    }

    auto choose = [&result](Field field, const auto &before, const auto &now,
                             const auto &draft, auto &destination) {
        if (draft == before || draft == now)
            return;
        if (now == before)
            destination = draft;
        else
            result.conflicts |= field;
    };

    // Tombstones retain the current record's metadata, rather than silently
    // applying a concurrent draft's values to a deleted item.
    if (current.deleted || edited.deleted) {
        result.proposed.deleted = true;
    } else {
        choose(Title, base.title, current.title, edited.title, result.proposed.title);
        choose(Due, base.dueUtcMillis, current.dueUtcMillis, edited.dueUtcMillis,
               result.proposed.dueUtcMillis);
        choose(Complete, base.complete, current.complete, edited.complete,
               result.proposed.complete);
    }

    if (result.conflicts)
        result.status = Status::Conflict;
    else if (sameContent(result.proposed, current))
        result.status = Status::Unchanged;
    else if (current.revision == std::numeric_limits<std::uint64_t>::max())
        result.status = Status::RevisionExhausted;
    else {
        result.status = Status::Applied;
        ++result.proposed.revision;
    }
    return result;
}

} // namespace nearline::tasks
