#include "taskstore.h"
#include "accountclient.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>
#include <QUuid>
#include <algorithm>
#include <utility>

namespace {
constexpr int maxRows = 1024;
constexpr int maxActors = 8;
constexpr int maxVersions = maxActors;
constexpr qint64 maxCounter = 2147483647;
constexpr qsizetype maxFile = 12 * 1024 * 1024;
constexpr qsizetype maxPage = 42 * 1024;
constexpr int pageRows = 3;
constexpr qint64 minReminder = 946684800000LL; // 2000-01-01 UTC
constexpr qint64 maxReminder = 4102444800000LL; // 2100-01-01 UTC
constexpr qint64 reminderGrace = 24 * 60 * 60 * 1000LL;

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QString dataFile() {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return base.isEmpty() ? QString() : base + "/private-tasks/nearby-v1.json";
}
QByteArray compact(const QJsonArray &array) {
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}
}

TaskStore::TaskStore(AccountClient *legacyAccount, QObject *parent) : TaskStore(dataFile(), parent) {
    importLegacy(legacyAccount);
}

TaskStore::TaskStore(const QString &localFile, QObject *parent)
    : QObject(parent), fileName_(localFile), replica_(newId()) {
    load();
}

bool TaskStore::validId(const QString &id) {
    return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}

bool TaskStore::validValue(Field field, const QJsonValue &value) {
    switch (field) {
    case Title: return value.isString() && value.toString().size() <= 256;
    case Due: {
        if (!value.isString()) return false;
        const auto text = value.toString();
        if (text.isEmpty()) return true;
        if (text.size() != 10) return false;
        const auto date = QDate::fromString(text, Qt::ISODate);
        return date.isValid() && date.toString(Qt::ISODate) == text;
    }
    case Done:
    case Deleted: return value.isBool();
    case Reminder: {
        const auto instant = value.toInteger(-1);
        return instant == 0 || (instant >= minReminder && instant < maxReminder && instant % 60000 == 0);
    }
    default: return false;
    }
}

bool TaskStore::includes(const Clock &newer, const Clock &older) {
    for (auto it = older.cbegin(); it != older.cend(); ++it)
        if (newer.value(it.key()) < it.value()) return false;
    return true;
}

TaskStore::Clock TaskStore::joined(Clock a, const Clock &b) {
    for (auto it = b.cbegin(); it != b.cend(); ++it)
        a[it.key()] = qMax(a.value(it.key()), it.value());
    return a;
}

TaskStore::Clock TaskStore::context(const Row &row) {
    Clock result;
    for (const auto &field : row)
        for (const auto &variant : field) result = joined(std::move(result), variant.clock);
    return result;
}

bool TaskStore::mergeVersions(Versions &versions, const Versions &incoming) {
    auto merged = versions;
    for (const auto &next : incoming) {
        bool superseded = false;
        for (const auto &old : merged) {
            if (old.clock == next.clock) {
                if (!(old == next)) return false;
                superseded = true;
            } else if (includes(old.clock, next.clock)) {
                superseded = true;
            }
        }
        if (superseded) continue;
        merged.erase(std::remove_if(merged.begin(), merged.end(), [&next](const Variant &old) {
            return includes(next.clock, old.clock);
        }), merged.end());
        merged.push_back(next);
    }
    if (merged.size() > maxVersions) return false;
    std::sort(merged.begin(), merged.end(), [](const Variant &a, const Variant &b) {
        if (a.author != b.author) return a.author < b.author;
        return a.clock.value(a.author) < b.clock.value(b.author);
    });
    // Valid replicas write only one state per local event.
    for (qsizetype i = 1; i < merged.size(); ++i)
        if (merged[i - 1].author == merged[i].author
            && merged[i - 1].clock.value(merged[i].author) == merged[i].clock.value(merged[i].author))
            return false;
    versions = std::move(merged);
    return true;
}

