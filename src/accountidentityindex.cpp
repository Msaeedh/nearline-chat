#include "accountidentityindex.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlQuery>
#include <QSqlError>
#include <QLockFile>
#include <QSet>
#include <QUuid>

namespace NearlineAccountIdentity {
namespace {
bool uuid(const QString &id) {
    return id.size() == 36 && !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}
bool hashId(const QString &id) {
    static const QRegularExpression hex(QStringLiteral("^[a-f0-9]{64}$"));
    return hex.match(id).hasMatch();
}
QString digest(const QByteArray &tag, const QByteArray &data) {
    return QString::fromLatin1(QCryptographicHash::hash(tag + '\0' + data, QCryptographicHash::Sha256).toHex());
}
QString pinString(const QByteArray &pin) { return QString::fromLatin1(pin.toHex()); }
Device storedDevice(const QJsonObject &row, const QString &field) {
    return {row.value(field).toString(), QByteArray::fromHex(row.value(field+"Pin").toString().toLatin1())};
}
constexpr qsizetype maxBytes = 32 * 1024 * 1024;
void appendAlias(QJsonObject &entry, const QString &previous, const QString &next) {
    if (previous == next || !hashId(previous)) return;
    auto aliases = entry.value("aliases").toArray();
    if (!aliases.contains(previous)) aliases.append(previous);
    entry["aliases"] = aliases;
}
bool validEntry(const QString &key, const QJsonObject &entry) {
    const auto origin = storedDevice(entry,"origin");
    const auto remote = entry.value("peer").toString();
    const auto message = entry.value("message").toString();
    const auto pin = entry.value("peerPin").toString();
    const auto scope = entry.value("scope").toString();
    const auto local = entry.value("account").toString();
    const auto remotePrincipal = entry.value("remote").toString();
    if (!origin.valid() || !uuid(remote) || !uuid(message) || !entry.value("outgoing").isBool()
        || key != recordKey(origin.id, remote,message,entry.value("outgoing").toBool())
        || (!pin.isEmpty() && !hashId(pin)) || (!scope.isEmpty() && !hashId(scope))
        || !hashId(local) || !hashId(remotePrincipal) || entry.value("conversation").toString() != conversation(local,remotePrincipal)
        || !entry.value("aliases").isArray() || entry.value("aliases").toArray().size() > 8) return false;
    const auto owner = storedDevice(entry,"remoteOwner");
    if ((!entry.value("remoteOwner").toString().isEmpty() || !entry.value("remoteOwnerPin").toString().isEmpty())
        && (!owner.valid() || principal(owner)!=remotePrincipal || owner.id==remote || pin.isEmpty())) return false;
    for (const auto &alias : entry.value("aliases").toArray())
        if (!hashId(alias.toString())) return false;
    return true;
}
}
bool Device::valid() const { return uuid(id) && pin.size()==32; }
QString principal(const Device &anchor) {
    return anchor.valid() ? digest("Nearline principal v1",anchor.id.toUtf8()+anchor.pin) : QString{};
}
QString unknownPeerPrincipal(const Device &origin, const QString &peerId) {
    return origin.valid() && uuid(peerId)
        ? digest("Nearline unverified archive v1",origin.id.toUtf8()+origin.pin+peerId.toUtf8()) : QString{};
}
QString conversation(const QString &account, const QString &remote) {
    return hashId(account) && hashId(remote) ? digest("Nearline conversation v1",account.toLatin1()+remote.toLatin1()) : QString{};
}
QString scopeProof(const Pair &pair) {
    return pair.device.valid() && pair.scope.size()==32
        ? digest("Nearline routing scope v1",pair.device.id.toUtf8()+pair.device.pin+pair.scope) : QString{};
}
QString recordKey(const QString &origin, const QString &peer, const QString &message, bool outgoing) {
    return uuid(origin)&&uuid(peer)&&uuid(message)
        ? digest("Nearline source record v1",origin.toUtf8()+peer.toUtf8()+message.toUtf8()+(outgoing?"1":"0")) : QString{};
}
Membership Membership::resolve(const Device &self, const QString &type,
        const QList<Pair> &pairs, const QString &preferredPc) {
    Membership result;
    if (!self.valid() || (type!="pc" && type!="phone")) return result;
    result.self_=result.owner_=self;
    QHash<QString,Pair> unique;
    QSet<QString> invalid;
    for (const auto &pair : pairs) {
        if (!pair.device.valid() || pair.device.id==self.id || pair.device.pin==self.pin || pair.scope.size()!=32
            || pair.type!=(type=="pc"?"phone":"pc")) continue;
        if (unique.contains(pair.device.id) && scopeProof(unique.value(pair.device.id))!=scopeProof(pair))
            invalid.insert(pair.device.id);
        else unique.insert(pair.device.id,pair);
    }
    for (const auto &id:invalid) unique.remove(id);
    // Two transport UUIDs using the same certificate are ambiguous.
    QHash<QByteArray,QString> pins;
    invalid.clear();
    for (const auto &p:unique) {
        if (pins.contains(p.device.pin)) { invalid.insert(p.device.id); invalid.insert(pins.value(p.device.pin)); }
        else pins.insert(p.device.pin,p.device.id);
    }
    for (const auto &id:invalid) unique.remove(id);
    if(type=="pc") result.members_=unique;
    else {
        const auto match = unique.contains(preferredPc) ? preferredPc : preferredPc.isEmpty()&&unique.size()==1 ? unique.constBegin().key() : QString{};
        if (!match.isEmpty()) { result.owner_=unique.value(match).device; result.members_.insert(match,unique.value(match)); }
    }
    return result;
}
bool Membership::allows(const Device &device, const QByteArray &scope) const {
    const auto p=members_.value(device.id);
    return device.valid() && scope.size()==32 && p.device==device && p.scope==scope;
}
bool Membership::ownGroup(const Device &device) const {
    return device.valid() && (device==self_ || members_.value(device.id).device==device);
}

namespace {
QByteArray identityBytes(const QJsonObject &entry) { return QJsonDocument(entry).toJson(QJsonDocument::Compact); }
bool sqlRun(const QSqlDatabase &db,const QString &sql) { QSqlQuery query(db);return query.exec(sql); }
QString legacyDigest(const QByteArray &bytes) { return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()); }
bool legacyContents(const QString &path,QByteArray &bytes,QJsonObject &entries) {
    if(!QFileInfo::exists(path))return !QFileInfo(path).isSymLink();
    QFile file(path);
    if(QFileInfo(path).isSymLink()||!file.open(QIODevice::ReadOnly)||file.size()>maxBytes)return false;
    bytes=file.readAll();QJsonParseError err;
    const auto root=QJsonDocument::fromJson(bytes,&err).object();
    if(err.error!=QJsonParseError::NoError||root.value("version").toInt()!=1||!root.value("records").isObject())return false;
    entries=root.value("records").toObject();
    for(auto it=entries.begin();it!=entries.end();++it)if(!validEntry(it.key(),it.value().toObject()))return false;
    return true;
}
}
Index::Index(QString path,int maxRecords):path_(std::move(path)),maxRecords_(maxRecords) {
    if(path_.isEmpty()||maxRecords_<0||!QDir().mkpath(QFileInfo(path_).absolutePath())){invalidate("Identity index storage unavailable");return;}
    QLockFile lock(path_+".identity-migration.lock");
    if(!lock.tryLock(3000)){invalidate("Identity migration is already running");return;}
    const auto final=path_+".sqlite3",stage=final+".migrating",marker=path_+".migrated";
    if(QFileInfo(final).isSymLink()||QFileInfo(marker).isSymLink()){invalidate("Unexpected identity storage link");return;}
    if(!QFileInfo::exists(final)){
        if(QFileInfo::exists(marker)){invalidate("Migrated identity index missing; stale JSON will not be restored");return;}
        // Only our private staging files are replaceable. Original JSON remains intact.
        for(const auto &suffix:QStringList{"","-journal","-wal","-shm"}){
            const auto part=stage+suffix;if(QFileInfo(part).isSymLink()||(QFileInfo::exists(part)&&!QFile::remove(part))){invalidate("Identity migration stage unavailable");return;}
        }
        if(!openDatabase(stage)||!migrateLegacy()||!verifyDatabase()){healthy_=false;closeDatabase();return;}
        closeDatabase();
        if(!QFile::rename(stage,final)){invalidate("Identity atomic migration switch failed");return;}
    }
    if(!openDatabase(final)||!verifyDatabase()||!finishMigration()){healthy_=false;closeDatabase();return;}
    {
        QSqlQuery mode(db_);
        if(!mode.exec("PRAGMA journal_mode=WAL")||!mode.next()||mode.value(0).toString().toLower()!="wal"){
            invalidate("Identity WAL unavailable");return;
        }
    }
    if(!sqlRun(db_,"PRAGMA synchronous=FULL")||!sqlRun(db_,"PRAGMA secure_delete=ON"))invalidate("Identity durability settings failed");
}
Index::~Index(){closeDatabase();}
bool Index::openDatabase(const QString &path){
    connection_=QUuid::createUuid().toString();
    db_=QSqlDatabase::addDatabase("QSQLITE",connection_);db_.setDatabaseName(path);db_.setConnectOptions("QSQLITE_BUSY_TIMEOUT=3000");
    if(!db_.open())return invalidate("SQLite identity index open failed: "+db_.lastError().text());
    if(!QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::WriteOwner))return invalidate("Identity index permissions failed");
    if(!sqlRun(db_,"PRAGMA synchronous=FULL")||!sqlRun(db_,"PRAGMA secure_delete=ON"))return invalidate("Identity durability settings failed");
    return true;
}
void Index::closeDatabase(){if(!connection_.isEmpty()){db_.close();db_=QSqlDatabase();QSqlDatabase::removeDatabase(connection_);connection_.clear();}}
bool Index::fail(const QString &reason)const{error_=reason;return false;}
bool Index::invalidate(const QString &reason)const{healthy_=false;return fail(reason);}
bool Index::migrateLegacy(){
    QByteArray bytes;QJsonObject entries;
    if(!legacyContents(path_,bytes,entries)||(maxRecords_&&entries.size()>maxRecords_))return invalidate("Invalid or oversized legacy identity index");
    if(!db_.transaction())return invalidate("Identity migration transaction unavailable");
    auto rollback=[&]{db_.rollback();return invalidate("Identity migration transaction failed");};
    if(!sqlRun(db_,"CREATE TABLE meta(k TEXT PRIMARY KEY NOT NULL,v TEXT NOT NULL)")||
       !sqlRun(db_,"CREATE TABLE identities(k TEXT PRIMARY KEY NOT NULL,row BLOB NOT NULL) WITHOUT ROWID"))return rollback();
    QSqlQuery meta(db_);meta.prepare("INSERT INTO meta VALUES(?,?)");
    for(const auto &field:QList<QPair<QString,QString>>{{"schema","1"},{"legacyDigest",legacyDigest(bytes)}}){meta.bindValue(0,field.first);meta.bindValue(1,field.second);if(!meta.exec())return rollback();}
    QSqlQuery insert(db_);insert.prepare("INSERT INTO identities VALUES(?,?)");
    for(auto it=entries.begin();it!=entries.end();++it){insert.bindValue(0,it.key());insert.bindValue(1,identityBytes(it.value().toObject()));if(!insert.exec())return rollback();}
    QSqlQuery verify(db_);verify.setForwardOnly(true);
    if(!verify.exec("SELECT k,row FROM identities ORDER BY k"))return rollback();
    qsizetype count=0;
    while(verify.next()){
        const auto key=verify.value(0).toString();
        if(!entries.contains(key)||QJsonDocument::fromJson(verify.value(1).toByteArray()).object()!=entries.value(key).toObject())return rollback();
        ++count;
    }
    if(verify.lastError().isValid()||count!=entries.size())return rollback();
    if(!db_.commit())return rollback();
    return true;
}
bool Index::verifyDatabase()const{
    QSqlQuery q(db_);if(!q.exec("PRAGMA quick_check")||!q.next()||q.value(0).toString()!="ok")return invalidate("Identity integrity check failed");
    if(!q.exec("SELECT v FROM meta WHERE k='schema'")||!q.next()||q.value(0).toString()!="1")return invalidate("Unknown identity index schema");
    if(!q.exec("SELECT v FROM meta WHERE k='legacyDigest'")||!q.next()||!hashId(q.value(0).toString()))return invalidate("Identity migration provenance missing");
    if(!q.exec("SELECT COUNT(*) FROM identities")||!q.next()||(maxRecords_&&q.value(0).toLongLong()>maxRecords_))return invalidate("Invalid or oversized identity index");
    q.finish();q.setForwardOnly(true);
    if(!q.exec("SELECT k,row FROM identities"))return invalidate("Identity rows unavailable");
    while(q.next())if(!validEntry(q.value(0).toString(),QJsonDocument::fromJson(q.value(1).toByteArray()).object()))return invalidate("Invalid source record identity");
    if(q.lastError().isValid())return invalidate("Identity scan failed");
    return true;
}
bool Index::finishMigration()const{
    const auto marker=path_+".migrated";
    if(QFileInfo::exists(marker)){QFile f(marker);if(!f.open(QIODevice::ReadOnly)||f.readAll()!="sqlite-v1")return invalidate("Identity migration marker invalid");return true;}
    // Crash after rename but before marker: confirm exact legacy source, never
    // accept a structurally valid but different database or stale backup.
    QByteArray bytes;QJsonObject entries;QSqlQuery q(db_);
    if(!legacyContents(path_,bytes,entries)||!q.exec("SELECT v FROM meta WHERE k='legacyDigest'")||!q.next()||q.value(0).toString()!=legacyDigest(bytes))return invalidate("Identity migration source changed");
    q.finish();q.setForwardOnly(true);if(!q.exec("SELECT k,row FROM identities"))return invalidate("Identity migration rows unavailable");
    qsizetype count=0;while(q.next()){const auto key=q.value(0).toString();if(!entries.contains(key)||QJsonDocument::fromJson(q.value(1).toByteArray()).object()!=entries.value(key).toObject())return invalidate("Identity migration row mismatch");++count;}
    if(q.lastError().isValid()||count!=entries.size())return invalidate("Identity migration count mismatch");
    QSaveFile f(marker);f.setDirectWriteFallback(false);
    if(!f.open(QIODevice::WriteOnly)||!f.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)||f.write("sqlite-v1")!=9||!f.commit())return invalidate("Cannot commit identity migration marker");
    return true;
}
QJsonObject Index::entry(const QString &key)const{
    if(!healthy_||!hashId(key))return {};
    QSqlQuery q(db_);q.prepare("SELECT row FROM identities WHERE k=?");q.addBindValue(key);
    if(!q.exec()){invalidate("Identity lookup failed");return {};}
    if(!q.next()){if(q.lastError().isValid())invalidate("Identity lookup failed");return {};}
    const auto row=QJsonDocument::fromJson(q.value(0).toByteArray()).object();
    if(!validEntry(key,row)){invalidate("Invalid source record identity");return {};}
    return row;
}
bool Index::commit(const QString &key,const QJsonObject &prior,const QJsonObject &next){
    if(!healthy_||!validEntry(key,next))return false;
    if(!sqlRun(db_,"BEGIN IMMEDIATE"))return fail("Identity write transaction unavailable");
    auto rollback=[&](const QString &why){sqlRun(db_,"ROLLBACK");return fail(why);};
    if(entry(key)!=prior||!healthy_)return rollback("Identity record changed before commit");
    if(prior.isEmpty()&&maxRecords_){QSqlQuery count(db_);if(!count.exec("SELECT COUNT(*) FROM identities")||!count.next()||count.value(0).toLongLong()>=maxRecords_)return rollback("Identity index capacity reached");}
    QSqlQuery q(db_);q.prepare("INSERT INTO identities(k,row) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET row=excluded.row");q.addBindValue(key);q.addBindValue(identityBytes(next));
    if(!q.exec()||!sqlRun(db_,"COMMIT"))return rollback("Identity index commit failed");
    error_.clear();return true;
}
bool Index::observe(const Observation &o){
    if(!healthy_)return false;
    const auto key=recordKey(o.origin.id,o.peerId,o.message,o.outgoing);
    if(key.isEmpty()||!o.origin.valid()||!hashId(o.accountPrincipal)
       ||(!o.peerPin.isEmpty()&&o.peerPin.size()!=32)
       ||(!o.pairingScope.isEmpty()&&(!o.sourceProven||o.pairingScope.size()!=32))
       ||(o.remoteOwner.valid()&&o.peerPin.size()!=32))return fail("Invalid historical identity evidence");
    auto prior=entry(key);
    if(!healthy_)return false;
    if(!prior.isEmpty() && storedDevice(prior,"origin")!=o.origin)return fail("Original device certificate conflict");
    const auto oldPeerPin=prior.value("peerPin").toString();
    if(!oldPeerPin.isEmpty()&&!o.peerPin.isEmpty()&&oldPeerPin!=pinString(o.peerPin))return fail("Original peer certificate conflict");
    // Previously known origin authority is not silently overridden after an
    // unpair/re-pair; only a newly authenticated source reassertion changes scope.
    auto next=prior;
    if(prior.isEmpty()){
        next={{"origin",o.origin.id},{"originPin",pinString(o.origin.pin)},{"peer",o.peerId},{"peerPin",pinString(o.peerPin)},
              {"message",o.message},{"outgoing",o.outgoing},{"account",o.accountPrincipal},{"aliases",QJsonArray{}},
              {"scope",QString{}}};
    } else {
        if(oldPeerPin.isEmpty()&&o.peerPin.size()==32)next["peerPin"]=pinString(o.peerPin);
        // Only promote standalone historical rows into a verified owner account.
        // Never move old owner-account records into a different owner/account.
        if(o.sourceProven&&next.value("account").toString()==principal(o.origin))
            next["account"]=o.accountPrincipal;
    }
    if(o.sourceProven&&o.pairingScope.size()==32 && next.value("account").toString()==o.accountPrincipal)
        next["scope"]=scopeProof(Pair{o.origin,{},o.pairingScope});
    const Device peer{o.peerId,QByteArray::fromHex(next.value("peerPin").toString().toLatin1())};
    const auto standalone=peer.valid()?principal(peer):unknownPeerPrincipal(o.origin,o.peerId);
    auto remote=next.value("remote").toString();
    const auto unknown=unknownPeerPrincipal(o.origin,o.peerId);
    if(remote.isEmpty()||remote==unknown)remote=standalone;
    if(o.remoteOwner.valid()&&o.remoteOwner.id!=o.peerId&&remote==standalone){
        remote=principal(o.remoteOwner);
        next["remoteOwner"]=o.remoteOwner.id;
        next["remoteOwnerPin"]=pinString(o.remoteOwner.pin);
    }
    next["remote"]=remote;
    const auto id=conversation(next.value("account").toString(),remote);
    appendAlias(next,prior.value("conversation").toString(),id);
    next["conversation"]=id;
    if(!validEntry(key,next))return fail("Historical identity migration exceeds alias capacity");
    if(next==prior)return true;
    return commit(key,prior,next);
}
QVariantList Index::conversations()const{
    if(!healthy_)return {};
    struct Group {QString id,account,remote;QStringList keys,peers;QSet<QString> seenPeers;};
    QMap<QString,Group> groups;QSqlQuery q(db_);q.setForwardOnly(true);
    if(!q.exec("SELECT k,row FROM identities ORDER BY k")){invalidate("Identity conversation query failed");return {};}
    while(q.next()){
        const auto key=q.value(0).toString();const auto row=QJsonDocument::fromJson(q.value(1).toByteArray()).object();
        if(!validEntry(key,row)){invalidate("Invalid source record identity");return {};}
        const auto conv=row.value("conversation").toString(),peer=row.value("peer").toString();auto &group=groups[conv];
        group.id=conv;group.account=row.value("account").toString();group.remote=row.value("remote").toString();group.keys.append(key);
        if(!group.seenPeers.contains(peer)){group.seenPeers.insert(peer);group.peers.append(peer);}
    }
    if(q.lastError().isValid()){invalidate("Identity conversation scan failed");return {};}
    QVariantList result;for(const auto &g:groups)result.append(QVariantMap{{"conversationId",g.id},{"accountPrincipal",g.account},{"peerPrincipal",g.remote},{"recordKeys",g.keys},{"transportPeerIds",g.peers}});
    return result;
}
Index::Route Index::route(const QString &key,const Membership &current,const QByteArray &livePeerPin)const{
    const auto row=entry(key);
    if(!healthy_||row.isEmpty()||row.value("account").toString()!=current.account())return Route::Unavailable;
    const auto origin=storedDevice(row,"origin");
    if(origin==current.self()){
        const auto peer=storedDevice(row,"peer");
        return peer.valid()&&livePeerPin==peer.pin?Route::LocalAuthority:Route::Unavailable;
    }
    const auto pair=current.pair(origin.id);
    return pair.device==origin && current.allows(origin,pair.scope)
        && row.value("scope").toString()==scopeProof(pair)?Route::PairedOriginRequired:Route::Unavailable;
}
} // namespace NearlineAccountIdentity
