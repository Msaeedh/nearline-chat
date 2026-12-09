#include "taskstore.h"
#include "accountclient.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QTimeZone>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QUuid>

using nearline::tasks::Status;

namespace {
bool validId(const QString &id) {
    return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}
constexpr auto maxRows = 1024;
constexpr auto maxBytes = 4 * 1024 * 1024;
}

TaskStore::TaskStore(AccountClient *account, QObject *parent) : QObject(parent), account_(account) {
    connect(account, &AccountClient::changed, this, &TaskStore::refreshIdentity);
    pulse_.setInterval(1600);
    connect(&pulse_, &QTimer::timeout, this, &TaskStore::cycle);
    refreshIdentity();
    pulse_.start();
}

bool TaskStore::authenticated() const { return !namespace_.isEmpty() && account_->authenticated(); }

QString TaskStore::dueDate(const Task &task) {
    return task.dueUtcMillis ? QDateTime::fromMSecsSinceEpoch(*task.dueUtcMillis, QTimeZone::UTC).date().toString(Qt::ISODate) : QString();
}

QJsonObject TaskStore::encode(const Task &task) {
    QJsonObject out{{"id", QString::fromStdString(task.id)}, {"revision", qint64(task.revision)},
        {"title", QString::fromStdString(task.title)}, {"done", task.complete}, {"deleted", task.deleted}};
    out.insert("due_utc_ms", task.dueUtcMillis ? QJsonValue(qint64(*task.dueUtcMillis)) : QJsonValue(QJsonValue::Null));
    return out;
}

std::optional<TaskStore::Task> TaskStore::decode(const QJsonObject &item) {
    const auto id = item.value("id").toString();
    const auto rev = item.value("revision").toInteger(-1);
    const auto title = item.value("title").toString();
    if (!validId(id) || rev < 0 || rev > 2147483647 || !item.value("title").isString()
        || title.size() > 256 || !item.value("done").isBool() || !item.value("deleted").isBool()) return {};
    std::optional<qint64> due;
    const auto value = item.value("due_utc_ms");
    if (!value.isNull()) {
        auto millis = value.toInteger(-1);
        if (millis < -62135596800000LL || millis > 253402214400000LL || millis % 86400000) return {};
        due = millis;
    }
    return Task{id.toStdString(), quint64(rev), title.toStdString(), due, item.value("done").toBool(), item.value("deleted").toBool()};
}

QVariantList TaskStore::tasks() const {
    QVariantList list;
    if (!authenticated()) return list;
    for (const auto &row : rows_) {
        if (row.draft.deleted && !row.other) continue;
        QVariantMap item{{"id", QString::fromStdString(row.draft.id)}, {"title", QString::fromStdString(row.draft.title)},
            {"due", dueDate(row.draft)}, {"done", row.draft.complete}, {"draftConflict", bool(row.other)}, {"pending", row.dirty}};
        if (row.other) {
            item["localTitle"] = QString::fromStdString(row.draft.title);
            item["otherTitle"] = QString::fromStdString(row.other->title);
            item["localDue"] = dueDate(row.draft);
            item["otherDue"] = dueDate(*row.other);
            item["localDone"] = row.draft.complete;
            item["otherDone"] = row.other->complete;
            item["localDeleted"] = row.draft.deleted;
            item["otherDeleted"] = row.other->deleted;
        }
        list.push_back(item);
    }
    return list;
}

void TaskStore::refreshIdentity() {
    const auto chosen = account_->authenticated()
        ? account_->serviceUrl() + QStringLiteral("|") + account_->accountId() : QString();
    if (namespace_ == chosen) return;
    namespace_ = chosen;
    rows_.clear();
    message_.clear();
    inFlight_.clear();
    nextRequestAt_ = 0;
    if (!namespace_.isEmpty()) {
        const auto dir = account_->root_ + "/private-tasks";
        QDir().mkpath(dir);
        fileName_ = dir + "/" + QString::fromLatin1(QCryptographicHash::hash(namespace_.toUtf8(), QCryptographicHash::Sha256).toHex()) + ".json";
        load();
    } else fileName_.clear();
    emit changed();
}

