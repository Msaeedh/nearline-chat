#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonValue>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <array>
#include <functional>

class AccountClient;

// GUI-thread store with no network calls. Only an authenticated, locally paired
// transport may call the Nearby export/import API.
class TaskStore final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool authenticated READ authenticated CONSTANT)
public:
    explicit TaskStore(AccountClient *legacyAccount, QObject *parent = nullptr);
    explicit TaskStore(const QString &localFile, QObject *parent = nullptr);

    QVariantList tasks() const;
    QString message() const { return message_; }
    bool authenticated() const { return true; }  // QML compatibility; no sign-in is required.

    // Each complete row stays within this reply page. Fetch next using the
    // last row's "id" as the exclusive cursor. Empty means end, not deletion.
    QJsonArray exportNearby(const QString &afterId = {}, int limit = 3, bool reminders = true) const;
    bool importNearby(const QJsonArray &rows, bool reminders = true);
    QByteArray nearbyDigest(bool reminders = true) const;
    QStringList dueReminders(qint64 now) const;
    QStringList takeDueReminders(qint64 now,
        const std::function<bool(const QString &, qint64)> &alreadyDelivered = {});
    QString prepareSystemReminderStore() const;
    Q_INVOKABLE qint64 parseReminder(const QString &localDateTime) const;
    Q_INVOKABLE bool saveWithReminder(const QString &id, const QString &title, const QString &due,
                                     qint64 reminder, const QString &openedTitle,
                                     const QString &openedDue, qint64 openedReminder);

    Q_INVOKABLE bool save(const QString &id, const QString &title, const QString &due);
    Q_INVOKABLE bool saveEdited(const QString &id, const QString &title, const QString &due,
                                 const QString &openedTitle, const QString &openedDue);
    Q_INVOKABLE bool setDone(const QString &id, bool done);
    Q_INVOKABLE bool erase(const QString &id);
    Q_INVOKABLE bool resolve(const QString &id, bool first);
    Q_INVOKABLE bool resolveChoice(const QString &id, int choice);
signals:
    void changed();
private:
    using Clock = QMap<QString, qint64>;
    enum Field { Title, Due, Done, Deleted, Reminder, FieldCount };
    struct Variant {
        QJsonValue value;
        QString author;
        Clock clock;
        bool operator==(const Variant &o) const {
            return value == o.value && author == o.author && clock == o.clock;
        }
    };
    using Versions = QList<Variant>;
    using Row = std::array<Versions, FieldCount>;
    static bool validId(const QString &id);
    static bool validValue(Field field, const QJsonValue &value);
    static bool includes(const Clock &newer, const Clock &older);
    static Clock joined(Clock a, const Clock &b);
    static Clock context(const Row &row);
    static bool mergeVersions(Versions &versions, const Versions &incoming);
    static QJsonObject encode(const QString &id, const Row &row, bool reminders = true);
    static bool decode(const QJsonObject &object, QString &id, Row &row, bool reminders = true);
    static QJsonValue current(const Row &row, Field field);
    static Field conflict(const Row &row);
    static QList<QJsonValue> choices(const Versions &versions);
    bool writeField(Row &row, Field field, const QJsonValue &value) const;
    void load();
    void importLegacy(AccountClient *account);
    QJsonObject pendingSystemReminders() const;
    bool persist() const;
    bool update(const QString &id, const Row &row);
    void showError(const QString &message);
    QString fileName_;
    QString replica_;
    QString message_;
    QMap<QString, Row> rows_;
    QMap<QString, qint64> alerted_;
};