QJsonObject TaskStore::encode(const QString &id, const Row &row, bool reminders) {
    QJsonArray fields;
    const int count = reminders && !row[Reminder].isEmpty() ? FieldCount : Reminder;
    for (int i = 0; i < count; ++i) {
        const auto &field = row[i];
        QJsonArray versions;
        for (const auto &variant : field) {
            QJsonObject clock;
            for (auto it = variant.clock.cbegin(); it != variant.clock.cend(); ++it) clock.insert(it.key(), it.value());
            versions.append(QJsonArray{variant.value, variant.author, clock});
        }
        fields.append(versions);
    }
    return {{"id", id}, {"fields", fields}};
}

bool TaskStore::decode(const QJsonObject &object, QString &id, Row &row, bool reminders) {
    const auto fields = object.value("fields").toArray();
    id = object.value("id").toString();
    if (object.size() != 2 || !validId(id)
            || (fields.size() != Reminder && (!reminders || fields.size() != FieldCount))) return false;
    for (int i = 0; i < fields.size(); ++i) {
        const auto field = fields.at(i).toArray();
        if (field.isEmpty() || field.size() > maxVersions) return false;
        for (const auto &entry : field) {
            const auto v = entry.toArray();
            if (v.size() != 3 || !validValue(Field(i), v.at(0))) return false;
            const auto author = v.at(1).toString();
            const auto stamp = v.at(2).toObject();
            if (!validId(author) || !stamp.contains(author) || stamp.size() > maxActors) return false;
            Clock clock;
            for (auto it = stamp.constBegin(); it != stamp.constEnd(); ++it) {
                const auto n = it.value().toInteger();
                if (!validId(it.key()) || n <= 0 || n > maxCounter) return false;
                clock.insert(it.key(), n);
            }
            if (!mergeVersions(row[i], {{v.at(0), author, clock}})) return false;
        }
        if (row[i].size() != field.size()) return false;
    }
    return context(row).size() <= maxActors;
}

QList<QJsonValue> TaskStore::choices(const Versions &versions) {
    QList<QJsonValue> out;
    for (const auto &v : versions) if (!out.contains(v.value)) out.push_back(v.value);
    return out;
}

TaskStore::Field TaskStore::conflict(const Row &row) {
    if (choices(row[Deleted]).size() > 1) return Deleted;
    const auto gone = row[Deleted].first().value.toBool();
    if (gone) {
        // A deletion superseding all observed edits is final; a concurrent
        // unseen edit is a conflict even when it didn't edit the delete field.
        for (int field = Title; field < FieldCount; ++field) {
            if (field == Deleted) continue;
            for (const auto &edit : row[field]) {
                bool observed = false;
                for (const auto &del : row[Deleted]) observed |= includes(del.clock, edit.clock);
                if (!observed) return Deleted;
            }
        }
        return FieldCount;
    }
    for (int field = Title; field < FieldCount; ++field)
        if (field != Deleted && choices(row[field]).size() > 1) return Field(field);
    return FieldCount;
}

QJsonValue TaskStore::current(const Row &row, Field field) {
    if (row[field].isEmpty()) return QJsonValue(qint64(0));
    return row[field].first().value;
}

bool TaskStore::writeField(Row &row, Field field, const QJsonValue &value) const {
    auto next = context(row);
    if (next.value(replica_) >= maxCounter) return false;
    next[replica_] = next.value(replica_) + 1;
    return next.size() <= maxActors && mergeVersions(row[field], {{value, replica_, next}});
}

