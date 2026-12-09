#pragma once

#include <QObject>
#include <QHash>
#include <QTimer>
#include <QJsonObject>
#include <QVariantList>
#include "taskmerge.h"

class AccountClient;

class TaskStore final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool authenticated READ authenticated NOTIFY changed)
public:
    explicit TaskStore(AccountClient *account, QObject *parent = nullptr);
    QVariantList tasks() const;
    QString message() const { return message_; }
    bool authenticated() const;
    Q_INVOKABLE bool save(const QString &id, const QString &title, const QString &due);
    Q_INVOKABLE bool setDone(const QString &id, bool done);
    Q_INVOKABLE bool erase(const QString &id);
    Q_INVOKABLE bool resolve(const QString &id, bool keepMine);
signals:
    void changed();
private:
    using Task = nearline::tasks::Task;
    struct Row { Task base, draft; std::optional<Task> other; bool dirty = false, restore = false; };
    static QJsonObject encode(const Task &task);
    static std::optional<Task> decode(const QJsonObject &object);
    static QString dueDate(const Task &task);
    void refreshIdentity();
    void cycle();
    bool adopt(const Task &incoming);
    void load();
    bool persist();
    bool update(const QString &id, const Row &row);
    QString fileName_;
    QString namespace_;
    QString message_;
    AccountClient *account_;
    QHash<QString, Row> rows_;
    QTimer pulse_;
    qint64 nextRequestAt_ = 0;
    QString inFlight_;
};