bool TaskStore::persist() {
    if (fileName_.isEmpty()) return false;
    QJsonArray rows;
    for (const auto &row : rows_) {
        QJsonObject object{{"base", encode(row.base)}, {"draft", encode(row.draft)}, {"dirty", row.dirty}, {"restore", row.restore}};
        if (row.other) object.insert("other", encode(*row.other));
        rows.append(object);
    }
    const auto bytes = QJsonDocument(rows).toJson(QJsonDocument::Compact);
    QSaveFile file(fileName_);
    file.setDirectWriteFallback(false);
    return bytes.size() <= maxBytes && file.open(QIODevice::WriteOnly)
        && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && file.write(bytes) == bytes.size() && file.commit();
}

void TaskStore::load() {
    QFile file(fileName_);
    if (!file.exists()) return;
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxBytes) {
        message_ = tr("Could not read the private task list.");
        fileName_.clear();
        return;
    }
    const auto doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isArray() || doc.array().size() > maxRows) {
        message_ = tr("Could not read the private task list.");
        fileName_.clear();
        return;
    }
    for (const auto &record : doc.array()) {
        const auto object = record.toObject();
        auto base = decode(object.value("base").toObject());
        auto draft = decode(object.value("draft").toObject());
        auto other = decode(object.value("other").toObject());
        if (!base || !draft || base->id != draft->id || (other && other->id != draft->id)
                || (object.contains("other") && !other)) {
            rows_.clear();
            message_ = tr("Could not read the private task list.");
            fileName_.clear();
            return;
        }
        const auto id = QString::fromStdString(base->id);
        rows_.insert(id, {*base, *draft, other, object.value("dirty").toBool(), object.value("restore").toBool()});
    }
}

bool TaskStore::update(const QString &id, const Row &row) {
    if (!authenticated() || fileName_.isEmpty() || id == inFlight_) return false;
    const bool existed = rows_.contains(id);
    if (!existed && rows_.size() >= maxRows) return false;
    const auto old = rows_.value(id);
    rows_.insert(id, row);
    if (!persist()) {
        if (existed) rows_.insert(id, old); else rows_.remove(id);
        message_ = tr("Could not save your task on this device.");
        emit changed();
        return false;
    }
    message_.clear();
    nextRequestAt_ = 0;
    emit changed();
    return true;
}

