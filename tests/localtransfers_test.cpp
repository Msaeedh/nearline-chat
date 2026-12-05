#include "localtransfers.h"
#include "peerhub.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <QThread>
#include <QEventLoop>
#include <QTimer>
#include <iostream>

namespace {
template <typename P> bool until(P checked, int ms = 5000) {
    if (checked()) return true;
    bool passed = false;
    QEventLoop loop;
    QTimer tick;
    tick.setInterval(6);
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
        if ((passed = checked())) loop.quit();
    });
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    tick.start();
    loop.exec();
    return passed;
}
QByteArray digest(const QUrl &url) {
    QFile f(url.toLocalFile());
    QCryptographicHash h(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly) && h.addData(&f) ? h.result() : QByteArray();
}
QVariantMap approval(const LocalTransfers &files) {
    for (const auto &item : files.tasks())
        if (item.toMap().value("approve").toBool()) return item.toMap();
    return {};
}
QVariantMap newest(const LocalTransfers &files) {
    return files.downloads().isEmpty() ? QVariantMap{} : files.downloads().first().toMap();
}
#define CHECK(c) do { if (!(c)) { std::cerr << "Failed at " << __LINE__ << ": " #c << '\n'; return 1; } } while(false)
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    CHECK(root.isValid());
    PeerHub::DiscoveryOptions aOpts, bOpts;
    {
        QUdpSocket a, b;
        CHECK(a.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        CHECK(b.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        aOpts.bindPort = a.localPort(); bOpts.bindPort = b.localPort();
    }
    aOpts.loopbackTargets = {bOpts.bindPort}; bOpts.loopbackTargets = {aOpts.bindPort};
    aOpts.heartbeatMs = bOpts.heartbeatMs = 80;
    aOpts.expiryMs = bOpts.expiryMs = 500;
    aOpts.savePreferences = bOpts.savePreferences = false;
    PeerHub a(aOpts), b(bOpts);
    a.setDisplayName("Alice"); b.setDisplayName("Bob");
    LocalTransfers aFiles(&a, root.filePath("alice"), false), bFiles(&b, root.filePath("bob"), false);
    const auto alice = a.localTransferIdentity(), bob = b.localTransferIdentity();
    CHECK(until([&] { return a.localTransferAvailable(bob) && b.localTransferAvailable(alice); }));
    a.selectPeer(bob); b.selectPeer(alice);

    const QString big = root.filePath("big.bin");
    {
        QFile f(big);
        CHECK(f.open(QIODevice::WriteOnly));
        CHECK(f.write("nearline-approved-file!") > 0);
        CHECK(f.resize(100000001));
        CHECK(f.seek(f.size() - 3) && f.write("end") == 3);
    }
    const QUrl bigUrl = QUrl::fromLocalFile(big);
    CHECK(aFiles.offer(bob,bigUrl));
    CHECK(until([&] { return !approval(bFiles).isEmpty(); }));
    CHECK(approval(bFiles).value("moved").toInt() == 0 && bFiles.downloads().isEmpty());
    CHECK(aFiles.tasks().first().toMap().value("moved").toInt() == 0);
    aFiles.cancel(aFiles.tasks().first().toMap().value("id").toString());
    CHECK(until([&] { return approval(bFiles).isEmpty(); }));
    CHECK(bFiles.downloads().isEmpty());
    CHECK(aFiles.offer(bob,bigUrl));
    CHECK(until([&] { return !approval(bFiles).isEmpty(); }));
    bFiles.accept(approval(bFiles).value("id").toString());
    CHECK(until([&] { return !newest(bFiles).isEmpty() && !a.messages().isEmpty(); },20000));
    CHECK(newest(bFiles).value("size").toLongLong() == 100000001);
    const auto copy = bFiles.copyUrl(newest(bFiles).value("id").toString());
    const auto hash = digest(bigUrl);
    CHECK(hash.size() == 32 && hash == digest(copy));
    CHECK(b.messages().first().toMap().value("localCopy").toString() == copy.toLocalFile());
    bFiles.removeDownload(newest(bFiles).value("id").toString(), false);
    CHECK(bFiles.downloads().isEmpty() && QFile::exists(copy.toLocalFile()));

    const auto small = QUrl::fromLocalFile(root.filePath("small.txt"));
    {
        QFile f(small.toLocalFile());
        CHECK(f.open(QIODevice::WriteOnly) && f.write("direct download") == 15);
    }
    CHECK(aFiles.addShare(small));
    CHECK(aFiles.shares().size() == 1 && !aFiles.shares().first().toMap().contains("path"));
    CHECK(bFiles.browse(alice));
    CHECK(until([&] { return bFiles.remoteShares().size() == 1; }));
    const auto row = bFiles.remoteShares().first().toMap();
    CHECK(row.value("name") == "small.txt" && !row.contains("path"));
    CHECK(bFiles.download(alice, row.value("id").toString(), false));
    CHECK(until([&] { return !newest(bFiles).isEmpty(); }));
    const auto smallId = newest(bFiles).value("id").toString();
    const auto saved = bFiles.copyUrl(smallId);
    CHECK(digest(small) == digest(saved));
    bFiles.removeDownload(smallId,true);
    CHECK(!QFile::exists(saved.toLocalFile()) && QFile::exists(small.toLocalFile()));
    aFiles.removeShare(row.value("id").toString());
    CHECK(aFiles.shares().isEmpty() && QFile::exists(small.toLocalFile()));

    // The multi-select picker adds original files in one operation, with
    // duplicates ignored and readable files retained if another is missing.
    const auto missing = QUrl::fromLocalFile(root.filePath("no-longer-present.txt"));
    CHECK(!aFiles.addShares({small, bigUrl, small, missing}));
    CHECK(aFiles.shares().size() == 2);
    CHECK(aFiles.addShares({small, bigUrl}) && aFiles.shares().size() == 2);
    for (const auto &share : aFiles.shares())
        CHECK(!share.toMap().contains("path"));
    CHECK(bFiles.browse(alice));
    CHECK(until([&] { return bFiles.remoteShares().size() == 2; }));
    return 0;
}
