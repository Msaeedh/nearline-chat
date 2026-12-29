#include "localpairing.h"
#include "linkedclipboard.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QStandardPaths>
#include "peerhub.h"
#include "accountmembershipevidence.h"
#include "localtasksync.h"
#include "taskstore.h"
#include "devicesessionwire.h"
#include "trusteddeviceaccess.h"
#include "linkedscheduleinbox.h"
#include "systemmicformat.h"
#include "presenterhost.h"
#include "presenterlink.h"
#include <QSslSocket>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QTimer>
#include <QVariantMap>
#include <cstdio>

int main(int argc, char **argv) {
    std::unique_ptr<QCoreApplication> owner;
    if (argc == 4 && QByteArray(argv[3]) == "clipboard")
        owner = std::make_unique<QGuiApplication>(argc, argv);
    else owner = std::make_unique<QCoreApplication>(argc, argv);
    auto &app = *owner;
    app.setApplicationName("NearlineLocalPairingSmoke");
    app.setOrganizationName("NearlineTest");
    const auto args = app.arguments();
    if (args.size() != 4) return 2;
    if (args[3] == "clipboard" || args[3] == "clipboard-id" || args[3].startsWith("chat-sync") || args[3].startsWith("attachment-lane-") || args[3].startsWith("attachment-auto-"))
        app.setOrganizationName("NearlineFixture");
    const auto role = args[1];
    const QDir coordination(args[2]);
    const bool phone = role.startsWith("phone");
    const auto own = QStringLiteral("fixture-") + role;
    const auto other = phone ? QStringLiteral("fixture-pc") : QStringLiteral("fixture-phone");
    const bool phoneCancel = args[3] == "cancel", pcCancel = args[3] == "cancel-pc";
    const bool expire = args[3] == "expire", unpairedReload = args[3] == "unpaired-reload";
    const bool cancel = phoneCancel || pcCancel || expire;
    const bool presenterTest = args[3] == "presenter-pair";
    const bool handshake = args[3] == "pair" || presenterTest || cancel;
    auto fileRead = [&](const QString &name) {
        QFile f(coordination.filePath(name));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
    };
    auto fileWrite = [&](const QString &name, const QByteArray &v) {
        QFile f(coordination.filePath(name));
        return f.open(QIODevice::WriteOnly) && f.write(v) == v.size();
    };
    PeerHub::DiscoveryOptions options;
    options.bindPort = qEnvironmentVariableIntValue(phone ? "PAIR_PHONE_UDP" : "PAIR_PC_UDP");
    options.loopbackTargets = {quint16(qEnvironmentVariableIntValue(phone ? "PAIR_PC_UDP" : "PAIR_PHONE_UDP"))};
    options.heartbeatMs = 150;
    options.expiryMs = 3500;
    const bool replyFixture=args[3].startsWith("chat-sync-reply-");
    const bool mutationFixture=args[3].startsWith("chat-sync-mutation-");
    const bool memberFixture=args[3].startsWith("chat-sync-member-");
    const bool captureCoalesce=args[3].startsWith("chat-sync-capture-");
    const bool longHistory=args[3].startsWith("chat-sync-long-");
    const bool readActions = args[3].startsWith("chat-sync-action-");
    const bool sendActions = args[3].startsWith("chat-sync-send-");
    const bool reactionActions=args[3].startsWith("chat-sync-reaction-");
    const bool pinActions=args[3].startsWith("chat-sync-pin-");
    const bool chatSync = args[3] == "chat-sync" || args[3] == "chat-sync-reconnect" || args[3] == "chat-sync-disabled" || args[3] == "chat-sync-default-off";
    const bool attachmentSync = args[3].startsWith("attachment-lane-");
    const bool automaticArchive = args[3].startsWith("attachment-auto-");
    options.savePreferences = options.saveHistory = args[3] == "clipboard" || args[3] == "clipboard-id" || chatSync || attachmentSync || automaticArchive || readActions || sendActions || reactionActions || pinActions || longHistory || mutationFixture || replyFixture || captureCoalesce || memberFixture;
    if (options.savePreferences) {
        options.bindPort = qEnvironmentVariableIntValue("CLIPBOARD_PORT");
        options.loopbackTargets.clear();
        for (const auto &port : qEnvironmentVariable("CLIPBOARD_TARGETS").split(','))
            if (const auto n = port.toUShort()) options.loopbackTargets.append(n);
    }
    options.loopbackSimulatedPhone = phone;
    options.loopbackMemberEvidenceFixture = memberFixture;
    const QString ownChat = phone ? "00000000-0000-4000-8000-000000000101" : "00000000-0000-4000-8000-000000000102";
    const QString otherChat = phone ? "00000000-0000-4000-8000-000000000102" : "00000000-0000-4000-8000-000000000101";
    auto longBody=[](const QString &owner,int n){
        const auto prefix=owner+QString(" long %1\nسلام\n").arg(n);
        if(n==1)return prefix+QString(119*1024,u'س')+"\nlast line";
        return prefix+QString(256*1024-prefix.toUtf8().size(),u'"');
    };
    const QString captureTarget="00000000-0000-4000-8000-000000000701",captureQuote="00000000-0000-4000-8000-000000000702";
    if(captureCoalesce&&args[3]=="chat-sync-capture-first"){
        QSettings().setValue("discovery/tlsPins/"+ownChat,QByteArray(32,phone?'p':'c'));
        ChatHistory h("nearby-v1");
        if(!h.save(ownChat,"Capture fixture",{
            QVariantMap{{"messageId",captureTarget},{"kind","text"},{"text","coalescing target"},{"outgoing",true},{"delivery","sent"},{"receivedAt",qint64(1790000000000LL)}},
            QVariantMap{{"messageId",captureQuote},{"kind","text"},{"text","coalescing quote"},{"replyTo",captureTarget},{"outgoing",false},{"delivery","sent"},{"receivedAt",qint64(1790000000001LL)}}}))return 11;
    }
    if(longHistory){
        QSettings().setValue("discovery/tlsPins/"+ownChat,QByteArray(32,phone?'p':'c'));
        ChatHistory history("nearby-v1");auto rows=history.load(ownChat);
        const bool seed=args[3]=="chat-sync-long-first",delta=args[3]=="chat-sync-long-delta";
        if(seed||delta){
            for(int n=seed?1:3;n<=(seed?2:3);++n){
                const auto mid=QString("00000000-0000-4000-8000-%1").arg(200+n,12,10,QLatin1Char('0'));
                rows.append(QVariantMap{{"messageId",mid},{"kind","text"},{"text",longBody(role,n)},
                    {"outgoing",true},{"delivery","sent"},{"receivedAt",qint64(1790000000000LL+n)}});
            }
            if(!history.save(ownChat,"Same display name",rows))return 180;
        }
    }
    if (chatSync) {
        // Original local third-party certificate is recorded in its own
        // profile, never installed as trusted on the receiving device.
        QSettings().setValue("discovery/tlsPins/"+ownChat,QByteArray(32,phone?'p':'c'));
        ChatHistory history("nearby-v1");
        auto rows = history.load(ownChat);
        const bool reconnect = args[3] == "chat-sync-reconnect";
        const bool disabled = args[3] == "chat-sync-disabled";
        const bool defaultOff = args[3] == "chat-sync-default-off";
        if (reconnect && (rows.size() != 1 || history.load(otherChat).size() != 1)) return 120;
        if ((defaultOff || disabled) && (rows.size() != (disabled ? 3 : 2) || history.load(otherChat).size() != 2)) return 129;
        const QString mid = disabled ? "00000000-0000-4000-8000-000000000204"
            : defaultOff ? "00000000-0000-4000-8000-000000000203"
            : reconnect ? "00000000-0000-4000-8000-000000000202" : "00000000-0000-4000-8000-000000000201";
        rows.append(QVariantMap{{"messageId", mid}, {"kind", "text"}, {"text", role + (reconnect ? "-new" : "-original")},
            {"outgoing", !reconnect}, {"homeUnread", reconnect}, {"delivery", "sent"}, {"receivedAt", qint64(1790000000000LL + (reconnect ? 1000 : 0))}});
        if (!history.save(ownChat, "Same display name", rows)) return 121;
    }
    if(attachmentSync) {
        const auto ownPin=NearlineSecurity::deviceFingerprint(), remotePin=QByteArray::fromHex(fileRead(other+".pin"));
        const bool source=ownPin>remotePin;
        if(source||args[3]=="attachment-lane-conflicting-peer")
            QSettings().setValue("discovery/tlsPins/00000000-0000-4000-8000-000000000101",source?QByteArray(32,'z'):QByteArray(32,'q'));
    }
    auto archivePayload=[](bool fromPhone,int n){
        QByteArray payload(LinkedAttachmentStore::ChunkBytes*2+37,Qt::Uninitialized);
        for(qsizetype i=0;i<payload.size();++i)payload[i]=char((i*(fromPhone?193:71)+n*11)&255);
        return payload;
    };
    auto archiveId=[](int n){return QString("00000000-0000-4000-8000-%1").arg(300+n,12,10,QLatin1Char('0'));};
    if(automaticArchive){
        QSettings().setValue("discovery/tlsPins/"+ownChat,QByteArray(32,phone?'p':'c'));
        const int n=args[3]=="attachment-auto-first"?1:args[3]=="attachment-auto-reconnect"?2:args[3]=="attachment-auto-default-off"?3:0;
        if(n){
            ChatHistory history("nearby-v1");auto rows=history.load(ownChat);
            QVariantMap row{{"messageId",archiveId(n)},{"kind","file"},{"name",role+QString("-document-%1.bin").arg(n)},
                {"outgoing",true},{"delivery","sent"},{"receivedAt",qint64(1790000000000LL+n*1000)},
                {"data",QString::fromLatin1(archivePayload(phone,n).toBase64())}};
            history.archive(ownChat,row);rows.append(row);
            if(!history.save(ownChat,"Same display name",rows))return 194;
        }
    }
    if(reactionActions){
        QSettings().setValue("discovery/tlsPins/"+ownChat,QByteArray(32,phone?'p':'c'));
        ChatHistory history("nearby-v1");
        const auto mid=QStringLiteral("00000000-0000-4000-8000-000000000401");
        if(args[3]=="chat-sync-reaction-seed"){
            QVariantMap row{{"messageId",mid},{"kind","text"},{"text",role+"-reaction-original"},{"outgoing",phone},
                {"delivery","sent"},{"receivedAt",qint64(1790000000000LL)},{"_myReactionRevision",0},
                {"peerReaction","❤️"},{"_peerReactionRevision",2}};
            if(!history.save(ownChat,"Same display name",{row}))return 204;
        }else if(args[3]=="chat-sync-reaction-remove-stage"){
            auto rows=history.load(ownChat);
            if(rows.size()!=1)return 205;
            auto row=rows.first().toMap();row["peerReaction"]="😂";row["_peerReactionRevision"]=3;rows[0]=row;
            if(!history.save(ownChat,"Same display name",rows))return 206;
        }
    }
    if(pinActions&&args[3]=="chat-sync-pin-seed"){
        QSettings().setValue("discovery/tlsPins/"+ownChat,QByteArray(32,phone?'p':'c'));
        ChatHistory history("nearby-v1");QVariantList rows;
        for(int n=1;n<=2;++n){
            rows.append(QVariantMap{{"messageId",QString("00000000-0000-4000-8000-%1").arg(500+n,12,10,QLatin1Char('0'))},
                {"kind","text"},{"text",role+QString("-pin-original-%1").arg(n)},{"outgoing",phone},{"delivery","sent"},
                {"receivedAt",qint64(1790000000000LL+n*1000)},{"pinnedLocal",n==2}});
        }
        if(!history.save(ownChat,"Same display name",rows))return 233;
    }
    if(mutationFixture&&args[3]=="chat-sync-mutation-edit-capability-missing"){
        ChatHistory h("nearby-v1");const auto id=QString::fromLatin1(fileRead("fixture-third.id"));auto metadata=h.loadContactMetadata(id);
        if(metadata.value("verifiedMutationPin").toString().isEmpty()||!fileWrite("mutation-capability-backup",QJsonDocument::fromVariant(metadata).toJson(QJsonDocument::Compact)))return 10;
        metadata.remove("verifiedMutationPin");h.saveContactMetadata(id,metadata);
    }
    if(replyFixture&&args[3]=="chat-sync-reply-ambiguous"){
        ChatHistory h("nearby-v1");const auto peer=QString::fromLatin1(fileRead("fixture-third.id"));
        const auto quote=QString::fromLatin1(fileRead("reply-target-id"));auto rows=h.load(peer);
        rows.append(QVariantMap{{"messageId",quote},{"kind","text"},{"text","Ambiguous opposite direction"},
            {"outgoing",true},{"delivery","sent"},{"receivedAt",QDateTime::currentMSecsSinceEpoch()}});
        const QString missing="00000000-0000-4000-8000-000000000991",message="00000000-0000-4000-8000-000000000992";
        rows.append(QVariantMap{{"messageId",message},{"kind","text"},{"text","Unresolved quote"},
            {"replyTo",missing},{"outgoing",false},{"delivery","sent"},{"receivedAt",QDateTime::currentMSecsSinceEpoch()}});
        if(!h.save(peer,"third",rows))return 9;
    }
    PeerHub hub(options);
    if (args[3] == "clipboard-id") {
        const auto base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        const auto pin = NearlineSecurity::deviceFingerprint();
        return pin.size() == 32 && fileWrite(own + ".pin", pin.toHex())
            && fileWrite(own + ".id", hub.localTransferIdentity().toLatin1())
            && fileWrite(own + ".data", base.toUtf8()) ? 0 : 119;
    }
    if (handshake && !fileWrite(own + ".id", hub.localTransferIdentity().toLatin1())) return 33;
    const auto selfId = QString::fromLatin1(fileRead(own + ".id"));
    LocalPairing pairing;
    pairing.useNearby(&hub);
    if (phone && expire) pairing.shortenPhoneApprovalTimeoutForTest();
    const auto selfName = phone ? QStringLiteral("Phone owner profile") : QStringLiteral("Windows requester");
    const auto peerName = phone ? QStringLiteral("Windows requester") : QStringLiteral("Phone owner profile");
    pairing.setSelf(selfId, selfName, phone ? QStringLiteral("phone") : QStringLiteral("pc"));
    const auto selfPin = NearlineSecurity::deviceFingerprint();
    // Publish the expected identity once. Relaunch modes verify the existing
    // fixture instead of truncating the pin while the other process reads it.
    if (selfPin.size() != 32 || (handshake ? !fileWrite(own + ".pin", selfPin.toHex())
                                         : fileRead(own + ".pin") != selfPin.toHex())) return 3;
    if (unpairedReload) {
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto peerId = QString::fromLatin1(fileRead(other + ".id"));
        return pairing.devices().isEmpty() && pairing.verifiedPeer(peerPin).isEmpty()
            && pairing.pairingPermissions(peerId) == -1 ? 0 : 90;
    }
    if(memberFixture){
        using namespace NearlineAccountIdentity;
        const auto mode=args[3].mid(QString("chat-sync-member-").size());
        const bool third=role=="third",source=role=="pc";
        const auto pcId=QString::fromLatin1(fileRead("fixture-pc.id")),phoneId=QString::fromLatin1(fileRead("fixture-phone.id")),thirdId=QString::fromLatin1(fileRead("fixture-third.id"));
        const auto pcPin=QByteArray::fromHex(fileRead("fixture-pc.pin")),phonePin=QByteArray::fromHex(fileRead("fixture-phone.pin")),thirdPin=QByteArray::fromHex(fileRead("fixture-third.pin"));
        const auto linkedId=source?phoneId:pcId;const auto linkedPin=source?phonePin:pcPin;const auto scope=pairing.pairingScope(linkedId);
        if(!third&&pairing.verifiedPeer(linkedPin)!=linkedId)return 11;
        const QString rootText="Owner original before offline",directText="Phone original while PC is off",secondText="Second guarded phone message",groupText="Grouped composer phone message",expiryText="Grouped composer queues invalid evidence",incomingText="Third sends to phone while owner off",op="00000000-0000-4000-8000-000000000811",queueOp="00000000-0000-4000-8000-000000000812",secondOp="00000000-0000-4000-8000-000000000813";
        const auto rootMid=QString::fromLatin1(fileRead("member-root-id")),ref=recordKey(pcId,thirdId,rootMid,true);
        const auto principalPc=principal({pcId,pcPin});
        const auto localRef=recordKey(phoneId,thirdId,op,true),secondRef=recordKey(phoneId,thirdId,secondOp,true);
        ChatHistory history("nearby-v1");
        auto row=[&](const QString &peer,const QString &text,const QString &mid=QString{}){
            for(const auto &v:history.load(peer)){const auto m=v.toMap();if(m.value("text")==text&&(mid.isEmpty()||m.value("messageId")==mid))return m;}
            return QVariantMap{};
        };
        auto count=[&](const QString &peer,const QString &mid){int n=0;for(const auto &v:history.load(peer))if(v.toMap().value("messageId")==mid)++n;return n;};
        auto grouped=[&](){int matches=0;for(const auto &v:hub.experimentalAccountConversations()){
            const auto group=v.toMap();bool root=false,direct=false;
            for(const auto &m:group.value("messages").toList()){const auto r=m.toMap();root|=r.value("text")==rootText;direct|=r.value("text")==directText;}
            if(root&&direct&&(!third||group.value("peerPrincipal")==principalPc))++matches;
        }return matches==1;};
        auto groupId=[&](){for(const auto &v:hub.experimentalUnifiedGroups()){
            const auto group=v.toMap();for(const auto &value:group.value("messages").toList())if(value.toMap().value("text")==rootText)return group.value("conversationId").toString();
        }return QString{};};
        hub.setDisplayName(role+" member proof");hub.setAccountMemberEvidenceEnabled(true);hub.setLinkedProfileMembers(pairing.devices());
        TaskStore tasks(coordination.filePath(own+".member-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);hub.setExperimentalUnifiedUi(true);
        if(mode=="expiry"){
            if(!phone)return 0;
            const auto credential=hub.ownMemberCredential();const auto checked=NearlineMembershipEvidence::verify(credential,{pcId,pcPin},{phoneId,phonePin},QDateTime::currentMSecsSinceEpoch());
            if(!checked.valid()||NearlineMembershipEvidence::verify(credential,{pcId,pcPin},{phoneId,phonePin},checked.expires).valid()
                ||NearlineMembershipEvidence::verify(credential,{pcId,QByteArray(32,'z')},{phoneId,phonePin},checked.issued).valid()
                ||NearlineMembershipEvidence::verify(credential,{pcId,pcPin},{phoneId,QByteArray(32,'z')},checked.issued).valid()
                ||NearlineMembershipEvidence::verify(credential,{pcId,pcPin},{phoneId,phonePin},checked.issued,"bad scope").valid())return 12;
            auto forged=credential;auto claims=forged.value("claims").toObject();claims["expires"]=QString::number(checked.expires-1);forged["claims"]=claims;
            if(NearlineMembershipEvidence::verify(forged,{pcId,pcPin},{phoneId,phonePin},checked.issued).valid()
                ||hub.receiveAccountMembershipOffer(forged,pcId,pcPin,scope)
                ||hub.receiveAccountMembershipOffer(credential,pcId,pcPin,QByteArray(32,'z')))return 13;
            // Expired/unavailable credential: retain independently trusted
            // direct send locally, but do not transmit until renewed proof.
            const auto path=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-member-evidence-v1/"+principalPc+".json");
            QSaveFile f(path);const auto bytes=QJsonDocument(forged).toJson(QJsonDocument::Compact);
            if(!f.open(QIODevice::WriteOnly)||f.write(bytes)!=bytes.size()||!f.commit()||!hub.ownMemberCredential().isEmpty())return 14;
            if(hub.sendAccountTextDirect(secondRef,"Queued without valid evidence",queueOp)!=queueOp||
                row(thirdId,"Queued without valid evidence",queueOp).value("delivery")!="queued")return 15;
            const auto queued=hub.sendExperimentalUnified(groupId(),expiryText);
            const auto queuedRow=row(thirdId,expiryText,queued);
            if(queued.isEmpty()||queuedRow.value("delivery")!="queued"||queuedRow.value("_accountDirectReference").toString().isEmpty())return 31;
            hub.setVerifiedAccountMembership("phone",{});
            if(!hub.ownMemberCredential().isEmpty()||hub.directAccountTextAuthority(thirdId,ref)||hub.accountLinkAllowed(pcId,pcPin,scope))return 16;
            return 0;
        }
        if(mode=="seed"||mode=="catchup")if(!third){sync.setEnabled(true);hub.setNearbyTaskPort(sync.port());}
        if(mode=="direct"||mode=="restart")if(phone&&hub.ownMemberCredential().isEmpty())return 17;
        bool sent=false,secondSent=false,groupSent=false;QTimer poll;poll.setInterval(50);
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if(!third&&(mode=="seed"||mode=="catchup"))sync.setRoutes(hub.nearbyTaskRoutes());
            if(mode=="seed"){
                if(source){
                    if(!sent){for(const auto &v:hub.peers())if(v.toMap().value("id")==thirdId){sent=hub.sendTo(thirdId,rootText);break;}}
                    const auto m=row(thirdId,rootText);
                    if(m.value("delivery")=="sent"&&!fileWrite("member-root-id",m.value("messageId").toString().toLatin1())){app.exit(18);return;}
                    if(m.value("delivery")=="sent"&&fileRead("member-phone-seed")=="ok"&&fileRead("member-third-seed")=="ok")app.exit(0);
                }else if(phone){
                    const auto root=QString::fromLatin1(fileRead("member-root-id"));const auto m=row(thirdId,rootText,root);
                    if(!root.isEmpty()&&m.value("_linkedHistoryOrigin")==pcId&&!hub.ownMemberCredential().isEmpty()){
                        if(!fileWrite("member-phone-seed","ok")){app.exit(19);return;}app.exit(0);}
                }else if(!row(pcId,rootText).isEmpty()){
                    if(!fileWrite("member-third-seed","ok")){app.exit(20);return;}
                    if(!fileRead("member-root-id").isEmpty())app.exit(0);
                }
            }else if(mode=="direct"||mode=="restart"){
                if(phone){
                    if(mode=="direct"&&!sent){if(!hub.directAccountTextAuthority(thirdId,ref))return;
                        if(hub.sendAccountTextDirect(ref,directText,op)!=op||hub.sendAccountTextDirect(ref,directText,op)!=op||
                           !hub.sendAccountTextDirect(ref,"different",op).isEmpty()){app.exit(21);return;}sent=true;}
                    if(mode=="restart"&&(hub.sendAccountTextDirect(ref,directText,op)!=op||hub.sendAccountTextDirect(localRef,secondText,secondOp)!=secondOp)){app.exit(22);return;}
                    const auto m=row(thirdId,directText,op);
                    if(m.value("delivery")!="sent")return;
                    if(mode=="direct"&&!secondSent){if(!hub.directAccountTextAuthority(thirdId,localRef))return;
                        if(hub.sendAccountTextDirect(localRef,secondText,secondOp)!=secondOp){app.exit(28);return;}secondSent=true;}
                    const auto second=row(thirdId,secondText,secondOp);if(second.value("delivery")!="sent")return;
                    if(mode=="direct"&&!groupSent){
                        const auto group=groupId();if(group.isEmpty())return;
                        const auto newOp=hub.sendExperimentalUnified(group,groupText);
                        if(newOp.isEmpty()||!fileWrite("member-group-op",newOp.toLatin1())){app.exit(32);return;}groupSent=true;
                    }
                    const auto groupOp=QString::fromLatin1(fileRead("member-group-op"));
                    const auto groupRow=row(thirdId,groupText,groupOp);
                    if(groupOp.isEmpty()||groupRow.value("delivery")!="sent")return;
                    if(groupRow.value("_accountDirectReference").toString().isEmpty()||count(thirdId,groupOp)!=1){app.exit(33);return;}
                    const auto received=row(thirdId,incomingText);if(received.isEmpty()||received.value("outgoing").toBool())return;
                    if(count(thirdId,op)!=1||count(thirdId,secondOp)!=1||m.contains("_linkedHistoryOrigin")
                        ||second.value("_accountDirectReference")!=localRef||!fileWrite("member-phone-"+mode,"ok")){app.exit(23);return;}
                    if(fileRead("member-third-"+mode)=="ok")app.exit(0);
                }else if(third){
                    const auto m=row(phoneId,directText,op);
                    const auto groupOp=QString::fromLatin1(fileRead("member-group-op"));
                    if(m.isEmpty()||row(phoneId,secondText,secondOp).isEmpty()||groupOp.isEmpty()||row(phoneId,groupText,groupOp).isEmpty()||!grouped())return;
                    if(mode=="direct"&&!sent){
                        // Recipient chooses the independently authenticated
                        // reachable member of the same visible grouped owner.
                        bool available=false;for(const auto &v:hub.peers()){const auto p=v.toMap();if(p.value("id")==phoneId&&p.value("online").toBool()&&p.value("linkedProfileOwner")==pcId)available=true;}
                        if(!available)return;
                        const auto group=groupId();if(group.isEmpty())return;
                        if(hub.sendExperimentalUnified(group,incomingText).isEmpty()){app.exit(29);return;}sent=true;
                    }
                    const auto outgoing=row(phoneId,incomingText);if(outgoing.value("delivery")!="sent")return;
                    if(count(phoneId,op)!=1||count(phoneId,secondOp)!=1||hub.nearbyPinnedCertificate(pcId)!=pcPin||hub.nearbyPinnedCertificate(phoneId)!=phonePin
                        ||!fileWrite("member-third-"+mode,"ok")){app.exit(24);return;}
                    if(fileRead("member-phone-"+mode)=="ok")app.exit(0);
                }
            }else if(mode=="catchup"){
                if(source){
                    const auto m=row(thirdId,directText,op);
                    if(m.value("_linkedHistoryOrigin")!=phoneId||row(thirdId,secondText,secondOp).value("_linkedHistoryOrigin")!=phoneId
                        ||row(thirdId,groupText).value("_linkedHistoryOrigin")!=phoneId
                        ||row(thirdId,incomingText).value("_linkedHistoryOrigin")!=phoneId||row(thirdId,incomingText).value("outgoing").toBool()||!grouped())return;
                    if(count(thirdId,op)!=1||count(thirdId,secondOp)!=1||!fileWrite("member-catchup","ok")){app.exit(25);return;}
                    if(fileRead("member-catchup-phone")=="ok")app.exit(0);
                }else if(phone&&fileRead("member-catchup")=="ok"){
                    if(!fileWrite("member-catchup-phone","ok")){app.exit(26);return;}app.exit(0);
                }
            }
        });
        poll.start();QTimer::singleShot(24000,&app,[&]{qWarning()<<"member fixture timeout"<<role<<mode<<"sync"<<sync.chatSyncError()<<sync.chatRowsSent()<<sync.chatRowsReceived()<<"credential"<<!hub.ownMemberCredential().isEmpty()<<"routes"<<hub.nearbyTaskRoutes().size()<<"root"<<!row(thirdId,rootText).isEmpty()<<"direct"<<!row(thirdId,directText,op).isEmpty();app.exit(27);});return app.exec();
    }
    if(captureCoalesce){
        hub.setActive(false);
        TaskStore tasks(coordination.filePath(own+".capture-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);
        const auto old=hub.linkedHistoryCapturePasses(3),latest=hub.linkedHistoryCapturePasses(15),ids=hub.linkedHistoryIdentityPasses();
        if(old!=1||latest!=1||ids!=1)return 12; // startup once, not duplicate scans
        hub.selectPeer(ownChat);
        if(args[3]=="chat-sync-capture-restart"){
            // Prior source persisted while timer was pending; startup reconciles it.
            const auto body=hub.linkedTextOperationPage(hub.linkedTextJournalHead(true,true,true,true)-1,hub.linkedTextJournalHead(true,true,true,true),1,true,true,true,true).first().toObject().value("row").toObject();
            if(body.value("message")!=captureTarget||body.value("accountPinned").toBool()||body.value("accountPinRevision").toInt()!=22)return 13;
            // Hide target: old content is redacted immediately, while reply
            // metadata is reconciled asynchronously without recreating target.
            if(!hub.hideMessageHere(captureTarget))return 14;
            const auto page=hub.linkedTextOperationPage(0,hub.linkedTextJournalHead(true,true,true,true),1,true,true,true,true);
            if(page.size()!=1||!page.first().toObject().value("skip").toBool())return 15;
            const auto priorHead=hub.linkedTextJournalHead(true,true,true,true);
            QTimer::singleShot(400,&app,[&,priorHead]{
                // Local hide is not a remote deletion: exact historical
                // quote reference stays, but the hidden target is unavailable
                // locally and its old operation bodies must stay redacted.
                const auto head=hub.linkedTextJournalHead(true,true,true,true);
                const auto page=hub.linkedTextOperationPage(0,head,3,true,true,true,true);
                bool quoteUnavailable=false;
                for(const auto &v:hub.experimentalAccountConversations())for(const auto &m:v.toMap().value("messages").toList()){
                    const auto row=m.toMap();
                    if(row.value("accountReplyTo")==captureTarget)quoteUnavailable=!row.value("replyAvailable").toBool();
                }
                app.exit(head==priorHead&&page.size()==3&&page.first().toObject().value("skip").toBool()&&quoteUnavailable?0:16);
            });return app.exec();
        }
        // Real UI selection changes and generic model notifications should
        // not trigger journal capture. No network sync is enabled here.
        for(int i=0;i<60;++i){hub.selectPeer({});hub.selectPeer(ownChat);emit hub.peersChanged();emit hub.messagesChanged();}
        QTimer::singleShot(400,&app,[&,old,latest,ids]{
            if(hub.linkedHistoryCapturePasses(3)!=old||hub.linkedHistoryCapturePasses(15)!=latest||hub.linkedHistoryIdentityPasses()!=ids){app.exit(17);return;}
            for(int i=0;i<21;++i)if(!hub.setMessagePinnedHere(captureTarget,i%2==0)){app.exit(18);return;}
            if(hub.linkedHistoryCapturePasses(3)!=old||hub.linkedHistoryCapturePasses(15)!=latest){app.exit(19);return;}
            // Simulate authenticated prepare racing the pending timer.
            if(!hub.refreshLinkedTextJournal(15)||hub.linkedHistoryCapturePasses(15)!=latest+1||hub.linkedHistoryCapturePasses(3)!=old){app.exit(20);return;}
            QTimer::singleShot(400,&app,[&,old,latest,ids]{
                if(hub.linkedHistoryCapturePasses(3)!=old+1||hub.linkedHistoryCapturePasses(15)!=latest+1||hub.linkedHistoryIdentityPasses()!=ids+2){app.exit(21);return;}
                const auto head=hub.linkedTextJournalHead(true,true,true,true);
                const auto row=hub.linkedTextOperationPage(head-1,head,1,true,true,true,true).first().toObject().value("row").toObject();
                if(head!=3||row.value("message")!=captureTarget||!row.value("accountPinned").toBool()||row.value("accountPinRevision").toInt()!=21){app.exit(22);return;}
                // Exit before the coalescing timer fires; prior durable
                // source mutation must be recovered at startup.
                if(!hub.setMessagePinnedHere(captureTarget,false)){app.exit(23);return;}
                if(hub.linkedHistoryCapturePasses(15)!=latest+1){app.exit(24);return;}
                app.exit(0);
            });
        });return app.exec();
    }
    if(replyFixture){
        const auto mode=args[3].mid(QString("chat-sync-reply-").size());
        const bool third=role=="third",source=role=="pc";
        const auto pcId=QString::fromLatin1(fileRead("fixture-pc.id")),phoneId=QString::fromLatin1(fileRead("fixture-phone.id")),thirdId=QString::fromLatin1(fileRead("fixture-third.id"));
        const auto pcPin=QByteArray::fromHex(fileRead("fixture-pc.pin")),phonePin=QByteArray::fromHex(fileRead("fixture-phone.pin")),thirdPin=QByteArray::fromHex(fileRead("fixture-third.pin"));
        const auto linkedId=source?phoneId:pcId;const auto linkedPin=source?phonePin:pcPin;const auto scope=pairing.pairingScope(linkedId);
        if(!third&&pairing.verifiedPeer(linkedPin)!=linkedId)return 11;
        const QString rootText="Original thread",thirdText="Reply from third",nativeText="Reply from PC",routedText="Reply from phone\nسلام",editText="Edited quoted text";
        auto rootMid=QString::fromLatin1(fileRead("reply-root-id")),targetMid=QString::fromLatin1(fileRead("reply-target-id")),nativeMid=QString::fromLatin1(fileRead("reply-native-id")),routedMid=QString::fromLatin1(fileRead("reply-routed-id"));
        ChatHistory history("nearby-v1");
        auto localRow=[&](const QString &mid){for(const auto &v:history.load(third?pcId:thirdId)){const auto row=v.toMap();if(row.value("messageId")==mid)return row;}return QVariantMap{};};
        auto grouped=[&](const QString &key){for(const auto &v:hub.experimentalAccountConversations())for(const auto &m:v.toMap().value("messages").toList()){const auto row=m.toMap();if(row.value("sourceRecordKey")==key)return row;}return QVariantMap{};};
        auto keyOf=[&](const QString &mid,bool outgoing){return NearlineAccountIdentity::recordKey(pcId,thirdId,mid,outgoing);};
        TaskStore tasks(coordination.filePath(own+".reply-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);if(!third)sync.useLinkedTextHistory(&hub);
        const auto targetKey=keyOf(targetMid,false);
        const auto opFile="reply-operation",intentFile="reply-intent";
        if(mode=="stage"){
            if(!phone||targetKey.isEmpty())return 12;
            const auto row=grouped(keyOf(nativeMid,true));
            if(row.value("replyTargetSourceRecordKey")!=targetKey||!row.value("replyAvailable").toBool()||
                row.value("accountReplyTo")!=targetMid||!row.value("accountReplyKnown").toBool())return 13;
            const auto incoming=grouped(targetKey);
            if(incoming.value("replyTargetSourceRecordKey")!=keyOf(rootMid,true)||!incoming.value("replyAvailable").toBool())return 14;
            hub.setExperimentalUnifiedUi(true);
            QString groupId;
            for(const auto &value:hub.experimentalUnifiedGroups()){
                const auto group=value.toMap();for(const auto &entry:group.value("messages").toList()){
                    const auto candidate=entry.toMap();if(candidate.value("sourceRecordKey")!=targetKey)continue;
                    if(!candidate.value("canReplyFromAccount").toBool())return 243;
                    groupId=group.value("conversationId").toString();
                }
            }
            if(groupId.isEmpty()||!hub.sendExperimentalUnifiedReply("unrelated-group",targetKey,routedText).isEmpty())return 244;
            const auto op=hub.sendExperimentalUnifiedReply(groupId,targetKey,routedText),renewed=hub.queueAccountReply(targetKey,routedText);
            int pendingVisible=0;
            for(const auto &value:hub.experimentalUnifiedGroups()){
                const auto group=value.toMap();if(group.value("conversationId")!=groupId)continue;
                for(const auto &entry:group.value("messages").toList()){
                    const auto candidate=entry.toMap();if(candidate.value("sourceRecordKey")!="intent:"+op)continue;
                    if(candidate.value("text")!=routedText||candidate.value("replyTargetSourceRecordKey")!=targetKey
                        ||!candidate.value("replyAvailable").toBool()||!candidate.value("pendingOnly").toBool()||candidate.value("receivedAt").toLongLong()<=0)return 245;
                    ++pendingVisible;
                }
            }
            if(pendingVisible!=1)return 246;
            if(op.isEmpty()||op!=renewed||!hub.queueAccountReply(keyOf(targetMid,true),routedText).isEmpty())return 15;
            const auto pending=hub.accountReplyOutbox(targetKey);
            if(pending.size()!=1||pending.first().toMap().value("operation")!=op||pending.first().toMap().value("status")!="pending"||!pending.first().toMap().value("pending").toBool())return 16;
            const auto intent=hub.nextAccountRead(pcId,pcPin,scope,true,true,true,true,true,true);
            if(intent.value("operation")!=op||!hub.nextAccountRead(pcId,pcPin,scope,true,true,true,true,true).isEmpty())return 17;
            return fileWrite(opFile,op.toLatin1())&&fileWrite(intentFile,QJsonDocument(intent).toJson(QJsonDocument::Compact))?0:18;
        }
        const auto operation=QString::fromLatin1(fileRead(opFile));const auto intent=QJsonDocument::fromJson(fileRead(intentFile)).object();
        if(mode=="replay"){
            if(!source)return 19;
            const auto row=localRow(routedMid);
            if(row.value("replyTo")!=targetMid||row.value("_linkedSendReplyTargetKey")!=targetKey||
                !hub.experimentalRoutedTextAuthority(thirdId,routedMid)||!row.value("_nearbyQueued").toBool())return 20;
            const auto path=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-read-actions-v1/"+hub.experimentalAccountPrincipal()+"/receipts/"+
                QString::fromLatin1(QCryptographicHash::hash(phoneId.toUtf8()+phonePin+scope+operation.toUtf8(),QCryptographicHash::Sha256).toHex())+".json");
            QFile f(path);if(!f.open(QIODevice::ReadOnly))return 21;auto reservation=QJsonDocument::fromJson(f.readAll()).object();f.close();
            if(reservation.value("sourceOperation")!=routedMid)return 22;
            reservation["receipt"]=QJsonObject{};QSaveFile out(path);
            if(!out.open(QIODevice::WriteOnly)||out.write(QJsonDocument(reservation).toJson(QJsonDocument::Compact))<0||!out.commit()||hub.experimentalRoutedTextAuthority(thirdId,routedMid))return 23;
            const auto receipt=hub.acceptAccountRead(intent,phoneId,phonePin,scope,true,true,true,true,true,true);
            if(receipt.value("status")!="origin-queued"||receipt.value("sourceMessage")!=routedMid||!hub.experimentalRoutedTextAuthority(thirdId,routedMid))return 24;
            auto conflict=intent;conflict["message"]=rootMid;
            if(hub.acceptAccountRead(conflict,phoneId,phonePin,scope,true,true,true,true,true,true).value("status")!="conflict"||
                !hub.acceptAccountRead(intent,phoneId,phonePin,scope,true,true,true,true,true).isEmpty()||
                !hub.acceptAccountRead(intent,phoneId,phonePin,QByteArray(32,'z'),true,true,true,true,true,true).isEmpty())return 25;
            return 0;
        }
        if(mode=="invalid"){
            if(!source)return 26;
            auto candidate=hub.exportLinkedTextHistory({},100,true,true,true,true);
            bool tested=false;
            for(const auto &v:candidate){auto obj=v.toObject();if(obj.value("message")!=nativeMid)continue;
                tested=true;
                if(hub.importLinkedTextHistory({obj},phoneId,true,true,true))return 27; // old format cannot accept reply metadata
                obj["replyTarget"]=QString(64,'a');
                if(hub.importLinkedTextHistory({obj},phoneId,true,true,true,true))return 27;}
            return tested?0:28;
        }
        if(mode=="clear-requester"||mode=="cleared-requester"){
            if(!phone)return 42;
            if(mode=="clear-requester"){hub.selectPeer(thirdId);if(!hub.clearSelectedChat())return 43;}
            if(!history.load(thirdId).isEmpty())return 44;
            const auto rows=hub.accountReplyOutbox(targetKey);
            return rows.size()==1&&rows.first().toMap().value("status")=="source-updated"&&!rows.first().toMap().value("pending").toBool()?0:45;
        }
        if(mode=="ambiguous"){
            if(!source)return 6;bool ambiguous=false,missing=false;
            for(const auto &v:hub.exportLinkedTextHistory({},100,true,true,true,true)){const auto row=v.toObject();
                if(row.value("message")==nativeMid)ambiguous=row.value("replyTo")==targetMid&&row.value("replyTarget").toString().isEmpty();
                if(row.value("message")=="00000000-0000-4000-8000-000000000992")missing=row.value("replyTo")=="00000000-0000-4000-8000-000000000991"&&row.value("replyTarget").toString().isEmpty();}
            return ambiguous&&missing&&!hub.sendAccountReply(keyOf(targetMid,true),"Cannot quote ambiguous target")?0:7;
        }
        const bool seed=mode=="seed",running=mode=="run",deliver=mode=="deliver",edit=mode=="edit-target",erase=mode=="delete-target",eraseReply=mode=="delete-reply";
        if(!seed&&!running&&!deliver&&!edit&&!erase&&!eraseReply)return 29;
        if(!third){sync.setEnabled(true);hub.setNearbyTaskPort(sync.port());}
        hub.setDisplayName(role);
        QTimer poll;poll.setInterval(50);bool sent=false,secondSent=false;
        const auto readyName=own+".reply-"+mode+".ready";
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            bool authenticated=false;
            if(!third){
                const auto routes=hub.nearbyTaskRoutes();sync.setRoutes(routes);
                bool direct=false,cap=false;
                for(const auto &v:hub.peers()){const auto r=v.toMap();if(r.value("id")==linkedId&&r.value("connectionStatus")=="direct")direct=true;}
                for(const auto &v:routes){const auto r=v.toMap();if(r.value("fingerprint").toByteArray()==linkedPin&&r.value("linkedTextSync").toInt()==15)cap=true;}
                authenticated=direct&&cap;
            }
            if(seed){
                if(source&&!sent){if(!hub.sendTo(thirdId,rootText))return;sent=true;}
                if(source)for(const auto &v:history.load(thirdId)){const auto r=v.toMap();if(r.value("text")==rootText&&r.value("delivery")=="sent"){
                    rootMid=r.value("messageId").toString();fileWrite("reply-root-id",rootMid.toLatin1());}}
                if(!source)rootMid=QString::fromLatin1(fileRead("reply-root-id"));
                if(rootMid.isEmpty()||localRow(rootMid).value("text")!=rootText)return;
                if(third&&!sent){hub.selectPeer(pcId);if(!hub.sendReply(thirdText,rootMid))return;sent=true;}
                if(third)for(const auto &v:history.load(pcId)){const auto r=v.toMap();if(r.value("text")==thirdText&&r.value("delivery")=="sent"){
                    targetMid=r.value("messageId").toString();fileWrite("reply-target-id",targetMid.toLatin1());}}
                if(!third)targetMid=QString::fromLatin1(fileRead("reply-target-id"));
                if(targetMid.isEmpty()||localRow(targetMid).value("text")!=thirdText)return;
                if(source&&!secondSent){if(!hub.sendAccountReply(keyOf(targetMid,false),nativeText))return;secondSent=true;}
                if(source)for(const auto &v:history.load(thirdId)){const auto r=v.toMap();if(r.value("text")==nativeText&&r.value("delivery")=="sent"){
                    nativeMid=r.value("messageId").toString();fileWrite("reply-native-id",nativeMid.toLatin1());}}
                if(!source)nativeMid=QString::fromLatin1(fileRead("reply-native-id"));
                if(nativeMid.isEmpty()||localRow(nativeMid).value("text")!=nativeText)return;
                if(phone){const auto row=grouped(keyOf(nativeMid,true));
                    if(row.value("replyTargetSourceRecordKey")!=keyOf(targetMid,false)||!row.value("replyAvailable").toBool()||
                        !row.value("accountReplyKnown").toBool()||localRow(nativeMid).contains("replyTo")){app.exit(30);return;}}
                else if(localRow(nativeMid).value("replyTo")!=targetMid){app.exit(31);return;}
            }
            if(running){
                if(phone){
                    if(hub.accountReadStatus(operation)!="origin-queued")return;
                    const auto rows=hub.accountReplyOutbox(targetKey);
                    if(rows.size()!=1||rows.first().toMap().value("status")!="origin-queued"||
                        rows.first().toMap().value("targetRecordKey")!=targetKey||hub.queueAccountReply(targetKey,routedText)!=operation){app.exit(32);return;}
                }else if(source){
                    for(const auto &v:history.load(thirdId)){const auto row=v.toMap();if(row.value("text")!=routedText)continue;
                        routedMid=row.value("messageId").toString();}
                    if(routedMid.isEmpty()||!hub.experimentalRoutedTextAuthority(thirdId,routedMid))return;
                    if(localRow(routedMid).value("replyTo")!=targetMid||!localRow(routedMid).value("_nearbyQueued").toBool()||
                        !fileWrite("reply-routed-id",routedMid.toLatin1())){app.exit(33);return;}
                }
            }
            if(deliver){
                const auto row=localRow(routedMid);
                if(row.value("text")!=routedText||row.value("_nearbyQueued").toBool())return;
                if(phone){const auto m=grouped(keyOf(routedMid,true));const auto rows=hub.accountReplyOutbox(targetKey);
                    if(m.value("replyTargetSourceRecordKey")!=targetKey||!m.value("replyAvailable").toBool()||
                        rows.size()!=1||rows.first().toMap().value("status")!="source-updated"||rows.first().toMap().value("receiptStatus")!="origin-queued"){app.exit(34);return;}}
                else if(row.value("replyTo")!=targetMid){app.exit(35);return;}
            }
            if(edit||erase){
                if(third&&!sent){hub.selectPeer(pcId);if(!(erase?hub.deleteMessageForEveryone(targetMid):hub.editMessageForEveryone(targetMid,editText)))return;sent=true;}
                const auto row=localRow(targetMid);
                if(row.value("_mutationRevision").toInt()!=(erase?2:1)||row.value("messageDeleted").toBool()!=erase||
                    (!erase&&row.value("text")!=editText)||row.contains("_nearbyMutationOp"))return;
                if(phone){const auto m=grouped(keyOf(routedMid,true));
                    if(m.value("accountReplyTo")!=targetMid||m.value("replyTargetSourceRecordKey")!=targetKey||m.value("replyAvailable").toBool()==erase||
                        (erase&&!hub.queueAccountReply(targetKey,"Cannot quote deleted target").isEmpty())){app.exit(36);return;}}
            }
            if(eraseReply){
                if(source&&!sent){hub.selectPeer(thirdId);if(!hub.deleteMessageForEveryone(routedMid))return;sent=true;}
                const auto row=localRow(routedMid);
                if(!row.value("messageDeleted").toBool()||row.value("_mutationRevision").toInt()!=1||row.contains("_nearbyMutationOp"))return;
                if(row.contains("replyTo")||row.contains("_linkedReplyTo")||row.contains("_linkedReplyTargetKey")){app.exit(39);return;}
                if(phone){const auto rows=hub.accountReplyOutbox(targetKey);
                    if(rows.size()!=1||rows.first().toMap().value("status")!="source-updated"||rows.first().toMap().value("pending").toBool()){app.exit(40);return;}
                    const auto path=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-read-actions-v1/"+hub.experimentalAccountPrincipal()+"/outbox/"+operation+".json");
                    QFile f(path);if(!f.open(QIODevice::ReadOnly)||QJsonDocument::fromJson(f.readAll()).object().value("sourceObserved")!=QJsonValue(true)){app.exit(41);return;}
                }
            }
            if(!third&&!authenticated)return;
            if(!fileWrite(readyName,"ok")){app.exit(37);return;}
            const QStringList roles=running?QStringList{"pc","phone"}:QStringList{"pc","phone","third"};
            for(const auto &r:roles)if(fileRead("fixture-"+r+".reply-"+mode+".ready")!="ok")return;
            poll.stop();QTimer::singleShot(500,&app,[&]{app.exit(0);});
        });poll.start();QTimer::singleShot(22000,&app,[&]{app.exit(38);});return app.exec();
    }
    if(mutationFixture){
        const auto mode=args[3].mid(QString("chat-sync-mutation-").size());
        const bool third=role=="third",source=role=="pc";
        const auto pcId=QString::fromLatin1(fileRead("fixture-pc.id"));
        const auto phoneId=QString::fromLatin1(fileRead("fixture-phone.id"));
        const auto thirdId=QString::fromLatin1(fileRead("fixture-third.id"));
        const auto thirdPin=QByteArray::fromHex(fileRead("fixture-third.pin"));
        const auto phonePin=QByteArray::fromHex(fileRead("fixture-phone.pin"));
        const auto pcPin=QByteArray::fromHex(fileRead("fixture-pc.pin"));
        const auto linkedId=source?phoneId:pcId;const auto linkedPin=source?phonePin:pcPin;
        const auto scope=pairing.pairingScope(linkedId);
        if(!third&&!(source&&mode=="revoke-deliver")&&mode!="revoke-requester-restart"&&pairing.verifiedPeer(linkedPin)!=linkedId)return 11;
        const QString original="Original authoritative message",edited="Edited on linked phone\nسلام";
        const QString second="Second original message";
        ChatHistory history("nearby-v1");
        auto mid=QString::fromLatin1(fileRead("mutation-message-id"));
        auto secondMid=QString::fromLatin1(fileRead("mutation-second-id"));
        const auto localRow=[&](const QString &id){
            const auto rows=history.load(third?pcId:thirdId);
            for(const auto &v:rows){const auto r=v.toMap();if(r.value("messageId")==id)return r;}
            return QVariantMap{};
        };
        TaskStore tasks(coordination.filePath(own+".mutation-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);if(!third)sync.useLinkedTextHistory(&hub);
        const bool deleting=mode.startsWith("delete"),revoking=mode.startsWith("revoke");
        const QString action=deleting?"delete":revoking?"revoke":"edit";
        const auto anchorId=revoking?secondMid:mid;
        const auto key=NearlineAccountIdentity::recordKey(pcId,thirdId,anchorId,true);
        const auto opFile="mutation-"+action+"-op",intentFile="mutation-"+action+"-intent",wireFile="mutation-"+action+"-wire";
        if(mode.endsWith("-stage")){
            if(!phone)return 12;
            const auto row=localRow(anchorId);
            if(row.isEmpty()||row.value("_linkedHistoryOrigin")!=pcId||
                row.value("_mutationRevision").toInt()!=(deleting?1:0))return 13;
            hub.setExperimentalUnifiedUi(true);
            QString groupId;
            const auto expectedRevision=deleting?1:0;
            const auto body=revoking?QStringLiteral("Revoked edit"):edited;
            for(const auto &value:hub.experimentalUnifiedGroups()){
                const auto group=value.toMap();
                for(const auto &entry:group.value("messages").toList()){
                    const auto candidate=entry.toMap();
                    if(candidate.value("sourceRecordKey")!=key)continue;
                    if(!candidate.value("canRouteMutation").toBool()||candidate.value("accountMutationRevision").toInt()!=expectedRevision)return 240;
                    groupId=group.value("conversationId").toString();
                }
            }
            if(groupId.isEmpty()||!hub.mutateExperimentalUnified("unrelated-group",key,body,deleting,expectedRevision).isEmpty()
                ||!hub.mutateExperimentalUnified(groupId,key,body,deleting,expectedRevision+1).isEmpty())return 241;
            const auto op=hub.mutateExperimentalUnified(groupId,key,body,deleting,expectedRevision);
            if(!hub.mutateExperimentalUnified(groupId,key,"Different in-flight mutation",false,expectedRevision).isEmpty())return 242;
            auto intent=hub.nextAccountRead(pcId,pcPin,scope,true,true,true,true,true);
            if(op.isEmpty()||intent.value("operation")!=op||hub.accountReadStatus(op)!="pending"||
                hub.routedMutationStatus(key).value("status")!="pending"||!hub.routedMutationStatus(key).value("pending").toBool()||
                (deleting?hub.queueAccountDelete(key):hub.queueAccountEdit(key,revoking?"Revoked edit":edited))!=op||
                !hub.queueAccountEdit(key,"Different in-flight mutation").isEmpty()||
                !hub.nextAccountRead(pcId,pcPin,scope,true,true,true,true).isEmpty()||
                !hub.queueAccountDelete(NearlineAccountIdentity::recordKey(pcId,thirdId,anchorId,false)).isEmpty())return 14;
            return fileWrite(opFile,op.toLatin1())&&fileWrite(intentFile,QJsonDocument(intent).toJson(QJsonDocument::Compact))?0:15;
        }
        const auto intent=QJsonDocument::fromJson(fileRead(intentFile)).object();
        const auto operation=QString::fromLatin1(fileRead(opFile));
        if(mode=="edit-capability-missing"){
            if(!source)return 9;
            const auto response=hub.acceptAccountRead(intent,phoneId,phonePin,scope,true,true,true,true,true);
            if(response.value("status")!="retry"||localRow(mid).value("text")!=original||localRow(mid).contains("_nearbyMutationOp"))return 8;
            history.saveContactMetadata(thirdId,QJsonDocument::fromJson(fileRead("mutation-capability-backup")).object().toVariantMap());
            return 0;
        }
        if(mode.endsWith("-replay")){
            if(!source)return 16;
            const auto row=localRow(anchorId);const auto wire=row.value("_nearbyMutationOp").toString();
            if(wire.size()!=36||wire==operation||!hub.experimentalRoutedMutationAuthority(thirdId,anchorId)||
                row.value("_mutationRevision").toInt()!=(deleting?2:1)||row.value("messageDeleted").toBool()!=deleting)return 17;
            const auto path=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-read-actions-v1/"+hub.experimentalAccountPrincipal()+"/receipts/"+
                QString::fromLatin1(QCryptographicHash::hash(phoneId.toUtf8()+phonePin+scope+operation.toUtf8(),QCryptographicHash::Sha256).toHex())+".json");
            QFile f(path);if(!f.open(QIODevice::ReadOnly))return 18;auto reservation=QJsonDocument::fromJson(f.readAll()).object();f.close();
            if(reservation.value("sourceOperation")!=wire)return 19;
            reservation["receipt"]=QJsonObject{};QSaveFile out(path);
            if(!out.open(QIODevice::WriteOnly)||out.write(QJsonDocument(reservation).toJson(QJsonDocument::Compact))<0||!out.commit()||hub.experimentalRoutedMutationAuthority(thirdId,anchorId))return 20;
            if(hub.acceptAccountRead(intent,phoneId,phonePin,scope,true,true,true,true,true).value("status")!="origin-queued"||
                !hub.experimentalRoutedMutationAuthority(thirdId,anchorId)||localRow(anchorId).value("_nearbyMutationOp")!=wire)return 21;
            auto changed=intent;changed["revision"]=intent.value("revision").toInt()+1;
            auto stale=intent;stale["operation"]=QUuid::createUuid().toString(QUuid::WithoutBraces);
            auto wrongPin=stale;wrongPin["operation"]=QUuid::createUuid().toString(QUuid::WithoutBraces);wrongPin["peerPin"]=QString(64,'a');
            auto wrongDirection=stale;wrongDirection["outgoing"]=false;
            if(hub.acceptAccountRead(changed,phoneId,phonePin,scope,true,true,true,true,true).value("status")!="conflict"||
                hub.acceptAccountRead(stale,phoneId,phonePin,scope,true,true,true,true,true).value("status")!="conflict"||
                hub.acceptAccountRead(wrongPin,phoneId,phonePin,scope,true,true,true,true,true).value("status")!="conflict"||
                !hub.acceptAccountRead(wrongDirection,phoneId,phonePin,scope,true,true,true,true,true).isEmpty()||
                !hub.acceptAccountRead(intent,phoneId,phonePin,scope,true,true,true,true).isEmpty()||
                !hub.acceptAccountRead(intent,phoneId,phonePin,QByteArray(32,'z'),true,true,true,true,true).isEmpty())return 22;
            return fileWrite(wireFile,wire.toLatin1())?0:23;
        }
        if(mode=="revoke-requester"||mode=="revoke-requester-restart"){
            if(!phone)return 5;
            if(mode=="revoke-requester"&&!pairing.unpair(pcId))return 4;
            const auto status=hub.routedMutationStatus(key);
            if(status.value("status")!="revoked"||status.value("pending").toBool()||status.value("operation")!=operation||
                !hub.queueAccountEdit(key,"Cannot act after unpair").isEmpty())return 3;
            return 0;
        }
        if(mode=="revoke-check"){
            if(!source||!pairing.setDeviceDisabled(phoneId,true)||hub.experimentalRoutedMutationAuthority(thirdId,secondMid)||
                !hub.acceptAccountRead(intent,phoneId,phonePin,scope,true,true,true,true,true).isEmpty())return 24;
            return 0;
        }
        const bool seed=mode=="seed",running=mode.endsWith("-run"),delivering=mode.endsWith("-deliver");
        if(!seed&&!running&&!delivering)return 25;
        if(!third&&!(revoking&&delivering)){
            sync.setEnabled(true);hub.setNearbyTaskPort(sync.port());
        }
        hub.setDisplayName(role);
        QTimer poll;poll.setInterval(50);bool sent=false,secondSent=false;
        const auto readyName=own+".mutation-"+mode+".ready";
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            bool authenticatedCap=false;
            if(!third&&!(revoking&&delivering)){
                auto routes=hub.nearbyTaskRoutes();
                for(auto &v:routes){auto r=v.toMap();if(r.value("fingerprint").toByteArray()==linkedPin&&(r.value("linkedTextSync").toInt()==13||r.value("linkedTextSync").toInt()==15)){
                    authenticatedCap=true;r["linkedTextSync"]=13;v=r;}}
                sync.setRoutes(routes);
                // Source route must be challenge-verified, not just beacon metadata.
                bool direct=false;
                for(const auto &v:hub.peers()){const auto r=v.toMap();if(r.value("id")==linkedId&&r.value("connectionStatus")=="direct")direct=true;}
                authenticatedCap=authenticatedCap&&direct;
            }
            if(seed&&source){
                if(!sent){if(!hub.sendTo(thirdId,original))return;sent=true;}
                const auto prior=history.load(thirdId);
                for(const auto &v:prior){const auto r=v.toMap();if(r.value("text")==original&&r.value("delivery")=="sent"){
                    mid=r.value("messageId").toString();fileWrite("mutation-message-id",mid.toLatin1());}}
                if(mid.isEmpty())return;
                if(!secondSent){if(!hub.sendTo(thirdId,second))return;secondSent=true;}
                for(const auto &v:history.load(thirdId)){const auto r=v.toMap();if(r.value("text")==second&&r.value("delivery")=="sent"){
                    secondMid=r.value("messageId").toString();fileWrite("mutation-second-id",secondMid.toLatin1());}}
                if(secondMid.isEmpty()||history.loadContactMetadata(thirdId).value("verifiedMutationPin").toString()!=QString::fromLatin1(thirdPin.toHex())||!authenticatedCap)return;
            }
            if(seed&&!source){
                mid=QString::fromLatin1(fileRead("mutation-message-id"));secondMid=QString::fromLatin1(fileRead("mutation-second-id"));
                if(mid.isEmpty()||secondMid.isEmpty()||localRow(mid).value("text")!=original||localRow(secondMid).value("text")!=second)return;
                if(!third&&(!authenticatedCap||sync.chatRowsReceived()<2))return;
            }
            if(running){
                if(!authenticatedCap)return;
                if(phone){if(hub.accountReadStatus(operation)!="origin-queued")return;
                    if(hub.routedMutationStatus(key).value("status")!="origin-queued"||!hub.routedMutationStatus(key).value("pending").toBool()||
                        (deleting?hub.queueAccountDelete(key):hub.queueAccountEdit(key,revoking?"Revoked edit":edited))!=operation){app.exit(7);return;}
                    // Settled replica retains prior content until actual third-party ACK.
                    if(localRow(anchorId).value("text")!=(deleting?edited:revoking?second:original)){app.exit(26);return;}}
                else if(source){
                    const auto row=localRow(anchorId);if(!hub.experimentalRoutedMutationAuthority(thirdId,anchorId))return;
                    if(row.value("_mutationRevision").toInt()!=(deleting?2:1)||row.value("messageDeleted").toBool()!=deleting){app.exit(27);return;}
                }
            }
            if(delivering){
                const auto row=localRow(anchorId);
                if(revoking){if(source){if(hub.experimentalRoutedMutationAuthority(thirdId,anchorId)||!row.contains("_nearbyMutationOp")){app.exit(28);return;}}
                    else if(row.value("text")!=second||row.value("_mutationRevision").toInt()!=0){app.exit(29);return;}}
                else {
                    if(row.value("_mutationRevision").toInt()!=(deleting?2:1)||row.value("messageDeleted").toBool()!=deleting||
                        (!deleting&&row.value("text")!=edited)||row.contains("_nearbyMutationOp"))return;
                    if(phone&&(hub.routedMutationStatus(key).value("status")!="source-updated"||hub.routedMutationStatus(key).value("pending").toBool()||
                        hub.routedMutationStatus(key).value("receiptStatus")!="origin-queued")){app.exit(6);return;}
                    if(!third&&!authenticatedCap)return;
                }
            }
            if(!fileWrite(readyName,"ok")){app.exit(30);return;}
            const QStringList peers=seed||delivering?(revoking?QStringList{"pc","third"}:QStringList{"phone","pc","third"}):QStringList{"phone","pc"};
            for(const auto &r:peers)if(fileRead("fixture-"+r+".mutation-"+mode+".ready")!="ok")return;
            poll.stop();QTimer::singleShot(revoking&&delivering?2500:500,&app,[&]{
                if(revoking&&delivering&&(source?!localRow(secondMid).contains("_nearbyMutationOp"):localRow(secondMid).value("text")!=second)){app.exit(31);return;}
                app.exit(0);
            });
        });poll.start();QTimer::singleShot(20000,&app,[&]{app.exit(32);});return app.exec();
    }
    if(longHistory){
        const auto peerPin=QByteArray::fromHex(fileRead(other+".pin")),scope=pairing.pairingScope(QString::fromLatin1(fileRead(other+".id")));
        const auto peerId=QString::fromLatin1(fileRead(other+".id"));
        if(pairing.verifiedPeer(peerPin)!=peerId)return 181;
        TaskStore tasks(coordination.filePath(own+".long-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);
        const bool seed=args[3]=="chat-sync-long-first",delta=args[3]=="chat-sync-long-delta";
        const int expected=seed?2:3,changes=seed?2:delta?1:0;
        const auto sc=QString::fromLatin1(QCryptographicHash::hash(QByteArray("nearline-linked-text-long-v1:")+hub.experimentalAccountPrincipal().toLatin1()+peerId.toUtf8()+peerPin+scope,QCryptographicHash::Sha256).toHex());
        if(hub.linkedTextJournalHead(true,true,true)!=expected||hub.linkedTextCheckpoint(sc,true,true,true)!=expected-changes||
            !hub.exportLinkedTextHistory({},10,true,true).isEmpty())return 182;
        const auto candidate=hub.exportLinkedTextHistory({},1,true,true,true);
        if(candidate.size()!=1||hub.importLinkedTextHistory(candidate,peerId,true,true))return 183;
        auto invalid=candidate.first().toObject();invalid["text"]=QString(256*1024+1,u'x');
        if(hub.importLinkedTextHistory({invalid},peerId,true,true,true))return 183;
        invalid["text"]=QString("invalid")+QChar(1);
        if(hub.importLinkedTextHistory({invalid},peerId,true,true,true))return 183;
        sync.setEnabled(true);
        const auto round=args[3]+QString(".port");
        if(!sync.port()||!fileWrite(own+round,QByteArray::number(sync.port())))return 184;
        QTimer poll;poll.setInterval(50);bool configured=false;
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if(!configured){const auto port=fileRead(other+round).toInt();if(!port)return;
                sync.setRoutes({QVariantMap{{"address","127.0.0.1"},{"port",port},{"fingerprint",peerPin},{"linkedTextSync",11}}});configured=true;}
            hub.selectPeer(otherChat);const auto rows=hub.messages();
            if(rows.size()!=expected||sync.unchangedChatSessions()==0||hub.linkedTextCheckpoint(sc,true,true,true)!=expected)return;
            for(int n=1;n<=expected;++n){const auto row=rows.at(n-1).toMap();
                if(row.value("text").toString()!=longBody(phone?"pc":"phone",n)||row.value("_linkedHistoryOrigin")!=peerId){app.exit(185);return;}}
            if(!hub.nearbyPinnedCertificate(otherChat).isEmpty()||(!changes&&(sync.chatRowsSent()||sync.chatRowsReceived()))||
                (changes&&(sync.chatRowsSent()<changes||sync.chatRowsReceived()<changes))){app.exit(186);return;}
            if(!fileWrite(own+round+".ready","ok")){app.exit(187);return;}
            if(fileRead(other+round+".ready")=="ok"){poll.stop();QTimer::singleShot(500,&app,[&]{app.exit(0);});}
        });poll.start();QTimer::singleShot(18000,&app,[&]{app.exit(188);});return app.exec();
    }
    if(pinActions){
        const auto peerPin=QByteArray::fromHex(fileRead(other+".pin"));
        const auto peerId=QString::fromLatin1(fileRead(other+".id"));
        const auto scope=pairing.pairingScope(peerId);
        if(pairing.verifiedPeer(peerPin)!=peerId)return 234;
        const auto mid=QStringLiteral("00000000-0000-4000-8000-000000000501"),legacyMid=QStringLiteral("00000000-0000-4000-8000-000000000502");
        const auto key=NearlineAccountIdentity::recordKey(peerId,otherChat,mid,!phone),legacyKey=NearlineAccountIdentity::recordKey(peerId,otherChat,legacyMid,!phone);
        const auto round="."+args[3];
        const bool seed=args[3]=="chat-sync-pin-seed",stage=args[3]=="chat-sync-pin-stage",set=args[3]=="chat-sync-pin-set";
        const bool removeStage=args[3]=="chat-sync-pin-unset-stage",remove=args[3]=="chat-sync-pin-unset",replay=args[3]=="chat-sync-pin-replay",revoke=args[3]=="chat-sync-pin-revoke";
        if(revoke&&!phone&&!pairing.setDeviceDisabled(peerId,true))return 235;
        TaskStore tasks(coordination.filePath(own+".pin-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);
        auto localRow=[&](){ChatHistory h("nearby-v1");const auto rows=h.load(ownChat);if(rows.size()!=2)return QVariantMap{};
            for(const auto &v:rows){const auto r=v.toMap();if(r.value("messageId")==mid)return r;}return QVariantMap{};};
        auto state=[&](int revision,bool pinned,bool localPinned){
            hub.selectPeer(otherChat);const auto rows=hub.messages();if(rows.size()!=2||!hub.nearbyPinnedCertificate(otherChat).isEmpty())return false;
            bool target=false,legacy=false,groupTarget=false,groupLegacy=false;
            for(const auto &v:rows){const auto r=v.toMap();if(r.value("_linkedHistoryOrigin")!=peerId||r.value("outgoing").toBool()!=!phone)return false;
                if(r.value("messageId")==mid)target=r.contains("_accountPinRevision")&&r.value("_accountPinRevision").toInt()==revision&&r.value("_accountPinned").toBool()==pinned&&r.value("pinnedLocal",false).toBool()==localPinned;
                if(r.value("messageId")==legacyMid)legacy=r.contains("_accountPinRevision")&&r.value("_accountPinRevision").toInt()==0&&r.value("_accountPinned").toBool()&&!r.value("pinnedLocal").toBool();}
            for(const auto &v:hub.experimentalAccountConversations())for(const auto &m:v.toMap().value("messages").toList()){
                const auto msg=m.toMap();
                if(msg.value("sourceRecordKey")==key)groupTarget=msg.value("accountPinKnown").toBool()&&msg.value("accountPinned").toBool()==pinned&&msg.value("accountPinRevision").toInt()==revision;
                if(msg.value("sourceRecordKey")==legacyKey)groupLegacy=msg.value("accountPinKnown").toBool()&&msg.value("accountPinned").toBool()&&msg.value("accountPinRevision").toInt()==0;
            }
            return target&&legacy&&groupTarget&&groupLegacy;
        };
        auto incomingIntent=[&](const QString &phase){return QJsonDocument::fromJson(fileRead(other+".pin-"+phase+"-intent")).object();};
        if(stage||removeStage){
            if(!state(stage?0:1,removeStage,false))return 236;
            if(removeStage){
                const auto incoming=incomingIntent("set");
                const auto row=localRow();const auto srcOp=row.value("_linkedPinOperation").toString();
                if(srcOp.size()!=36||srcOp==incoming.value("operation").toString()||!row.value("pinnedLocal").toBool())return 237;
                const auto dir=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-read-actions-v1/"+hub.experimentalAccountPrincipal()+"/receipts");
                const auto path=QDir(dir).filePath(QString::fromLatin1(QCryptographicHash::hash(peerId.toUtf8()+peerPin+scope+incoming.value("operation").toString().toUtf8(),QCryptographicHash::Sha256).toHex())+".json");
                QFile f(path);if(!f.open(QIODevice::ReadOnly))return 238;
                auto reservation=QJsonDocument::fromJson(f.readAll()).object();f.close();
                if(reservation.value("sourceOperation")!=srcOp)return 239;
                reservation["receipt"]=QJsonObject{};QSaveFile save(path);
                if(!save.open(QIODevice::WriteOnly)||save.write(QJsonDocument(reservation).toJson(QJsonDocument::Compact))<0||!save.commit())return 240;
                if(hub.acceptAccountRead(incoming,peerId,peerPin,scope,true,true,true).value("status")!="origin-applied"
                    ||localRow().value("_linkedPinOperation")!=srcOp||localRow().value("_accountPinRevision").toInt()!=1)return 241;
                auto changed=incoming;changed["pinned"]=false;
                auto stale=changed;stale["operation"]="00000000-0000-4000-8000-000000000503";
                auto badPin=incoming;badPin["operation"]="00000000-0000-4000-8000-000000000504";badPin["peerPin"]=QString::fromLatin1(QByteArray(32,'x').toHex());
                auto badDir=incoming;badDir["operation"]="00000000-0000-4000-8000-000000000505";badDir["outgoing"]=!phone;
                if(hub.acceptAccountRead(changed,peerId,peerPin,scope,true,true,true).value("status")!="conflict"
                    ||hub.acceptAccountRead(stale,peerId,peerPin,scope,true,true,true).value("status")!="conflict"
                    ||hub.acceptAccountRead(badPin,peerId,peerPin,scope,true,true,true).value("status")!="conflict"
                    ||hub.acceptAccountRead(badDir,peerId,peerPin,scope,true,true,true).value("status")!="conflict"
                    ||!hub.acceptAccountRead(incoming,peerId,peerPin,QByteArray(32,'z'),true,true,true).isEmpty()
                    ||!hub.acceptAccountRead(incoming,peerId,peerPin,scope,true,true,false).isEmpty())return 242;
                // The old per-device pin toggle remains local on an imported row.
                hub.selectPeer(otherChat);
                if(!hub.setMessagePinnedHere(mid,true)||!state(1,true,true))return 243;
            }
            if(!hub.experimentalUnifiedGroups().isEmpty())return 63;
            hub.setExperimentalUnifiedUi(true);
            QString group;
            for(const auto &value:hub.experimentalUnifiedGroups()){
                const auto g=value.toMap();if(g.value("transportPeerIds").toStringList().contains(otherChat))group=g.value("conversationId").toString();
            }
            if(group.isEmpty()||hub.pinExperimentalUnified("wrong-group",key,stage)
                ||!hub.pinExperimentalUnified(group,key,stage)||hub.pinExperimentalUnified(group,key,stage))return 64;
            const auto op=hub.nextAccountRead(peerId,peerPin,scope,true,true,true).value("operation").toString();
            bool pending=false;
            for(const auto &v:hub.experimentalUnifiedGroups())for(const auto &m:v.toMap().value("messages").toList()){
                const auto msg=m.toMap();
                if(msg.value("sourceRecordKey")==key&&msg.value("pinPending").toBool()&&!msg.value("pinEnabled").toBool())pending=true;
            }
            if(!pending)return 65;
            if(op.isEmpty()||hub.accountReadStatus(op)!="pending"||!hub.queueAccountPin(NearlineAccountIdentity::recordKey(peerId,otherChat,mid,phone),true).isEmpty()
                ||!hub.nextAccountRead(peerId,peerPin,scope,true,true,false).isEmpty())return 244;
            const auto intent=hub.nextAccountRead(peerId,peerPin,scope,true,true,true);const QString phase=stage?"set":"unset";
            return intent.value("operation")==op&&fileWrite(own+".pin-"+phase+"-id",op.toLatin1())
                &&fileWrite(own+".pin-"+phase+"-intent",QJsonDocument(intent).toJson(QJsonDocument::Compact))?0:245;
        }
        if(replay){
            if(!state(2,false,true))return 246;
            const auto op=localRow().value("_linkedPinOperation").toString();
            if(hub.acceptAccountRead(incomingIntent("unset"),peerId,peerPin,scope,true,true,true).value("status")!="origin-applied"||localRow().value("_linkedPinOperation")!=op)return 247;
            auto old=QJsonDocument::fromJson(fileRead(other+".pin-v1")).object();
            if(!hub.importLinkedTextHistory(QJsonArray{old},peerId,true,true)||!state(2,false,true))return 248;
            old["accountPinRevision"]=2;old["accountPinned"]=true;
            if(hub.importLinkedTextHistory(QJsonArray{old},peerId,true,true)||!state(2,false,true))return 249;
            // The source's ordinary local pin control advances only the
            // pin-aware journal, not the legacy text or reaction journals.
            const auto textHead=hub.linkedTextJournalHead(),reactionHead=hub.linkedTextJournalHead(true),pinHead=hub.linkedTextJournalHead(true,true);
            hub.selectPeer(ownChat);
            if(!hub.setMessagePinnedHere(legacyMid,false)||hub.linkedTextJournalHead()!=textHead||
                hub.linkedTextJournalHead(true)!=reactionHead||hub.linkedTextJournalHead(true,true)!=pinHead)return 60;
            // A negotiated v9 prepare captures exactly the pin generation,
            // rather than forcing five journals on every local UI mutation.
            if(!hub.refreshLinkedTextJournal(9)||hub.linkedTextJournalHead()!=textHead||hub.linkedTextJournalHead(true)!=reactionHead||hub.linkedTextJournalHead(true,true)!=pinHead+1)return 60;
            bool promoted=false;
            for(const auto &v:hub.exportLinkedTextHistory({},120,true,true)){const auto m=v.toObject();
                if(m.value("message")==legacyMid)promoted=m.value("accountPinned")==false&&m.value("accountPinRevision").toInt()==1;}
            if(!promoted)return 61;
            if(!hub.hideMessageHere(legacyMid))return 62;
            auto hidden=incomingIntent("set");
            hidden["operation"]="00000000-0000-4000-8000-000000000506";hidden["message"]=legacyMid;hidden["revision"]=1;hidden["pinned"]=true;
            if(hub.acceptAccountRead(hidden,peerId,peerPin,scope,true,true,true).value("status")!="conflict")return 63;
            const auto pending=hub.queueAccountPin(key,true);
            return !pending.isEmpty()&&fileWrite(own+".pin-revoke-id",pending.toLatin1())?0:250;
        }
        if(revoke){
            if(!state(2,false,true)||(!phone&&(hub.accountReadStatus(QString::fromLatin1(fileRead(own+".pin-revoke-id")))!="revoked"
                ||!hub.acceptAccountRead(incomingIntent("unset"),peerId,peerPin,scope,true,true,true).isEmpty())))return 251;
            hub.setVerifiedAccountMembership(phone?"phone":"pc",{});
            return !hub.accountLinkAllowed(peerId,peerPin,scope)&&hub.acceptAccountRead(incomingIntent("unset"),peerId,peerPin,scope,true,true,true).isEmpty()?0:252;
        }
        const QString phase=set?"set":"unset";const auto request=QString::fromLatin1(fileRead(own+".pin-"+phase+"-id"));
        if(!seed&&(request.isEmpty()||hub.accountReadStatus(request)!="pending"))return 253;
        const auto checkpointScope=QString::fromLatin1(QCryptographicHash::hash(QByteArray("nearline-linked-text-pin-v1:")+hub.experimentalAccountPrincipal().toLatin1()+peerId.toUtf8()+peerPin+scope,QCryptographicHash::Sha256).toHex());
        const auto initialHead=hub.linkedTextJournalHead(true,true),initialHave=hub.linkedTextCheckpoint(checkpointScope,true,true);
        sync.setEnabled(true);
        if(!sync.port()||!fileWrite(own+round+".port",QByteArray::number(sync.port())))return 254;
        QTimer poll;poll.setInterval(50);bool configured=false;
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if(!configured){const auto port=fileRead(other+round+".port").toInt();if(!port)return;
                sync.setRoutes({QVariantMap{{"address","127.0.0.1"},{"port",port},{"fingerprint",peerPin},{"linkedTextSync",9}}});configured=true;}
            if(!seed&&hub.accountReadStatus(request)!="origin-applied")return;
            if(!state(seed?0:set?1:2,set,remove))return;
            if(!seed){const auto row=localRow();const auto op=row.value("_linkedPinOperation").toString();
                if(op.size()!=36||op==incomingIntent(phase).value("operation").toString()||row.value("_accountPinRevision").toInt()!=(set?1:2)
                    ||row.value("pinnedLocal").toBool()!=set||row.contains("_nearbyMutationOp")||row.contains("_nearbyReactionOp")||row.contains("_nearbyReadOp")){app.exit(55);return;}
                if(set){bool saved=false;for(const auto &v:hub.exportLinkedTextHistory({},120,true,true)){const auto m=v.toObject();
                    if(m.value("message")==mid){saved=fileWrite(own+".pin-v1",QJsonDocument(m).toJson(QJsonDocument::Compact));break;}}
                    if(!saved){app.exit(56);return;}}
            }
            const auto expected=seed?2:1;
            const auto sourceHead=hub.linkedTextJournalHead(true,true),checkpoint=hub.linkedTextCheckpoint(checkpointScope,true,true);
            if(sourceHead>initialHead+(seed?0:1)||checkpoint>initialHave+expected){
                std::fprintf(stderr,"Pin duplicate durable delta: source %lld/%lld checkpoint %lld/%lld\n",static_cast<long long>(sourceHead),static_cast<long long>(initialHead+(seed?0:1)),static_cast<long long>(checkpoint),static_cast<long long>(initialHave+expected));
                app.exit(57);return;
            }
            // One side may observe the peer's committed state before its own
            // page is sent. Replays after an interrupted ACK can also increase
            // wire-page counters without creating a duplicate journal delta.
            if(!sync.unchangedChatSessions()||sync.chatRowsSent()<expected||sync.chatRowsReceived()<expected
                ||sourceHead!=initialHead+(seed?0:1)||checkpoint!=initialHave+expected)return;
            if(!fileWrite(own+round+".ready","ok")){app.exit(58);return;}
            if(fileRead(other+round+".ready")=="ok"){poll.stop();QTimer::singleShot(500,&app,[&]{app.exit(0);});}
        });poll.start();QTimer::singleShot(16000,&app,[&]{app.exit(59);});return app.exec();
    }
    if(reactionActions){
        const auto peerPin=QByteArray::fromHex(fileRead(other+".pin"));
        const auto peerId=QString::fromLatin1(fileRead(other+".id"));
        const auto scope=pairing.pairingScope(peerId);
        if(pairing.verifiedPeer(peerPin)!=peerId)return 207;
        const auto mid=QStringLiteral("00000000-0000-4000-8000-000000000401");
        const auto key=NearlineAccountIdentity::recordKey(peerId,otherChat,mid,!phone);
        const auto round="."+args[3];
        const bool seed=args[3]=="chat-sync-reaction-seed",stage=args[3]=="chat-sync-reaction-stage", set=args[3]=="chat-sync-reaction-set";
        const bool removeStage=args[3]=="chat-sync-reaction-remove-stage",remove=args[3]=="chat-sync-reaction-remove", replay=args[3]=="chat-sync-reaction-replay",revoke=args[3]=="chat-sync-reaction-revoke";
        if(revoke&&!phone&&!pairing.setDeviceDisabled(peerId,true))return 208;
        TaskStore tasks(coordination.filePath(own+".reaction-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);
        auto localRow=[&](){ChatHistory h("nearby-v1");const auto rows=h.load(ownChat);return rows.size()==1?rows.first().toMap():QVariantMap{};};
        auto replica=[&](){hub.selectPeer(otherChat);const auto rows=hub.messages();if(rows.size()!=1)return QVariantMap{};
            const auto row=rows.first().toMap();return row.value("_linkedHistoryOrigin")==peerId&&row.value("messageId")==mid&&row.value("outgoing").toBool()==!phone?row:QVariantMap{};};
        auto state=[&](int myRev,const QString &emoji,int peerRev,const QString &peerEmoji){
            const auto row=replica();
            if(row.isEmpty()||row.value("_myReactionRevision").toInt()!=myRev||row.value("myReaction").toString()!=emoji
                ||row.value("_peerReactionRevision").toInt()!=peerRev||row.value("peerReaction").toString()!=peerEmoji
                ||!hub.nearbyPinnedCertificate(otherChat).isEmpty())return false;
            for(const auto &v:hub.experimentalAccountConversations())for(const auto &m:v.toMap().value("messages").toList()){
                const auto msg=m.toMap();
                if(msg.value("sourceRecordKey")==key&&msg.value("myReaction").toString()==emoji
                    &&msg.value("_myReactionRevision").toInt()==myRev&&msg.value("peerReaction").toString()==peerEmoji
                    &&msg.value("_peerReactionRevision").toInt()==peerRev)return true;
            }
            return false;
        };
        auto incomingIntent=[&](const QString &phase){return QJsonDocument::fromJson(fileRead(other+".reaction-"+phase+"-intent")).object();};
        if(stage||removeStage){
            if(!state(stage?0:1,stage?QString{}:QString("👍"),2,"❤️"))return 209;
            if(removeStage){
                const auto incoming=incomingIntent("set");
                const auto row=localRow();const auto srcOp=row.value("_nearbyReactionOp").toString();
                if(srcOp.size()!=36||srcOp==incoming.value("operation").toString()||!hub.experimentalRoutedReactionAuthority(ownChat,mid,phone))return 210;
                const auto dir=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-read-actions-v1/"+hub.experimentalAccountPrincipal()+"/receipts");
                const auto path=QDir(dir).filePath(QString::fromLatin1(QCryptographicHash::hash(peerId.toUtf8()+peerPin+scope+incoming.value("operation").toString().toUtf8(),QCryptographicHash::Sha256).toHex())+".json");
                QFile f(path);if(!f.open(QIODevice::ReadOnly))return 211;
                auto reservation=QJsonDocument::fromJson(f.readAll()).object();f.close();
                if(reservation.value("sourceOperation")!=srcOp)return 212;
                reservation["receipt"]=QJsonObject{};QSaveFile save(path);
                if(!save.open(QIODevice::WriteOnly)||save.write(QJsonDocument(reservation).toJson(QJsonDocument::Compact))<0||!save.commit()
                    ||hub.experimentalRoutedReactionAuthority(ownChat,mid,phone))return 213;
                if(hub.acceptAccountRead(incoming,peerId,peerPin,scope,true,true).value("status")!="origin-queued"
                    ||localRow().value("_nearbyReactionOp")!=srcOp||!hub.experimentalRoutedReactionAuthority(ownChat,mid,phone))return 214;
                auto changed=incoming;changed["emoji"]="👎";
                auto stale=changed;stale["operation"]="00000000-0000-4000-8000-000000000402";
                auto wrongPin=incoming;wrongPin["operation"]="00000000-0000-4000-8000-000000000403";wrongPin["peerPin"]=QString::fromLatin1(QByteArray(32,'x').toHex());
                auto wrongPeer=incoming;wrongPeer["operation"]="00000000-0000-4000-8000-000000000404";wrongPeer["peer"]=otherChat;
                auto wrongDirection=incoming;wrongDirection["operation"]="00000000-0000-4000-8000-000000000405";wrongDirection["outgoing"]=!phone;
                if(hub.acceptAccountRead(changed,peerId,peerPin,scope,true,true).value("status")!="conflict"
                    ||hub.acceptAccountRead(stale,peerId,peerPin,scope,true,true).value("status")!="conflict"
                    ||hub.acceptAccountRead(wrongPin,peerId,peerPin,scope,true,true).value("status")!="conflict"
                    ||hub.acceptAccountRead(wrongPeer,peerId,peerPin,scope,true,true).value("status")!="conflict"
                    ||hub.acceptAccountRead(wrongDirection,peerId,peerPin,scope,true,true).value("status")!="conflict"
                    ||!hub.acceptAccountRead(incoming,peerId,QByteArray(32,'z'),scope,true,true).isEmpty()
                    ||!hub.acceptAccountRead(incoming,peerId,peerPin,QByteArray(32,'z'),true,true).isEmpty()
                    ||!hub.acceptAccountRead(incoming,peerId,peerPin,scope,true,false).isEmpty())return 215;
            }
            if(!hub.experimentalUnifiedGroups().isEmpty())return 233;
            hub.setExperimentalUnifiedUi(true);
            QString group;
            for(const auto &value:hub.experimentalUnifiedGroups()){
                const auto g=value.toMap();if(g.value("transportPeerIds").toStringList().contains(otherChat))group=g.value("conversationId").toString();
            }
            if(group.isEmpty()||hub.reactExperimentalUnified("wrong-group",key,"👍")
                ||!hub.reactExperimentalUnified(group,key,stage?"👍":"")||hub.reactExperimentalUnified(group,key,stage?"👍":""))return 234;
            const auto op=hub.nextAccountRead(peerId,peerPin,scope,true,true).value("operation").toString();
            bool pending=false;
            for(const auto &v:hub.experimentalUnifiedGroups())for(const auto &m:v.toMap().value("messages").toList()){
                const auto msg=m.toMap();
                if(msg.value("sourceRecordKey")==key&&msg.value("reactionPending").toBool()&&!msg.value("reactionEnabled").toBool())pending=true;
            }
            if(!pending)return 235;
            if(op.isEmpty()||hub.accountReadStatus(op)!="pending"||!hub.queueAccountReaction(NearlineAccountIdentity::recordKey(peerId,otherChat,mid,phone),"👍").isEmpty()
                ||!hub.nextAccountRead(peerId,peerPin,scope,true,false).isEmpty())return 216;
            const auto intent=hub.nextAccountRead(peerId,peerPin,scope,true,true);
            const auto phase=stage?QString("set"):QString("remove");
            return intent.value("operation")==op&&fileWrite(own+".reaction-"+phase+"-id",op.toLatin1())
                &&fileWrite(own+".reaction-"+phase+"-intent",QJsonDocument(intent).toJson(QJsonDocument::Compact))?0:217;
        }
        if(replay){
            if(!state(2,"",3,"😂")||!hub.experimentalRoutedReactionAuthority(ownChat,mid,phone))return 218;
            const auto row=localRow();const auto op=row.value("_nearbyReactionOp").toString();
            if(hub.acceptAccountRead(incomingIntent("remove"),peerId,peerPin,scope,true,true).value("status")!="origin-queued"||localRow().value("_nearbyReactionOp")!=op)return 219;
            auto old=QJsonDocument::fromJson(fileRead(other+".reaction-v1")).object();
            if(!hub.importLinkedTextHistory(QJsonArray{old},peerId,true)||!state(2,"",3,"😂"))return 220;
            old["myReactionRevision"]=2;old["myReaction"]="👍";
            if(hub.importLinkedTextHistory(QJsonArray{old},peerId,true)||!state(2,"",3,"😂"))return 221;
            old["myReaction"]="";old["peerReactionRevision"]=3;old["peerReaction"]="❤️";
            if(hub.importLinkedTextHistory(QJsonArray{old},peerId,true)||!state(2,"",3,"😂"))return 232;
            const auto pending=hub.queueAccountReaction(key,"👍");
            return !pending.isEmpty()&&fileWrite(own+".reaction-revoke-id",pending.toLatin1())?0:222;
        }
        if(revoke){
            if(!state(2,"",3,"😂")||(!phone&&(hub.accountReadStatus(QString::fromLatin1(fileRead(own+".reaction-revoke-id")))!="revoked"
                ||hub.experimentalRoutedReactionAuthority(ownChat,mid,phone)
                ||!hub.acceptAccountRead(incomingIntent("remove"),peerId,peerPin,scope,true,true).isEmpty())))return 223;
            const auto priorAccount=hub.experimentalAccountPrincipal();
            hub.setVerifiedAccountMembership(phone?"phone":"pc",{});
            if((phone&&hub.experimentalAccountPrincipal()==priorAccount)||hub.accountLinkAllowed(peerId,peerPin,scope)
                ||!hub.acceptAccountRead(incomingIntent("remove"),peerId,peerPin,scope,true,true).isEmpty())return 231;
            return 0;
        }
        const auto phase=set?QString("set"):QString("remove");
        const auto request=QString::fromLatin1(fileRead(own+".reaction-"+phase+"-id"));
        if(!seed&&(request.isEmpty()||hub.accountReadStatus(request)!="pending"))return 224;
        sync.setEnabled(true);
        if(!sync.port()||!fileWrite(own+round+".port",QByteArray::number(sync.port())))return 225;
        QTimer poll;poll.setInterval(50);bool configured=false;
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if(!configured){const auto port=fileRead(other+round+".port").toInt();if(!port)return;
                sync.setRoutes({QVariantMap{{"address","127.0.0.1"},{"port",port},{"fingerprint",peerPin},{"linkedTextSync",7}}});configured=true;}
            if(!seed&&hub.accountReadStatus(request)!="origin-queued")return;
            if(!state(seed?0:set?1:2,set?QString("👍"):QString{},remove?3:2,remove?QString("😂"):QString("❤️")))return;
            if(!seed){const auto row=localRow();const auto op=row.value("_nearbyReactionOp").toString();
                if(op.size()!=36||op==incomingIntent(phase).value("operation").toString()||!hub.experimentalRoutedReactionAuthority(ownChat,mid,phone)){app.exit(226);return;}
                if(set){const auto rows=hub.exportLinkedTextHistory({},120,true);
                    if(rows.size()!=1||!fileWrite(own+".reaction-v1",QJsonDocument(rows.first().toObject()).toJson(QJsonDocument::Compact))){app.exit(227);return;}}
            }
            if(!sync.unchangedChatSessions())return;
            if(sync.chatRowsSent()!=(remove?2:1)||sync.chatRowsReceived()!=(remove?2:1)){app.exit(228);return;}
            if(!fileWrite(own+round+".ready","ok")){app.exit(229);return;}
            if(fileRead(other+round+".ready")=="ok"){poll.stop();QTimer::singleShot(500,&app,[&]{app.exit(0);});}
        });poll.start();QTimer::singleShot(16000,&app,[&]{app.exit(230);});return app.exec();
    }
    if(automaticArchive){
        const auto peerPin=QByteArray::fromHex(fileRead(other+".pin"));
        const auto peerId=QString::fromLatin1(fileRead(other+".id"));
        const bool first=args[3]=="attachment-auto-first", reconnect=args[3]=="attachment-auto-reconnect";
        const bool unchanged=args[3]=="attachment-auto-unchanged", off=args[3]=="attachment-auto-default-off", revoked=args[3]=="attachment-auto-revoked";
        const bool expectedNew=first||reconnect;const int expected=first?1:2;
        const QString round="."+args[3];
        if(pairing.verifiedPeer(peerPin)!=peerId)return 195;
        if(revoked&&!phone&&!pairing.setDeviceDisabled(peerId,true))return 196;
        const auto root=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        LinkedAttachmentStore store(QDir(root).filePath("auto-archive-cache"));
        TaskStore tasks(coordination.filePath(own+".auto-archive-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);
        if(!off||phone)sync.useAccountAttachmentHistory(&store);
        const auto countReplica=[&](int limit){
            hub.selectPeer(otherChat);
            int found=0;
            const auto groupId=NearlineAccountIdentity::conversation(hub.experimentalAccountPrincipal(),NearlineAccountIdentity::principal({otherChat,QByteArray(32,phone?'c':'p')}));
            for(const auto &item:hub.messages()){
                const auto row=item.toMap();
                if(row.value("_linkedHistoryOrigin")!=peerId||row.value("kind")!="file")continue;
                int n=0;for(int j=1;j<=3;++j)if(row.value("messageId")==archiveId(j))n=j;
                if(n<1||n>limit||row.value("name")!=QString(phone?"pc":"phone")+QString("-document-%1.bin").arg(n)
                    ||row.value("receivedAt").toLongLong()!=1790000000000LL+n*1000)return -1;
                QFile f(row.value("archivePath").toString());if(!f.open(QIODevice::ReadOnly)||f.readAll()!=archivePayload(!phone,n))return -2;
                ++found;
            }
            if(!hub.nearbyPinnedCertificate(otherChat).isEmpty())return -3;
            if(found){
                bool grouped=false;
                for(const auto &v:hub.experimentalAccountConversations()){
                    const auto group=v.toMap();if(group.value("conversationId")!=groupId)continue;
                    grouped=group.value("messages").toList().size()==found;
                }
                if(!grouped)return -4;
            }
            return found;
        };
        const auto catalogVerified=[&]{
            const auto scope=QString::fromLatin1(QCryptographicHash::hash(QByteArray("nearline-linked-attachment-v1:")+peerId.toUtf8()+peerPin
                +pairing.pairingScope(peerId)+hub.experimentalAccountPrincipal().toUtf8(),QCryptographicHash::Sha256).toHex());
            QFile file(QDir(root).filePath("linked-attachment-catalog-v1/"+scope+".json"));
            if(!file.open(QIODevice::ReadOnly))return false;
            const auto catalog=QJsonDocument::fromJson(file.readAll()).object();
            const auto records=catalog.value("records").toArray();
            if(catalog.value("version").toInt()!=1||records.size()!=expected)return false;
            for(int n=1;n<=expected;++n)if(records.at(n-1)!=otherChat+archiveId(n)+"1")return false;
            return true;
        };
        // Restart already has the prior replicas before any network session.
        if(countReplica(first?0:reconnect?1:2)!=(first?0:reconnect?1:2))return 197;
        sync.setEnabled(true);
        if((revoked&&!phone?sync.port()!=0:sync.port()==0)||!fileWrite(own+round+".port",QByteArray::number(sync.port())))return 198;
        QTimer poll;poll.setInterval(50);bool configured=false;
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if(!configured){auto ports=fileRead(other+round+".port");if(ports.isEmpty())return;
                const int port=ports.toInt();
                if(port>0)sync.setRoutes({QVariantMap{{"address","127.0.0.1"},{"port",port},{"fingerprint",peerPin},
                    {"linkedTextSync",qEnvironmentVariableIntValue("ARCHIVE_REPLY_CAP")?(off&&phone?15:16):qEnvironmentVariableIntValue("ARCHIVE_LONG_CAP")?(off&&phone?11:12):qEnvironmentVariableIntValue("ARCHIVE_PIN_CAP")?(off&&phone?9:10):qEnvironmentVariableIntValue("ARCHIVE_REACTION_CAP")?(off&&phone?7:8):(off&&phone?5:6)}}});configured=true;}
            const int count=countReplica(expected);
            if(count<0||count>expected){app.exit(199);return;}
            if(expectedNew&&count==expected){
                if(sync.automaticAttachmentRequests()!=1||sync.attachmentChunksReceived()!=3||!sync.automaticCatalogsReceived()||!catalogVerified()){app.exit(200);return;}
                if(!fileWrite(own+round+".ready","ok")){app.exit(201);return;}
                if(fileRead(other+round+".ready")=="ok"){poll.stop();QTimer::singleShot(500,&app,[&]{app.exit(0);});}
            }
            if(!expectedNew&&(count!=2||sync.automaticAttachmentRequests()!=0||sync.attachmentChunksReceived()!=0)){app.exit(202);return;}
        });
        poll.start();
        QTimer::singleShot(expectedNew?25000:8500,&app,[&]{
            const bool catalogOk=unchanged?(sync.automaticCatalogsReceived()>0&&catalogVerified()):!sync.automaticCatalogsReceived();
            app.exit(!expectedNew&&catalogOk&&countReplica(2)==2&&!sync.automaticAttachmentRequests()&&!sync.attachmentChunksReceived()?0:203);
        });return app.exec();
    }
    if (attachmentSync) {
        using Store = LinkedAttachmentStore;
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto peerId = QString::fromLatin1(fileRead(other + ".id"));
        const bool receiver = selfPin < peerPin;
        const bool same = args[3] == "attachment-lane-duplicate";
        const bool success = args[3] == "attachment-lane-first" || same;
        const bool defaultOff = args[3] == "attachment-lane-default-off";
        const bool missing = args[3] == "attachment-lane-missing";
        const bool denied = args[3] == "attachment-lane-denied";
        const bool disabled = args[3] == "attachment-lane-disabled";
        const bool hidden = args[3] == "attachment-lane-hidden";
        const bool imported = args[3] == "attachment-lane-imported";
        const bool badEvidence = args[3]=="attachment-lane-bad-evidence";
        const bool conflictingPeer = args[3]=="attachment-lane-conflicting-peer";
        const auto round = "." + args[3];
        if (pairing.verifiedPeer(peerPin) != peerId) return 181;
        if (disabled && !phone && !pairing.setDeviceDisabled(peerId, true)) return 182;
        QByteArray payload(Store::ChunkBytes * 3 + 117, Qt::Uninitialized);
        for (qsizetype i = 0; i < payload.size(); ++i) payload[i] = char((i * 193) & 255);
        Store::Manifest manifest;
        manifest.peer = "00000000-0000-4000-8000-000000000101";
        manifest.message = success ? QStringLiteral("00000000-0000-4000-8000-000000000201")
            : defaultOff ? QStringLiteral("00000000-0000-4000-8000-000000000202")
            : missing ? QStringLiteral("00000000-0000-4000-8000-000000000203")
            : denied ? QStringLiteral("00000000-0000-4000-8000-000000000204")
            : disabled ? QStringLiteral("00000000-0000-4000-8000-000000000205")
            : hidden ? QStringLiteral("00000000-0000-4000-8000-000000000206")
            : badEvidence ? QStringLiteral("00000000-0000-4000-8000-000000000208")
            : conflictingPeer ? QStringLiteral("00000000-0000-4000-8000-000000000209")
            : QStringLiteral("00000000-0000-4000-8000-000000000207");
        manifest.kind = "file";
        manifest.name = "test.bin";
        manifest.bytes = payload.size();
        manifest.sha256 = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
        const auto localRoot = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        ChatHistory archives("nearby-v1");
        if (!receiver && !missing) {
            auto rows = archives.load(manifest.peer);
            if (!same) {
                QVariantMap row{{"messageId",manifest.message}, {"outgoing",manifest.outgoing}, {"kind",manifest.kind},
                    {"name",manifest.name}, {"delivery","sent"}, {"data",QString::fromLatin1(payload.toBase64())},
                    {"receivedAt",qint64(1790000000000LL)}};
                if (hidden) row["hiddenLocal"] = true;
                if (imported) row["_linkedHistoryOrigin"] = peerId;
                archives.archive(manifest.peer,row);
                rows.append(row);
                if (!archives.save(manifest.peer,"Archive fixture",rows)) return 183;
            }
        }
        auto lookup = [&](const QString &verified, const QString &record) -> Store::Manifest {
            if (receiver || verified != peerId || record != manifest.id()) return {};
            const auto original = archives.originalAttachmentArchive(manifest.peer, manifest.message, manifest.outgoing);
            if (original.isEmpty()) return {};
            return Store::describeLocalArchive(manifest, original.value("archivePath").toString());
        };
        Store store(QDir(localRoot).filePath("attachment-test-cache"));
        store.setEnabled(true);
        TaskStore tasks(coordination.filePath(own + ".attachment-tasks.json"));
        LocalTaskSync sync(&tasks, &pairing);
        // Exercise the attachment membership guard alongside the v3 account
        // text lane, not only an isolated paired transport.
        sync.useLinkedTextHistory(&hub);
        const auto expectedRecord=NearlineAccountIdentity::recordKey(peerId,manifest.peer,manifest.message,manifest.outgoing);
        const auto expectedPrincipal=NearlineAccountIdentity::principal({manifest.peer,QByteArray(32,'z')});
        const auto expectedConversation=NearlineAccountIdentity::conversation(hub.experimentalAccountPrincipal(),expectedPrincipal);
        auto liveReplica=[&]{
            hub.selectPeer(manifest.peer);
            const auto messages=hub.messages();
            if(messages.size()!=1)return false;
            const auto row=messages.first().toMap();
            if(row.value("messageId")!=manifest.message||row.value("name")!=manifest.name||row.value("_linkedHistoryOrigin")!=peerId
                ||row.value("_linkedPeerPin")!=QString::fromLatin1(QByteArray(32,'z').toHex())
                ||row.value("receivedAt").toLongLong()!=1790000000000LL||!hub.nearbyPinnedCertificate(manifest.peer).isEmpty())return false;
            QFile inHistory(row.value("archivePath").toString());
            if(!inHistory.open(QIODevice::ReadOnly)||inHistory.readAll()!=payload)return false;
            for(const auto &value:hub.experimentalAccountConversations()){
                const auto group=value.toMap();
                if(group.value("conversationId")!=expectedConversation)continue;
                const auto rows=group.value("messages").toList();
                const auto route=hub.experimentalAccountRoute(expectedRecord);
                return rows.size()==1&&rows.first().toMap().value("sourceRecordKey")==expectedRecord
                    &&group.value("peerPrincipal")==expectedPrincipal&&route.value("kind")=="paired-origin-required"&&route.value("origin")==peerId;
            }
            return false;
        };
        // Prove materialized row and account identity are present after a
        // process restart, before asking the source to replay a manifest.
        if(receiver&&same&&!liveReplica())return 192;
        if(success){
            sync.useAccountAttachmentHistory(&store);
            if(sync.requestLinkedAttachment(peerId,manifest))return 193; // metadata-free downgrade forbidden
        }else if (!defaultOff || receiver)
            sync.useLinkedAttachments(&store,
                [&](const QString &verified, const Store::Manifest &m) {
                    if (verified != peerId || m.id() != manifest.id() || m.kind != manifest.kind || m.name != manifest.name)
                        return false;
                    // The receiving side learns the digest and size on the
                    // authenticated connection, rather than sharing a manifest file.
                    return receiver || (!denied && lookup(verified,m.id()).json() == m.json());
                },
                [&](const QString &verified, const Store::Manifest &m) -> QString {
                    if (receiver || lookup(verified,m.id()).json() != m.json()) return {};
                    return archives.originalAttachmentArchive(m.peer,m.message,m.outgoing).value("archivePath").toString();
                }, lookup,
                [&](const QString &verified, const Store::Manifest &m) -> QJsonObject {
                    if (receiver || verified != peerId || lookup(verified,m.id()).json()!=m.json()) return {};
                    auto meta=hub.accountAttachmentMetadata(verified,m);
                    if(badEvidence)meta["originPin"]=QString::fromLatin1(QByteArray(32,'x').toHex());
                    return meta;
                },
                [&](const QString &verified, const QString &scope, const Store::Manifest &m, const QJsonObject &meta,
                        const Store::Authorize &auth) {
                    return receiver && verified == peerId && hub.materializeAccountAttachment(store,scope,m,verified,meta,auth);
                });
        sync.setEnabled(true);
        if ((disabled && !phone ? sync.port() != 0 : sync.port() == 0) ||
            !fileWrite(own + round + ".port", QByteArray::number(sync.port()))) return 184;
        bool configured = false, requested = false;
        QTimer poll; poll.setInterval(50);
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!configured) {
                const auto portBytes = fileRead(other + round + ".port");
                if (portBytes.isEmpty()) return;
                const auto port = portBytes.toInt();
                if (port > 0) sync.setRoutes({QVariantMap{{"address", "127.0.0.1"}, {"port", port},
                    {"fingerprint", peerPin}, {"linkedAttachmentSync", true}, {"linkedTextSync", true}}});
                configured = true;
            }
            if (!receiver) {
                if (fileRead(other + round + ".ready") == "ok") app.exit(0);
                return;
            }
            if (!requested) {
                requested = true;
                if (!sync.requestLinkedAttachmentRecord(peerId, manifest.id()) && !disabled) { app.exit(185); return; }
            }
            const auto local = sync.verifiedLinkedAttachment();
            if (!success) {
                if (!local.isEmpty() || sync.attachmentChunksReceived()) app.exit(186);
                for (const auto &value : archives.load(manifest.peer))
                    if (value.toMap().value("messageId").toString() == manifest.message) app.exit(190);
                return;
            }
            if (local.isEmpty()) return;
            QFile received(local);
            const auto count = sync.attachmentChunksReceived();
            const auto rows = archives.load(manifest.peer);
            if (rows.size()!=1) { app.exit(191); return; }
            const auto row = rows.first().toMap();
            QFile inHistory(row.value("archivePath").toString());
            if (!liveReplica() || !received.open(QIODevice::ReadOnly) || received.readAll() != payload || count != (same ? 0 : 4)
                    || row.value("messageId").toString()!=manifest.message || row.value("_linkedHistoryOrigin").toString()!=peerId
                    || row.value("receivedAt").toLongLong()!=1790000000000LL || row.value("name").toString()!=manifest.name
                    || archives.originalAttachmentArchive(manifest.peer,manifest.message,manifest.outgoing).size()!=0
                    || !inHistory.open(QIODevice::ReadOnly) || inHistory.readAll()!=payload
                    || !fileWrite(own + round + ".ready", "ok")) { app.exit(187); return; }
            app.exit(0);
        });
        QTimer::singleShot(success ? 12000 : 7400, &app, [&] {
            if (success) app.exit(188);
            else app.exit(sync.verifiedLinkedAttachment().isEmpty() && !sync.attachmentChunksReceived() ? 0 : 189);
        });
        poll.start();
        return app.exec();
    }
    if(sendActions){
        const auto peerPin=QByteArray::fromHex(fileRead(other+".pin"));
        const auto peerId=QString::fromLatin1(fileRead(other+".id"));
        const auto scope=pairing.pairingScope(peerId);
        if(pairing.verifiedPeer(peerPin)!=peerId)return 170;
        const auto mid=QStringLiteral("00000000-0000-4000-8000-000000000201");
        const auto key=NearlineAccountIdentity::recordKey(peerId,otherChat,mid,true);
        const bool longSend=qEnvironmentVariableIntValue("LONG_TEXT_CAP");
        const auto message=longSend?longBody(role,9):QString("Routed send from %1\nSecond line").arg(role);
        TaskStore tasks(coordination.filePath(own+".send-tasks.json"));
        if(args[3]=="chat-sync-send-revoke"&&!phone&&!pairing.setDeviceDisabled(peerId,true))return 171;
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);
        const auto operation=QString::fromLatin1(fileRead(own+".send-id"));
        auto groupId=[&]{
            for(const auto &v:hub.experimentalUnifiedGroups()){
                const auto group=v.toMap();
                if(group.value("transportPeerIds").toStringList().contains(otherChat))return group.value("conversationId").toString();
            }
            return QString{};
        };
        if(!hub.experimentalUnifiedGroups().isEmpty())return 200;
        hub.setExperimentalUnifiedUi(true);
        const auto group=groupId();
        auto pendingVisible=[&](const QString &op){
            for(const auto &v:hub.experimentalUnifiedGroups()){
                const auto g=v.toMap();if(g.value("conversationId")!=group)continue;
                int count=0;
                for(const auto &rowValue:g.value("messages").toList()){
                    const auto row=rowValue.toMap();
                    if(row.value("sourceRecordKey")=="intent:"+op&&row.value("text")==message&&row.value("pendingOnly").toBool())++count;
                }
                return count==1;
            }
            return false;
        };
        if(args[3]=="chat-sync-send-stage"){
            if(group.isEmpty()||!hub.sendExperimentalUnified("unrelated",message).isEmpty())return 201;
            const auto op=hub.sendExperimentalUnified(group,message);
            if(op.isEmpty()||hub.accountReadStatus(op)!="pending"||!pendingVisible(op)||!hub.sendExperimentalUnified(group,QString(256*1024+1,'x')).isEmpty()||!hub.sendExperimentalUnified(group,"  ").isEmpty())return 172;
            const auto i=hub.nextAccountRead(peerId,peerPin,scope,true,false,false,longSend);
            if((longSend&&!hub.nextAccountRead(peerId,peerPin,scope,true).isEmpty())||i.value("operation")!=op||i.value("text")!=message||!hub.nextAccountRead(peerId,peerPin,scope,false).isEmpty())return 173;
            return fileWrite(own+".send-id",op.toLatin1())&&fileWrite(own+".send-intent",QJsonDocument(i).toJson(QJsonDocument::Compact))?0:174;
        }
        const auto incoming=QJsonDocument::fromJson(fileRead(other+".send-intent")).object();
        const auto inboundOp=incoming.value("operation").toString();
        const auto findSource=[&]{
            ChatHistory h("nearby-v1");QString result;int count=0;
            for(const auto &v:h.load(ownChat)){const auto row=v.toMap();if(row.value("text")!=incoming.value("text").toString())continue;
                ++count;if(row.value("outgoing").toBool()&&row.value("_nearbyQueued").toBool()&&row.value("delivery")=="queued"
                    &&row.value("_linkedSendPeerPin")==QString::fromLatin1(QByteArray(32,phone?'p':'c').toHex()))result=row.value("messageId").toString();}
            return count==1?result:QString{};
        };
        if(args[3]=="chat-sync-send-replay"){
            const auto sourceOp=findSource();
            if(sourceOp.isEmpty()||sourceOp==inboundOp||!hub.experimentalRoutedTextAuthority(ownChat,sourceOp)||hub.accountReadStatus(operation)!="origin-queued"||hub.accountTextSourceMessage(operation)!=QString::fromLatin1(fileRead(other+".send-source-id")))return 175;
            // Deliberately reset only the durable receipt, leaving its
            // immutable UUID reservation and original outbox row in place.
            const auto directory=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-read-actions-v1/"+hub.experimentalAccountPrincipal()+"/receipts");
            const auto path=QDir(directory).filePath(QString::fromLatin1(QCryptographicHash::hash(peerId.toUtf8()+peerPin+scope+inboundOp.toUtf8(),QCryptographicHash::Sha256).toHex())+".json");
            QFile f(path);if(!f.open(QIODevice::ReadOnly))return 176;
            auto reserved=QJsonDocument::fromJson(f.readAll()).object();f.close();
            if(reserved.value("sourceOperation")!=sourceOp)return 177;
            reserved["receipt"]=QJsonObject{};QSaveFile save(path);
            if(!save.open(QIODevice::WriteOnly)||save.write(QJsonDocument(reserved).toJson(QJsonDocument::Compact))<0||!save.commit()||hub.experimentalRoutedTextAuthority(ownChat,sourceOp))return 178;
            const auto replay=hub.acceptAccountRead(incoming,peerId,peerPin,scope,true,false,false,longSend);
            if(replay.value("status")!="origin-queued"||replay.value("sourceMessage")!=sourceOp||findSource()!=sourceOp||!hub.experimentalRoutedTextAuthority(ownChat,sourceOp))return 179;
            auto conflict=incoming;conflict["text"]="Unexpected changed content";
            auto invalid=incoming;invalid["replyTo"]=mid;
            if(hub.acceptAccountRead(conflict,peerId,peerPin,scope,true,false,false,longSend).value("status")!="conflict"
                ||!hub.acceptAccountRead(invalid,peerId,peerPin,scope,true,false,false,longSend).isEmpty()
                ||!hub.acceptAccountRead(incoming,peerId,peerPin,scope,false).isEmpty()
                ||!hub.acceptAccountRead(incoming,peerId,peerPin,QByteArray(32,'z'),true,false,false,longSend).isEmpty())return 180;
            const auto revoked=hub.queueAccountText(key,"Must not send after revoke");
            return !revoked.isEmpty()&&fileWrite(own+".send-revoked-id",revoked.toLatin1())?0:181;
        }
        if(args[3]=="chat-sync-send-revoke"){
            const auto revoked=QString::fromLatin1(fileRead(own+".send-revoked-id"));
            if(!phone&&(hub.accountReadStatus(revoked)!="revoked"||!hub.acceptAccountRead(incoming,peerId,peerPin,scope,true,false,false,longSend).isEmpty()||hub.experimentalRoutedTextAuthority(ownChat,findSource())))return 182;
            return findSource().isEmpty()?183:0;
        }
        if(operation.isEmpty()||hub.accountReadStatus(operation)!="pending"||!pendingVisible(operation))return 184;
        sync.setEnabled(true);
        if(!sync.port()||!fileWrite(own+".send-port",QByteArray::number(sync.port())))return 185;
        QTimer poll;poll.setInterval(50);bool configured=false;
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if(!configured){const auto port=fileRead(other+".send-port").toInt();if(!port)return;
                sync.setRoutes({QVariantMap{{"address","127.0.0.1"},{"port",port},{"fingerprint",peerPin},{"linkedTextSync",longSend?11:5}}});configured=true;}
            if(hub.accountReadStatus(operation)!="origin-queued")return;
            const auto source=findSource();
            if(source.isEmpty()||source==inboundOp||!fileWrite(own+".send-source-id",source.toLatin1())||!fileWrite(own+".send-ready","ok")){app.exit(186);return;}
            if(fileRead(other+".send-ready")=="ok"){poll.stop();QTimer::singleShot(500,&app,[&]{app.exit(0);});}
        });poll.start();QTimer::singleShot(14000,&app,[&]{app.exit(187);});return app.exec();
    }
    if(readActions){
        const auto peerPin=QByteArray::fromHex(fileRead(other+".pin"));
        const auto peerId=QString::fromLatin1(fileRead(other+".id"));
        const auto scope=pairing.pairingScope(peerId);
        if(pairing.verifiedPeer(peerPin)!=peerId)return 150;
        TaskStore tasks(coordination.filePath(own+".action-tasks.json"));
        LocalTaskSync sync(&tasks,&pairing);sync.useLinkedTextHistory(&hub);
        const auto mid=QStringLiteral("00000000-0000-4000-8000-000000000202");
        const auto key=NearlineAccountIdentity::recordKey(peerId,otherChat,mid,false);
        const auto statusFile=own+".action-id";
        if(args[3]=="chat-sync-action-stage"){
            if(!hub.experimentalUnifiedGroups().isEmpty())return 202;
            hub.setExperimentalUnifiedUi(true);
            QString group;
            for(const auto &value:hub.experimentalUnifiedGroups()){
                const auto g=value.toMap();if(g.value("transportPeerIds").toStringList().contains(otherChat))group=g.value("conversationId").toString();
            }
            if(group.isEmpty()||hub.readExperimentalUnified("wrong",key)||!hub.readExperimentalUnified(group,key)||!hub.readExperimentalUnified(group,key))return 203;
            const auto operation=hub.nextAccountRead(peerId,peerPin,scope).value("operation").toString();
            if(operation.isEmpty()||hub.accountReadStatus(operation)!="pending"||hub.queueAccountRead(NearlineAccountIdentity::recordKey(peerId,otherChat,mid,true)).size())return 151;
            const auto intent=hub.nextAccountRead(peerId,peerPin,scope);
            if(intent.value("operation")!=operation||!hub.nextAccountRead(peerId,peerPin,QByteArray(32,'z')).isEmpty())return 152;
            ChatHistory retained("linked-read-retention-fixture");QVariantList rows;
            for(int n=0;n<170;++n){
                QVariantMap row{{"messageId",QString("00000000-0000-4000-8000-%1").arg(n+1000,12,10,QLatin1Char('0'))},
                    {"kind","text"},{"text","retention fixture"},{"outgoing",false},{"delivery","sent"}};
                if(n==0){row["_nearbyReadOp"]=operation;row["_linkedReadPeerPin"]=QString::fromLatin1(peerPin.toHex());}
                rows.append(row);
            }
            if(!retained.save(ownChat,"Retention",rows))return 167;
            const auto saved=retained.load(ownChat);
            if(saved.size()!=rows.size()||saved.first().toMap().value("_nearbyReadOp")!=operation)return 168;
            return fileWrite(statusFile,operation.toLatin1())&&fileWrite(own+".action-intent",QJsonDocument(intent).toJson(QJsonDocument::Compact))?0:153;
        }
        const auto operation=QString::fromLatin1(fileRead(statusFile));
        if(operation.isEmpty()||hub.accountReadStatus(operation)!="pending")return 154;
        sync.setEnabled(true);
        if(!sync.port()||!fileWrite(own+".action-port",QByteArray::number(sync.port())))return 155;
        QTimer poll;poll.setInterval(50);bool configured=false;
        QObject::connect(&poll,&QTimer::timeout,&app,[&]{
            if(!configured){const auto port=fileRead(other+".action-port").toInt();if(!port)return;
                sync.setRoutes({QVariantMap{{"address","127.0.0.1"},{"port",port},{"fingerprint",peerPin},{"linkedTextSync",4}}});configured=true;}
            if(hub.accountReadStatus(operation)!="origin-queued")return;
            const auto incoming=QJsonDocument::fromJson(fileRead(other+".action-intent")).object();
            const auto incomingOp=incoming.value("operation").toString();
            ChatHistory history("nearby-v1");bool found=false;QString sourceOperation;
            for(const auto &v:history.load(ownChat)){const auto row=v.toMap();if(row.value("messageId")==mid){sourceOperation=row.value("_nearbyReadOp").toString();found=sourceOperation.size()==36&&sourceOperation!=incomingOp&&!row.value("homeUnread").toBool()&&row.value("_linkedReadPeerPin")==QString::fromLatin1(QByteArray(32,phone?'p':'c').toHex());}}
            if(!found){app.exit(156);return;}
            // Replay exact authenticated intent, including a lost receipt. No new read UUID.
            if(fileRead(own+".action-ready")!="ok"){
                // Simulate process interruption after original history persisted
                // but before result receipt committed. The source-owned wire
                // operation ID stays identical on retry.
                const auto directory=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("linked-read-actions-v1/"+hub.experimentalAccountPrincipal()+"/receipts");
                const auto receiptPath=QDir(directory).filePath(QString::fromLatin1(QCryptographicHash::hash(peerId.toUtf8()+peerPin+scope+incomingOp.toUtf8(),QCryptographicHash::Sha256).toHex())+".json");
                QFile f(receiptPath);if(!f.open(QIODevice::ReadOnly)){app.exit(161);return;}
                auto reserved=QJsonDocument::fromJson(f.readAll()).object();f.close();
                if(reserved.value("sourceOperation")!=sourceOperation){app.exit(162);return;}
                reserved["receipt"]=QJsonObject{};
                QSaveFile save(receiptPath);
                if(!save.open(QIODevice::WriteOnly)||save.write(QJsonDocument(reserved).toJson(QJsonDocument::Compact))<0||!save.commit()){app.exit(163);return;}
            }
            if(hub.acceptAccountRead(incoming,peerId,peerPin,scope).value("status")!="origin-queued"){app.exit(157);return;}
            for(const auto &v:history.load(ownChat)){const auto row=v.toMap();if(row.value("messageId")==mid&&row.value("_nearbyReadOp")!=sourceOperation){app.exit(164);return;}}
            auto changed=incoming;changed["message"]="00000000-0000-4000-8000-000000000201";
            if(hub.acceptAccountRead(changed,peerId,peerPin,scope).value("status")!="conflict"||!hub.acceptAccountRead(incoming,peerId,peerPin,QByteArray(32,'z')).isEmpty()){app.exit(158);return;}
            auto wrongPin=incoming;wrongPin["operation"]="00000000-0000-4000-8000-000000000205";wrongPin["peerPin"]=QString::fromLatin1(QByteArray(32,'x').toHex());
            if(hub.acceptAccountRead(wrongPin,peerId,peerPin,scope).value("status")!="conflict"){app.exit(169);return;}
            if(fileRead(own+".action-ready")!="ok"&&(!hub.nextAccountRead(peerId,peerPin,scope).isEmpty()||!fileWrite(own+".action-ready","ok"))){app.exit(159);return;}
            if(fileRead(other+".action-ready")=="ok"){poll.stop();sync.setEnabled(false);
                const auto revoked=hub.queueAccountRead(key);
                if(revoked.isEmpty()||!fileWrite(own+".action-revoked-id",revoked.toLatin1())){app.exit(165);return;}app.exit(0);}
        });poll.start();QTimer::singleShot(14000,&app,[&]{app.exit(160);});return app.exec();
    }
    if (chatSync) {
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto peerId = QString::fromLatin1(fileRead(other + ".id"));
        if (pairing.verifiedPeer(peerPin) != peerId) return 122;
        const bool reconnect = args[3] == "chat-sync-reconnect";
        const bool disabled = args[3] == "chat-sync-disabled";
        const bool defaultOff = args[3] == "chat-sync-default-off";
        const QString round = disabled ? ".chat4" : defaultOff ? ".chat3" : reconnect ? ".chat2" : ".chat1";
        if (disabled && !phone && !pairing.setDeviceDisabled(peerId, true)) return 130;
        if (!reconnect && !disabled && !defaultOff) {
            // Validate retention past the prior row cap. Use a
            // third isolated test conversation; imported rows cannot export.
            const QString fullPeer = "00000000-0000-4000-8000-000000000103";
            const auto operation = [&](int n) {
                const auto mid = QString("00000000-0000-4000-8000-%1").arg(n, 12, 10, QLatin1Char('0'));
                return QJsonObject{{"id", fullPeer + mid + "0"}, {"peer", fullPeer}, {"message", mid},
                    {"name", "Capacity fixture"}, {"outgoing", false}, {"text", "fixture"},
                    {"deleted", false}, {"read", true}, {"at", "1790000000000"}, {"revision", 0}};
            };
            for (int i = 1; i <= 120; ++i)
                if (!hub.importLinkedTextHistory(QJsonArray{operation(i)}, peerId)) return 132;
            if (!hub.importLinkedTextHistory(QJsonArray{operation(121)}, peerId)) return 133;
            hub.selectPeer(fullPeer);
            if (hub.messages().size() != 121) return 134;
            // Do not allow arbitrary stale source IDs into the importer.
            if (hub.importLinkedTextHistory(QJsonArray{operation(121)}, "not-uuid")) return 135;
        }

        TaskStore tasks(coordination.filePath(own + ".chat-tasks.json"));
        LocalTaskSync sync(&tasks, &pairing);
        // Force a new-protocol request toward the default-off endpoint even
        // when an unauthenticated discovery hint claims it supports chat.
        if (!defaultOff || selfPin < peerPin) sync.useLinkedTextHistory(&hub);
        if(disabled&&!phone&&hub.accountReadStatus(QString::fromLatin1(fileRead(own+".action-revoked-id")))!="revoked")return 166;
        sync.setEnabled(true);
        if ((disabled && !phone ? sync.port() != 0 : sync.port() == 0)
            || !fileWrite(own + round + ".port", QByteArray::number(sync.port()))) return 123;
        QTimer poll; poll.setInterval(50);
        bool configured = false, verified = false;
        int expected = reconnect ? 2 : 1;
        if (disabled || defaultOff) expected = 2;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!configured) {
                const auto portBytes = fileRead(other + round + ".port");
                if (portBytes.isEmpty()) return;
                const auto port = portBytes.toInt();
                if (disabled && phone && port == 0) { configured = true; return; }
                if (port <= 0) return;
                sync.setRoutes({QVariantMap{{"address", "127.0.0.1"}, {"port", port}, {"fingerprint", peerPin},
                    {"reminders", true}, {"taskStatus", true}, {"linkedTextSync", true}}});
                configured = true;
            }
            hub.selectPeer(otherChat);
            const auto imported = hub.messages();
            if (disabled || defaultOff) { if (imported.size() != 2) app.exit(131); return; }
            if (imported.size() == expected && !verified) {
                for (const auto &entry : imported) {
                    const auto row = entry.toMap();
                    if (row.value("_linkedHistoryOrigin") != peerId || row.value("_nearbyQueued").toBool()
                        || !row.value("text").toString().startsWith(phone ? "pc-" : "phone-")) { app.exit(124); return; }
                }
                hub.selectPeer(ownChat);
                if (hub.messages().size() != expected) { app.exit(125); return; }
                // Both endpoints must derive the same account-scoped
                // conversation and original record keys from source evidence.
                const auto groups=hub.experimentalAccountConversations();
                QStringList conversations;
                for(const auto &value:groups) {
                    const auto group=value.toMap();
                    const auto ids=group.value("transportPeerIds").toStringList();
                    if(!ids.contains(ownChat)&&!ids.contains(otherChat))continue;
                    if(group.value("accountPrincipal").toString()!=hub.experimentalAccountPrincipal()
                        || group.value("messages").toList().size()!=expected) {app.exit(137);return;}
                    conversations.append(group.value("conversationId").toString());
                    for(const auto &message:group.value("messages").toList()) {
                        const auto msg=message.toMap();
                        const auto route=hub.experimentalAccountRoute(msg.value("sourceRecordKey").toString());
                        if((ids.contains(otherChat)&&route.value("kind").toString()!="paired-origin-required")
                            || (ids.contains(ownChat)&&route.value("kind").toString()!="unavailable")) {app.exit(138);return;}
                    }
                }
                conversations.sort();
                if(conversations.size()!=2 || !hub.nearbyPinnedCertificate(otherChat).isEmpty()
                    || !fileWrite(own+round+".principals",conversations.join("\n").toLatin1())) {app.exit(139);return;}
                if (!fileWrite(own + round + ".ready", "ok")) { app.exit(126); return; }
                verified = true;
            }
            if (verified && sync.unchangedChatSessions() > 0 && fileRead(other + round + ".ready") == "ok") {
                // Both initial and reconnect sessions transfer precisely one
                // source operation each; unchanged handshake carries no rows.
                if (sync.chatRowsSent() != 1 || sync.chatRowsReceived() != 1) { app.exit(136); return; }
                if(fileRead(own+round+".principals")!=fileRead(other+round+".principals")) {app.exit(140);return;}
                poll.stop();
                QTimer::singleShot(1000, &app, [&] {
                    hub.selectPeer(otherChat);
                    app.exit(hub.messages().size() == expected ? 0 : 127);
                });
            }
        });
        poll.start();
        QTimer::singleShot(disabled || defaultOff ? 7000 : 12000, &app, [&] {
            hub.selectPeer(otherChat);
            app.exit((disabled || defaultOff) && hub.messages().size() == 2
                && !sync.chatRowsSent() && !sync.chatRowsReceived() ? 0 : 128);
        });
        return app.exec();
    }
    if (args[3] == "tasks" || args[3] == "tasks-reconnect") {
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (pairing.verifiedPeer(peerPin) != QString::fromLatin1(fileRead(other + ".id"))) return 16;
        TaskStore tasks(coordination.filePath(own + ".tasks.json"));
        const auto due = qint64(1797163200000LL);
        const bool reconnect = args[3] == "tasks-reconnect";
        const auto secondDue = due + 120000;
        if (reconnect) {
            // Previous processes exited. The same saved pairing and tasks
            // must survive while these two devices independently add work.
            if (tasks.tasks().size() != 2 || !tasks.takeDueReminders(due).isEmpty()
                || !tasks.saveWithReminder({}, own + "-timed", {}, secondDue, {}, {}, 0)
                || !tasks.saveWithReminder({}, own + "-no-alert", {}, 0, {}, {}, 0)) return 17;
        } else if (!tasks.saveWithReminder({}, own, {}, due, {}, {}, 0)) return 17;
        const auto round = reconnect ? ".reconnect" : ".first";
        LocalTaskSync sync(&tasks, &pairing);
        sync.setNotificationState(phone ? 1 : 2);
        sync.setEnabled(true);
        if (!sync.port() || !fileWrite(own + ".task-port" + round, QByteArray::number(sync.port()))) return 18;
        QTimer poll;
        poll.setInterval(50);
        bool configured = false, finished = false;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!configured) {
                const auto port = fileRead(other + ".task-port" + round).toInt();
                if (port <= 0) return;
                sync.setRoutes({QVariantMap{{"address", QStringLiteral("127.0.0.1")},
                                            {"port", port}, {"fingerprint", peerPin}, {"reminders", true}, {"taskStatus", true}}});
                configured = true;
            }
            const int expectedRows = reconnect ? 6 : 2;
            if (!finished && tasks.tasks().size() == expectedRows) {
                for (const auto &row : tasks.tasks()) {
                    const auto entry = row.toMap();
                    const auto title = entry.value("title").toString();
                    const auto expectedDue = title.endsWith("-no-alert") ? 0
                        : (title.endsWith("-timed") ? secondDue : due);
                    if (entry.value("reminder").toLongLong() != expectedDue) { app.exit(21); return; }
                }
                const auto expectedDue = reconnect ? secondDue : due;
                if (tasks.takeDueReminders(expectedDue - 1).size() != 0
                    || tasks.takeDueReminders(expectedDue).size() != 2
                    || !tasks.takeDueReminders(expectedDue).isEmpty()) { app.exit(22); return; }
                finished = true;
                if (!fileWrite(own + ".tasks-ready" + round, "ok")) { app.exit(19); return; }
            }
            const auto observed = sync.deviceStatuses().value(0).toMap().value("status").toString();
            const auto expected = phone ? QStringLiteral("ready") : QStringLiteral("off");
            // Another digest exchange after replay must confirm the same snapshot
            // and must not duplicate tasks or fire an already delivered reminder.
            if (finished && observed == expected && fileRead(other + ".tasks-ready" + round) == "ok") {
                if (tasks.tasks().size() != expectedRows || !tasks.takeDueReminders(secondDue).isEmpty()) { app.exit(23); return; }
                poll.stop();
                QTimer::singleShot(800, &app, [&] { app.exit(0); });
            }
        });
        poll.start();
        QTimer::singleShot(11000, &app, [&] { app.exit(20); });
        return app.exec();
    }
    if (args[3] == "reload") {
        const auto pin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        pairing.setSelf(selfId, QStringLiteral("Renamed after restart"), phone ? QStringLiteral("phone") : QStringLiteral("pc"));
        const auto row = pairing.devices().value(0).toMap();
        const bool restored = pairing.verifiedPeer(pin) == otherId && pairing.pairingPermissions(otherId) == (phone ? 0 : 32)
            && pairing.pairingScope(otherId).size() == 32
            && pairing.pairingScope(otherId).toHex() == fileRead(own + ".pair-scope")
            && row.value("device_name") == peerName
            && row.value("device_suffix").toString().size() == 4
            && row.value("device_suffix").toString().toLatin1() == fileRead(own + ".suffix")
            && row.value("device_label").toString().startsWith((phone ? peerName : QStringLiteral("My test phone")) + QStringLiteral(" ["))
            && !pairing.forget(otherId);
        if (!restored || !pairing.unpair(otherId) || !pairing.devices().isEmpty()
            || !pairing.knownDevices().isEmpty() || !pairing.verifiedPeer(pin).isEmpty()
            || !pairing.rememberedPeer(pin).isEmpty() || pairing.pairingPermissions(otherId) >= 0
            || !pairing.pairingScope(otherId).isEmpty())
            return 4;
        LocalPairing afterUnpair;
        afterUnpair.setSelf(selfId, selfName, phone ? QStringLiteral("phone") : QStringLiteral("pc"));
        const auto unpaired = afterUnpair.unpairedDevices().value(0).toMap();
        if (unpaired.value("device_id").toString() != otherId
            || unpaired.value("device_label") != row.value("device_label")
            || unpaired.contains("fingerprint") || !afterUnpair.verifiedPeer(pin).isEmpty()
            || !afterUnpair.forget(otherId) || !afterUnpair.unpairedDevices().isEmpty())
            return 5;
        LocalPairing afterForget;
        afterForget.setSelf(selfId, selfName, phone ? QStringLiteral("phone") : QStringLiteral("pc"));
        return afterForget.unpairedDevices().isEmpty() && afterForget.devices().isEmpty() ? 0 : 6;
    }
    hub.setDisplayName(selfName);
    QObject::connect(&hub, &PeerHub::peersChanged, &app, [&] {
        pairing.setRoutes(hub.offlinePairingRoutes());
    });
    hub.setActive(true);
    if (args[3] == "clipboard") {
        // Three real local TLS installations, owner-PC plus two phones.
        // Derive one principal solely from the saved verified pairing roster.
        QList<NearlineAccountIdentity::Pair> membership;
        for(const auto &value:pairing.devices()){
            const auto v=value.toMap();
            const auto id=v.value("device_id").toString();
            const auto pin=v.value("fingerprint").toByteArray();
            if(pairing.verifiedPeer(pin)==id)
                membership.append({{id,pin},v.value("device_type").toString(),pairing.pairingScope(id)});
        }
        const auto context=NearlineAccountIdentity::Membership::resolve(
            {selfId,selfPin},pairing.localDeviceType(),membership);
        if(context.account().isEmpty()||!fileWrite(own+".account-principal",context.account().toLatin1()))return 141;
        if(phone && context.owner().id==selfId)return 142;
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        const auto otherPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (otherPin.size() != 32 || pairing.verifiedPeer(otherPin) != otherId) return 120;
        hub.setDeviceSessionReady(true);
        const QByteArray text = "sample linked clipboard data";
        bool enabled = phone, canPaste = phone;
        LinkedClipboard clip(&pairing, &hub, [&] { return enabled; },
            [](const QString &) { return int(NearlineDeviceSession::Policy::Clipboard); },
            [&] { return canPaste; }, !phone, [&] { return phone ? otherId : QString(); });
        auto *system = QGuiApplication::clipboard();
        QImage photo(22, 23, QImage::Format_RGB32);
        photo.fill(Qt::cyan);
        const auto imageMatches = [&] {
            const auto received = system->image();
            return received.size() == photo.size() && received.pixelColor(0, 0) == photo.pixelColor(0, 0);
        };
        int phase = 0;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (role == "phone2") {
                if (phase == 0 && system->text().toUtf8() == text) {
                    if (clip.sendClipboard() || !fileWrite("clipboard-phone2-relayed", "ok")) { app.exit(121); return; }
                    ++phase;
                } else if (phase == 1 && imageMatches()) {
                    if (!fileWrite("clipboard-phone2-image", "ok")) { app.exit(122); return; }
                    app.exit(0);
                }
                return;
            }
            if (phone) {
                if (phase == 0 && hub.deviceSessionAvailability(otherId, otherPin) == PeerHub::NearbySessionFailure::Ready) {
                    system->setText(QString::fromUtf8(text));
                    if (!clip.sendClipboard()) { app.exit(124); return; }
                    ++phase;
                } else if (phase == 1 && !clip.sending()) {
                    if (clip.deliveries().value(0).toMap().value("status") != "Clipboard not allowed"
                        || !fileWrite("clipboard-denied", "ok")) { app.exit(125); return; }
                    ++phase;
                } else if (phase == 2 && fileRead("clipboard-owner-ready") == "ok") {
                    if (!clip.sendClipboard()) { app.exit(126); return; }
                    ++phase;
                } else if (phase == 3 && !clip.sending()) {
                    const auto rows = clip.deliveries();
                    if (rows.size() != 2 || rows.value(0).toMap().value("status") != "Ready to copy on device"
                            || rows.value(1).toMap().value("status") != "Ready to paste"
                            || fileRead("clipboard-phone2-relayed") != "ok") {
                        // Clipboard writing is synchronous; allow the other process to
                        // record its observed system clipboard before checking the marker.
                        if (rows.size() == 2 && rows.value(0).toMap().value("status") == "Ready to copy on device"
                                && rows.value(1).toMap().value("status") == "Ready to paste") return;
                        app.exit(127); return;
                    }
                    if (!fileWrite("clipboard-origin-verified", "ok")) { app.exit(128); return; }
                    ++phase;
                } else if (phase == 4 && imageMatches()) {
                    if (!fileWrite("clipboard-phone-image", "ok")) { app.exit(129); return; }
                    app.exit(0);
                }
                return;
            }
            if (phase == 0 && fileRead("clipboard-denied") == "ok") {
                const auto second = QString::fromLatin1(fileRead("fixture-phone2.id"));
                const auto secondPin = QByteArray::fromHex(fileRead("fixture-phone2.pin"));
                if (hub.deviceSessionAvailability(second, secondPin) != PeerHub::NearbySessionFailure::Ready) return;
                if (clip.pending() || !system->text().isEmpty() || fileRead("clipboard-phone2-relayed") == "ok") {
                    app.exit(130); return;
                }
                enabled = true;
                clip.syncPolicy();
                if (!fileWrite("clipboard-owner-ready", "ok")) { app.exit(131); return; }
                ++phase;
            } else if (phase == 1 && fileRead("clipboard-origin-verified") == "ok") {
                if (!clip.pending() || !system->text().isEmpty() || clip.copyReceived()) { app.exit(132); return; }
                canPaste = true;
                if (!clip.copyReceived() || system->text().toUtf8() != text || clip.sendClipboard()) {
                    app.exit(133); return;
                }
                system->setImage(photo);
                if (!clip.sendClipboard()) { app.exit(134); return; }
                ++phase;
            } else if (phase == 2 && !clip.sending() && fileRead("clipboard-phone-image") == "ok"
                       && fileRead("clipboard-phone2-image") == "ok") {
                for (const auto &row : clip.deliveries())
                    if (row.toMap().value("status") != "Ready to paste") { app.exit(135); return; }
                if (clip.deliveries().size() != 2) { app.exit(136); return; }
                app.exit(0);
            }
        });
        poll.start(35);
        QTimer::singleShot(20000, &app, [&] {
            std::fprintf(stderr, "%s clipboard timed out in phase %d: %s\n", qPrintable(role), phase, qPrintable(clip.status()));
            app.exit(137);
        });
        return app.exec();
    }
    std::unique_ptr<NearlinePresenter::Host> presenterHost;
    std::function<void()> launchPresenterTest;
    if (presenterTest) launchPresenterTest = [&] {
        // Only the Windows renderer is simulated. Real Nearby discovery,
        // saved pairing, authenticated sockets and Presentation Link run here.
        presenterHost = std::make_unique<NearlinePresenter::Host>();
        auto *host = presenterHost.get();
        auto *link = new NearlinePresenter::Link(&pairing, &hub, host, host);
        hub.setDeviceSessionReady(true);
        const auto peerId = QString::fromLatin1(fileRead(other + ".id"));
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        auto phase = std::make_shared<int>(0);
        link->setPhonePermissionCheck([phase, peerId](const QString &id) { return id == peerId && *phase > 0 && *phase < 3; });
        auto *poll = new QTimer(link);
        poll->setInterval(45);
        QObject::connect(poll, &QTimer::timeout, &app, [&, phase, host, link, peerId, peerPin] {
            using Route = PeerHub::NearbySessionFailure;
            if (phone) {
                if (*phase == 0 && hub.deviceSessionAvailability(peerId, peerPin) == Route::Ready) {
                    if (!link->connectPc(peerId)) { app.exit(110); return; }
                    ++*phase;
                } else if (*phase == 1 && link->message().contains("allow Presentation control")) {
                    // A round trip is confirmed by the second wait state below.
                    if (!fileWrite("presenter-waiting-for-permission", "ok")) { app.exit(111); return; }
                    ++*phase;
                } else if (*phase == 2 && link->message().contains("Cover audience display")) {
                    if (link->connected() || !fileWrite("presenter-waiting-for-cover", "ok")) { app.exit(112); return; }
                    ++*phase;
                } else if (*phase == 3 && link->connected()) {
                    if (link->snapshot().value("page").toInt() != 1 || !link->control("jump", 2)) { app.exit(113); return; }
                    ++*phase;
                } else if (*phase == 4 && link->connected() && link->snapshot().value("page").toInt() == 2) {
                    auto *socket = link->findChild<QSslSocket *>();
                    if (!socket) { app.exit(114); return; }
                    socket->abort();
                    if (link->connected()) { app.exit(115); return; }
                    ++*phase;
                } else if (*phase == 5 && link->connected()) {
                    if (link->snapshot().value("page").toInt() != 2 || !fileWrite("presenter-reconnected", "ok")) {
                        app.exit(116); return;
                    }
                    ++*phase;
                } else if (*phase == 6 && !link->connected() && link->message().contains("allow Presentation control")) {
                    if (!fileWrite("presenter-grant-revoked", "ok")) { app.exit(117); return; }
                    app.exit(0);
                }
            } else {
                if (*phase == 0 && fileRead("presenter-waiting-for-permission") == "ok") {
                    ++*phase;
                } else if (*phase == 1 && fileRead("presenter-waiting-for-cover") == "ok") {
                    if (!host->openOutput("fixture output", 0)) { app.exit(118); return; }
                    host->stage({});
                    host->start();
                    host->jump(1);
                    ++*phase;
                } else if (*phase == 2 && fileRead("presenter-reconnected") == "ok") {
                    if (host->page() != 2 || !host->live()) { app.exit(119); return; }
                    ++*phase;
                    link->checkPhonePermission();
                } else if (*phase == 3 && fileRead("presenter-grant-revoked") == "ok") {
                    app.exit(0);
                }
            }
        });
        poll->start();
        QTimer::singleShot(10500, link, [&, phase, link] {
            std::fprintf(stderr, "%s presenter stalled at phase %d: %s\n", qPrintable(role), *phase, qPrintable(link->message()));
            app.exit(120);
        });
    };
    using Caps = NearlineDeviceSession::Policy;
    using LockState = NearlineDeviceLock::State;
    using Failure = DeviceSessionWire::Failure;
    DeviceSessionWire session(&pairing, &hub, true), probe(&pairing, &hub);
    DeviceSessionWire scheduleProbe(&pairing, &hub);
    DeviceSessionWire playback(&pairing, &hub), microphone(&pairing, &hub);
    DeviceSessionWire storage(&pairing, &hub);
    session.setAudioLanes(&playback, &microphone);
    session.setStorageLane(&storage);
    const QByteArray playbackFixture(3840, '\x27');
    bool playbackStarted = false, firstPlaybackReceived = false, lastPlaybackSent = false;
    bool lastPlaybackReceived = false;
    QObject::connect(&playback, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        if (phone || caps != Caps::Audio || id != QString::fromLatin1(fileRead(other + ".id"))
                || !playback.approveLocally(Caps::Audio)) app.exit(92);
    });
    QObject::connect(&playback, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps != Caps::Audio || producing == phone
                || (!phone && !playback.sendPlayback(playbackFixture, 48000, 2))) app.exit(93);
    });
    QObject::connect(&playback, &DeviceSessionWire::playbackReceived, &app, [&](const QByteArray &pcm, int rate, int channels) {
        if (!phone || rate != 48000 || channels != 2 || pcm != playbackFixture) { app.exit(94); return; }
        if (!firstPlaybackReceived) firstPlaybackReceived = true;
        else if (fileRead("clipboard-round-trip") == "ok" && !lastPlaybackReceived) {
            lastPlaybackReceived = true;
            if (!fileWrite("playback-after-other-tools", "ok")) app.exit(95);
            else session.endVoluntarily();
        } else app.exit(96);
    });
    LinkedScheduleInbox inbox(coordination.filePath(own + ".schedule.json"));
    const qint64 scheduleNow = 1797163200000LL;
    const QJsonObject schedulePlan{{"id", "845dfef3-08db-4c12-930f-312f58d4ff49"},
        {"action", "rooms"}, {"at", scheduleNow + 60000}, {"revision", 1}, {"withdrawn", false}};
    if (phone) inbox.start(scheduleNow);
    bool scheduleStarted = false, scheduleDone = false, gotLock = false;
    int scheduleResponses = 0, scheduleAttempts = 0, lockAttempts = 0;
    inbox.setPermission([&](const QByteArray &pin, const QString &action) {
        return fileRead("schedule-owner-granted") == "ok" && action == "rooms" && pin == QByteArray::fromHex(fileRead(other + ".pin"));
    });
    if (phone) session.setScheduleReceiver([&](const QByteArray &pin, const QJsonObject &plan) {
        if (plan != schedulePlan || pin != QByteArray::fromHex(fileRead(other + ".pin"))) {
            app.exit(85); return QJsonObject{};
        }
        const auto ack = inbox.receive(pin, plan, scheduleNow);
        if (fileRead("schedule-owner-granted") != "ok") {
            if (ack.value("code") != QJsonValue("denied") || !inbox.rows().isEmpty()) app.exit(86);
        } else if (ack.value("code") != QJsonValue("recorded") ||
                   LinkedScheduleInbox(coordination.filePath(own + ".schedule.json")).rows().size() != 1) app.exit(87);
        return ack;
    });
    QObject::connect(&scheduleProbe, &DeviceSessionWire::scheduleReply, &app,
        [&](const QByteArray &pin, const QJsonObject &ack) {
            if (phone || pin != QByteArray::fromHex(fileRead(other + ".pin")) ||
                ack.value("id") != schedulePlan.value("id") || ack.value("revision") != schedulePlan.value("revision") ||
                ack.value("code") != QJsonValue(++scheduleResponses == 1 ? "denied" : "recorded"))
                app.exit(88);
        });
    const auto scheduleAttempt = [&] {
        ++scheduleAttempts;
        return scheduleProbe.submitSchedule(QString::fromLatin1(fileRead(other + ".id")),
                  QByteArray::fromHex(fileRead(other + ".pin")), schedulePlan);
    };
    QObject::connect(&scheduleProbe, &DeviceSessionWire::scheduleSubmissionFinished, &app, [&] {
        const auto failure = scheduleProbe.failure();
        // The real sender must keep this revision pending after a dropped
        // connection. Resend the identical request, not a new schedule.
        if (failure == DeviceSessionWire::Failure::ClosedBeforeApproval && scheduleAttempts < 3) {
            QTimer::singleShot(180, &app, [&] { if (!scheduleAttempt()) app.exit(90); });
            return;
        }
        if (phone || failure != DeviceSessionWire::Failure::None ||
            scheduleResponses < 1 || scheduleResponses > 2) {
            std::fprintf(stderr, "%s schedule request finished: failure=%d receipts=%d\n",
                qPrintable(role), int(failure), scheduleResponses);
            app.exit(89); return;
        }
        if (scheduleResponses == 1) {
            // Stand-in for the owner changing only this device's permission,
            // after the initial denial has actually made it back to the PC.
            if (!fileWrite("schedule-owner-granted", "ok")) { app.exit(93); return; }
            scheduleAttempts = 0;
            QTimer::singleShot(180, &app, [&] { if (!scheduleAttempt()) app.exit(90); });
        } else {
            scheduleDone = true;
            if (gotLock && !fileWrite("probe-confirmed", "ok")) app.exit(91);
        }
    });
    session.setLockStateProvider([] { return LockState::Unlocked; });
    bool sessionTest = false, startedOffer = false, localApproved = false;
    bool gotList = false, storageStopped = false, startedDecline = false, receivedDecline = false;
    int inboundOfferCount = 0;
    int shutdownOffers = 0, shutdownAttempts = 0, shutdownExecutions = 0;
    bool shutdownDenied = false, shutdownReceived = false, shutdownCompleted = false;
    bool micStarted = false, micReceived = false, micFinished = false;
    bool clipboardStarted = false, clipboardReceived = false;
    const auto phoneClipboard = QStringLiteral("Text from phone: \u0633\u0644\u0627\u0645");
    const auto pcClipboard = QStringLiteral("Text from PC\nSecond line");
    const QByteArray micFixture(NearlineSystemMic::PacketBytes, '\x47');
    QSettings shutdownPermissions(coordination.filePath(own + ".shutdown.ini"), QSettings::IniFormat);
    const auto shutdownGrant = [&] {
        return NearlineDeviceAccess::key(selfPin, QByteArray::fromHex(fileRead(other + ".pin")),
                                         QString::fromLatin1(fileRead(other + ".id")));
    };
    QObject::connect(&microphone, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        if (phone || caps != Caps::SystemMic || id != QString::fromLatin1(fileRead(other + ".id"))
                || shutdownExecutions != 1 || !microphone.approveLocally(Caps::SystemMic)) app.exit(73);
    });
    QObject::connect(&storage, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        if (!phone || id != QString::fromLatin1(fileRead(other + ".id")) || ++inboundOfferCount != 1
                || caps != Caps::Storage || !fileWrite("storage-offered", "ok")) app.exit(36);
        // Keep the offer open during an independent passive lock probe.
    });
    QObject::connect(&session, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        if (caps == Caps::Clipboard) {
            if (phone || !micReceived || id != otherId ||
                    !NearlineDeviceAccess::allowed(Caps::Clipboard, caps)
                    || !session.approveLocally(Caps::Clipboard)) app.exit(78);
            return;
        }
        if (caps == Caps::Shutdown) {
            if (phone || !receivedDecline || id != otherId || ++shutdownOffers > 2) { app.exit(61); return; }
            const auto key = shutdownGrant();
            if (!NearlineDeviceAccess::allowed(NearlineDeviceAccess::configured(shutdownPermissions, key), caps)) {
                if (shutdownOffers != 1 || shutdownExecutions || key.isEmpty()) { app.exit(62); return; }
                // First request is denied for an otherwise authenticated pair.
                shutdownPermissions.setValue(key, Caps::Shutdown);
                session.refuse(Failure::PermissionNotConfigured);
            } else if (shutdownOffers != 2 || !session.approveLocally(Caps::Shutdown)) app.exit(63);
            return;
        }
        ++inboundOfferCount;
        if (!phone || id != otherId) { app.exit(35); return; }
        if (inboundOfferCount == 2 && caps == Caps::Pointer && localApproved && !storageStopped) {
            session.endVoluntarily();
        } else app.exit(37);
    });
    QObject::connect(&probe, &DeviceSessionWire::lockStateReceived, &app, [&](LockState state) {
        if (phone || localApproved || state != LockState::Unlocked || gotLock) { app.exit(38); return; }
        gotLock = true;
    });
    QObject::connect(&probe, &DeviceSessionWire::lockProbeFinished, &app, [&] {
        if (!gotLock && probe.failure() == Failure::ClosedBeforeApproval && lockAttempts < 3) {
            QTimer::singleShot(180, &app, [&] {
                ++lockAttempts;
                if (!probe.probeLockState(QString::fromLatin1(fileRead(other + ".id")),
                          QByteArray::fromHex(fileRead(other + ".pin")))) app.exit(39);
            });
            return;
        }
        if (!gotLock || probe.failure() != Failure::None) {
            std::fprintf(stderr, "%s lock probe finished: failure=%d gotLock=%d\n",
                qPrintable(role), int(probe.failure()), gotLock);
            app.exit(39);
        }
    });
    QObject::connect(&session, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps == Caps::Clipboard) {
            if (producing == phone || (phone && (!clipboardStarted || session.sendClipboardText(QString(9000, 'x'))
                    || !session.sendClipboardText(phoneClipboard)))) app.exit(79);
            return;
        }
        if (caps == Caps::Shutdown) {
            if (producing == phone || (phone && shutdownAttempts != 2)
                    || (!phone && session.sendShutdownResult(true))) { app.exit(64); return; }
            if (phone && (!session.sendShutdownRequest() || session.sendShutdownRequest()))
                app.exit(65);
            return;
        }
        app.exit(40);
    });
    QObject::connect(&storage, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps != Caps::Storage || producing != phone || fileRead("probe-confirmed") != "ok") {
            app.exit(40); return;
        }
        localApproved = true;
        // A primary input request can reach its own lane while the storage
        // session remains active; its rejection must not close that storage.
        if (!phone) {
            startedDecline = true;
            if (!session.connectToDevice(QString::fromLatin1(fileRead(other + ".id")),
                    QByteArray::fromHex(fileRead(other + ".pin")), Caps::Pointer)) app.exit(51);
        }
    });
    QObject::connect(&microphone, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps != Caps::SystemMic) { app.exit(97); return; }
        if (producing == phone || (phone && !micStarted)
            || (phone && (microphone.sendSystemMic(micFixture.left(micFixture.size() - 2))
                          || microphone.sendPlayback(micFixture, 48000, 1)
                          || !microphone.sendSystemMic(micFixture)))
            || (!phone && microphone.sendSystemMic(micFixture))) app.exit(74);
    });
    QObject::connect(&storage, &DeviceSessionWire::storageRequestReceived, &app, [&](const QJsonObject &request) {
        if (!phone || !localApproved || request["operation"].toString() != "test-list"
                || !storage.sendStorageReply({{"operation", "test-list-result"}})) app.exit(42);
    });
    QObject::connect(&storage, &DeviceSessionWire::storageReplyReceived, &app, [&](const QJsonObject &reply) {
        if (phone || !localApproved || reply["operation"].toString() != "test-list-result") { app.exit(43); return; }
        gotList = true;
        storage.endVoluntarily();
    });
    QObject::connect(&session, &DeviceSessionWire::shutdownRequestReceived, &app, [&] {
        // Mock OS submission; no part of this test calls Windows shutdown.
        if (phone || shutdownOffers != 2 || ++shutdownExecutions != 1
                || !NearlineDeviceAccess::allowed(NearlineDeviceAccess::configured(shutdownPermissions, shutdownGrant()), Caps::Shutdown)
                || !session.sendShutdownResult(true) || session.sendShutdownResult(false)) { app.exit(66); return; }
        session.endVoluntarily();
    });
    QObject::connect(&session, &DeviceSessionWire::shutdownResultReceived, &app, [&](bool submitted) {
        if (!phone || shutdownAttempts != 2 || !submitted || shutdownReceived || !fileWrite("shutdown-received", "ok"))
            app.exit(67);
        shutdownReceived = true;
    });
    QObject::connect(&microphone, &DeviceSessionWire::systemMicReceived, &app, [&](const QByteArray &pcm) {
        if (phone || pcm != micFixture || micReceived || !fileWrite("mic-received", "ok")) { app.exit(75); return; }
        micReceived = true;
        microphone.endVoluntarily();
    });
    QObject::connect(&session, &DeviceSessionWire::clipboardTextReceived, &app, [&](const QString &text) {
        if (clipboardReceived || text != (phone ? pcClipboard : phoneClipboard)) { app.exit(80); return; }
        clipboardReceived = true;
        if (!phone) {
            if (!session.sendClipboardText(pcClipboard)) app.exit(81);
        } else {
            if (!fileWrite("clipboard-round-trip", "ok")) { app.exit(82); return; }
            // The playback handler closes clipboard after the final audio packet.
        }
    });
    QObject::connect(&microphone, &DeviceSessionWire::sessionStopped, &app, [&] {
        if (!phone) return;
        if (fileRead("mic-received") == "ok" && microphone.failure() == Failure::None) micFinished = true;
        else app.exit(76);
    });
    QObject::connect(&session, &DeviceSessionWire::sessionStopped, &app, [&] {
        if (clipboardStarted || (!phone && clipboardReceived)) {
            const bool afterStop = session.sendClipboardText("after-stop");
            const bool ok = clipboardReceived && fileRead("clipboard-round-trip") == "ok"
                && fileRead("playback-after-other-tools") == "ok"
                && session.failure() == Failure::None && !afterStop;
            if (!ok) std::fprintf(stderr, "%s clipboard stopped: received=%d failure=%d after-stop=%d\n",
                qPrintable(role), clipboardReceived, int(session.failure()), afterStop);
            QTimer::singleShot(150, &app, [&, ok] { app.exit(ok ? 0 : 83); });
            return;
        }
        if (phone && shutdownAttempts) {
            if (shutdownAttempts == 1 && session.failure() == Failure::PermissionNotConfigured) shutdownDenied = true;
            else if (shutdownAttempts == 2 && shutdownReceived && session.failure() == Failure::None) shutdownCompleted = true;
            else app.exit(68);
            return;
        }
        if (!phone && shutdownOffers) return;
        if (startedDecline && !phone) {
            receivedDecline = session.failure() == Failure::Declined;
            if (!receivedDecline || !storage.sendStorageRequest({{"operation", "test-list"}})) app.exit(44);
        }
    });
    QObject::connect(&storage, &DeviceSessionWire::sessionStopped, &app, [&] {
        if (!storageStopped) {
            if ((!phone && !gotList) || storage.failure() != Failure::None) {
                std::fprintf(stderr, "%s storage stopped: failure=%d approved=%d gotList=%d scheduleDone=%d\n",
                    qPrintable(role), int(storage.failure()), localApproved, gotList, scheduleDone);
                app.exit(45); return;
            }
            storageStopped = true;
            if (!phone && !fileWrite("decline-seen", "ok")) app.exit(44);
        }
    });
    bool began = false, didType = false, didCancel = false;
    QString completedId;
    QObject::connect(&pairing, &LocalPairing::linkEstablished, &app, [&](const QString &id) {
        if (cancel || !completedId.isEmpty()) { app.exit(58); return; }
        completedId = id;
    });
    QTimer tick;
    tick.setInterval(50);
    QObject::connect(&tick, &QTimer::timeout, &app, [&] {
        const auto otherPin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        if (otherPin.size() != 32 || otherId.isEmpty()) return;
        const auto routes = hub.offlinePairingRoutes();
        bool found = false;
        for (const auto &row : routes) {
            const auto route = row.toMap();
            if (route.value("id") != otherId) continue;
            if (!began && !phone && !hub.nearbyPairingPeer(otherId).isEmpty()) {
                const auto candidates = pairing.candidates();
                if (route.value("port").toInt() <= 0) {
                    if (!candidates.isEmpty() || !fileWrite("pc-saw-disabled", "ok")) { app.exit(56); return; }
                } else {
                    if (candidates.size() != 1 || candidates.first().toMap().value("name").toString() != peerName) {
                        app.exit(57); return;
                    }
                    found = true;
                }
            }
        }
        if (!began && (phone ? fileRead("pc-saw-disabled") == "ok" : found)) {
            began = true;
            if (phone ? !pairing.enablePhonePairing() : !pairing.begin(otherId)) { app.exit(5); return; }
        }
        if (phone && pairing.state() == "showCode" && (pairing.peerName() != peerName
            || !pairing.devices().isEmpty() || !fileWrite("code", pairing.code().toLatin1()))) {
            app.exit(7); return;
        }
        if (phone && pairing.state() == "confirmPhone") {
            if (phoneCancel) { didCancel = true; pairing.cancel(); }
            if (phoneCancel || expire) return;
            if (pairing.approvePhone(-1) || !pairing.devices().isEmpty() || !pairing.approvePhone(0)) { app.exit(9); return; }
        }
        if (!phone && pairing.state() == "enterCode" && !didType) {
            const auto code = QString::fromLatin1(fileRead("code"));
            if (code.size() != 6) return;
            if (pairing.confirm(code == "000000" ? "999999" : "000000", 0) || pairing.state() != "enterCode"
                    || !pairing.message().contains("NL-1123")
                    || !pairing.devices().isEmpty()) { app.exit(10); return; }
            didType = true;
            if (pairing.confirm(code, -1) || !pairing.devices().isEmpty()) { app.exit(11); return; }
            if (pcCancel) { didCancel = true; pairing.cancel(); return; }
            if (!pairing.setPairingNickname("My test phone")
                    || !pairing.savePairingTemplate(Caps::Storage)
                    || pairing.pairingTemplate() != int(Caps::Storage)
                    || !pairing.confirm(code, 32)) { app.exit(11); return; }
        }
        if (pairing.state() == "paired" && !sessionTest) {
            const auto suffix = pairing.devices().value(0).toMap().value("device_suffix").toString();
            if (cancel || completedId != otherId || pairing.verifiedPeer(otherPin) != otherId || pairing.devices().size() != 1
                    || pairing.pairingPermissions(otherId) != (phone ? 0 : 32)
                    || pairing.pairingScope(otherId).size() != 32
                    || !fileWrite(own + ".pair-scope", pairing.pairingScope(otherId).toHex())
                    || suffix.size() != 4 || !fileWrite(own + ".suffix", suffix.toLatin1()) || !session.listenForOffers()) { app.exit(12); return; }
            if (!phone) {
                const auto row = pairing.knownDevices().value(0).toMap();
                if (row.value("device_name").toString() != peerName
                        || row.value("device_nickname") != "My test phone"
                        || !row.value("device_label").toString().startsWith("My test phone")
                        || !pairing.setDeviceDisabled(otherId, true)
                        || !pairing.verifiedPeer(otherPin).isEmpty()
                        || !pairing.devices().isEmpty()
                        || pairing.rememberedPeer(otherPin) != otherId
                        || !pairing.knownDevices().value(0).toMap().value("device_disabled").toBool()
                        || session.connectToDevice(otherId, otherPin, Caps::Storage)) { app.exit(106); return; }
                LocalPairing reloaded;
                reloaded.setSelf(selfId, selfName, "pc");
                const auto stored = reloaded.knownDevices().value(0).toMap();
                if (stored.value("device_suffix").toString() != suffix
                        || stored.value("device_nickname") != "My test phone"
                        || !stored.value("device_disabled").toBool()
                        || !reloaded.verifiedPeer(otherPin).isEmpty()
                        || !pairing.setDeviceDisabled(otherId, false)
                        || pairing.verifiedPeer(otherPin) != otherId
                        || pairing.pairingPermissions(otherId) != 32) { app.exit(107); return; }
            }
            sessionTest = true;
            if (presenterTest) {
                tick.stop();
                launchPresenterTest();
            }
            return;
        }
        if (sessionTest) {
            if (phone) {
                if (micFinished && !clipboardStarted) {
                    if (session.sendClipboardText("before-session")
                        || !session.connectToDevice(otherId, otherPin, Caps::Clipboard)) { app.exit(84); return; }
                    clipboardStarted = true;
                    return;
                }
                if (shutdownCompleted && !playbackStarted) {
                    if (!playback.connectToDevice(otherId, otherPin, Caps::Audio)) { app.exit(98); return; }
                    playbackStarted = true;
                    return;
                }
                if (firstPlaybackReceived && !micStarted) {
                    if (microphone.sendSystemMic(micFixture)
                            || microphone.connectToDevice(otherId, otherPin, Caps::SystemMic | Caps::Audio)
                            || !microphone.connectToDevice(otherId, otherPin, Caps::SystemMic)) {
                        app.exit(77); return;
                    }
                    micStarted = true;
                    return;
                }
                if (!localApproved && fileRead("probe-confirmed") == "ok" && !storage.approveLocally(Caps::Storage)) {
                    app.exit(47); return;
                }
                if (fileRead("decline-seen") == "ok" && !shutdownAttempts) {
                    if (!storageStopped || inboundOfferCount != 2 || session.sendShutdownRequest()
                            || session.connectToDevice(otherId, QByteArray(32, 'x'), Caps::Shutdown)
                            || session.failure() != Failure::Identity
                            || session.connectToDevice(otherId, otherPin, Caps::Shutdown | Caps::Screen)
                            || !session.connectToDevice(otherId, otherPin, Caps::Shutdown)) { app.exit(70); return; }
                    shutdownAttempts = 1;
                } else if (shutdownDenied && shutdownAttempts == 1) {
                    shutdownAttempts = 2;
                    if (!session.connectToDevice(otherId, otherPin, Caps::Shutdown)) app.exit(71);
                }
            } else {
                if (clipboardReceived && !lastPlaybackSent && fileRead("clipboard-round-trip") == "ok") {
                    if (!playback.sendPlayback(playbackFixture, 48000, 2)) { app.exit(99); return; }
                    lastPlaybackSent = true;
                }
                if (!startedOffer && !hub.deviceSessionRoutes().isEmpty()) {
                    if (probe.probeLockState(otherId, QByteArray(32, 'x')) || probe.failure() != Failure::Identity
                        || !storage.connectToDevice(otherId, otherPin, Caps::Storage)) { app.exit(49); return; }
                    startedOffer = true;
                }
                if (gotLock && !scheduleStarted && fileRead("storage-offered") == "ok") {
                    if (scheduleProbe.submitSchedule(otherId, QByteArray(32, 'x'), schedulePlan) ||
                        scheduleProbe.failure() != Failure::Identity ||
                        !scheduleAttempt()) {
                        std::fprintf(stderr, "%s first schedule could not start: %d\n",
                            qPrintable(role), int(scheduleProbe.failure()));
                        app.exit(92); return;
                    }
                    scheduleStarted = true;
                }
                if (!gotLock && fileRead("storage-offered") == "ok" && fileRead("probe-sent") != "ok") {
                    ++lockAttempts;
                    if (!probe.probeLockState(otherId, otherPin) || !fileWrite("probe-sent", "ok")) { app.exit(50); return; }
                }
                if (micReceived && (!receivedDecline || shutdownOffers != 2 || shutdownExecutions != 1)) app.exit(69);
            }
            return;
        }
        if (began && cancel && pairing.state() == "idle") {
            const bool sawExpected = phone && expire ? pairing.message().contains("NL-1104")
                : didCancel || pairing.message().contains("NL-1117")
                    || pairing.message().contains("NL-1112");
            app.exit(sawExpected && pairing.devices().isEmpty() && pairing.verifiedPeer(otherPin).isEmpty()
                     && pairing.pairingPermissions(otherId) == -1 ? 0 : 13);
            return;
        }
        if (began && !didCancel && pairing.state() == "idle") {
            std::fprintf(stderr, "%s: %s\n", qPrintable(role), qPrintable(pairing.message()));
            app.exit(14);
        }
    });
    tick.start();
    QTimer::singleShot(presenterTest ? 15000 : 10000, &app, [&] {
        std::fprintf(stderr, "%s timed out in %s: %s\n", qPrintable(role),
                qPrintable(pairing.state()), qPrintable(pairing.message()));
        app.exit(15);
    });
    return app.exec();
}
