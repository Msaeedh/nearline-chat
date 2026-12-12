#include "linkedscheduleinbox.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QStringList>
#include <QTemporaryDir>
#include <QUuid>

#define CHECK(test) do { if (!(test)) qFatal("Linked schedule check at %d: %s", __LINE__, #test); } while (false)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto path = directory.filePath("incoming.json");
    const QByteArray pc(32, 'w'), phone(32, 'm');
    const qint64 now = 1797000000000;
    const auto id = [] { return QUuid::createUuid().toString(QUuid::WithoutBraces); };
    const auto make = [](const QString &id, const QString &action, qint64 when, int rev, bool withdraw = false) {
        return QJsonObject{{"id", id}, {"action", action}, {"at", when},
            {"revision", rev}, {"withdrawn", withdraw}};
    };
    bool pcGranted = true;
    const auto checkPermission = [&](const QByteArray &source, const QString &) {
        return source == pc && pcGranted;
    };
    QStringList executed;
    const auto execute = [&](const QString &action) -> QString {
        executed.append(action);
        return action == "lock" ? "requested" : "completed";
    };
    const auto status = [](const LinkedScheduleInbox &store, int row) {
        return store.rows().at(row).toObject().value("state").toString();
    };
    const auto recorded = [](const QJsonObject &ack, const QString &code, const QString &key, int rev) {
        return ack == QJsonObject{{"code", code}, {"id", key}, {"revision", rev}};
    };
    LinkedScheduleInbox store(path);
    store.setPermission(checkPermission);
    store.setExecutor(execute);
    store.start(now);
    const auto a = id();
    const auto v1 = make(a, "lock", now + 60000, 1);
    const auto v2 = make(a, "lock", now + 120000, 2);
    CHECK(store.receive({}, v1, now).value("code") == QJsonValue("invalid"));
    CHECK(recorded(store.receive(phone, v1, now), "denied", a, 1));
    CHECK(recorded(store.receive(pc, v1, now), "recorded", a, 1));
    CHECK(recorded(store.receive(pc, v2, now), "recorded", a, 2));
    CHECK(recorded(store.receive(pc, v2, now), "recorded", a, 2));
    CHECK(recorded(store.receive(pc, v1, now), "stale", a, 1));
    CHECK(recorded(store.receive(pc, make(a, "lock", now + 180000, 2), now), "conflict", a, 2));
    store.tick(now + 60000);
    CHECK(executed.isEmpty());
    pcGranted = false;
    CHECK(recorded(store.receive(pc, make(a, "lock", now + 120000, 3, true), now + 61000), "recorded", a, 3));
    store.tick(now + 120000);
    CHECK(executed.isEmpty() && status(store, 0) == "canceled");

    pcGranted = true;
    CHECK(recorded(store.receive(pc, v2, now + 62000), "stale", a, 2));
    const auto b = id();
    const auto c = id();
    CHECK(recorded(store.receive(pc, make(b, "lock", now + 240000, 1), now + 120001), "recorded", b, 1));
    CHECK(recorded(store.receive(pc, make(c, "rooms", now + 300000, 1), now + 120001), "recorded", c, 1));
    LinkedScheduleInbox restarted(path);
    restarted.setPermission(checkPermission);
    restarted.setExecutor(execute);
    restarted.start(now + 240001);
    restarted.tick(now + 240002);
    CHECK(executed.isEmpty() && status(restarted, 1) == "missed");
    restarted.tick(now + 300000);
    CHECK(executed == QStringList{"rooms"} && status(restarted, 2) == "completed");
    restarted.tick(now + 300010);
    CHECK(executed.size() == 1);

    const auto d = id();
    CHECK(recorded(restarted.receive(pc, make(d, "lock", now + 360000, 1), now + 310000), "recorded", d, 1));
    pcGranted = false;
    restarted.tick(now + 360000);
    CHECK(executed.size() == 1 && status(restarted, 3) == "blocked");
    pcGranted = true;
    const auto past = id();
    CHECK(recorded(restarted.receive(pc, make(past, "lock", now + 360000, 1), now + 360001), "expired", past, 1));

    // A withdrawal which overtakes an edit is still authoritative, even if
    // the receiver never got the newer appointment time.
    const auto ahead = id();
    CHECK(recorded(restarted.receive(pc, make(ahead, "lock", now + 600000, 1), now + 370000), "recorded", ahead, 1));
    CHECK(recorded(restarted.receive(pc, make(ahead, "lock", now + 540000, 3, true), now + 370001), "recorded", ahead, 3));
    CHECK(recorded(restarted.receive(pc, make(ahead, "lock", now + 540000, 2), now + 370002), "stale", ahead, 2));
    CHECK(status(restarted, 4) == "canceled");

    const auto revoke = id();
    CHECK(recorded(restarted.receive(pc, make(revoke, "lock", now + 650000, 1), now + 400000), "recorded", revoke, 1));
    CHECK(restarted.revoke(pc, now + 450000));
    restarted.tick(now + 650000);
    CHECK(status(restarted, 5) == "blocked" && executed.size() == 1);

    // Cleanup must not let an old request become schedulable after clock rollback.
    constexpr qint64 day = 86400000;
    const auto future = id();
    CHECK(recorded(restarted.receive(pc, make(future, "todo", now + 405 * day, 1),
        now + 400 * day), "recorded", future, 1));
    LinkedScheduleInbox rolledBack(path);
    rolledBack.setPermission(checkPermission);
    rolledBack.start(now + 400000);
    CHECK(recorded(rolledBack.receive(pc, make(a, "lock", now + 120000, 1), now),
        "expired", a, 1));

    LinkedScheduleInbox pages(directory.filePath("pages.json"));
    pages.setPermission([](const QByteArray &, const QString &) { return true; });
    int opens = 0;
    pages.setExecutor([&](const QString &) -> QString { return ++opens == 1 ? "deferred" : "completed"; });
    pages.start(now);
    const auto page = id();
    CHECK(recorded(pages.receive(pc, make(page, "todo", now + 80000, 1), now), "recorded", page, 1));
    pages.tick(now + 80000);
    CHECK(status(pages, 0) == "deferred");
    CHECK(recorded(pages.receive(pc, make(page, "todo", now + 80000, 2, true), now + 80001), "recorded", page, 2));
    CHECK(!pages.openDeferred(pc, page, now + 80002) && opens == 1);

    LinkedScheduleInbox obsolete(directory.filePath("obsolete.json"));
    obsolete.setPermission([](const QByteArray &, const QString &) { return true; });
    obsolete.setVerifyRevision([](const QByteArray &, const QJsonObject &) { return false; });
    obsolete.setExecutor([&](const QString &) -> QString { ++opens; return "requested"; });
    obsolete.start(now);
    const auto old = id();
    CHECK(recorded(obsolete.receive(pc, make(old, "lock", now + 90000, 1), now), "recorded", old, 1));
    obsolete.tick(now + 90000);
    CHECK(status(obsolete, 0) == "blocked" && opens == 1);
}
