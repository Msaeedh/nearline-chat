#pragma once
#include "accountidentityindex.h"
#include <QJsonObject>
#include <QString>

namespace NearlineMembershipEvidence {
using NearlineAccountIdentity::Device;
using NearlineAccountIdentity::Membership;
constexpr qint64 LifetimeMs = 24LL*60*60*1000;
struct Verified {
    Device owner, member;
    QString account, scopeCommitment;
    qint64 issued = 0, expires = 0;
    bool valid() const { return owner.valid()&&member.valid()&&!account.isEmpty()&&expires>issued; }
};
// Issue only after the actual paired TLS transport has identified member.
// Scope must come from the verified reciprocal roster, not the network input.
QJsonObject issue(const Membership &owner,const Device &member,const QByteArray &scope,qint64 now);
// expectedOwner must originate from caller's independent trusted owner pin;
// liveMember must originate from fresh authenticated member transport.
// A validated assertion is historical grouping evidence only, not a TLS pin,
// pairing authorization or permission grant.
Verified verify(const QJsonObject &credential,const Device &expectedOwner,const Device &liveMember,
                qint64 now,const QString &expectedScopeCommitment = {});
// Receiver stores only the credential for its own current member scope. A
// revoked/changed local pairing immediately makes load() return empty.
bool saveForMember(const QString &path,const QJsonObject &credential,const Membership &current,
                   const Device &authenticatedOwner,const QByteArray &scope,qint64 now);
QJsonObject loadForMember(const QString &path,const Membership &current,qint64 now);
}
