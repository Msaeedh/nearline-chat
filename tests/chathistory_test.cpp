#include "chathistory.h"
#include "peerhub.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>

#include <functional>
#include <iostream>
#include <memory>

namespace {
bool await(const std::function<bool()> &condition, int timeout = 4000) {
    if (condition()) return true;
    QEventLoop loop;
    QTimer poll;
    bool passed = false;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if ((passed = condition())) loop.quit();
    });
    poll.start(10);
    QTimer::singleShot(timeout, &loop, &QEventLoop::quit);
    loop.exec();
    return passed;
}
QString onlinePeer(PeerHub &hub, const QString &name) {
    for (const auto &entry : hub.peers()) {
        const auto row = entry.toMap();
        if (row.value("name").toString() == name && row.value("online").toBool())
            return row.value("id").toString();
    }
    return {};
}
#define CHECK(predicate) do { if (!(predicate)) { \
    std::cerr << "Chat history failed at line " << __LINE__ << ": " #predicate << '\n'; \
    return 1; } } while (false)
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir preferences;
    CHECK(preferences.isValid());
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    qputenv("XDG_DATA_HOME", preferences.path().toUtf8());
#else
    QStandardPaths::setTestModeEnabled(true);
#endif
    app.setOrganizationName(QStringLiteral("NearlineTests"));
    // Keep Windows temporary paths short while isolating each run and peer.
    const auto run = QUuid::createUuid().toString(QUuid::Id128).left(12);
    const auto appA = QStringLiteral("A-") + run;
    const auto appB = QStringLiteral("B-") + run;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    PeerHub::DiscoveryOptions aOpts, bOpts;
    {
        QUdpSocket aPort, bPort;
        CHECK(aPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        CHECK(bPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        aOpts.bindPort = aPort.localPort();
        bOpts.bindPort = bPort.localPort();
    }
    aOpts.loopbackTargets = {bOpts.bindPort};
    bOpts.loopbackTargets = {aOpts.bindPort};
    aOpts.heartbeatMs = bOpts.heartbeatMs = 100;
    aOpts.expiryMs = bOpts.expiryMs = 550;

    app.setApplicationName(appA);
    auto a = std::make_unique<PeerHub>(aOpts);
    a->setDisplayName("Alice");
    app.setApplicationName(appB);
    auto b = std::make_unique<PeerHub>(bOpts);
    b->setDisplayName("Bob");

    CHECK(await([&] { return !onlinePeer(*a, "Bob").isEmpty() && !onlinePeer(*b, "Alice").isEmpty(); }));
    const auto aliceId = onlinePeer(*b, "Alice");
    const auto bobId = onlinePeer(*a, "Bob");
    a->selectPeer(bobId);
    b->selectPeer(aliceId);
    CHECK(b->send("Hello with persistent history"));
    CHECK(await([&] { return a->messages().size() == 1; }));
    const QByteArray attachment(123456, 'b');
    CHECK(b->sendPayload({{"kind", "file"}, {"name", "attachment.txt"}, {"data", QString::fromLatin1(attachment.toBase64())}}));
    CHECK(await([&] { return a->messages().size() == 2; }));
    const auto archived = a->messages().last().toMap().value("archivePath").toString();
    CHECK(QFile::exists(archived));

    // Simulate process restart: recreate the hub and load its out-of-process
    // storage while the other peer retains a live identity and discovery route.
    a.reset();
    app.setApplicationName(appA);
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->displayName() == "Alice");
    CHECK(a->messages().size() == 2);
    CHECK(a->messages().first().toMap().value("text") == "Hello with persistent history");
    const auto loaded = a->messages().last().toMap();
    CHECK(loaded.value("data").toString().isEmpty() && loaded.value("archivePath").toString() == archived);
    QFile file(archived);
    CHECK(file.open(QIODevice::ReadOnly) && file.readAll() == attachment);
    file.close();
    CHECK(await([&] { return onlinePeer(*a, "Bob") == bobId && onlinePeer(*b, "Alice") == aliceId; }));
    // Queue while the recipient is unavailable, including across sender
    // restart, and deliver both in order against the same peer identity.
    b->setActive(false);
    CHECK(await([&] { return onlinePeer(*a, "Bob").isEmpty(); }));
    CHECK(a->send("Queued first"));
    CHECK(a->send("Queued second"));
    const auto queued = a->messages().mid(2);
    CHECK(queued.size() == 2 && queued.first().toMap().value("delivery") == "queued");
    const auto firstId = queued.first().toMap().value("messageId");
    CHECK(b->messages().size() == 2);
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->messages().size() == 4);
    CHECK(a->messages().at(2).toMap().value("delivery") == "queued");
    CHECK(a->messages().at(2).toMap().value("messageId") == firstId);
    b->setActive(true);
    CHECK(await([&] {
        return b->messages().size() == 4
            && a->messages().last().toMap().value("delivery") == "sent";
    }));
    CHECK(b->messages().at(2).toMap().value("messageId") == firstId);
    CHECK(b->messages().at(2).toMap().value("text") == "Queued first");
    CHECK(b->messages().at(3).toMap().value("text") == "Queued second");
    const auto separateCopy = QDir(preferences.path()).filePath("download.txt");
    CHECK(QFile::copy(archived, separateCopy));
    CHECK(a->deleteSelectedChat());
    CHECK(a->selectedPeerId().isEmpty() && a->messages().isEmpty() && a->peers().isEmpty()
        && !QFile::exists(archived) && QFile::exists(separateCopy));
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    CHECK(await([&] { return onlinePeer(*b, "Alice") == aliceId; }));
    CHECK(a->peers().isEmpty());
    a->selectPeer(bobId);
    CHECK(a->selectedPeerId().isEmpty() && a->messages().isEmpty());
    CHECK(b->send("A new conversation"));
    // The test starts sending as soon as the peer restarts; allow a stale
    // connect attempt and at least one full retry before diagnosing failure.
    CHECK(await([&] { return onlinePeer(*a, "Bob") == bobId; }, 12000));
    a->selectPeer(bobId);
    CHECK(a->messages().size() == 1 && a->messages().first().toMap().value("text") == "A new conversation");
    a.reset();
    const auto aStore = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    b.reset();
    app.setApplicationName(appB);
    const auto bStore = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir(aStore).removeRecursively();
    QDir(bStore).removeRecursively();
    return 0;
}
