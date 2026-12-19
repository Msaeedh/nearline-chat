#include "linkedscheduleoutbox.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
#include <utility>

namespace {
constexpr qint64 epochMin = 946684800000LL;
constexpr qint64 epochMax = 4102444800000LL;
constexpr qint64 day = 86400000LL;
constexpr qint64 retention = 7 * day;
constexpr qint64 horizon = 366 * day;
constexpr int maxRows = 128;
constexpr int maxTargets = 24;
constexpr int maxRevision = 2147483647;
constexpr int maxFile = 384 * 1024;
const QSet<QString> actions{"nearby", "rooms", "todo", "lock", "reminder", "downloads"};
const QSet<QString> terminalReplies{"recorded", "denied", "expired", "stale", "conflict", "finished"};
const QSet<QString> storedReplies{"recorded", "denied", "expired", "stale", "conflict", "finished", "unpaired"};

bool validTime(qint64 at) { return at >= epochMin && at < epochMax; }
bool validFuture(qint64 at, qint64 now) { return validTime(at) && at > now && at - now <= horizon; }
QString hexPin(const QByteArray &pin) { return pin.size() == 32 ? QString::fromLatin1(pin.toHex()) : QString{}; }
bool validPin(const QString &pin) {
    return !pin.isEmpty() && hexPin(QByteArray::fromHex(pin.toLatin1())) == pin;
}
bool validId(const QString &id) {
    const auto uuid = QUuid(id);
    return !uuid.isNull() && id == uuid.toString(QUuid::WithoutBraces);
}
QJsonObject makePlan(const QJsonObject &row) {
    return {{"id", row.value("id")}, {"action", row.value("action")}, {"at", row.value("at")},
        {"revision", row.value("revision")}, {"withdrawn", row.value("withdrawn")}};
}
int targetIndex(const QJsonArray &targets, const QString &pin) {
    for (int i = 0; i < targets.size(); ++i)
        if (targets.at(i).toObject().value("pin") == QJsonValue(pin)) return i;
    return -1;
}
bool validate(const QJsonArray &rows) {
    if (rows.size() > maxRows) return false;
    QSet<QString> ids;
    for (const auto &value : rows) {
        const auto row = value.toObject();
        const auto id = row.value("id").toString();
        const auto revision = row.value("revision").toInteger();
        const auto at = row.value("at").toInteger();
        const auto latestAt = row.value("latestAt").toInteger();
        const auto targets = row.value("targets").toArray();
        if (row.size() != 7 || !validId(id) || ids.contains(id) || revision <= 0 ||
            revision > maxRevision || !actions.contains(row.value("action").toString()) ||
            !validTime(at) || !validTime(latestAt) || at > latestAt ||
            !row.value("withdrawn").isBool() || targets.isEmpty() || targets.size() > maxTargets) return false;
        ids.insert(id);
        QSet<QString> pins;
        for (const auto &targetValue : targets) {
            const auto target = targetValue.toObject();
            const auto pin = target.value("pin").toString();
            const auto reply = target.value("reply").toString();
            const auto answered = target.value("answered").toInteger(-1);
            if (target.size() != 3 || !validPin(pin) || pins.contains(pin) ||
                answered < 0 || answered > revision || !target.value("reply").isString() ||
                (answered == 0 ? !reply.isEmpty() : !storedReplies.contains(reply))) return false;
            pins.insert(pin);
        }
    }
    return true;
}
}

LinkedScheduleOutbox::LinkedScheduleOutbox(QString path) : path_(std::move(path)) {
    QFile f(path_);
    if (!f.exists()) return;
    if (f.open(QIODevice::ReadOnly) && f.size() <= maxFile) {
        const auto saved = QJsonDocument::fromJson(f.readAll()).object();
        const auto rows = saved.value("rows").toArray();
        const auto floor = saved.value("clockFloor").toInteger();
        if (saved.size() == 3 && saved.value("version").toInt() == 1 && validTime(floor) &&
            saved.value("rows").isArray() && validate(rows)) {
            rows_ = rows;
            clockFloor_ = floor;
            return;
        }
    }
    // Fail closed on unreadable or unfamiliar data.
    path_.clear();
}

bool LinkedScheduleOutbox::write(const QJsonArray &next, qint64 now) {
    const auto floor = qMax(now, clockFloor_);
    if (path_.isEmpty() || !validTime(floor) || !validate(next)) return false;
    const auto payload = QJsonDocument(QJsonObject{{"version", 1}, {"clockFloor", floor},
        {"rows", next}}).toJson(QJsonDocument::Compact);
    QSaveFile f(path_);
    f.setDirectWriteFallback(false);
    if (payload.size() > maxFile || !QDir().mkpath(QFileInfo(path_).absolutePath()) ||
        !f.open(QIODevice::WriteOnly) || !f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        f.write(payload) != payload.size() || !f.commit()) return false;
    rows_ = next;
    clockFloor_ = floor;
    return true;
}

int LinkedScheduleOutbox::locate(const QString &id) const {
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_.at(i).toObject().value("id") == QJsonValue(id)) return i;
    return -1;
}