bool TaskStore::save(const QString &id, const QString &title, const QString &due) {
    const auto text = title.trimmed();
    const auto date = QDate::fromString(due, Qt::ISODate);
    if (text.isEmpty() || text.size() > 256 || (!due.isEmpty() && (!date.isValid() || date.toString(Qt::ISODate) != due))) return false;
    Row row;
    const auto key = id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : id;
    if (id.isEmpty()) row.base.id = row.draft.id = key.toStdString();
    else {
        if (!rows_.contains(id)) return false;
        row = rows_.value(id);
    }
    if (row.other || row.draft.deleted) return false;
    row.draft.title = text.toStdString();
    if (!due.isEmpty()) row.draft.dueUtcMillis = QDateTime(date, QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
    else row.draft.dueUtcMillis.reset();
    row.dirty = true;
    return update(key, row);
}

bool TaskStore::setDone(const QString &id, bool done) {
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    if (row.other || row.draft.deleted) return false;
    row.draft.complete = done;
    row.dirty = true;
    return update(id, row);
}

bool TaskStore::erase(const QString &id) {
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    if (row.other || row.draft.deleted) return false;
    if (!row.base.revision && id != inFlight_) {
        rows_.remove(id);
        if (persist()) { emit changed(); return true; }
        rows_.insert(id, row);
        return false;
    }
    row.draft.deleted = true;
    row.dirty = true;
    return update(id, row);
}

bool TaskStore::resolve(const QString &id, bool keepMine) {
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    if (!row.other) return false;
    const auto result = nearline::tasks::merge(row.base, *row.other, row.draft);
    // Keep automatically merged fields on a field-level conflict. If one
    // side deleted the task, preserve the complete chosen snapshot instead.
    auto chosen = keepMine ? row.draft : *row.other;
    if (result.status == Status::Conflict && !(result.conflicts & nearline::tasks::Delete)) {
        chosen = result.proposed;
        if (keepMine) {
            if (result.conflicts & nearline::tasks::Title) chosen.title = row.draft.title;
            if (result.conflicts & nearline::tasks::Due) chosen.dueUtcMillis = row.draft.dueUtcMillis;
            if (result.conflicts & nearline::tasks::Complete) chosen.complete = row.draft.complete;
        }
    }
    row.base = *row.other;
    row.draft = chosen;
    row.draft.revision = row.base.revision;
    row.other.reset();
    row.restore = row.base.deleted && !row.draft.deleted;
    row.dirty = !nearline::tasks::sameContent(row.base, row.draft);
    return update(id, row);
}

bool TaskStore::adopt(const Task &incoming) {
    const auto id = QString::fromStdString(incoming.id);
    auto it = rows_.find(id);
    if (it == rows_.end()) {
        if (rows_.size() >= maxRows) return false;
        rows_.insert(id, {incoming, incoming, {}, false, false});
        return true;
    }
    auto &row = it.value();
    if (incoming.revision <= row.base.revision || (row.other && incoming.revision <= row.other->revision)) return false;
    if (!row.dirty || nearline::tasks::sameContent(row.draft, incoming)) {
        row = {incoming, incoming, {}, false, false};
        return true;
    }
    auto merged = nearline::tasks::merge(row.base, incoming, row.draft);
    if (merged.status == Status::Applied || merged.status == Status::Unchanged) {
        row = {incoming, merged.proposed, {}, merged.status == Status::Applied, false};
        row.draft.revision = incoming.revision;
    } else row.other = incoming;
    return true;
}

void TaskStore::cycle() {
    if (!authenticated() || !account_->enabled_ || fileName_.isEmpty() || !inFlight_.isEmpty()) return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (now < nextRequestAt_) return;
    QJsonObject payload;
    QString operation = "tasks/list";
    QString target = "#list";
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) {
        if (!it->dirty || it->other) continue;
        target = it.key();
        operation = "tasks/put";
        payload = encode(it->draft);
        payload.remove("revision");
        payload.insert("base_revision", qint64(it->base.revision));
        if (it->restore) payload.insert("restore", true);
        break;
    }
    inFlight_ = target;
    nextRequestAt_ = now + (target == "#list" ? 6000 : 1600);
    const auto key = namespace_;
    account_->post(operation, payload, true, [self = QPointer<TaskStore>(this), key, target](const AccountClient::Response &r) {
        if (!self || self->namespace_ != key) return;
        self->inFlight_.clear();
        if (!r.ok()) {
            self->message_ = r.status == 404 ? tr("Update the Nearline account service to sync tasks.")
                : tr("Tasks are on this device. Sync will retry.");
            self->nextRequestAt_ = QDateTime::currentMSecsSinceEpoch() + 15000;
            emit self->changed();
            return;
        }
        const auto previous = self->rows_;
        bool changedRows = false;
        if (target == "#list") {
            for (const auto &item : r.data.value("tasks").toArray()) {
                const auto row = decode(item.toObject());
                if (row && row->revision) changedRows = self->adopt(*row) || changedRows;
            }
        } else {
            const auto row = decode(r.data.value("task").toObject());
            if (row && row->revision && QString::fromStdString(row->id) == target) {
                if (r.data.value("applied").toBool()) {
                    self->rows_.insert(target, {*row, *row, {}, false, false});
                    changedRows = true;
                } else changedRows = self->adopt(*row);
            }
        }
        if (!changedRows && self->message_.isEmpty()) return;
        if (changedRows && !self->persist()) {
            self->rows_ = previous;
            self->message_ = tr("Could not save the synchronized task list.");
        } else self->message_.clear();
        emit self->changed();
    });
}
