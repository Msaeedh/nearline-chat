#include "accountidentityindex.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QElapsedTimer>
#include <cstdio>
using namespace NearlineAccountIdentity;
#define CHECK(test) do { if(!(test)){std::fprintf(stderr,"Account identity check failed at %d: %s\n",__LINE__,#test);return 1;} }while(false)
static Device device(int id,char pin) {
    return {QString("00000000-0000-4000-8000-%1").arg(id,12,10,QLatin1Char('0')),QByteArray(32,pin)};
}
static QString mid(int id) { return device(id,'m').id; }
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    const auto pc=device(1,'p'),a=device(2,'a'),b=device(3,'b'),otherPc=device(4,'q');
    const auto remoteOwner=device(5,'r'),remoteMember=device(6,'s'),unrelated=device(7,'u');
    const QByteArray sa(32,'1'),sb(32,'2'),sr(32,'3'),changedScope(32,'4');
    const Pair linkA{a,"phone",sa},linkB{b,"phone",sb};
    const Pair ownerA{pc,"pc",sa},ownerB{pc,"pc",sb},another{otherPc,"pc",sr};
    const auto pcContext=Membership::resolve(pc,"pc",{linkA,linkB});
    const auto aContext=Membership::resolve(a,"phone",{ownerA}),bContext=Membership::resolve(b,"phone",{ownerB});
    CHECK(pcContext.account()==aContext.account()&&aContext.account()==bContext.account());
    CHECK(pcContext.allows(a,sa)&&pcContext.allows(b,sb));
    CHECK(!pcContext.allows(a,sb)&&!aContext.allows(b,sb)); // no indirect delegation
    const auto ambiguous=Membership::resolve(a,"phone",{ownerA,another});
    CHECK(ambiguous.account()==principal(a)&&!ambiguous.allows(pc,sa)&&!ambiguous.allows(otherPc,sr));
    CHECK(Membership::resolve(a,"phone",{ownerA,another},pc.id).account()==pcContext.account());
    CHECK(!Membership::resolve(a,"phone",{another},pc.id).allows(otherPc,sr));
    // Same name is absent from the model. Distinct UUIDs and certificate pins
    // are not collapsed; replayed UUID under another certificate conflicts.
    CHECK(principal(remoteMember)!=principal(unrelated));
    CHECK(principal(remoteMember)!=principal({remoteMember.id,unrelated.pin}));
    CHECK(!Membership::resolve(pc,"pc",{linkA,{Device{a.id,unrelated.pin},"phone",sr}}).allows(a,sa)); // conflicting duplicate
    QTemporaryDir dir;CHECK(dir.isValid());
    const auto file=dir.filePath("identity.json");
    Index index(file);
    Observation old{a,remoteMember.id,remoteMember.pin,mid(101),true,principal(a),{}, {},true};
    CHECK(index.observe(old));
    const auto key=recordKey(a.id,remoteMember.id,mid(101),true);
    const auto standalone=index.entry(key).value("conversation").toString();
    CHECK(standalone==conversation(principal(a),principal(remoteMember)));
    // Two independent authenticated group proofs were checked by the live
    // caller before supplying the owner anchor. Preserve original transport.
    old.accountPrincipal=pcContext.account();old.remoteOwner=remoteOwner;
    CHECK(index.observe(old));
    const auto shared=conversation(pcContext.account(),principal(remoteOwner));
    CHECK(index.entry(key).value("conversation").toString()==shared);
    CHECK(index.entry(key).value("aliases").toArray().contains(standalone));
    CHECK(index.entry(key).value("peer").toString()==remoteMember.id);
    CHECK(index.route(key,aContext,remoteMember.pin)==Index::Route::LocalAuthority);
    CHECK(index.route(key,aContext,remoteOwner.pin)==Index::Route::Unavailable);
    // Source reassertion via a verified origin on owner PC records exact scope.
    old.pairingScope=sa;
    CHECK(index.observe(old));
    CHECK(index.route(key,pcContext,{})==Index::Route::PairedOriginRequired);
    Observation other{b,remoteOwner.id,remoteOwner.pin,mid(102),false,pcContext.account(),{},sb,true};
    CHECK(index.observe(other));
    const auto otherKey=recordKey(b.id,remoteOwner.id,mid(102),false);
    CHECK(index.entry(otherKey).value("conversation").toString()==shared);
    Observation stranger{b,unrelated.id,unrelated.pin,mid(103),false,pcContext.account(),{},sb,true};
    CHECK(index.observe(stranger));
    CHECK(index.conversations().size()==2);
    // Prior history remains regrouped after offline restart. A revoked member
    // never routes edits or receives historical authority automatically.
    Index restart(file);
    CHECK(restart.healthy()&&restart.entry(key).value("conversation").toString()==shared);
    auto revoked=Membership::resolve(pc,"pc",{linkB});
    CHECK(restart.route(key,revoked,{})==Index::Route::Unavailable);
    CHECK(restart.route(otherKey,revoked,{})==Index::Route::PairedOriginRequired);
    const auto repaired=Membership::resolve(pc,"pc",{{a,"phone",changedScope},linkB});
    CHECK(restart.route(key,repaired,{})==Index::Route::Unavailable);
    old.pairingScope=changedScope;
    CHECK(restart.observe(old)&&restart.route(key,repaired,{})==Index::Route::PairedOriginRequired);
    auto conflict=old;conflict.origin.pin=unrelated.pin;
    CHECK(!restart.observe(conflict));
    conflict=old;conflict.peerPin=unrelated.pin;
    CHECK(!restart.observe(conflict));
    // New owner must not inherit historical records from the previous owner.
    old.accountPrincipal=principal(otherPc);old.pairingScope=sr;
    CHECK(restart.observe(old));
    CHECK(restart.entry(key).value("account").toString()==pcContext.account());
    CHECK(restart.route(key,Membership::resolve(otherPc,"pc",{{a,"phone",sr}}),{})==Index::Route::Unavailable);
    CHECK(restart.entry(key).value("origin").toString()==a.id);
    // Unknown historical peer is isolated per authoritative origin. Proof may
    // promote it later without deleting the former conversation alias.
    Observation unknown{a,unrelated.id,{},mid(104),true,pcContext.account(),{},changedScope,true};
    CHECK(restart.observe(unknown));
    const auto unknownKey=recordKey(a.id,unrelated.id,mid(104),true);
    CHECK(restart.entry(unknownKey).value("remote").toString()==unknownPeerPrincipal(a,unrelated.id));
    const auto previous=restart.entry(unknownKey).value("conversation").toString();
    unknown.peerPin=unrelated.pin;
    CHECK(restart.observe(unknown)&&restart.entry(unknownKey).value("remote").toString()==principal(unrelated));
    CHECK(restart.entry(unknownKey).value("aliases").toArray().contains(previous));
    const auto write=[](const QString &path,const QByteArray &bytes){QFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size();};
    const auto read=[](const QString &path){QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};};
    const auto legacy=dir.filePath("legacy.json");
    const auto savedEntry=restart.entry(key),savedOther=restart.entry(otherKey);
    const auto originalJson=QJsonDocument(QJsonObject{{"version",1},{"records",QJsonObject{{key,savedEntry},{otherKey,savedOther}}}}).toJson(QJsonDocument::Compact);
    CHECK(write(legacy,originalJson));
    CHECK(write(legacy+".sqlite3.migrating","synthetic interrupted staging"));
    {
        Index migrated(legacy);
        CHECK(migrated.healthy()&&migrated.entry(key)==savedEntry&&migrated.entry(otherKey)==savedOther);
        CHECK(migrated.route(key,repaired,{})==Index::Route::PairedOriginRequired);
        CHECK(read(legacy)==originalJson);
    }
    CHECK(QFile::remove(legacy+".migrated")); // simulate crash after verified DB rename
    {Index migrated(legacy);CHECK(migrated.healthy()&&migrated.entry(key)==savedEntry);}
    CHECK(QFile::remove(legacy+".migrated"));
    CHECK(write(legacy,originalJson+" ")); // still valid JSON, wrong exact provenance
    {Index stale(legacy);CHECK(!stale.healthy()&&stale.entry(key).isEmpty());}
    CHECK(read(legacy)==originalJson+" ");
    CHECK(write(legacy,originalJson));
    {Index migrated(legacy);CHECK(migrated.healthy()&&migrated.entry(key)==savedEntry);}
    CHECK(QFile::rename(legacy+".sqlite3",legacy+".sqlite3.backup"));
    {Index missing(legacy);CHECK(!missing.healthy()&&missing.entry(key).isEmpty());}
    CHECK(read(legacy)==originalJson);
    CHECK(write(legacy+".sqlite3","invalid sqlite bytes"));
    {Index corrupt(legacy);CHECK(!corrupt.healthy()&&corrupt.entry(key).isEmpty());}
    CHECK(read(legacy)==originalJson);
    const auto limitedPath=dir.filePath("limited.json");
    {Index limited(limitedPath,2);CHECK(limited.healthy()&&limited.observe(other)&&limited.observe(stranger)&&!limited.observe(unknown));CHECK(!limited.entry(otherKey).isEmpty());}
    {Index limited(limitedPath,2);CHECK(limited.healthy()&&!limited.entry(otherKey).isEmpty()&&limited.entry(unknownKey).isEmpty());}
    const auto largePath=dir.filePath("large.json");constexpr int largeCount=60000;
    QElapsedTimer clock;clock.start();
    {
        Index large(largePath);CHECK(large.healthy());
        for(int n=1;n<=largeCount;++n){Observation observation{a,remoteMember.id,remoteMember.pin,mid(1000+n),true,pcContext.account(),remoteOwner,sa,true};CHECK(large.observe(observation));}
        const auto groups=large.conversations();CHECK(groups.size()==1&&groups.first().toMap().value("recordKeys").toStringList().size()==largeCount);
    }
    const auto physical=QFileInfo(largePath+".sqlite3").size();
    CHECK(physical>32*1024*1024);
    {
        Index reopen(largePath);CHECK(reopen.healthy());
        const auto first=recordKey(a.id,remoteMember.id,mid(1001),true),last=recordKey(a.id,remoteMember.id,mid(1000+largeCount),true);
        CHECK(reopen.route(first,pcContext,{})==Index::Route::PairedOriginRequired&&reopen.route(last,pcContext,{})==Index::Route::PairedOriginRequired);
        CHECK(reopen.conversations().first().toMap().value("recordKeys").toStringList().size()==largeCount);
    }
    std::printf("Indexed %d identities (%lld bytes), preserved exact migration and restart in %lld ms\n",largeCount,static_cast<long long>(physical),static_cast<long long>(clock.elapsed()));
    return 0;
}
