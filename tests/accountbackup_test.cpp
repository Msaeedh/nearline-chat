#include "accountbackup.h"
#include "chathistory.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>

namespace {
bool await(AccountBackup &b) {
    QElapsedTimer timer;
    timer.start();
    while (b.busy() && timer.elapsed() < 15000) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    return !b.busy();
}
bool write(const QString &name, const QByteArray &data) {
    if (!QDir().mkpath(QFileInfo(name).absolutePath())) return false;
    QFile file(name);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(data) == data.size();
}
QByteArray read(const QString &name) {
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
#ifdef Q_OS_WIN
    QStandardPaths::setTestModeEnabled(true);
#else
    qputenv("XDG_DATA_HOME", temp.filePath("data").toUtf8());
    qputenv("XDG_CONFIG_HOME", temp.filePath("config").toUtf8());
#endif
    const auto suffix = QUuid::createUuid().toString(QUuid::WithoutBraces);
    app.setOrganizationName(QStringLiteral("NearlineBackupTests"));
    app.setApplicationName(QStringLiteral("Source-") + suffix);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, temp.path());
    const auto root = [] { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation); };
    const auto localRoot = [] { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation); };
    const auto original = root(), originalLocal = localRoot();
    const QString name = QStringLiteral("Fixture profile");
    const auto url = QUrl::fromLocalFile(temp.filePath(QStringLiteral("account.nearlinebackup")));
    const QString password = QStringLiteral("Archive fixture passphrase 728");
    constexpr auto scope = "nearby-v1";
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto peer = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QByteArray body = "Fixture attachment bytes.";

    QSettings settings;
    settings.setValue("discovery/displayName", name);
    settings.setValue("appearance/language", "fa");
    settings.setValue("chat/conversationState", QVariantMap{{"nearby:fixture", QVariantMap{
        {"draft", "Unsent fixture text"}, {"unread", true}, {"muted", true}, {"secret", "do not copy"}}}});
    settings.setValue("localFiles/shares", QVariantList{QVariantMap{{"path", "shared-fixture-file.pdf"}}});
    settings.setValue("rooms/v1/joined", QVariantList{QVariantMap{{"room", "test-room"},
        {"address", "https://relay.example"}, {"title", "Test Room"}, {"key", "secret-room-key"}}});
    settings.sync();
    ChatHistory history(scope);
    QVariantMap file{{"kind", "file"}, {"name", QStringLiteral("گزارش.pdf")}, {"outgoing", false},
                     {"messageId", id}, {"delivery", "received"}, {"data", QString::fromLatin1(body.toBase64())}};
    history.archive(peer, file);
    if (file.value("archivePath").toString().isEmpty() || !history.save(peer, "Fixture peer", {file})) {
        qWarning() << "Cannot prepare test chat." << original;
        return 2;
    }
    (void)history.memberIdentity();
    const auto profilePath = QDir(originalLocal).filePath("profile-photo.png");
    QImage icon(64, 64, QImage::Format_ARGB32);
    icon.fill(Qt::darkBlue);
    if (!QDir().mkpath(originalLocal) || !icon.save(profilePath, "PNG")) return 3;
    const auto linked = QDir(original).filePath("linked-account");
    const auto linkedKey = QString::fromLatin1(QCryptographicHash::hash(
        "https://accounts.example|fixture-account|source-device", QCryptographicHash::Sha256).toHex());
    if (!write(QDir(linked).filePath("install.json"),
            R"({"service":"https://accounts.example","account_id":"fixture-account","device_id":"source-device","token":"linked-device-secret"})")
        || !write(QDir(linked).filePath("inbox/" + linkedKey + "/messages.json"),
            R"({"contacts":[],"messages":[{"id":"deleted-message","direction":"incoming","kind":"file","text":"old removed text","filename":"old.pdf","deleted_remote":true,"mutation_revision":2},{"id":"kept-message","direction":"outgoing","kind":"text","text":"kept","reply_to":"original-message","hidden_local":true,"pinned_local":true,"mutation_revision":1}]})"))
        return 4;

    AccountBackup backup;
    backup.exportBackup(url, password);
    if (!await(backup) || !backup.status().startsWith("Encrypted backup saved")) return 5;
    const auto originalCiphertext = read(url.toLocalFile());
    if (!originalCiphertext.startsWith(QByteArray("NLBK\x01", 5))
        || originalCiphertext.contains("Fixture profile") || originalCiphertext.contains(body)) return 6;
    backup.exportBackup(url, password);
    if (!await(backup) || read(url.toLocalFile()) != originalCiphertext || !backup.status().contains("already exists")) return 7;
    backup.previewBackup(url, password);
    if (!await(backup) || !backup.previewReady() || !backup.summary().contains(name)
        || backup.confirmRestore() || !backup.status().contains("already has Nearline data") || backup.pending()) return 8;
    backup.cancelPreview();

    app.setApplicationName(QStringLiteral("Destination-") + suffix);
    const auto restored = root(), restoredLocal = localRoot();
    backup.previewBackup(url, "Wrong fixture passphrase 999");
    if (!await(backup) || backup.previewReady()) return 9;
    auto damaged = originalCiphertext;
    damaged[damaged.size() - 3] ^= char(0x20);
    const auto badPath = temp.filePath("tampered.nearlinebackup");
    if (!write(badPath, damaged)) return 10;
    backup.previewBackup(QUrl::fromLocalFile(badPath), password);
    if (!await(backup) || backup.previewReady()) return 11;
    backup.previewBackup(url, password);
    if (!await(backup) || !backup.previewReady() || !backup.confirmRestore() || !backup.pending()
        || !QSettings().value("discovery/displayName").toString().isEmpty()) return 12;
    if (!AccountBackup::restoreOnStartup().startsWith("Nearline backup restored") || backup.pending()) return 13;
    QSettings output;
    if (output.value("discovery/displayName").toString() != name || output.value("appearance/language").toString() != "fa"
        || output.contains("localFiles/shares") || output.contains("rooms/v1/joined")
        || QFile::exists(QDir(restored).filePath("linked-account/install.json"))) return 14;
    const auto room = output.value("backup/roomDirectory").toList().value(0).toMap();
    if (room.value("room") != QVariant("test-room") || room.contains("key") || backup.roomsToRejoin().size() != 1) return 15;
    auto rows = ChatHistory(scope).load(peer);
    if (rows.size() != 1 || rows.first().toMap().value("name").toString() != QStringLiteral("گزارش.pdf")
        || read(rows.first().toMap().value("archivePath").toString()) != body) return 16;
    if (QImage(QDir(restoredLocal).filePath("profile-photo.png")).pixelColor(0, 0) != icon.pixelColor(0, 0)) return 17;

    const auto state = output.value("chat/conversationState").toMap().value("nearby:fixture").toMap();
    if (state.value("draft").toString() != "Unsent fixture text" || !state.value("unread").toBool()
        || !state.value("muted").toBool() || state.contains("secret")) return 18;
    const auto linkedOut = QDir(restored).filePath("linked-account");
    const auto target = QDir(linkedOut).filePath("inbox/rebound-fixture");
    AccountBackup::adoptAccountJournal(linkedOut, "https://other.example", "fixture-account", target);
    if (QFileInfo::exists(target)) return 19;
    AccountBackup::adoptAccountJournal(linkedOut, "https://accounts.example", "fixture-account", target);
    const auto journal = QJsonDocument::fromJson(read(QDir(target).filePath("messages.json"))).object();
    const auto messages = journal.value("messages").toArray();
    const auto deleted = messages.at(0).toObject(), kept = messages.at(1).toObject();
    if (messages.size() != 2 || !deleted.value("deleted_remote").toBool()
        || deleted.contains("text") || deleted.contains("filename") || !deleted.value("attachment_removed").toBool()
        || deleted.value("mutation_revision").toInt() != 2 || !kept.value("hidden_local").toBool()
        || !kept.value("pinned_local").toBool() || kept.value("mutation_revision").toInt() != 1
        || kept.value("reply_to").toString() != QStringLiteral("original-message")) return 20;

    // Delete only the unique fixture paths generated from this test's app names.
    const QSet<QString> fixtureRoots{original, originalLocal, restored, restoredLocal};
    for (const auto &path : fixtureRoots)
        if (!path.isEmpty() && QFileInfo(path).fileName().endsWith(suffix)) QDir(path).removeRecursively();
    return 0;
}