QVariantList TaskStore::tasks() const {
    QVariantList list;
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) {
        const auto &row = it.value();
        const auto field = conflict(row);
        const auto value = [&row](Field f) { return current(row, f); };
        if (value(Deleted).toBool() && field == FieldCount) continue;
        QVariantMap item{{"id", it.key()}, {"title", value(Title).toString()},
            {"due", value(Due).toString()}, {"done", value(Done).toBool()},
            {"reminder", value(Reminder).toInteger()}, {"draftConflict", field != FieldCount}, {"pending", false}};
        if (field != FieldCount) {
            const auto options = field == Deleted ? QList<QJsonValue>{false, true} : choices(row[field]);
            const auto pick = [&](Field f, int index) { return f == field ? options.at(index) : value(f); };
            QVariantList versions;
            for (int i = 0; i < options.size(); ++i) {
                versions.push_back(QVariantMap{{"title", pick(Title, i).toString()},
                    {"due", pick(Due, i).toString()}, {"done", pick(Done, i).toBool()},
                    {"deleted", pick(Deleted, i).toBool()}, {"reminder", pick(Reminder, i).toInteger()}});
            }
            item.insert("versions", versions);
            item.insert("localTitle", pick(Title, 0).toString());
            item.insert("otherTitle", pick(Title, 1).toString());
            item.insert("localDeleted", pick(Deleted, 0).toBool());
            item.insert("otherDeleted", pick(Deleted, 1).toBool());
            item.insert("conflictField", int(field));
        }
        list.push_back(item);
    }
    return list;
}

QJsonArray TaskStore::exportNearby(const QString &afterId, int limit, bool reminders) const {
    if (!afterId.isEmpty() && !validId(afterId)) return {};
    QJsonArray page;
    const auto count = qBound(1, limit, pageRows);
    qsizetype size = 2;
    for (auto it = rows_.upperBound(afterId); it != rows_.cend() && page.size() < count; ++it) {
        const auto object = encode(it.key(), it.value(), reminders);
        size += 1 + QJsonDocument(object).toJson(QJsonDocument::Compact).size();
        if (size > maxPage) break;
        page.append(object);
    }
    return page;
}

QByteArray TaskStore::nearbyDigest(bool reminders) const {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) {
        hash.addData(QJsonDocument(encode(it.key(), it.value(), reminders)).toJson(QJsonDocument::Compact));
        hash.addData(QByteArrayView("\n", 1));
    }
    return hash.result();
}

bool TaskStore::importNearby(const QJsonArray &page, bool reminders) {
    if (fileName_.isEmpty() || page.size() > pageRows || compact(page).size() > maxPage) return false;
    auto next = rows_;
    QString previous;
    for (const auto &entry : page) {
        QString id;
        Row incoming;
        if (!decode(entry.toObject(), id, incoming, reminders) || id <= previous) return false;
        previous = id;
        const auto it = next.find(id);
        if (it == next.end()) {
            if (next.size() >= maxRows) return false;
            next.insert(id, incoming);
            continue;
        }
        for (int field = 0; field < FieldCount; ++field)
            if (!mergeVersions(it.value()[field], incoming[field])) return false;
        if (context(it.value()).size() > maxActors) return false;
    }
    if (next == rows_) return true;
    const auto before = std::exchange(rows_, std::move(next));
    if (!persist()) {
        rows_ = before;
        showError(tr("Could not save synchronized tasks on this device."));
        return false;
    }
    message_.clear();
    emit changed();
    return true;
}

void TaskStore::showError(const QString &message) {
    if (message_ == message) return;
    message_ = message;
    emit changed();
}

// Keep the alarm projection in the same atomic file as the task update.
// A wake after an edit or deletion always reads the current committed data.
QJsonObject TaskStore::pendingSystemReminders() const {
    QJsonObject pending;
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) {
        const auto &row = it.value();
        const auto due = current(row, Reminder).toInteger();
        if (due && alerted_.value(it.key()) != due && !current(row, Done).toBool()
            && !current(row, Deleted).toBool() && conflict(row) == FieldCount)
            pending.insert(it.key(), due);
    }
    return pending;
}

QString TaskStore::prepareSystemReminderStore() const {
    return persist() ? fileName_ : QString();
}

bool TaskStore::persist() const {
    if (fileName_.isEmpty()) return false;
    const auto parent = QFileInfo(fileName_).absolutePath();
    if (!QDir().mkpath(parent)) return false;
    QJsonArray bucket;
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) bucket.append(encode(it.key(), it.value()));
    QJsonObject delivered;
    for (auto it = alerted_.cbegin(); it != alerted_.cend(); ++it) delivered.insert(it.key(), it.value());
    const auto data = QJsonDocument(QJsonObject{{"version", 1}, {"replica", replica_}, {"rows", bucket},
                                                {"reminded", delivered}, {"pendingSystemReminders", pendingSystemReminders()}})
        .toJson(QJsonDocument::Compact);
    QSaveFile file(fileName_);
    file.setDirectWriteFallback(false);
    return data.size() <= maxFile && file.open(QIODevice::WriteOnly)
        && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && file.write(data) == data.size() && file.commit();
}

