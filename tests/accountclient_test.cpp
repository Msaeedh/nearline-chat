#include "accountclient.h"

#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QEventLoop>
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
    if (app.arguments().size() != 5) return 2;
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

    if (!pc->markRead(peer) || !waitUntil([&] {
        for (const auto &item : phone->messages())
            if (item.toMap().value("text").toString() == text && item.toMap().value("read").toBool()) return true;
        return false;
    })) return fail("Read state set on the PC did not converge on the phone.");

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
    fixture.kill();
    fixture.waitForFinished(3000);
    return 0;
}
