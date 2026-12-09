#include "accountclient.h"
#include "taskstore.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTemporaryDir>
#include <QThread>

#include <functional>
#include <memory>

static bool waitUntil(const std::function<bool()> &condition, int timeout = 11000) {
    QElapsedTimer clock;
    clock.start();
    while (!condition() && clock.elapsed() < timeout) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        QThread::msleep(15);
    }
    return condition();
}

static int countText(AccountClient &client, const QString &value) {
    int count = 0;
    for (const auto &entry : client.messages()) {
        const auto row = entry.toMap();
        if (row.value("kind").toString() == "text"
            && (row.value("text").toString() == value || row.value("body").toString() == value))
            ++count;
    }
    return count;
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const bool taskOnly = app.arguments().size() == 6 && app.arguments().last() == "--tasks";
    if (app.arguments().size() != 5 && !taskOnly) return 2;
    const auto args = app.arguments();
    QTemporaryDir storage;
    if (!storage.isValid()) return 3;
    QProcess fixture;
    fixture.setProcessChannelMode(QProcess::SeparateChannels);
    fixture.start(args[1], {args[2], args[3], args[4], storage.path()});
    QByteArray header;
    if (!waitUntil([&] {
        header += fixture.readAllStandardOutput();
        return header.count('\n') >= 2 || fixture.state() == QProcess::NotRunning;
    }, 14000) || header.count('\n') < 2) {
        qCritical().noquote() << "HTTPS account fixture did not start" << fixture.readAllStandardError();
        return 4;
    }
    const auto lines = header.split('\n');
    const auto server = QStringLiteral("https://127.0.0.1:") + QString::fromLatin1(lines.value(0).trimmed());
    const auto certPath = QString::fromUtf8(lines.value(1).trimmed());
    auto setup = [&](const QString &key, const QString &kind) {
        return std::make_unique<AccountClient>(storage.filePath(key), kind, "1.4.0");
    };
    auto fail = [&](QString message) {
        qCritical().noquote() << message;
        fixture.kill();
        fixture.waitForFinished(3000);
        return 5;
    };
    {
        auto untrusted = setup("untrusted", "pc");
        if (untrusted->configure("http://127.0.0.1"))
            return fail("HTTP account path was accepted.");
        if (!untrusted->configure(server) || !untrusted->createAccount("Invalid TLS", "PC")
            || !waitUntil([&] { return !untrusted->busy(); }) || untrusted->authenticated())
            return fail("Account client did not reject the unknown HTTPS certificate.");
    }
    auto ssl = QSslConfiguration::defaultConfiguration();
    const auto trust = QSslCertificate::fromPath(certPath);
    if (trust.isEmpty()) return fail("Could not load generated fixture CA.");
    ssl.addCaCertificates(trust);
    QSslConfiguration::setDefaultConfiguration(ssl);
    auto pc = setup("pc", "pc");
    auto phone = setup("phone", "phone");
    auto other = setup("other", "pc");
    if (!pc->configure(server) || !pc->createAccount(QStringLiteral("مینا"), "Primary PC")
        || !waitUntil([&] { return pc->authenticated() && !pc->busy() && !pc->devices().isEmpty(); }))
        return fail("Could not create the first account: " + pc->statusText());
    if (!phone->configure(server) || !pc->startPairing()
        || !waitUntil([&] { return !pc->pairCode().isEmpty() && !pc->busy(); })
        || !phone->requestPairing(pc->pairCode(), "Travel phone")
        || !waitUntil([&] { return !pc->pendingPairings().isEmpty(); }) || phone->authenticated())
        return fail("Pairing did not wait for explicit approval.");
    const auto request = pc->pendingPairings().first().toMap().value("request_id").toString();
    if (request.isEmpty() || !pc->approvePairing(request)
        || !waitUntil([&] {
            return phone->authenticated() && pc->devices().size() == 2 && phone->devices().size() == 2;
        }) || phone->deviceId() == pc->deviceId() || phone->accountId() != pc->accountId()
        || phone->preferredDevice() != pc->deviceId())
        return fail("Verified pairing did not preserve the first-PC default or distinct credentials.");
    if (!other->configure(server) || !other->createAccount("Other account", "Desktop")
        || !waitUntil([&] { return other->authenticated() && !other->busy(); })
        || !other->lookup(pc->accountId()) || !waitUntil([&] { return !other->busy(); }))
        return fail("Could not start a conversation with the shared account ID: " + other->statusText());

    if (taskOnly) {
        TaskStore pcTasks(pc.get()), phoneTasks(phone.get()), outsiderTasks(other.get());
        const auto row = [](const TaskStore &store) { return store.tasks().value(0).toMap(); };
        if (!pcTasks.save({}, QStringLiteral("Initial task"), QStringLiteral("2026-12-10"))
            || !waitUntil([&] { return phoneTasks.tasks().size() == 1 && pcTasks.tasks().size() == 1; }, 18000))
            return fail("New private task did not synchronize.");
        const auto id = row(pcTasks).value("id").toString();
        pc->setSyncEnabled(false);
        phone->setSyncEnabled(false);
        if (!pcTasks.save(id, "Call teammate", "2026-12-10")
            || !phoneTasks.save(id, "Initial task", "2026-12-11"))
            return fail("Could not save independent offline edits.");
        {
            TaskStore reopened(phone.get());
            if (row(reopened).value("due").toString() != "2026-12-11")
                return fail("Offline task disappeared across a restart.");
        }
        pc->setSyncEnabled(true);
        if (!waitUntil([&] { return !row(pcTasks).value("pending").toBool(); }, 12000))
            return fail("First offline edit did not sync.");
        phone->setSyncEnabled(true);
        if (!waitUntil([&] { return row(pcTasks).value("due").toString() == "2026-12-11"
                                && row(phoneTasks).value("title").toString() == "Call teammate"; }, 22000)
            || !outsiderTasks.tasks().isEmpty())
            return fail("Disjoint changes did not merge privately.");
        pc->setSyncEnabled(false);
        phone->setSyncEnabled(false);
        if (!pcTasks.save(id, "PC edit", "2026-12-11")
            || !phoneTasks.save(id, "Phone edit", "2026-12-11"))
            return fail("Concurrent title edits were not stored offline.");
        pc->setSyncEnabled(true);
        if (!waitUntil([&] { return !row(pcTasks).value("pending").toBool(); }, 12000))
            return fail("PC title edit did not sync.");
        phone->setSyncEnabled(true);
        if (!waitUntil([&] { return row(phoneTasks).value("draftConflict").toBool(); }, 12000)
            || row(phoneTasks).value("localTitle").toString() != "Phone edit"
            || row(phoneTasks).value("otherTitle").toString() != "PC edit"
            || !phoneTasks.resolve(id, true))
            return fail("Conflicting offline titles were lost or could not be resolved.");
        if (!waitUntil([&] { return row(pcTasks).value("title").toString() == "Phone edit"
                                && !row(phoneTasks).value("pending").toBool(); }, 18000)
            || row(phoneTasks).value("draftConflict").toBool())
            return fail("Resolved title did not sync exactly once.");
        // The deleting device reconnects first. The offline edit must not
        // resurrect the task until its owner explicitly keeps that edit.
        pc->setSyncEnabled(false);
        phone->setSyncEnabled(false);
        if (!pcTasks.erase(id) || !phoneTasks.save(id, "Keep important task", "2026-12-11"))
            return fail("Offline delete and edit were not saved.");
        pc->setSyncEnabled(true);
        // Wait for the authoritative deletion before allowing the edit to sync.
        if (!waitUntil([&] {
            const auto paths = QDir(storage.filePath("pc/private-tasks")).entryList({"*.json"}, QDir::Files);
            if (paths.size() != 1) return false;
            QFile file(storage.filePath("pc/private-tasks/" + paths.first()));
            if (!file.open(QIODevice::ReadOnly)) return false;
            const auto rows = QJsonDocument::fromJson(file.readAll()).array();
            return rows.size() == 1
                && rows.first().toObject().value("base").toObject().value("deleted").toBool()
                && !rows.first().toObject().value("dirty").toBool();
        }, 12000))
            return fail("Offline deletion did not synchronize.");
        phone->setSyncEnabled(true);
        if (!waitUntil([&] { return row(phoneTasks).value("draftConflict").toBool(); }, 12000)
            || !row(phoneTasks).value("otherDeleted").toBool()
            || row(phoneTasks).value("localTitle").toString() != "Keep important task"
            || !pcTasks.tasks().isEmpty() || !phoneTasks.resolve(id, true))
            return fail("Delete-versus-edit did not preserve the conflict for explicit resolution.");
        if (!waitUntil([&] { return row(pcTasks).value("title").toString() == "Keep important task"
                                && !row(phoneTasks).value("pending").toBool(); }, 18000)
            || row(phoneTasks).value("draftConflict").toBool())
            return fail("Chosen restore did not reach both devices.");
        fixture.kill();
        fixture.waitForFinished(3000);
        return 0;
    }

    const QByteArray pcPin(32, 'p'), phonePin(32, 'm'), otherPin(32, 'x');
    if (!pc->registerLanIdentity(pcPin) || !phone->registerLanIdentity(phonePin)
        || !other->registerLanIdentity(otherPin)
        || !waitUntil([&] {
            return pc->verifiedLanPeer(pcPin, phonePin) == phone->deviceId()
                && phone->verifiedLanPeer(phonePin, pcPin) == pc->deviceId()
                && other->hasVerifiedLanIdentity(otherPin);
        }, 15500)
        || !pc->verifiedLanPeer(pcPin, otherPin).isEmpty()
        || !pc->verifiedLanPeer(QByteArray(32, 'z'), phonePin).isEmpty()
        || !other->verifiedLanPeer(otherPin, pcPin).isEmpty())
        return fail("Authenticated private LAN identity bindings did not stay within the same account.");

    const auto text = QStringLiteral("یک پیام، دو دستگاه");
    if (!other->sendText(pc->accountId(), text)) return fail("Account message could not be queued.");
    if (!waitUntil([&] {
        if (pc->selectedAccount() != other->accountId()) pc->selectAccount(other->accountId());
        if (phone->selectedAccount() != other->accountId()) phone->selectAccount(other->accountId());
        return countText(*pc, text) == 1 && countText(*phone, text) == 1;
    }, 19000))
        return fail("One account message was not persisted on both linked devices.");
    const auto linkedId = phone->deviceId();
    phone.reset();
    phone = setup("phone", "phone");
    if (!phone->authenticated() || phone->deviceId() != linkedId
        || !phone->selectAccount(other->accountId()) || countText(*phone, text) != 1)
        return fail("Linked credential, journal, or duplicate protection was lost on restart.");
    const auto peer = other->accountId();
    const auto owner = pc->accountId();
    const auto find = [](AccountClient &client, const QString &filename, const QString &direction) {
        for (const auto &entry : client.messages()) {
            const auto row = entry.toMap();
            if (row.value("filename").toString() == filename && row.value("direction").toString() == direction)
                return row;
        }
        return QVariantMap{};
    };
    const auto uploadStatus = [&](const QString &name) {
        return find(*other, name, "outgoing").value("status").toString();
    };
    const auto body = QByteArray("nearline account file fixture").toBase64();
    const auto payload = [&](const QString &name) {
        return QVariantMap{{"kind", "file"}, {"name", name}, {"data", QString::fromLatin1(body)}};
    };
    const auto bytesMatch = [&](AccountClient &client, const QVariantMap &row, const QString &name) {
        const auto packet = client.receivedPayload(row.value("id").toString());
        return packet.value("name").toString() == name && packet.value("data").toByteArray() == body;
    };
    const auto advance = [&](int seconds) {
        QSaveFile file(storage.filePath("account-test-clock"));
        const auto raw = QByteArray::number(seconds);
        return file.open(QIODevice::WriteOnly) && file.write(raw) == raw.size() && file.commit();
    };

    const auto voiceName = QStringLiteral("Voice note.wav");
    const auto voiceBody = QByteArray::fromHex(
        "524946462600000057415645666d74201000000001000100401f0000803e00000200100064617461020000000000")
        .toBase64();
    const QVariantMap voicePayload{{"kind", "voice"}, {"name", voiceName}, {"data", QString::fromLatin1(voiceBody)}};
    int pcVoiceNotifications = 0, phoneVoiceNotifications = 0, senderNotifications = 0;
    QObject::connect(pc.get(), &AccountClient::receivedMessage, &app, [&](const QVariantMap &msg) {
        if (msg.value("kind").toString() == "voice") ++pcVoiceNotifications;
    });
    QObject::connect(phone.get(), &AccountClient::receivedMessage, &app, [&](const QVariantMap &msg) {
        if (msg.value("kind").toString() == "voice") ++phoneVoiceNotifications;
    });
    QObject::connect(other.get(), &AccountClient::receivedMessage, &app, [&](const QVariantMap &) {
        ++senderNotifications;
    });
    const auto voiceMatches = [&](AccountClient &receiver) {
        const auto row = find(receiver, voiceName, "incoming");
        const auto data = receiver.receivedPayload(row.value("id").toString());
        return data.value("name").toString() == voiceName && data.value("data").toByteArray() == voiceBody;
    };
    if (!other->sendPayload(owner, voicePayload) || !waitUntil([&] {
            return voiceMatches(*pc) && voiceMatches(*phone);
        }) || pcVoiceNotifications != 1 || phoneVoiceNotifications != 1 || senderNotifications != 0)
        return fail("Voice did not synchronize once to both recipients, or the sender was notified for its own message.");

    QString textId;
    for (const auto &item : pc->messages())
        if (item.toMap().value("text").toString() == text)
            textId = item.toMap().value("id").toString();
    const auto voiceId = find(*pc, voiceName, "incoming").value("id").toString();
    QStringList dismissedOnPhone;
    QObject::connect(phone.get(), &AccountClient::receivedMessageRead, &app,
        [&](const QString &from, const QString &id) { if (from == peer) dismissedOnPhone.append(id); });
    if (textId.isEmpty() || voiceId.isEmpty() || !pc->markVisibleRead(peer, {textId}) || !waitUntil([&] {
        for (const auto &item : phone->messages())
            if (item.toMap().value("id").toString() == textId && item.toMap().value("read").toBool())
                return dismissedOnPhone == QStringList{textId};
        return false;
    }) || find(*phone, voiceName, "incoming").value("read").toBool())
        return fail("Reading a visible message dismissed the wrong linked notice or marked unseen messages read.");
    if (!pc->markRead(peer) || !waitUntil([&] {
        return find(*phone, voiceName, "incoming").value("read").toBool()
            && dismissedOnPhone == QStringList{textId, voiceId};
    })) return fail("Explicit mark-chat-read did not converge for the remaining linked message.");

    const auto initialFile = QStringLiteral("آزمون پوشه.txt");
    if (!other->sendPayload(owner, payload(initialFile)) || !waitUntil([&] {
            return uploadStatus(initialFile) == "delivered";
        }) || !find(*phone, initialFile, "incoming").isEmpty())
        return fail("Recipient's default first-PC file route was not exclusive.");
    const auto received = find(*pc, initialFile, "incoming");
    const auto fileId = received.value("id").toString();
    if (!bytesMatch(*pc, received, initialFile)
        || pc->forgetReceivedFiles(owner, {fileId}) || !pc->forgetReceivedFiles(peer, {fileId})
        || received.value("size").toLongLong() != QByteArray::fromBase64(body).size()
        || find(*pc, initialFile, "incoming").value("attachmentAvailable").toBool()
        || !pc->receivedPayload(fileId).isEmpty())
        return fail("Per-chat file cleanup did not preserve metadata and enforce ownership.");

    if (!phone->setPreferredDevice(linkedId)
        || !waitUntil([&] { return !phone->busy() && phone->preferredDevice() == linkedId; }))
        return fail("Recipient could not set its preferred destination.");
    const auto preferredFile = QStringLiteral("phone preferred.txt");
    if (!other->sendPayload(owner, payload(preferredFile)) || !waitUntil([&] {
            return uploadStatus(preferredFile) == "delivered";
        }) || !find(*pc, preferredFile, "incoming").isEmpty()
        || !bytesMatch(*phone, find(*phone, preferredFile, "incoming"), preferredFile))
        return fail("Recipient-defined file preference did not send the file to the phone.");

    if (!pc->setPreferredDevice(pc->deviceId())
        || !waitUntil([&] { return !pc->busy() && pc->preferredDevice() == pc->deviceId(); }))
        return fail("Could not restore the primary PC destination.");
    pc->setSyncEnabled(false);
    if (!advance(40)) return fail("Could not advance the isolated presence clock.");
    const auto fallbackFile = QStringLiteral("offline PC fallback.txt");
    if (!other->sendPayload(owner, payload(fallbackFile)) || !waitUntil([&] {
            return uploadStatus(fallbackFile) == "delivered";
        }) || !bytesMatch(*phone, find(*phone, fallbackFile, "incoming"), fallbackFile))
        return fail("Offline primary PC did not fall back to the linked phone.");

    phone->setSyncEnabled(false);
    if (!advance(80)) return fail("Could not advance the isolated device clock.");
    const auto retryFile = QStringLiteral("retry-window.txt");
    int failures = 0;
    QObject::connect(other.get(), &AccountClient::deliveryFailed, &app, [&](const QString &, const QString &) { ++failures; });
    if (!other->sendPayload(owner, payload(retryFile)) || !waitUntil([&] {
            return uploadStatus(retryFile) == "queued";
        }) || !advance(250) || !waitUntil([&] { return failures == 1 && uploadStatus(retryFile) == "failed"; }))
        return fail("Expired account transfer did not become a retryable failure.");
    const auto retryId = find(*other, retryFile, "outgoing").value("id").toString();
    phone->setSyncEnabled(true);
    if (retryId.isEmpty() || !other->retry(retryId) || !waitUntil([&] {
            return uploadStatus(retryFile) == "delivered";
        }) || !bytesMatch(*phone, find(*phone, retryFile, "incoming"), retryFile))
        return fail("Retry did not keep the same transfer and deliver it to the eligible phone.");

    pc->setSyncEnabled(true);
    if (!pc->selectAccount(owner) || !phone->selectAccount(owner)) return fail("Could not open My Devices chat.");
    const auto selfFile = QStringLiteral("own device.txt");
    if (!pc->sendToDevice(linkedId, payload(selfFile)) || !waitUntil([&] {
            return bytesMatch(*phone, find(*phone, selfFile, "incoming"), selfFile);
        })) return fail("Explicit self-transfer did not reach the selected linked device.");

    if (!pc->revokeDevice(linkedId) || !waitUntil([&] { return !phone->authenticated(); }, 18000))
        return fail("Revoked device retained account access.");
    if (!pc->verifiedLanPeer(pcPin, phonePin).isEmpty())
        return fail("A revoked device retained its LAN certificate binding.");
    auto nearbyPhone = setup("nearby-phone", "phone");
    const auto accountName = QStringLiteral("مینا");
    QString reportedPhoneName = QStringLiteral("Different");
    const auto pcPeer = QVariantMap{{"id", "nearby-pc"}, {"name", accountName}, {"type", "desktop"},
                                    {"address", "192.168.10.2"}, {"version", "1.5.0"}};
    nearbyPhone->useNearbyPairing([&] { return accountName; }, [&](const QString &) { return pcPeer; },
                                [](auto &&...) { return false; });
    pc->useNearbyPairing([&] { return accountName; },
        [&](const QString &id) {
            return QVariantMap{{"id", id}, {"name", reportedPhoneName}, {"type", "mobile"},
                               {"address", "192.168.10.3"}, {"version", "1.5.0"}};
        },
        [&](const QString &id, const QString &url, const QString &invitation, const QString &name) {
            QTimer::singleShot(0, &app, [&, id, url, invitation, name] {
                nearbyPhone->receiveNearbyPairing("nearby-pc", name, url, invitation);
                pc->nearbyPairingDelivered(id, true);
            });
            return true;
        });
    if (pc->startNearbyPairing("nearby-phone"))
        return fail("Mismatched Nearby display names were allowed to reach the HTTPS pairing step.");
    reportedPhoneName = accountName;
    if (!pc->startNearbyPairing("nearby-phone") || !waitUntil([&] {
            return pc->nearbyPairingState() == "awaiting-code" && nearbyPhone->nearbyPairingState() == "invited";
        }) || nearbyPhone->authenticated() || !nearbyPhone->nearbyPairingCode().isEmpty()
        || !pc->nearbyPairingCode().isEmpty() || !nearbyPhone->serviceUrl().isEmpty())
        return fail("Nearby invitation leaked a code or mutated the phone before its consent.");
    if (!nearbyPhone->acceptNearbyPairing() || !waitUntil([&] {
            return nearbyPhone->nearbyPairingState() == "display-code";
        }) || !pc->nearbyPairingCode().isEmpty())
        return fail("The six-digit code did not appear exclusively on the consenting phone.");
    const auto pin = nearbyPhone->nearbyPairingCode();
    const auto wrongPin = pin == "012345" ? QStringLiteral("012346") : QStringLiteral("012345");
    if (pin.size() != 6 || !pc->verifyNearbyPairing(wrongPin)
        || !waitUntil([&] { return !pc->busy(); }) || nearbyPhone->authenticated()
        || !pc->verifyNearbyPairing(pin)
        || !waitUntil([&] { return nearbyPhone->authenticated(); })
        || nearbyPhone->accountId() != pc->accountId() || nearbyPhone->deviceId() == pc->deviceId())
        return fail("Nearby pairing accepted an incorrect code or did not link the phone to the computer account.");
    const auto savedFile = QStringLiteral("Notes for myself.txt");
    const auto savedText = QStringLiteral("A note to myself");
    if (!nearbyPhone->selectAccount(owner) || !pc->selectAccount(owner)
        || !pc->sendText(owner, savedText) || !pc->sendPayload(owner, payload(savedFile))
        || !waitUntil([&] {
            return countText(*nearbyPhone, savedText) == 1
                && bytesMatch(*nearbyPhone, find(*nearbyPhone, savedFile, "outgoing"), savedFile);
        }) || countText(*pc, savedText) != 1)
        return fail("Saved Messages did not sync one copy of notes and attachment bytes across linked devices.");
    const auto originalText = QStringLiteral("Message before correction");
    const auto editedText = QStringLiteral("Corrected account message");
    const auto messageByText = [](AccountClient &client, const QString &value) {
        for (const auto &item : client.messages()) {
            const auto row = item.toMap();
            if (row.value("text").toString() == value) return row;
        }
        return QVariantMap{};
    };
    if (!nearbyPhone->selectAccount(peer) || !pc->selectAccount(peer) || !other->selectAccount(owner)
        || !waitUntil([&] { return other->messageMutationSupported(); })
        || !other->sendText(owner, originalText) || !waitUntil([&] {
            return countText(*pc, originalText) == 1 && countText(*nearbyPhone, originalText) == 1;
        }))
        return fail("Could not stage a linked-account message mutation fixture.");
    auto originalRow = messageByText(*pc, originalText);
    const auto mutationId = originalRow.value("id").toString();
    if (mutationId.isEmpty() || !pc->setMessagePinnedHere(mutationId, true)
        || !messageByText(*pc, originalText).value("pinnedLocal").toBool()
        || messageByText(*nearbyPhone, originalText).value("pinnedLocal").toBool()
        || pc->editMessageForEveryone(mutationId, editedText)
        || !other->editMessageForEveryone(mutationId, editedText)
        || !waitUntil([&] { return countText(*pc, editedText) == 1 && countText(*nearbyPhone, editedText) == 1; }))
        return fail("Account message edit, permissions, or private pin failed.");
    const auto replyText = QStringLiteral("Linked reply to the revised message");
    if (!pc->accountReplySupported() || pc->sendReply(owner, replyText, mutationId)
        || !pc->sendReply(peer, replyText, mutationId)
        || !waitUntil([&] { return messageByText(*other, replyText).value("reply_to").toString() == mutationId; }))
        return fail("Linked reply quoted the wrong conversation or lost its reference over HTTPS.");
    const auto resultRow = messageByText(*pc, editedText);
    if (!resultRow.value("pinnedLocal").toBool() || !resultRow.value("messageEdited").toBool()
        || resultRow.value("created_at") != originalRow.value("created_at")
        || !nearbyPhone->hideMessageHere(mutationId) || countText(*nearbyPhone, editedText) != 0
        || countText(*pc, editedText) != 1)
        return fail("An edit moved the message, removed its pin, or a local hide affected another device.");
    nearbyPhone.reset();
    nearbyPhone = setup("nearby-phone", "phone");
    if (!nearbyPhone->selectAccount(peer) || countText(*nearbyPhone, editedText) != 0
        || !other->deleteMessageForEveryone(mutationId)
        || !waitUntil([&] { return countText(*pc, editedText) == 0 && countText(*other, editedText) == 0; }))
        return fail("Local hide was not durable or delete did not synchronize.");
    nearbyPhone->refresh();
    if (countText(*nearbyPhone, editedText) != 0)
        return fail("A deleted account message reappeared after reconnect.");
    if (!nearbyPhone->signOutCurrentDevice()
        || !waitUntil([&] { return !nearbyPhone->authenticated() && pc->devices().size() == 1; }, 18000)
        || !pc->authenticated())
        return fail("Phone sign-out did not revoke only that device.");
    fixture.kill();
    fixture.waitForFinished(3000);
    return 0;
}