void TaskStore::load() {
    QFile file(fileName_);
    if (!file.exists()) return;
    const auto unreadable = [&] {
        rows_.clear();
        fileName_.clear(); // Never overwrite an unreadable or newer-format store.
        message_ = tr("Could not read the private task list on this device.");
    };
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxFile) { unreadable(); return; }
    const auto envelope = QJsonDocument::fromJson(file.readAll()).object();
    const auto id = envelope.value("replica").toString();
    const auto array = envelope.value("rows").toArray();
    if (envelope.value("version").toInt() != 1 || !validId(id)
        || !envelope.value("rows").isArray() || array.size() > maxRows) { unreadable(); return; }
    for (const auto &entry : array) {
        QString taskId;
        Row row;
        if (!decode(entry.toObject(), taskId, row) || rows_.contains(taskId)) { unreadable(); return; }
        rows_.insert(taskId, row);
    }
    replica_ = id;
    const auto delivered = envelope.value("reminded").toObject();
    for (auto it = delivered.constBegin(); it != delivered.constEnd(); ++it)
        if (rows_.contains(it.key()) && validValue(Reminder, it.value()) && it.value().toInteger() > 0)
            alerted_.insert(it.key(), it.value().toInteger());
}

bool TaskStore::update(const QString &id, const Row &row) {
    if (fileName_.isEmpty() || context(row).size() > maxActors) return false;
    const bool existed = rows_.contains(id);
    if (!existed && rows_.size() >= maxRows) {
        showError(tr("This device has reached the private task history limit."));
        return false;
    }
    const auto old = rows_.value(id);
    if (existed && old == row) return true;
    rows_.insert(id, row);
    if (!persist()) {
        if (existed) rows_.insert(id, old); else rows_.remove(id);
        showError(tr("Could not save your task on this device."));
        return false;
    }
    message_.clear();
    emit changed();
    return true;
}

bool TaskStore::save(const QString &id, const QString &title, const QString &due) {
    const auto name = title.trimmed();
    if (name.isEmpty() || !validValue(Title, name) || !validValue(Due, due)) return false;
    if (id.isEmpty()) {
        Row created;
        const Clock stamp{{replica_, 1}};
        created[Title].append({name, replica_, stamp});
        created[Due].append({due, replica_, stamp});
        created[Done].append({false, replica_, stamp});
        created[Deleted].append({false, replica_, stamp});
        return update(newId(), created);
    }
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    if (conflict(row) != FieldCount || row[Deleted].first().value.toBool()) return false;
    if (row[Title].first().value != QJsonValue(name) && !writeField(row, Title, name)) return false;
    if (row[Due].first().value != QJsonValue(due) && !writeField(row, Due, due)) return false;
    return update(id, row);
}

bool TaskStore::saveEdited(const QString &id, const QString &title, const QString &due,
                           const QString &openedTitle, const QString &openedDue) {
    const auto reminder = current(rows_.value(id), Reminder).toInteger();
    return saveWithReminder(id, title, due, reminder, openedTitle, openedDue, reminder);
}

qint64 TaskStore::parseReminder(const QString &localDateTime) const {
    if (localDateTime.isEmpty()) return 0;
    const auto time = QDateTime::fromString(localDateTime, QStringLiteral("yyyy-MM-dd HH:mm"));
    if (!time.isValid() || time.toString(QStringLiteral("yyyy-MM-dd HH:mm")) != localDateTime) return -1;
    const auto stamp = time.toMSecsSinceEpoch();
    return validValue(Reminder, stamp) ? stamp : -1;
}