QString LinkedScheduleOutbox::add(const QString &action, qint64 at, const QList<QByteArray> &pins, qint64 now) {
    const auto current = qMax(now, clockFloor_);
    if (!validFuture(at, current) || !actions.contains(action) ||
        pins.isEmpty() || pins.size() > maxTargets) return {};
    QJsonArray targets;
    QSet<QString> seen;
    for (const auto &pin : pins) {
        const auto hex = hexPin(pin);
        if (hex.isEmpty() || seen.contains(hex)) return {};
        seen.insert(hex);
        targets.append(QJsonObject{{"pin", hex}, {"reply", QString{}}, {"answered", 0}});
    }
    auto next = rows_;
    for (auto i = next.size(); i-- > 0;)
        if (next.at(i).toObject().value("latestAt").toInteger() + retention <= current) next.removeAt(i);
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    next.append(QJsonObject{{"id", id}, {"action", action}, {"revision", 1}, {"at", at},
        {"latestAt", at}, {"withdrawn", false}, {"targets", targets}});
    return write(next, now) ? id : QString{};
}

bool LinkedScheduleOutbox::edit(const QString &id, qint64 at, qint64 now) { return revise(id, at, false, now); }
bool LinkedScheduleOutbox::cancel(const QString &id, qint64 now) { return revise(id, 0, true, now); }

bool LinkedScheduleOutbox::revise(const QString &id, qint64 at, bool cancel, qint64 now) {
    const auto i = locate(id);
    if (i < 0) return false;
    auto row = rows_.at(i).toObject();
    const auto revision = row.value("revision").toInteger();
    const auto current = qMax(now, clockFloor_);
    const auto oldAt = row.value("at").toInteger();
    if (revision >= maxRevision || row.value("withdrawn").toBool()) return false;
    if (!cancel && (oldAt <= current || !validFuture(at, current))) return false;
    // The receiver rejects a stale withdrawal more than seven days after
    // the plan timestamp. Keep sending it while it can change that plan.
    const auto latestAt = row.value("latestAt").toInteger();
    if (cancel && latestAt + retention <= current) return false;
    if (!cancel && at == oldAt) return true;
    const auto nextAt = cancel ? latestAt : at;
    auto targets = row.value("targets").toArray();
    for (qsizetype ti = 0; ti < targets.size(); ++ti) {
        auto target = targets.at(ti).toObject();
        if (target.value("reply") == QJsonValue("unpaired")) {
            target["answered"] = revision + 1;
            targets.replace(ti, target);
        }
    }
    row["targets"] = targets;
    row["revision"] = revision + 1;
    row["at"] = nextAt;
    row["latestAt"] = qMax(nextAt, row.value("latestAt").toInteger());
    row["withdrawn"] = cancel;
    auto next = rows_;
    next.replace(i, row);
    return write(next, now);
}

bool LinkedScheduleOutbox::recordReply(const QByteArray &pin, const QJsonObject &reply, qint64 now) {
    const auto hex = hexPin(pin);
    const auto index = locate(reply.value("id").toString());
    const auto code = reply.value("code").toString();
    if (hex.isEmpty() || index < 0 || reply.size() != 3 || !terminalReplies.contains(code)) return false;
    auto row = rows_.at(index).toObject();
    const auto revision = row.value("revision");
    if (reply.value("revision") != revision) return false;
    auto targets = row.value("targets").toArray();
    const auto targetI = targetIndex(targets, hex);
    if (targetI < 0) return false;
    auto target = targets.at(targetI).toObject();
    if (target.value("answered") == revision) return target.value("reply") == QJsonValue(code);
    target["reply"] = code;
    target["answered"] = revision;
    targets.replace(targetI, target);
    row["targets"] = targets;
    auto next = rows_;
    next.replace(index, row);
    return write(next, now);
}

bool LinkedScheduleOutbox::forgetTarget(const QByteArray &pin, qint64 now) {
    const auto hex = hexPin(pin);
    if (hex.isEmpty()) return false;
    auto next = rows_;
    bool changed = false;
    for (qsizetype i = 0; i < next.size(); ++i) {
        auto row = next.at(i).toObject();
        auto targets = row.value("targets").toArray();
        const auto ti = targetIndex(targets, hex);
        if (ti < 0) continue;
        auto target = targets.at(ti).toObject();
        if (target.value("reply") == QJsonValue("unpaired")) continue;
        target["reply"] = "unpaired";
        target["answered"] = row.value("revision");
        targets.replace(ti, target);
        row["targets"] = targets;
        next.replace(i, row);
        changed = true;
    }
    return !changed || write(next, now);
}

QList<LinkedScheduleOutbox::Submission> LinkedScheduleOutbox::pending(qint64 now) const {
    const auto current = qMax(now, clockFloor_);
    QList<Submission> result;
    for (const auto &value : rows_) {
        const auto row = value.toObject();
        const auto at = row.value("at").toInteger();
        if (row.value("withdrawn").toBool() ? at + retention <= current : at <= current) continue;
        const auto targets = row.value("targets").toArray();
        for (const auto &targetValue : targets) {
            const auto target = targetValue.toObject();
            if (target.value("answered") != row.value("revision"))
                result.append({QByteArray::fromHex(target.value("pin").toString().toLatin1()), makePlan(row)});
        }
    }
    return result;
}

bool LinkedScheduleOutbox::permitsLocalRevision(const QByteArray &source, const QJsonObject &entry) const {
    const auto index = locate(entry.value("id").toString());
    const auto pin = hexPin(source);
    if (index < 0 || pin.isEmpty()) return false;
    const auto row = rows_.at(index).toObject();
    const auto targets = row.value("targets").toArray();
    const auto i = targetIndex(targets, pin);
    return i >= 0 && targets.at(i).toObject().value("reply") != QJsonValue("unpaired")
        && !row.value("withdrawn").toBool() && makePlan(row) == makePlan(entry);
}
