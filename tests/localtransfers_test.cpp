#include "localtransfers.h"
#include "peerhub.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <QSettings>
#include <memory>
#include <QThread>
#include <QEventLoop>
#include <QTimer>
#include <QUuid>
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
QVariantMap activeTransfer(const LocalTransfers &files) {
    for (const auto &item : files.tasks()) {
        const auto row = item.toMap();
        if (row.value("active").toBool() && row.value("streaming").toBool()) return row;
    }
    return {};
}
QVariantMap transferRow(const PeerHub &hub, const QString &id) {
    for (const auto &entry : hub.messages()) {
        const auto row = entry.toMap();
        if (row.value("messageId") == id && row.value("streamed").toBool()) return row;
    }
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
    QCoreApplication::setOrganizationName("NearlineTests");
    QCoreApplication::setApplicationName("LocalTransfers");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.filePath("settings"));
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
    auto aFilesOwner = std::make_unique<LocalTransfers>(&a, root.filePath("alice"), true);
    auto &aFiles = *aFilesOwner;
    LocalTransfers bFiles(&b, root.filePath("bob"), false);
    const auto alice = a.localTransferIdentity(), bob = b.localTransferIdentity();
    CHECK(until([&] { return a.localTransferAvailable(bob) && b.localTransferAvailable(alice); }));
    a.selectPeer(bob); b.selectPeer(alice);
    CHECK(!aFiles.offer(bob, QUrl::fromLocalFile(root.filePath("missing.txt"))));
    CHECK(aFiles.message().endsWith(" [NL-1201]"));
    CHECK(!aFiles.setDownloadsFolder(QUrl::fromLocalFile(root.filePath("not-a-folder"))));
    CHECK(aFiles.message().endsWith(" [NL-1205]"));

    const QString big = root.filePath("big.bin");
    {
        QFile f(big);
        CHECK(f.open(QIODevice::WriteOnly));
        CHECK(f.write("nearline-approved-file!") > 0);
        CHECK(f.resize(100000001));
        CHECK(f.seek(f.size() - 3) && f.write("end") == 3);
    }
    const QUrl bigUrl = QUrl::fromLocalFile(big);
    const auto custom = root.filePath("chosen-downloads");
    CHECK(QDir().mkpath(custom));
    CHECK(!bFiles.setDownloadsFolder(QUrl::fromLocalFile(root.filePath("not-a-folder"))));
    CHECK(!bFiles.customDownloadLocation());
    CHECK(aFiles.offer(bob,bigUrl));
    CHECK(until([&] { return !approval(bFiles).isEmpty(); }));
    CHECK(approval(bFiles).value("moved").toInt() == 0 && bFiles.downloads().isEmpty());
    CHECK(aFiles.tasks().first().toMap().value("moved").toInt() == 0);
    const auto canceledId = approval(bFiles).value("id").toString();
    CHECK(transferRow(a, canceledId).value("delivery") == "sending");
    CHECK(transferRow(b, canceledId).value("delivery") == "sending");
    aFiles.cancel(canceledId);
    CHECK(until([&] { return approval(bFiles).isEmpty(); }));
    CHECK(transferRow(a, canceledId).value("delivery") == "failed"
        && transferRow(b, canceledId).value("delivery") == "failed");
    CHECK(!transferRow(a, canceledId).contains("localCopy") && !transferRow(b, canceledId).contains("localCopy"));
    CHECK(bFiles.downloads().isEmpty());
    CHECK(aFiles.offer(bob,bigUrl));
    CHECK(until([&] { return !approval(bFiles).isEmpty(); }));
    const auto offerId = approval(bFiles).value("id").toString();
    bFiles.accept(offerId);
    CHECK(activeTransfer(bFiles).value("canPause").toBool());
    bFiles.setPaused(offerId, true);
    CHECK(until([&] { return activeTransfer(bFiles).value("canPause").toBool()
        && activeTransfer(aFiles).value("paused").toBool(); }));
    CHECK(activeTransfer(bFiles).value("localPaused").toBool() && bFiles.downloads().isEmpty());
    CHECK(activeTransfer(bFiles).value("eta").toDouble() == -1);
    const auto held = activeTransfer(bFiles).value("moved").toLongLong();
    CHECK(!until([&] { return activeTransfer(bFiles).value("moved").toLongLong() != held
        || !bFiles.downloads().isEmpty(); }, 200));
    CHECK(bFiles.setDownloadsFolder(QUrl::fromLocalFile(custom)));
    CHECK(bFiles.customDownloadLocation());
    bFiles.setPaused(offerId, false);
    CHECK(until([&] { return !newest(bFiles).isEmpty() && transferRow(a, offerId).value("delivery") == "sent"; },20000));
    CHECK(newest(bFiles).value("size").toLongLong() == 100000001);
    const auto copy = bFiles.copyUrl(newest(bFiles).value("id").toString());
    const auto hash = digest(bigUrl);
    CHECK(hash.size() == 32 && hash == digest(copy));
    CHECK(!QDir(custom).relativeFilePath(copy.toLocalFile()).startsWith(QStringLiteral("Nearline-")));
    CHECK(QFileInfo(copy.toLocalFile()).absolutePath().startsWith(QFileInfo(root.filePath("bob")).canonicalFilePath() + '/'));
    CHECK(transferRow(b, offerId).value("delivery") == "received");
    CHECK(transferRow(b, offerId).value("localCopy").toString() == copy.toLocalFile());
    CHECK(a.messages().size() == 2 && b.messages().size() == 2);
    bFiles.removeDownload(newest(bFiles).value("id").toString(), false);
    CHECK(bFiles.downloads().isEmpty() && QFile::exists(copy.toLocalFile()));
    CHECK(transferRow(b, offerId).value("_fileSize").toLongLong() == 100000001);
    CHECK(!bFiles.removeConversationCopy(bob, transferRow(b, offerId)));
    CHECK(QFile::exists(copy.toLocalFile()));
    CHECK(bFiles.removeConversationCopy(alice, transferRow(b, offerId)));
    CHECK(!QFile::exists(copy.toLocalFile()));
    CHECK(QFile::exists(bigUrl.toLocalFile()));
    CHECK(b.forgetReceivedFiles(alice, {offerId}));
    CHECK(transferRow(b, offerId).value("fileRemoved").toBool());
    CHECK(!transferRow(b, offerId).contains("localCopy"));

    const auto small = QUrl::fromLocalFile(root.filePath("small.txt"));
    {
        QFile f(small.toLocalFile());
        CHECK(f.open(QIODevice::WriteOnly) && f.write("direct download") == 15);
    }
    CHECK(aFiles.addShare(small));
    const auto renamedId = aFiles.shares().first().toMap().value("id").toString();
    CHECK(aFiles.renameShare(renamedId, QStringLiteral("Saved copy")));
    CHECK(aFiles.shares().first().toMap().value("name").toString() == QStringLiteral("Saved copy.txt"));
    CHECK(!aFiles.renameShare(renamedId, QStringLiteral("../escape")));
    CHECK(aFiles.renameShare(renamedId, QStringLiteral("small")));
    CHECK(QFile::exists(small.toLocalFile()));
    CHECK(aFiles.shares().size() == 1 && !aFiles.shares().first().toMap().contains("path"));
    // The pair of 100 MB SHA-256 checks above intentionally runs synchronously.
    // Re-establish the test route if it exceeded the synthetic 500 ms lease.
    a.refresh();
    b.refresh();
    CHECK(until([&] { return b.localTransferAvailable(alice) && a.localTransferAvailable(bob); }));
    CHECK(bFiles.browse(alice));
    CHECK(until([&] { return bFiles.remoteShares().size() == 1; }));
    const auto row = bFiles.remoteShares().first().toMap();
    CHECK(row.value("name") == "small.txt" && !row.contains("path"));
    CHECK(bFiles.download(alice, row.value("id").toString(), false));
    CHECK(until([&] { return !newest(bFiles).isEmpty(); }));
    const auto smallId = newest(bFiles).value("id").toString();
    const auto saved = bFiles.copyUrl(smallId);
    CHECK(digest(small) == digest(saved));
    CHECK(QFileInfo(saved.toLocalFile()).absolutePath().startsWith(QFileInfo(custom).canonicalFilePath() + '/'));
    const auto downloadTransfer = newest(bFiles).value("transfer").toString();
    CHECK(bFiles.removeConversationCopy(alice, transferRow(b, downloadTransfer)));
    CHECK(QFile::exists(saved.toLocalFile())); // Explicitly chosen external destination.

    bFiles.resetDownloadsFolder();
    CHECK(!bFiles.customDownloadLocation() && bFiles.copyUrl(smallId) == saved);
    const auto anotherCopy = QUrl::fromLocalFile(root.filePath("chosen-name.txt"));
    CHECK(!bFiles.saveDownloadAs(smallId, saved));
    CHECK(bFiles.saveDownloadAs(smallId, anotherCopy));
    CHECK(until([&] { return bFiles.message().contains("location you chose"); }));
    CHECK(digest(small) == digest(anotherCopy));
    bFiles.removeDownload(smallId,true);
    CHECK(!QFile::exists(saved.toLocalFile()) && QFile::exists(small.toLocalFile()));
    aFiles.removeShare(row.value("id").toString());
    CHECK(aFiles.shares().isEmpty() && QFile::exists(small.toLocalFile()));
    CHECK(bFiles.download(alice, row.value("id").toString(), false));
    CHECK(until([&] { return bFiles.remoteShares().isEmpty()
        && bFiles.remoteMessage().contains("no longer listed"); }));
    CHECK(bFiles.downloads().isEmpty());

    {
        PeerHub settingHub(aOpts);
        LocalTransfers persisted(&settingHub, root.filePath("persist-base"), true);
        CHECK(persisted.setDownloadsFolder(QUrl::fromLocalFile(custom)));
    }
    {
        PeerHub settingHub(aOpts);
        LocalTransfers persisted(&settingHub, root.filePath("persist-base"), true);
        CHECK(persisted.customDownloadLocation());
        CHECK(persisted.downloadsFolder().toLocalFile() == QFileInfo(custom).canonicalFilePath());
        persisted.resetDownloadsFolder();
    }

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
    const auto idFor = [](const LocalTransfers &files, const QString &name) {
        for (const auto &entry : files.remoteShares()) {
            const auto row = entry.toMap();
            if (row.value("name").toString() == name) return row.value("id").toString();
        }
        return QString{};
    };
    const auto cachedSmall = idFor(bFiles, "small.txt");
    CHECK(!cachedSmall.isEmpty());
    {
        QFile f(small.toLocalFile());
        CHECK(f.open(QIODevice::Append) && f.write(" changed") == 8);
    }
    CHECK(bFiles.download(alice, cachedSmall, false));
    CHECK(until([&] { return bFiles.remoteMessage().contains("file changed"); }));
    CHECK(aFiles.shares().size() == 2 && bFiles.remoteShares().size() == 2);
    CHECK(bFiles.browse(alice));
    CHECK(until([&] { return bFiles.remoteShares().size() == 2; }));
    CHECK(QFile::rename(small.toLocalFile(), root.filePath("moved.txt")));
    CHECK(bFiles.download(alice, cachedSmall, false));
    CHECK(until([&] { return aFiles.shares().size() == 1 && bFiles.remoteShares().size() == 1
        && bFiles.remoteMessage().contains("removed or moved"); }));
    CHECK(!bFiles.remoteMessage().contains(root.path()) && bFiles.downloads().isEmpty());
    CHECK(QFile::exists(root.filePath("moved.txt")));
    CHECK(bFiles.browse(alice));
    CHECK(until([&] { return bFiles.remoteShares().size() == 1; }));
    CHECK(idFor(bFiles, "small.txt").isEmpty());
    CHECK(QDir(root.path()).mkdir("mounted"));
    const auto temporary = QUrl::fromLocalFile(root.filePath("mounted/temporary.txt"));
    {
        QFile f(temporary.toLocalFile());
        CHECK(f.open(QIODevice::WriteOnly) && f.write("temporary") == 9);
    }
    CHECK(aFiles.addShare(temporary) && bFiles.browse(alice));
    CHECK(until([&] { return bFiles.remoteShares().size() == 2; }));
    const auto cachedTemporary = idFor(bFiles, "temporary.txt");
    CHECK(!cachedTemporary.isEmpty());
    // Simulate an inaccessible directory/volume, as distinct from a missing
    // file in a readable folder. It must remain shared when it comes back.
    CHECK(QDir(root.path()).rename("mounted", "unmounted"));
    CHECK(bFiles.download(alice, cachedTemporary, false));
    CHECK(until([&] { return bFiles.remoteMessage().contains("cannot open"); }));
    CHECK(aFiles.shares().size() == 2 && bFiles.remoteShares().size() == 2);
    CHECK(QDir(root.path()).rename("unmounted", "mounted"));
    aFiles.removeShare(cachedTemporary);
    CHECK(QFile::exists(temporary.toLocalFile()));
    CHECK(bFiles.browse(alice));
    CHECK(until([&] { return bFiles.remoteShares().size() == 1; }));
    const auto cachedBig = idFor(bFiles, "big.bin");
    CHECK(!cachedBig.isEmpty());
    // Pause on the upload side of a Shared Files request after actual bytes
    // leave the socket, then resume and verify the complete original bytes.
    QString uploadId;
    const auto pauseUpload = QObject::connect(&aFiles, &LocalTransfers::changed, &app, [&] {
        const auto row = activeTransfer(aFiles);
        const auto moved = row.value("moved").toLongLong();
        if (!uploadId.isEmpty() || !row.value("canPause").toBool()
            || moved <= 0 || moved >= row.value("size").toLongLong()) return;
        uploadId = row.value("id").toString();
        aFiles.setPaused(uploadId, true);
    });
    CHECK(bFiles.download(alice, cachedBig, true));
    CHECK(until([&] { return !uploadId.isEmpty() && activeTransfer(aFiles).value("canPause").toBool()
        && activeTransfer(bFiles).value("paused").toBool(); }));
    QObject::disconnect(pauseUpload);
    CHECK(bFiles.downloads().isEmpty());
    CHECK(transferRow(a, uploadId).value("sharedFile").toBool() && transferRow(b, uploadId).value("sharedFile").toBool());
    CHECK(transferRow(a, uploadId).value("delivery") == "sending" && transferRow(b, uploadId).value("delivery") == "sending");
    aFiles.setPaused(uploadId, false);
    CHECK(until([&] { return !newest(bFiles).isEmpty() && transferRow(a, uploadId).value("delivery") == "sent"; }, 20000));
    CHECK(transferRow(b, uploadId).value("delivery") == "received");
    CHECK(hash == digest(bFiles.copyUrl(newest(bFiles).value("id").toString())));
    // A real failed incoming download can be retried from its original
    // conversation after the destination is available again. Identity stays
    // the same, unrelated chats cannot retry it, and two taps make one copy.
    const auto unavailable = root.filePath("temporarily-unavailable");
    CHECK(QDir().mkpath(unavailable));
    CHECK(bFiles.setDownloadsFolder(QUrl::fromLocalFile(unavailable)));
    CHECK(QDir(root.path()).rmdir("temporarily-unavailable"));
    const auto downloadsBeforeRetry = bFiles.downloads().size();
    CHECK(until([&] { return a.localTransferAvailable(bob) && b.localTransferAvailable(alice); }));
    CHECK(aFiles.offer(bob, temporary));
    QString recoverableId;
    CHECK(until([&] {
        for (const auto &item : b.messages()) {
            const auto row = item.toMap();
            if (row.value("name") == "temporary.txt" && row.value("delivery") == "failed"
                && !row.value("sharedFile").toBool()) {
                recoverableId = row.value("messageId").toString();
                return transferRow(a, recoverableId).value("delivery") == "failed";
            }
        }
        return false;
    }));
    CHECK(!recoverableId.isEmpty() && bFiles.downloads().size() == downloadsBeforeRetry);
    CHECK(!bFiles.retryIncoming(bob, recoverableId));
    CHECK(QDir().mkpath(unavailable));
    CHECK(until([&] { return b.localTransferAvailable(alice); }));
    CHECK(bFiles.retryIncoming(alice, recoverableId));
    CHECK(!bFiles.retryIncoming(alice, recoverableId));
    CHECK(until([&] {
        return transferRow(b, recoverableId).value("delivery") == "received"
            && transferRow(a, recoverableId).value("delivery") == "sent";
    }));
    CHECK(bFiles.downloads().size() == downloadsBeforeRetry + 1);
    CHECK(newest(bFiles).value("transfer") == recoverableId);
    CHECK(digest(temporary) == digest(bFiles.copyUrl(newest(bFiles).value("id").toString())));
    CHECK(!bFiles.retryIncoming(alice, recoverableId));

    const auto unavailableAgain = root.filePath("temporarily-unavailable-again");
    CHECK(QDir().mkpath(unavailableAgain));
    CHECK(bFiles.setDownloadsFolder(QUrl::fromLocalFile(unavailableAgain)));
    CHECK(QDir(root.path()).rmdir("temporarily-unavailable-again"));
    const auto changes = QUrl::fromLocalFile(root.filePath("changes-after-offer.txt"));
    {
        QFile f(changes.toLocalFile());
        CHECK(f.open(QIODevice::WriteOnly) && f.write("original") == 8);
    }
    CHECK(aFiles.offer(bob, changes));
    QString rejectedRetryId;
    CHECK(until([&] {
        for (const auto &item : b.messages()) {
            const auto row = item.toMap();
            if (row.value("name") != "changes-after-offer.txt" || row.value("delivery") != "failed") continue;
            rejectedRetryId = row.value("messageId").toString();
            return transferRow(a, rejectedRetryId).value("delivery") == "failed";
        }
        return false;
    }));
    {
        QFile f(changes.toLocalFile());
        CHECK(f.open(QIODevice::Append) && f.write(" replaced") == 9);
    }
    CHECK(QDir().mkpath(unavailableAgain));
    CHECK(bFiles.retryIncoming(alice, rejectedRetryId));
    CHECK(until([&] {
        const auto row = transferRow(b, rejectedRetryId);
        return row.value("delivery") == "failed"
            && row.value("transferResult").toString().contains("Ask them to send the file again.");
    }));
    CHECK(bFiles.downloads().size() == downloadsBeforeRetry + 1);
    CHECK(transferRow(a, rejectedRetryId).value("delivery") == "failed");

    a.setActive(false);
    CHECK(until([&] { return !b.localTransferAvailable(alice); }));
    CHECK(!bFiles.download(alice, cachedBig, true));
    CHECK(bFiles.remoteShares().size() == 1 && aFiles.shares().size() == 1);
    aFilesOwner.reset();
    // Simulate process termination after the durable start marker but before a
    // finish/ACK. The reopened UI must not claim delivery or resume blindly.
    const auto interruptedId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        QSettings cfg;
        auto rows = cfg.value("localFiles/transferHistory").toList();
        rows.prepend(QVariantMap{{"id", interruptedId}, {"peer", bob}, {"name", "interrupted.bin"},
            {"size", 101}, {"status", "Previous session"}, {"active", false}, {"outcome", "interrupted"}});
        cfg.setValue("localFiles/transferHistory", rows);
        cfg.sync();
    }
    LocalTransfers reopened(&a, root.filePath("alice"), true);
    CHECK(reopened.shares().size() == 1 && reopened.shares().first().toMap().value("name").toString() == "big.bin");
    bool completed = false, incomplete = false, interrupted = false;
    for (const auto &entry : reopened.tasks()) {
        const auto row = entry.toMap();
        CHECK(!row.value("active").toBool() && !row.contains("path") && !row.contains("localCopy"));
        if (row.value("id").toString() == uploadId) completed = row.value("outcome") == "completed";
        if (row.value("id").toString() == canceledId) incomplete = row.value("outcome") == "incomplete";
        if (row.value("id").toString() == interruptedId)
            interrupted = row.value("outcome") == "interrupted" && !row.value("retryable").toBool();
    }
    CHECK(completed && incomplete && interrupted);
    return 0;
}
