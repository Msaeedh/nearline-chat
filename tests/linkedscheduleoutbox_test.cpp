#include "linkedscheduleoutbox.h"
#include "linkedscheduleinbox.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

#define CHECK(test) do { if (!(test)) qFatal("Linked schedule check at %d: %s", __LINE__, #test); } while (false)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    constexpr qint64 now = 1797000000000;
    constexpr qint64 day = 86400000;
    const QByteArray pc(32, 'w'), phone(32, 'm'), tablet(32, 't'), wrong(32, 'x');
    const auto file = tmp.filePath("outgoing.json");
    LinkedScheduleOutbox outbox(file);
    CHECK(outbox.add("wrong-action", now + day, {phone}, now).isEmpty());
    CHECK(outbox.add("lock", now + day, {phone, phone}, now).isEmpty());
    CHECK(outbox.add("lock", now, {phone}, now).isEmpty());
    const auto id = outbox.add("lock", now + 15 * day, {phone, tablet}, now);
    CHECK(!id.isEmpty());
    LinkedScheduleInbox inbox(tmp.filePath("phone.json"));
    inbox.setPermission([&](const QByteArray &src, const QString &action) { return src == pc && action == "lock"; });
    inbox.start(now);
    CHECK(outbox.pending(now).size() == 2);
    const auto first = outbox.pending(now).at(0);
    CHECK(first.target == phone);
    CHECK(outbox.permitsLocalRevision(phone, first.plan));
    CHECK(!outbox.permitsLocalRevision(wrong, first.plan));
    const auto ack = inbox.receive(pc, first.plan, now);
    CHECK(ack.value("code") == QJsonValue("recorded"));
    CHECK(!outbox.recordReply(wrong, ack, now));
    auto mismatch = ack;
    mismatch["revision"] = 2;
    CHECK(!outbox.recordReply(phone, mismatch, now));
    CHECK(outbox.recordReply(phone, ack, now));
    CHECK(outbox.recordReply(phone, ack, now));
    CHECK(outbox.pending(now).size() == 1 && outbox.pending(now).at(0).target == tablet);

    LinkedScheduleOutbox restored(file);
    CHECK(restored.pending(now).size() == 1);
    // Bring it forward locally while the phone is disconnected. The phone
    // still has the later revision; a cancellation must cover that date.
    CHECK(restored.edit(id, now + day, now));
    CHECK(!restored.permitsLocalRevision(phone, first.plan));
    CHECK(restored.pending(now).size() == 2);
    CHECK(!restored.recordReply(phone, ack, now));
    CHECK(restored.forgetTarget(tablet, now));
    CHECK(restored.pending(now).size() == 1);
    CHECK(restored.pending(now + day).isEmpty());
    CHECK(restored.cancel(id, now + 10 * day));
    CHECK(!restored.edit(id, now + 16 * day, now + 10 * day));
    CHECK(restored.pending(now + 10 * day).size() == 1);
    const auto removal = restored.pending(now + 10 * day).first();
    CHECK(removal.target == phone && removal.plan.value("withdrawn").toBool());
    CHECK(removal.plan.value("at").toInteger() == now + 15 * day);
    CHECK(removal.plan.value("revision").toInt() == 3);
    const auto withdrawal = inbox.receive(pc, removal.plan, now + 10 * day);
    CHECK(withdrawal.value("code") == QJsonValue("recorded"));
    CHECK(inbox.rows().at(0).toObject().value("state") == QJsonValue("canceled"));
    CHECK(restored.recordReply(phone, withdrawal, now + 10 * day));
    CHECK(restored.pending(now + 10 * day).isEmpty());

    const auto other = restored.add("rooms", now + 20 * day, {phone}, now + 10 * day);
    CHECK(!other.isEmpty());
    CHECK(!restored.recordReply(phone, QJsonObject{{"code", "unavailable"}, {"id", other}, {"revision", 1}}, now + 10 * day));
    CHECK(restored.pending(now + 10 * day).size() == 1);
    CHECK(restored.pending(now + 21 * day).isEmpty());
    const auto broken = tmp.filePath("invalid.json");
    QFile malformed(broken);
    CHECK(malformed.open(QIODevice::WriteOnly) && malformed.write("unknown") == 7);
    malformed.close();
    LinkedScheduleOutbox corrupt(broken);
    CHECK(corrupt.add("nearby", now + day, {phone}, now).isEmpty());
    CHECK(malformed.open(QIODevice::ReadOnly) && malformed.readAll() == QByteArray("unknown"));
    return 0;
}