bool TaskStore::saveWithReminder(const QString &id, const QString &title, const QString &due,
                                 qint64 reminder, const QString &openedTitle,
                                 const QString &openedDue, qint64 openedReminder) {
    const auto name = title.trimmed();
    if (name.isEmpty() || !validValue(Title, name) || !validValue(Due, due)
            || !validValue(Reminder, reminder)) return false;
    if (id.isEmpty()) {
        Row created;
        const Clock stamp{{replica_, 1}};
        created[Title].append({name, replica_, stamp});
        created[Due].append({due, replica_, stamp});
        created[Done].append({false, replica_, stamp});
        created[Deleted].append({false, replica_, stamp});
        if (reminder) created[Reminder].append({reminder, replica_, stamp});
        return update(newId(), created);
    }
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    if (conflict(row) != FieldCount || row[Deleted].first().value.toBool()) {
        showError(tr("This task changed while you were editing. Reopen it before saving."));
        return false;
    }
    const auto currentTitle = current(row, Title).toString(), currentDue = current(row, Due).toString();
    const auto currentReminder = current(row, Reminder).toInteger();
    const bool titleTouched = name != openedTitle, dueTouched = due != openedDue;
    const bool reminderTouched = reminder != openedReminder;
    if ((titleTouched && currentTitle != openedTitle && currentTitle != name)
        || (dueTouched && currentDue != openedDue && currentDue != due)
        || (reminderTouched && currentReminder != openedReminder && currentReminder != reminder)) {
        showError(tr("This field changed on another device. Close and reopen the editor to review it."));
        return false;
    }
    if (titleTouched && name != currentTitle && !writeField(row, Title, name)) return false;
    if (dueTouched && due != currentDue && !writeField(row, Due, due)) return false;
    if (reminderTouched && reminder != currentReminder && !writeField(row, Reminder, reminder)) return false;
    return update(id, row);
}

QStringList TaskStore::dueReminders(qint64 now) const {
    QStringList result;
    for (auto it = rows_.cbegin(); it != rows_.cend(); ++it) {
        const auto &row = it.value();
        const auto due = current(row, Reminder).toInteger();
        if (!due || due > now || due < now - reminderGrace || alerted_.value(it.key()) == due
                || current(row, Done).toBool() || current(row, Deleted).toBool()
                || conflict(row) != FieldCount) continue;
        result.append(it.key());
    }
    return result;
}

QStringList TaskStore::takeDueReminders(qint64 now,
        const std::function<bool(const QString &, qint64)> &alreadyDelivered) {
    QStringList result;
    const auto previous = alerted_;
    for (const auto &id : dueReminders(now)) {
        const auto due = current(rows_.constFind(id).value(), Reminder).toInteger();
        alerted_.insert(id, due);
        if (!alreadyDelivered || !alreadyDelivered(id, due)) result.append(id);
    }
    if (alerted_ == previous || persist()) return result;
    alerted_ = previous;
    return {};
}

bool TaskStore::setDone(const QString &id, bool done) {
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    if (conflict(row) != FieldCount || row[Deleted].first().value.toBool()) return false;
    if (row[Done].first().value == QJsonValue(done)) return true;
    return writeField(row, Done, done) && update(id, row);
}

bool TaskStore::erase(const QString &id) {
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    if (conflict(row) != FieldCount || row[Deleted].first().value.toBool()) return false;
    // Keep a tombstone: a linked device might have already received this task.
    return writeField(row, Deleted, true) && update(id, row);
}

bool TaskStore::resolve(const QString &id, bool first) {
    return resolveChoice(id, first ? 0 : 1);
}

bool TaskStore::resolveChoice(const QString &id, int choice) {
    if (!rows_.contains(id)) return false;
    auto row = rows_.value(id);
    const auto field = conflict(row);
    if (field == FieldCount || choice < 0) return false;
    const auto options = field == Deleted ? QList<QJsonValue>{false, true} : choices(row[field]);
    if (choice >= options.size()) return false;
    return writeField(row, field, options.at(choice)) && update(id, row);
}

