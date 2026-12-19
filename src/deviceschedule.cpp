#include "deviceschedule.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QUuid>

namespace {
constexpr int rowLimit = 64;
constexpr qint64 lockGrace = 10000;
constexpr qint64 pageGrace = 60000;

const QSet<QString> statuses{QStringLiteral("scheduled"), QStringLiteral("running"),
    QStringLiteral("completed"), QStringLiteral("blocked"), QStringLiteral("missed"),
    QStringLiteral("unconfirmed"), QStringLiteral("canceled"), QStringLiteral("deferred"),
    QStringLiteral("requested")};
}

DeviceSchedule::DeviceSchedule(const QString &path, QObject *parent) : QObject(parent), path_(path) {
    QFile file(path_);
    if (!file.exists()) return;
    if (file.open(QIODevice::ReadOnly) && file.size() <= 65536) {
        const auto doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isArray() && valid(doc.array())) { rows_ = doc.array(); return; }
    }
    error_ = tr("This device's schedules could not be read. The original file was left unchanged.");
    path_.clear();
}

bool DeviceSchedule::known(const QString &action) {
    if (action == "nearby" || action == "rooms" || action == "todo" || action == "lock"
        || action == "reminder" || action == "downloads") return true;
    const auto separator = action.indexOf(':');
    if (separator <= 0) return false;
    const auto kind = action.first(separator);
    const auto target = action.sliced(separator + 1);
    return (kind == "room" || kind == "chat" || kind == "task")
        && target.size() == 36 && !QUuid(target).isNull();
}

bool DeviceSchedule::valid(const QJsonArray &rows) {
    if (rows.size() > rowLimit) return false;
    QSet<QString> ids;
    for (const auto &value : rows) {
        const auto record = value.toObject();
        const auto id = record.value("id").toString();
        const auto action = record.value("action").toString();
        const auto status = record.value("status").toString();
        const auto when = record.value("at").toInteger();
        if (record.size() != 4 || QUuid(id).isNull() || ids.contains(id) || !known(action)
                || !statuses.contains(status) || when < 946684800000LL || when >= 4102444800000LL
                || (status == "deferred" && action == "lock"))
            return false;
        ids.insert(id);
    }
    return true;
}

bool DeviceSchedule::write(const QJsonArray &next) {
    if (path_.isEmpty() || !valid(next)) return false;
    QSaveFile file(path_);
    file.setDirectWriteFallback(false);
    const auto data = QJsonDocument(next).toJson(QJsonDocument::Compact);
    if (!QDir().mkpath(QFileInfo(path_).absolutePath()) || !file.open(QIODevice::WriteOnly)
            || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
            || file.write(data) != data.size() || !file.commit()) {
        error_ = tr("Could not save this device's schedules. No action was started.");
        emit changed();
        return false;
    }
    rows_ = next;
    error_.clear();
    emit changed();
    return true;
}

int DeviceSchedule::locate(const QString &id) const {
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_.at(i).toObject().value("id").toString() == id) return i;
    return -1;
}

bool DeviceSchedule::save(const QString &id, const QString &action, qint64 at) {
    if (!known(action) || at <= QDateTime::currentMSecsSinceEpoch()) return false;
    const auto index = locate(id);
    if (id.isEmpty() ? rows_.size() >= rowLimit :
        index < 0 || rows_.at(index).toObject().value("status") != QJsonValue("scheduled")) return false;
    auto next = rows_;
    const QJsonObject row{{"id", id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : id},
        {"action", action}, {"at", at}, {"status", "scheduled"}};
    if (index >= 0) next.replace(index, row); else next.append(row);
    return write(next);
}

void DeviceSchedule::change(const QString &id, const QString &status) {
    const auto index = locate(id);
    if (index < 0) return;
    auto next = rows_;
    auto row = next.at(index).toObject();
    row.insert("status", status);
    next.replace(index, row);
    write(next);
}

bool DeviceSchedule::cancel(const QString &id) {
    const auto i = locate(id);
    if (i < 0) return false;
    const auto status = rows_.at(i).toObject().value("status").toString();
    if (status != "scheduled" && status != "deferred") return false;
    change(id, "canceled");
    return rows_.at(i).toObject().value("status") == QJsonValue("canceled");
}

bool DeviceSchedule::removeFinished(const QString &id) {
    const auto i = locate(id);
    if (i < 0) return false;
    const auto status = rows_.at(i).toObject().value("status").toString();
    if (status == "scheduled" || status == "running" || status == "deferred") return false;
    auto next = rows_;
    next.removeAt(i);
    return write(next);
}

void DeviceSchedule::start(qint64 now) {
    if (running_) return;
    auto next = rows_;
    for (int i = 0; i < next.size(); ++i) {
        auto row = next.at(i).toObject();
        const auto status = row.value("status").toString();
        if (status == "running") row.insert("status", "unconfirmed");
        else if (status == "scheduled" && row.value("at").toInteger() <= now)
            row.insert("status", "missed");
        else continue;
        next.replace(i, row);
    }
    running_ = next == rows_ || write(next);
}

void DeviceSchedule::tick(qint64 now) {
    if (!running_ || inTick_ || !execute_) return;
    QScopedValueRollback guard(inTick_, true);
    for (const auto &value : std::as_const(rows_)) {
        const auto row = value.toObject();
        const auto when = row.value("at").toInteger();
        if (row.value("status") != QJsonValue("scheduled") || when > now) continue;
        const auto id = row.value("id").toString();
        const auto action = row.value("action").toString();
        if (now - when > (action == "lock" ? lockGrace : pageGrace)) { change(id, "missed"); return; }
        // Persist before the side effect: after a crash don't repeat an action.
        change(id, "running");
        const int index = locate(id);
        if (index < 0 || rows_.at(index).toObject().value("status") != QJsonValue("running")) return;
        const auto result = execute_(action);
        change(id, result == "completed" || (result == "deferred" && action != "lock")
            || (result == "requested" && action == "lock") ? result : QStringLiteral("blocked"));
        return;
    }
}

bool DeviceSchedule::openDeferred(const QString &id) {
    if (inTick_ || !execute_) return false;
    const auto index = locate(id);
    if (index < 0) return false;
    const auto row = rows_.at(index).toObject();
    const auto action = row.value("action").toString();
    if (row.value("status") != QJsonValue("deferred") || action == "lock") return false;
    QScopedValueRollback guard(inTick_, true);
    change(id, "running");
    const int current = locate(id);
    if (current < 0 || rows_.at(current).toObject().value("status") != QJsonValue("running")) return false;
    const auto result = execute_(action);
    change(id, result == "completed" || result == "deferred" ? result : QStringLiteral("blocked"));
    return result == "completed";
}
