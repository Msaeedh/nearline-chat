#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>

class QThread;

// Portable, opt-in backup. This deliberately does not clone a device identity.
class AccountBackup final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool previewReady READ previewReady NOTIFY changed)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString summary READ summary NOTIFY changed)
    Q_PROPERTY(QStringList roomsToRejoin READ roomsToRejoin NOTIFY changed)
public:
    explicit AccountBackup(QString startupStatus = {}, QObject *parent = nullptr);
    ~AccountBackup() override;

    bool busy() const { return thread_ != nullptr; }
    bool previewReady() const { return !staged_.isEmpty(); }
    bool pending() const;
    QString status() const { return status_; }
    QString summary() const { return summary_; }
    QStringList roomsToRejoin() const;

    Q_INVOKABLE void exportBackup(const QUrl &destination, const QString &password);
    Q_INVOKABLE void previewBackup(const QUrl &source, const QString &password);
    Q_INVOKABLE void cancelPreview();
    Q_INVOKABLE bool confirmRestore();
    Q_INVOKABLE void cancelPendingRestore();

    // Run after acquiring single-instance ownership, before loading settings or chat services.
    static QString restoreOnStartup();
    // Load the imported archive only after authentication to exactly the same account/service.
    static void adoptAccountJournal(const QString &accountRoot, const QString &service,
                                    const QString &accountId, const QString &journalDirectory);
signals:
    void changed();

private:
    void start(const QUrl &url, const QString &password, bool importing);
    QString staged_;
    QString status_;
    QString summary_;
    QThread *thread_ = nullptr;
};
