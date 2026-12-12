#include "taskstore.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtGlobal>

#define CHECK(condition) do { if (!(condition)) qFatal("TaskStore check failed at %d: %s", __LINE__, #condition); } while (false)

void exchange(const TaskStore &source, TaskStore &target) {
    QString cursor;
    for (int page = 0; page <= 1024; ++page) {
        const auto batch = source.exportNearby(cursor);
        if (batch.isEmpty()) return;
        CHECK(target.importNearby(batch));
        const auto next = batch.last().toObject().value("id").toString();
        CHECK(next > cursor);
        cursor = next;
    }
    qFatal("Task sync paging did not terminate");
}

QVariantMap task(const TaskStore &store, const QString &id) {
    for (const auto &row : store.tasks()) {
        const auto value = row.toMap();
        if (value.value("id").toString() == id) return value;
    }
    return {};
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    TaskStore a(tmp.filePath("pc.json")), b(tmp.filePath("phone.json")), c(tmp.filePath("tablet.json"));
    CHECK(a.authenticated() && a.tasks().isEmpty());
    CHECK(a.save({}, "Original", "2026-12-09"));
    CHECK(b.save({}, "Phone only", {}));
    const auto id = a.tasks().first().toMap().value("id").toString();
    exchange(a, b); exchange(b, a);
    CHECK(a.tasks().size() == 2 && b.tasks().size() == 2);
    CHECK(a.nearbyDigest() == b.nearbyDigest());

    // Different fields independently edited while disconnected.
    CHECK(a.save(id, "PC title", "2026-12-09"));
    CHECK(b.save(id, "Original", "2026-12-10"));
    exchange(a, b); exchange(b, a);
    CHECK(task(a, id).value("title") == "PC title");
    CHECK(task(a, id).value("due") == "2026-12-10");
    CHECK(!task(a, id).value("draftConflict").toBool());
    CHECK(a.nearbyDigest() == b.nearbyDigest());
    exchange(a, c);

    // All three competing titles stay visible until one is explicitly chosen.
    CHECK(a.save(id, "A title", "2026-12-10"));
    CHECK(b.save(id, "B title", "2026-12-10"));
    CHECK(c.save(id, "C title", "2026-12-10"));
    exchange(c, b); exchange(a, b); exchange(b, c); exchange(c, a);
    CHECK(a.nearbyDigest() == b.nearbyDigest() && b.nearbyDigest() == c.nearbyDigest());
    const auto options = task(a, id).value("versions").toList();
    CHECK(options.size() == 3);
    const auto chosenTitle = options.last().toMap().value("title");
    CHECK(a.resolveChoice(id, 2));
    exchange(b, a); exchange(a, b); exchange(a, c);
    CHECK(!task(a, id).value("draftConflict").toBool());
    CHECK(task(c, id).value("title") == chosenTitle);
    CHECK(a.nearbyDigest() == b.nearbyDigest() && b.nearbyDigest() == c.nearbyDigest());

    // A delete and a stale offline edit are retained, not auto-deleted.
    CHECK(a.erase(id) && task(a, id).isEmpty());
    CHECK(b.setDone(id, true));
    exchange(a, b); exchange(b, a);
    CHECK(task(a, id).value("draftConflict").toBool());
    const auto deletion = task(a, id).value("versions").toList();
    CHECK(deletion.size() == 2 && deletion.last().toMap().value("deleted").toBool());
    CHECK(a.resolveChoice(id, 0));
    exchange(a, b);
    CHECK(task(a, id).value("done").toBool() && task(b, id).value("done").toBool());
    CHECK(!task(b, id).value("draftConflict").toBool());

    // Replayed snapshots are idempotent and do not wake another sync.
    int updates = 0;
    QObject::connect(&a, &TaskStore::changed, &a, [&]{ ++updates; });
    exchange(b, a); exchange(b, a);
    CHECK(updates == 0);

    // Reject malformed input atomically.
    const auto before = a.nearbyDigest();
    auto invalid = b.exportNearby();
    invalid.append(QJsonObject{{"id", "invalid"}});
    CHECK(!a.importNearby(invalid) && a.nearbyDigest() == before);
    CHECK(updates == 0);

    TaskStore reopened(tmp.filePath("pc.json"));
    CHECK(reopened.nearbyDigest() == a.nearbyDigest());
    CHECK(reopened.erase(id));
    exchange(reopened, c);
    CHECK(task(c, id).isEmpty());

    // A remote change imported while the editor is open does not overwrite
    // an untouched field, and a stale dialog cannot silently replace a new value.
    CHECK(a.save({}, "While editing", "2026-12-10"));
    QString openId;
    for (const auto &row : a.tasks())
        if (row.toMap().value("title") == "While editing") openId = row.toMap().value("id").toString();
    exchange(a, b);
    CHECK(b.save(openId, "While editing", "2026-12-11"));
    exchange(b, a);
    CHECK(a.saveEdited(openId, "Local title", "2026-12-10", "While editing", "2026-12-10"));
    CHECK(task(a, openId).value("due") == "2026-12-11");
    CHECK(!a.saveEdited(openId, "Outdated title", "2026-12-10", "While editing", "2026-12-10"));
    CHECK(task(a, openId).value("title") == "Local title");
    CHECK(a.erase(openId));

    // More than one page: all IDs appear on lexicographic pagination.
    for (int i = 0; i < 12; ++i) CHECK(a.save({}, QString::number(i), {}));
    exchange(a, c); exchange(c, a);
    CHECK(a.nearbyDigest() == c.nearbyDigest() && a.tasks().size() == 13);
    // A timed task is delivered once on each replica after sync, without a
    // live connection. The delivery marker is local, not part of task sync.
    const auto at = qint64(1797163200000LL);
    TaskStore timed(tmp.filePath("timed-pc.json")), phone(tmp.filePath("timed-phone.json"));
    CHECK(timed.parseReminder(QStringLiteral("not a date")) == -1);
    CHECK(timed.parseReminder(QString{}) == 0);
    CHECK(timed.saveWithReminder({}, "A timed task", {}, at, {}, {}, 0));
    const auto timedId = timed.tasks().first().toMap().value("id").toString();
    const auto plan = [](const QString &fileName) -> QJsonObject {
        QFile file(fileName);
        CHECK(file.open(QIODevice::ReadOnly));
        return QJsonDocument::fromJson(file.readAll()).object().value("pendingSystemReminders").toObject();
    };
    const auto timedPath = timed.prepareSystemReminderStore();
    const auto phonePath = phone.prepareSystemReminderStore();
    CHECK(timedPath == tmp.filePath("timed-pc.json"));
    CHECK(plan(timedPath).keys() == QStringList{timedId});
    CHECK(plan(timedPath).value(timedId).toInteger() == at);
    CHECK(plan(phonePath).isEmpty());
    const auto v1 = timed.exportNearby({}, 3, false);
    CHECK(v1.first().toObject().value("fields").toArray().size() == 4);
    CHECK(!phone.importNearby(timed.exportNearby(), false));
    CHECK(phone.importNearby(v1, false));
    CHECK(task(phone, timedId).value("reminder").toLongLong() == 0);
    exchange(timed, phone);
    CHECK(task(phone, timedId).value("reminder").toLongLong() == at);
    CHECK(plan(phonePath).value(timedId).toInteger() == at);
    CHECK(timed.dueReminders(at - 1).isEmpty());
    CHECK(timed.dueReminders(at) == QStringList{timedId});
    CHECK(timed.dueReminders(at) == QStringList{timedId}); // Failed OS submission leaves it due.
    CHECK(timed.takeDueReminders(at - 1).isEmpty());
    CHECK(timed.takeDueReminders(at) == QStringList{timedId});
    CHECK(phone.takeDueReminders(at) == QStringList{timedId});
    CHECK(TaskStore(timedPath).dueReminders(at).isEmpty());
    CHECK(plan(timedPath).isEmpty() && plan(phonePath).isEmpty());
    CHECK(timed.takeDueReminders(at + 2000).isEmpty());
    TaskStore afterRestart(tmp.filePath("timed-pc.json"));
    CHECK(afterRestart.takeDueReminders(at + 2000).isEmpty());
    CHECK(afterRestart.nearbyDigest() == phone.nearbyDigest());
    CHECK(timed.saveWithReminder(timedId, "A timed task", {}, at + 60000, "A timed task", {}, at));
    exchange(timed, phone);
    CHECK(plan(phonePath).value(timedId).toInteger() == at + 60000);
    CHECK(phone.takeDueReminders(at + 59000).isEmpty());
    CHECK(phone.takeDueReminders(at + 60000) == QStringList{timedId});
    CHECK(timed.setDone(timedId, true));
    exchange(timed, phone);
    CHECK(plan(timedPath).isEmpty() && plan(phonePath).isEmpty());
    CHECK(timed.takeDueReminders(at + 60000).isEmpty());
    CHECK(phone.takeDueReminders(at + 60000).isEmpty());
    CHECK(timed.setDone(timedId, false));
    CHECK(plan(timedPath).contains(timedId));
    CHECK(timed.erase(timedId));
    CHECK(plan(timedPath).isEmpty());

    // Native alarms should stop while competing reminder times await a choice.
    CHECK(timed.saveWithReminder({}, "Conflicting alarm", {}, at, {}, {}, 0));
    const auto conflictId = timed.tasks().first().toMap().value("id").toString();
    exchange(timed, phone);
    CHECK(timed.saveWithReminder(conflictId, "Conflicting alarm", {}, at + 120000, "Conflicting alarm", {}, at));
    CHECK(phone.saveWithReminder(conflictId, "Conflicting alarm", {}, at + 180000, "Conflicting alarm", {}, at));
    exchange(phone, timed);
    CHECK(task(timed, conflictId).value("draftConflict").toBool());
    CHECK(plan(timedPath).isEmpty());
    CHECK(timed.resolveChoice(conflictId, 0));
    CHECK(plan(timedPath).contains(conflictId));
    const auto chosenDue = plan(timedPath).value(conflictId).toInteger();
    int nativeChecks = 0;
    CHECK(timed.takeDueReminders(chosenDue, [&](const QString &key, qint64 due) {
        ++nativeChecks;
        return key == conflictId && due == chosenDue;
    }).isEmpty());
    CHECK(nativeChecks == 1 && plan(timedPath).isEmpty());
    CHECK(timed.takeDueReminders(chosenDue).isEmpty());
    return 0;
}
