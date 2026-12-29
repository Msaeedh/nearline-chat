#pragma once
#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QSqlDatabase>
#include <QVariantList>

namespace NearlineAccountIdentity {
struct Device {
    QString id;
    QByteArray pin;
    bool valid() const;
    bool operator==(const Device &other) const { return id == other.id && pin == other.pin; }
    bool operator!=(const Device &other) const { return !(*this == other); }
};
struct Pair {
    Device device;
    QString type;
    QByteArray scope;
};
QString principal(const Device &anchor);
QString unknownPeerPrincipal(const Device &origin, const QString &peerId);
QString conversation(const QString &account, const QString &remote);
QString scopeProof(const Pair &pair);
QString recordKey(const QString &origin, const QString &peer, const QString &message, bool outgoing);

// Input must come from an authenticated pairing roster, never discovery or
// a display name. Phone ownership is ambiguous unless exactly one PC is linked
// or the user selected a verified PC. No incidental cross-PC account union.
class Membership {
public:
    static Membership resolve(const Device &self, const QString &type,
                              const QList<Pair> &verifiedPairs, const QString &preferredPc = {});
    QString account() const { return principal(owner_); }
    Device self() const { return self_; }
    Device owner() const { return owner_; }
    bool allows(const Device &device, const QByteArray &scope) const;
    Pair pair(const QString &id) const { return members_.value(id); }
    bool ownGroup(const Device &device) const;
private:
    Device self_, owner_;
    QHash<QString, Pair> members_;
};

// Immutable-source historical index. Only verified evidence can promote a
// device-specific alias to the owner principal. Underlying chat rows do not
// move; prior conversation aliases remain queryable. No text or files stored.
struct Observation {
    Device origin;                 // exact original sender/receiver installation
    QString peerId;
    QByteArray peerPin;            // empty if no historical authenticated peer proof
    QString message;
    bool outgoing = false;
    QString accountPrincipal;
    Device remoteOwner;           // present only for authenticated reciprocal group proof
    QByteArray pairingScope;      // only on verified live reassertion by origin
    bool sourceProven = false;
};
class Index {
public:
    enum class Route { Unavailable, LocalAuthority, PairedOriginRequired };
    explicit Index(QString path, int maxRecords = 0);
    ~Index();
    Index(const Index &) = delete;
    Index &operator=(const Index &) = delete;
    bool healthy() const { return healthy_; }
    QString lastError() const { return error_; }
    bool observe(const Observation &observation);
    QJsonObject entry(const QString &key) const;
    QVariantList conversations() const;
    // Route to the exact original peer/origin, never to an account alias.
    Route route(const QString &key, const Membership &current, const QByteArray &livePeerPin) const;
private:
    bool openDatabase(const QString &path);
    void closeDatabase();
    bool migrateLegacy();
    bool verifyDatabase() const;
    bool finishMigration() const;
    bool commit(const QString &key,const QJsonObject &prior,const QJsonObject &next);
    bool fail(const QString &reason) const;
    bool invalidate(const QString &reason) const;
    QString path_, connection_;
    mutable QString error_;
    int maxRecords_;
    mutable bool healthy_ = true;
    QSqlDatabase db_;
};
} // namespace NearlineAccountIdentity
