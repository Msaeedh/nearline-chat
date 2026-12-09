#include "../src/taskmerge.h"

#include <cstdlib>
#include <iostream>

using namespace nearline::tasks;

#define CHECK(expression) do { if (!(expression)) { \
    std::cerr << "Line " << __LINE__ << ": " #expression "\n"; \
    std::exit(EXIT_FAILURE); \
} } while (false)

int main()
{
    const Task base{"task-a", 3, "Book train", 1, false, false};
    Task current = base;
    Task edited = base;
    current.revision = 4;
    current.title = "Book express train";
    current.complete = true;
    edited.dueUtcMillis = std::nullopt;
    auto result = merge(base, current, edited);
    CHECK(result.status == Status::Applied && result.proposed.revision == 5);
    CHECK(result.proposed.id == base.id && result.proposed.title == current.title);
    CHECK(result.proposed.complete && !result.proposed.dueUtcMillis);

    edited = current;
    edited.revision = base.revision;
    result = merge(base, current, edited);
    CHECK(result.status == Status::Unchanged && result.proposed.revision == 4);

    edited.title = "Book bus";
    auto currentWithDue = current;
    currentWithDue.dueUtcMillis = 2;
    edited.dueUtcMillis = 3;
    result = merge(base, currentWithDue, edited);
    CHECK(result.status == Status::Conflict && result.conflicts == (Title | Due));
    CHECK(result.base.title == base.title && result.current.title == current.title);
    CHECK(result.edited.title == edited.title);
    CHECK(result.current.dueUtcMillis == 2 && result.edited.dueUtcMillis == 3);
    const Task resolved{
        current.id, current.revision, edited.title, edited.dueUtcMillis, true, false};
    result = merge(currentWithDue, currentWithDue, resolved);
    CHECK(result.status == Status::Applied && result.proposed.title == edited.title);

    edited = base;
    edited.deleted = true;
    result = merge(base, current, edited);
    CHECK(result.status == Status::Conflict && result.conflicts == Delete);
    CHECK(!result.current.deleted && result.edited.deleted);

    auto removed = base;
    removed.revision++;
    removed.deleted = true;
    result = merge(base, removed, base);
    CHECK(result.status == Status::Unchanged && result.proposed.deleted);
    CHECK(merge(base, removed, edited).status == Status::Unchanged);
    edited = base;
    edited.complete = true;
    result = merge(base, removed, edited);
    CHECK(result.status == Status::Conflict && result.conflicts == Delete);
    CHECK(result.current.deleted && result.edited.complete);
    edited = removed;
    edited.deleted = false;
    CHECK(merge(removed, removed, edited).status == Status::Invalid);

    edited = base;
    edited.deleted = true;
    result = merge(base, base, edited);
    CHECK(result.status == Status::Applied && result.proposed.deleted);
    CHECK(result.proposed.title == base.title);

    edited.id = "task-b";
    CHECK(merge(base, current, edited).status == Status::Invalid);
    edited = base;
    edited.revision++;
    CHECK(merge(base, current, edited).status == Status::Invalid);
    CHECK(merge(current, base, current).status == Status::Invalid);
    auto forgeries = current;
    forgeries.revision = base.revision;
    CHECK(merge(base, forgeries, base).status == Status::Invalid);
    current.revision = std::numeric_limits<std::uint64_t>::max();
    edited = base;
    edited.dueUtcMillis = 2;
    CHECK(merge(base, current, edited).status == Status::RevisionExhausted);
}