void TaskStore::importLegacy(AccountClient *account) {
    // Migrate only the cache for the profile that was already active on this
    // installation. Do not scan caches for other accounts or call the service.
    if (!account || !account->authenticated() || account->root_.isEmpty() || fileName_.isEmpty()
            || QFileInfo::exists(fileName_)) return;
    const auto ns = (account->serviceUrl() + QStringLiteral("|") + account->accountId()).toUtf8();
    const auto hash = QCryptographicHash::hash(ns, QCryptographicHash::Sha256);
    QFile file(account->root_ + "/private-tasks/" + QString::fromLatin1(hash.toHex()) + ".json");
    if (!file.exists()) return;
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) {
        showError(tr("The older private task cache could not be read; it was left unchanged."));
        return;
    }
    const auto old = QJsonDocument::fromJson(file.readAll());
    if (!old.isArray() || old.array().size() > maxRows) {
        showError(tr("The older private task cache could not be read; it was left unchanged."));
        return;
    }
    // Both installations derive the same author for already-reconciled
    // revisions. Dirty offline edits still receive a local replica ID.
    auto uuidBytes = hash.left(16);
    uuidBytes[6] = char((quint8(uuidBytes[6]) & 0x0f) | 0x50);
    uuidBytes[8] = char((quint8(uuidBytes[8]) & 0x3f) | 0x80);
    const auto legacyAuthor = QUuid::fromRfc4122(uuidBytes).toString(QUuid::WithoutBraces);
    using Values = std::array<QJsonValue, Reminder>;
    const auto read = [](const QJsonObject &obj, const QString &id, qint64 &revision, Values &values) {
        if (obj.value("id").toString() != id) return false;
        revision = obj.value("revision").toInteger(-1);
        if (revision < 0 || revision > maxCounter) return false;
        QString due;
        if (!obj.value("due_utc_ms").isNull()) {
            const auto time = obj.value("due_utc_ms").toInteger(-1);
            if (time < -62135596800000LL || time > 253402214400000LL || time % 86400000) return false;
            due = QDateTime::fromMSecsSinceEpoch(time, QTimeZone::UTC).date().toString(Qt::ISODate);
        }
        values = {obj.value("title"), due, obj.value("done"), obj.value("deleted")};
        for (int i = 0; i < Reminder; ++i) if (!validValue(Field(i), values[i])) return false;
        return true;
    };
    QMap<QString, Row> copied;
    for (const auto &entry : old.array()) {
        const auto wrapper = entry.toObject();
        const auto base = wrapper.value("base").toObject(), draft = wrapper.value("draft").toObject();
        const auto id = base.value("id").toString();
        Values baseFields, draftFields, otherFields;
        qint64 baseRev = 0, draftRev = 0, otherRev = 0;
        const bool remote = wrapper.contains("other");
        if (!validId(id) || copied.contains(id) || !read(base, id, baseRev, baseFields)
            || !read(draft, id, draftRev, draftFields)
            || (remote && (!read(wrapper.value("other").toObject(), id, otherRev, otherFields)
                            || otherRev <= baseRev))) {
            showError(tr("The older private task cache could not be read; it was left unchanged."));
            return;
        }
        Row row;
        for (int i = 0; i < Reminder; ++i) {
            if (baseRev > 0) row[i].append({baseFields[i], legacyAuthor, {{legacyAuthor, baseRev}}});
            if (baseRev <= 0 || draftFields[i] != baseFields[i]) {
                Clock edit{{replica_, 1}};
                if (baseRev > 0) edit.insert(legacyAuthor, baseRev);
                if (!mergeVersions(row[i], {{draftFields[i], replica_, edit}})) return;
            }
            if (remote && otherFields[i] != baseFields[i]
                && !mergeVersions(row[i], {{otherFields[i], legacyAuthor, {{legacyAuthor, otherRev}}}})) return;
        }
        copied.insert(id, row);
    }
    rows_ = std::move(copied);
    if (!persist()) {
        rows_.clear();
        showError(tr("The older tasks could not be copied; their original cache was left unchanged."));
    }
}
