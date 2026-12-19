#include "linkedscheduleinbox.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QHash>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QUuid>

namespace {
constexpr int rowLimit = 128;
constexpr int peerLimit = 24;
constexpr qint64 day = 86400000;
constexpr qint64 horizon = 366 * day;
constexpr qint64 retention = 7 * day;
constexpr qint64 earliest = 946684800000LL;
constexpr qint64 latest = 4102444800000LL;
constexpr qint64 maxRevision = 2147483647;
constexpr int maxFile = 65536;
const QSet<QString> actions{"nearby", "rooms", "todo", "lock", "reminder", "downloads"};
const QSet<QString> states{"scheduled", "running", "completed", "requested", "blocked",
    "canceled", "missed", "unconfirmed", "deferred"};

bool validId(const QString &id) {
    const auto uuid = QUuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}

bool validPlan(const QJsonObject &plan) {
    const auto revision = plan.value("revision").toInteger();
    const auto at = plan.value("at").toInteger();
    return plan.size() == 5 && validId(plan.value("id").toString())
        && actions.contains(plan.value("action").toString())
        && revision > 0 && revision <= maxRevision && at >= earliest && at < latest
        && plan.value("withdrawn").isBool();
}

bool validSource(const QString &source) {
    const auto decoded = QByteArray::fromHex(source.toLatin1());
    return decoded.size() == 32 && QString::fromLatin1(decoded.toHex()) == source;
}

QJsonArray retained(QJsonArray rows, qint64 now) {
    // All incoming non-withdrawn plans at or before now are rejected before
    // inserting, even when their tombstones have been pruned.
    for (auto i = rows.size(); i-- > 0;) {
        const auto row = rows.at(i).toObject();
        if (row.value("retire").toInteger() <= now
            && row.value("state") != QJsonValue("running")) rows.removeAt(i);
    }
    return rows;
}

bool validRows(const QJsonArray &rows) {
    if (rows.size() > rowLimit) return false;
    QSet<QString> keys;
    QHash<QString, int> counts;
    for (const auto &value : rows) {
        auto row = value.toObject();
        const auto source = row.take("source").toString();
        const auto state = row.take("state").toString();
        const auto retire = row.take("retire").toInteger();
        const auto key = source + row.value("id").toString();
        if (!validSource(source) || !states.contains(state) || !validPlan(row) || keys.contains(key)
            || retire < row.value("at").toInteger() + retention || retire > latest + horizon + retention
            || ++counts[source] > peerLimit
            || (row.value("withdrawn").toBool() != (state == "canceled"))
            || (state == "deferred" && row.value("action") == QJsonValue("lock"))) return false;
        keys.insert(key);
    }
    return true;
}
}

LinkedScheduleInbox::LinkedScheduleInbox(QString filePath) : filePath_(std::move(filePath)) {
    QFile file(filePath_);
    if (!file.exists()) return;
    if (file.open(QIODevice::ReadOnly) && file.size() <= maxFile) {
        const auto doc = QJsonDocument::fromJson(file.readAll()).object();
        const auto rows = doc.value("rows").toArray();
        const auto seen = doc.value("seenTime").toInteger();
        if (doc.size() == 3 && doc.value("version").toInt() == 1
            && doc.value("rows").isArray() && seen >= earliest && seen < latest && validRows(rows)) {
            seenTime_ = seen;
            rows_ = rows;
            return;
        }
    }
    // Never overwrite an unreadable or newer-version schedule journal.
    filePath_.clear();
}

bool LinkedScheduleInbox::write(const QJsonArray &next, qint64 now) {
    if (filePath_.isEmpty() || !validRows(next)) return false;
    const auto seen = qMax(now, seenTime_);
    if (seen < earliest || seen >= latest) return false;
    const auto data = QJsonDocument(QJsonObject{{"version", 1}, {"seenTime", seen}, {"rows", next}})
        .toJson(QJsonDocument::Compact);
    QSaveFile file(filePath_);
    file.setDirectWriteFallback(false);
    if (data.size() > maxFile || !QDir().mkpath(QFileInfo(filePath_).absolutePath())
        || !file.open(QIODevice::WriteOnly) || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || file.write(data) != data.size() || !file.commit()) return false;
    rows_ = next;
    seenTime_ = seen;
    return true;
}

int LinkedScheduleInbox::locate(const QString &sourceHex, const QString &id) const {
    for (int i = 0; i < rows_.size(); ++i) {
        const auto row = rows_.at(i).toObject();
        if (row.value("source") == QJsonValue(sourceHex) && row.value("id") == QJsonValue(id)) return i;
    }
    return -1;
}

