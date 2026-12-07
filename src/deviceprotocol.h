#pragma once

#include "messageactivity.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <functional>

// In-memory protocol for one invite-only, device-hosted room. The HTTP transport
// owns address restrictions, deadlines and per-request byte bounds. All calls to
// this class must use the same event-loop thread.
class DeviceProtocol final {
public:
    using Response = QPair<int, QJsonObject>;
    using Clock = std::function<qint64()>;

    DeviceProtocol(QString room, QString token, Clock clock = {}, QString owner = {});
    void setInitialRoomOptions(const QJsonObject &options);
    QJsonObject roomOptions() const;
    Response handle(const QByteArray &path, const QJsonObject &body);
    static constexpr bool voiceSupported() { return true; }

private:
    struct Member {
        QByteArray keyHash;
        QString name;
        qint64 seen = 0;
        qint64 voicePoll = -100'000;
        qint64 dial = -100'000;
        qint64 deliveredThrough = 0;
        bool fileChunks = false;
        QString photo, appVersion;
    };
    struct Message {
        QJsonObject value;
        qint64 time;
        qint64 seq;
        qsizetype size;
        QString recipient;
    };
    struct Recent {
        qint64 time;
        QString recipient;
    };
    struct FileTransfer {
        QString sender, transfer, name;
        qint64 bytes;
        qint64 nextIndex;
        qint64 touched;
    };
    struct Frame {
        QByteArray pcm;
        qint64 time;
    };
    struct Call {
        QString mode, caller, offerId;
        QHash<QString, qint64> participants;
        QHash<QString, QHash<QString, QList<Frame>>> audio;
        qint64 created;
        bool active;
    };

    QJsonObject administer(const QJsonValue &value, const QString &identity, const QByteArray &key, bool owner, qint64 now);
    Response sync(const QJsonObject &body, const QString &identity, const QByteArray &key, qint64 now);

    Response voice(const QJsonObject &body, const QString &identity, const QByteArray &key, qint64 now);
    void trim(qint64 now);
    void clearParticipant(Call &call, const QString &identity);
    int callFor(const QString &identity) const;
    int groupCall() const;
    QByteArray exchangePcm(Call &call, const QString &identity, const QByteArray &pcm, qint64 now);
    bool online(const QString &identity, qint64 now) const;

    struct ManagedInvite { QString id; qint64 expires; bool once, used; };
    struct AdminResult { qint64 time; QJsonObject result; };
    QHash<QByteArray, ManagedInvite> invites_;
    QHash<QByteArray, QSet<QByteArray>> grants_;
    QHash<QString, QByteArray> moderators_;
    QSet<QString> owners_;
    QSet<QByteArray> kicked_;
    QHash<QString, QJsonObject> roomPins_;
    QHash<QByteArray, AdminResult> adminResults_;
    struct RoomEdit { qint64 time; QString recipient; QJsonObject data; };
    QHash<QString, RoomEdit> roomEdits_;

    QString invitePrefix_;
    QString room_;
    const QByteArray secretHash_;
    const QByteArray ownerHash_;
    QString title_, description_;
    bool voiceNotes_ = false, groupCalls_ = true;
    Clock clock_;
    QElapsedTimer elapsed_;
    qint64 seq_ = 0;
    qsizetype queueSize_ = 0;
    QHash<QString, Member> members_;
    QList<Message> queue_;
    QHash<QString, Recent> recent_;
    MessageActivity messageActivity_;
    QHash<QString, FileTransfer> files_;
    QList<Call> calls_;
};
