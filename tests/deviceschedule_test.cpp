#include "deviceschedule.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QVariantMap>

#define CHECK(x) do { if (!(x)) qFatal("Device schedule test line %d: %s", __LINE__, #x); } while (false)

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir folder;
    CHECK(folder.isValid());
    const auto path = folder.filePath("schedules.json");
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto id = [](const DeviceSchedule &store, int i) { return store.entries().at(i).toMap().value("id").toString(); };
    const auto status = [](const DeviceSchedule &store, int i) { return store.entries().at(i).toMap().value("status").toString(); };
    DeviceSchedule store(path);
    QStringList executed;
    bool foreground = true;
    const auto executor = [&](const QString &action) -> QString {
        executed.append(action);
        if (action == "lock") return QStringLiteral("requested");
        return foreground ? QStringLiteral("completed") : QStringLiteral("deferred");
    };
    store.setExecutor(executor);
    store.start(now);
    CHECK(!store.save({}, "invalid", now + 30000));
    CHECK(!store.save({}, "lock", now - 1));
    CHECK(store.save({}, "lock", now + 30000));
    CHECK(store.save({}, "todo", now + 50000));
    CHECK(store.cancel(id(store, 0)));
    CHECK(!store.save(id(store, 0), "lock", now + 31000));
    CHECK(store.save(id(store, 1), "rooms", now + 60000));
    store.tick(now + 59999);
    CHECK(executed.isEmpty());
    foreground = false;
    store.tick(now + 60000);
    CHECK(executed == QStringList{"rooms"} && status(store, 1) == "deferred");
    foreground = true;
    CHECK(store.openDeferred(id(store, 1)));
    CHECK(executed.size() == 2 && status(store, 1) == "completed");
    CHECK(!store.openDeferred(id(store, 1)));
    CHECK(store.save({}, "lock", now + 70000));
    store.tick(now + 90000);
    CHECK(executed.size() == 2 && status(store, 2) == "missed");

    {
        DeviceSchedule scoped(folder.filePath("scoped.json"));
        scoped.start(now);
        const auto room = QStringLiteral("room:12345678-4321-4321-8321-000000000001");
        const auto task = QStringLiteral("task:12345678-4321-4321-8321-000000000002");
        CHECK(!scoped.save({}, "room:https://example.invalid", now + 120000));
        CHECK(!scoped.save({}, "lock:12345678-4321-4321-8321-000000000001", now + 120000));
        CHECK(scoped.save({}, room, now + 120000));
        CHECK(scoped.save({}, task, now + 180000));
        CHECK(scoped.save({}, "reminder", now + 240000));
        CHECK(scoped.save({}, "downloads", now + 300000));
        DeviceSchedule restored(folder.filePath("scoped.json"));
        CHECK(restored.entries().size() == 4);
        CHECK(restored.entries().at(0).toMap().value("action").toString() == room);
    }

    // A lock due before startup never runs even just milliseconds late.
    CHECK(store.save({}, "lock", now + 110000));
    DeviceSchedule restarted(path);
    restarted.setExecutor(executor);
    restarted.start(now + 110001);
    restarted.tick(now + 110002);
    CHECK(executed.size() == 2 && status(restarted, 3) == "missed");

    CHECK(restarted.save({}, "lock", now + 120000));
    restarted.tick(now + 120000);
    restarted.tick(now + 120001);
    CHECK(executed.size() == 3 && executed.last() == "lock" && status(restarted, 4) == "requested");

    // An ambiguous action left by a crash is not retried.
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    auto rows = QJsonDocument::fromJson(file.readAll()).array();
    file.close();
    auto last = rows.last().toObject();
    last["status"] = "running";
    rows.replace(rows.size() - 1, last);
    CHECK(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    CHECK(file.write(QJsonDocument(rows).toJson()) > 0);
    file.close();
    DeviceSchedule afterCrash(path);
    afterCrash.setExecutor(executor);
    afterCrash.start(now + 120005);
    afterCrash.tick(now + 120010);
    CHECK(status(afterCrash, 4) == "unconfirmed" && executed.size() == 3);
}