QJsonObject LinkedScheduleInbox::receive(const QByteArray &verifiedSource, const QJsonObject &plan, qint64 now) {
    if (verifiedSource.size() != 32 || !validPlan(plan)) return {{"code", "invalid"}};
    const auto id = plan.value("id").toString();
    const auto revision = plan.value("revision").toInteger();
    const auto ack = [&id, revision](const QString &code) {
        return QJsonObject{{"code", code}, {"id", id}, {"revision", revision}};
    };
    if (!started_ || inTick_ || filePath_.isEmpty()) return ack("unavailable");
    const auto action = plan.value("action").toString();
    const auto at = plan.value("at").toInteger();
    const bool withdrawn = plan.value("withdrawn").toBool();
    const auto source = QString::fromLatin1(verifiedSource.toHex());
    const auto index = locate(source, id);
    QJsonObject prior;
    if (index >= 0) prior = rows_.at(index).toObject();
    // A verified source is always allowed to withdraw its own old instruction,
    // even after its grant was revoked; it cannot edit another source's row.
    if (!withdrawn && (!permission_ || !permission_(verifiedSource, action))) return ack("denied");
    const auto current = qMax(now, seenTime_);
    if (at > now + horizon || at < current - retention) return ack("expired");
    const auto priorState = prior.take("state").toString();
    const auto priorRetire = prior.take("retire").toInteger();
    prior.remove("source");
    if (!prior.isEmpty()) {
        const auto priorRevision = prior.value("revision").toInteger();
        if (revision < priorRevision) return ack("stale");
        if (revision == priorRevision) {
            if (prior != plan) return ack("conflict");
            return ack("recorded");
        }
        if (prior.value("action") != plan.value("action")) return ack("conflict");
        if (priorState != "scheduled" && !(withdrawn && (priorState == "canceled" || priorState == "deferred")))
            return ack("finished");
    }
    if (!withdrawn && at <= current) return ack("expired");
    auto row = plan;
    row.insert("source", source);
    row.insert("state", withdrawn ? "canceled" : "scheduled");
    // A cancellation can arrive before an earlier edit with a different
    // timestamp. Keep that tombstone across the entire allowed send window.
    row.insert("retire", withdrawn ? qMax(priorRetire, current + horizon + retention)
                                    : qMax(priorRetire, at + retention));
    auto next = rows_;
    if (index < 0) next.append(row); else next.replace(index, row);
    next = retained(next, current);
    return ack(write(next, now) ? "recorded" : "unavailable");
}

bool LinkedScheduleInbox::setState(int index, const QString &state, qint64 now) {
    auto next = rows_;
    auto row = next.at(index).toObject();
    row.insert("state", state);
    next.replace(index, row);
    return write(next, now);
}

void LinkedScheduleInbox::start(qint64 now) {
    if (started_ || filePath_.isEmpty()) return;
    const auto current = qMax(now, seenTime_);
    auto next = rows_;
    for (int i = 0; i < next.size(); ++i) {
        auto row = next.at(i).toObject();
        auto state = row.value("state").toString();
        if (state == "running") row.insert("state", "unconfirmed");
        else if (state == "scheduled" && row.value("at").toInteger() <= current) row.insert("state", "missed");
        else continue;
        next.replace(i, row);
    }
    next = retained(next, current);
    started_ = next == rows_ || write(next, now);
}

void LinkedScheduleInbox::tick(qint64 now) {
    if (!started_ || inTick_ || !execute_) return;
    const QScopedValueRollback guard(inTick_, true);
    for (int i = 0; i < rows_.size(); ++i) {
        const auto row = rows_.at(i).toObject();
        if (row.value("state") != QJsonValue("scheduled")) continue;
        const auto when = row.value("at").toInteger();
        if (when > now) continue;
        const auto action = row.value("action").toString();
        const auto source = QByteArray::fromHex(row.value("source").toString().toLatin1());
        if (qMax(now, seenTime_) - when > (action == "lock" ? 10000 : 60000)) {
            setState(i, "missed", now);
            continue;
        }
        if (!permission_ || !permission_(source, action) || (verifyRevision_ && !verifyRevision_(source, row))) {
            setState(i, "blocked", now);
            continue;
        }
        if (!setState(i, "running", now)) continue;
        const auto result = execute_(action);
        if (result == "completed" || (result == "requested" && action == "lock")
            || (result == "deferred" && action != "lock")) setState(i, result, now);
        else setState(i, "blocked", now);
    }
}


bool LinkedScheduleInbox::openDeferred(const QByteArray &source, const QString &id, qint64 now) {
    if (!started_ || inTick_ || !execute_ || source.size() != 32) return false;
    const auto index = locate(QString::fromLatin1(source.toHex()), id);
    if (index < 0) return false;
    const auto row = rows_.at(index).toObject();
    const auto action = row.value("action").toString();
    if (row.value("state") != QJsonValue("deferred") || action == "lock") return false;
    if (!permission_ || !permission_(source, action) || (verifyRevision_ && !verifyRevision_(source, row))) {
        setState(index, "blocked", now);
        return false;
    }
    const QScopedValueRollback guard(inTick_, true);
    if (!setState(index, "running", now)) return false;
    const auto result = execute_(action);
    const auto state = result == "completed" ? QStringLiteral("completed") :
        result == "deferred" ? QStringLiteral("deferred") : QStringLiteral("blocked");
    return setState(index, state, now) && state == "completed";
}

bool LinkedScheduleInbox::revoke(const QByteArray &verifiedSource, qint64 now) {
    if (!started_ || inTick_ || verifiedSource.size() != 32) return false;
    const auto source = QString::fromLatin1(verifiedSource.toHex());
    auto next = rows_;
    for (int i = 0; i < next.size(); ++i) {
        auto row = next.at(i).toObject();
        const auto state = row.value("state").toString();
        if (row.value("source") != QJsonValue(source) || (state != "scheduled" && state != "deferred")) continue;
        row.insert("state", "blocked");
        next.replace(i, row);
    }
    return next == rows_ || write(next, now);
}
