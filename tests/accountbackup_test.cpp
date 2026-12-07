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
int fail(int step, const char *phase, const QString &status = {}) {
    qCritical().noquote() << "Account backup phase" << step << phase << ":" << status;
    return step;
}
QByteArray read(const QString &name) {
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return fail(1, "fixture temp directory");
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
        return fail(2, "fixture chat journal");
    }
    (void)history.memberIdentity();
    const auto profilePath = QDir(originalLocal).filePath("profile-photo.png");
    QImage icon(64, 64, QImage::Format_ARGB32);
    icon.fill(Qt::darkBlue);
    if (!QDir().mkpath(originalLocal) || !icon.save(profilePath, "PNG")) return fail(3, "fixture avatar");
    const auto linked = QDir(original).filePath("linked-account");
    const auto linkedKey = QString::fromLatin1(QCryptographicHash::hash(
        "https://accounts.example|fixture-account|source-device", QCryptographicHash::Sha256).toHex());
    if (!write(QDir(linked).filePath("install.json"),
            R"({"service":"https://accounts.example","account_id":"fixture-account","device_id":"source-device","token":"linked-device-secret"})")
        || !write(QDir(linked).filePath("inbox/" + linkedKey + "/messages.json"),
            R"({"contacts":[],"messages":[{"id":"deleted-message","direction":"incoming","kind":"file","text":"old removed text","filename":"old.pdf","deleted_remote":true,"mutation_revision":2},{"id":"kept-message","direction":"outgoing","kind":"text","text":"kept","reply_to":"original-message","hidden_local":true,"pinned_local":true,"mutation_revision":1}]})"))
        return fail(4, "fixture linked archive");

    AccountBackup backup;
    backup.exportBackup(url, password);
    if (!await(backup) || !backup.status().startsWith("Encrypted backup saved")) return fail(5, "export encrypted file", backup.status());
    const auto originalCiphertext = read(url.toLocalFile());
    if (!originalCiphertext.startsWith(QByteArray("NLBK\x01", 5))
        || originalCiphertext.contains("Fixture profile") || originalCiphertext.contains(body)) return fail(6, "validate encrypted artifact");
    backup.exportBackup(url, password);
    if (!await(backup) || read(url.toLocalFile()) != originalCiphertext || !backup.status().contains("already exists")) return fail(7, "reject overwrite", backup.status());
    backup.previewBackup(url, password);
    if (!await(backup) || !backup.previewReady() || !backup.summary().contains(name)
        || backup.confirmRestore() || !backup.status().contains("already has Nearline data") || backup.pending()) return fail(8, "preview and reject replacing a live profile", backup.status());
    backup.cancelPreview();

    app.setApplicationName(QStringLiteral("Destination-") + suffix);
    const auto restored = root(), restoredLocal = localRoot();
    backup.previewBackup(url, "Wrong fixture passphrase 999");
    if (!await(backup) || backup.previewReady()) return fail(9, "reject wrong password", backup.status());
    auto damaged = originalCiphertext;
    damaged[damaged.size() - 3] ^= char(0x20);
    const auto badPath = temp.filePath("tampered.nearlinebackup");
    if (!write(badPath, damaged)) return fail(10, "write deliberately damaged fixture");
    backup.previewBackup(QUrl::fromLocalFile(badPath), password);
    if (!await(backup) || backup.previewReady()) return fail(11, "reject tampered archive", backup.status());
    backup.previewBackup(url, password);
    if (!await(backup) || !backup.previewReady() || !backup.confirmRestore() || !backup.pending()
        || !QSettings().value("discovery/displayName").toString().isEmpty()) return fail(12, "preview a fresh profile and queue restart restore", backup.status());
    const auto restoration = AccountBackup::restoreOnStartup();
    if (!restoration.startsWith("Nearline backup restored") || backup.pending())
        return fail(13, "apply pending restore on startup", restoration);
    QSettings output;
    if (output.value("discovery/displayName").toString() != name || output.value("appearance/language").toString() != "fa"
        || output.contains("localFiles/shares") || output.contains("rooms/v1/joined")
        || QFile::exists(QDir(restored).filePath("linked-account/install.json"))) return fail(14, "restore profile and omit secrets");
    const auto room = output.value("backup/roomDirectory").toList().value(0).toMap();
    if (room.value("room") != QVariant("test-room") || room.contains("key") || backup.roomsToRejoin().size() != 1) return fail(15, "restore Room directory without keys");
    auto rows = ChatHistory(scope).load(peer);
    if (rows.size() != 1 || rows.first().toMap().value("name").toString() != QStringLiteral("گزارش.pdf")
        || read(rows.first().toMap().value("archivePath").toString()) != body) return fail(16, "restore chat metadata and attachment bytes");
    if (QImage(QDir(restoredLocal).filePath("profile-photo.png")).pixelColor(0, 0) != icon.pixelColor(0, 0)) return fail(17, "restore avatar");

    const auto state = output.value("chat/conversationState").toMap().value("nearby:fixture").toMap();
    if (state.value("draft").toString() != "Unsent fixture text" || !state.value("unread").toBool()
        || !state.value("muted").toBool() || state.contains("secret")) return fail(18, "restore allowed flags and draft");
    const auto linkedOut = QDir(restored).filePath("linked-account");
    const auto target = QDir(linkedOut).filePath("inbox/rebound-fixture");
    AccountBackup::adoptAccountJournal(linkedOut, "https://other.example", "fixture-account", target);
    if (QFileInfo::exists(target)) return fail(19, "reject adoption by the wrong service");
    AccountBackup::adoptAccountJournal(linkedOut, "https://accounts.example", "fixture-account", target);
    const auto journal = QJsonDocument::fromJson(read(QDir(target).filePath("messages.json"))).object();
    const auto messages = journal.value("messages").toArray();
    const auto deleted = messages.at(0).toObject(), kept = messages.at(1).toObject();
    if (messages.size() != 2 || !deleted.value("deleted_remote").toBool()
        || deleted.contains("text") || deleted.contains("filename") || !deleted.value("attachment_removed").toBool()
        || deleted.value("mutation_revision").toInt() != 2 || !kept.value("hidden_local").toBool()
        || !kept.value("pinned_local").toBool() || kept.value("mutation_revision").toInt() != 1
        || kept.value("reply_to").toString() != QStringLiteral("original-message")) return fail(20, "adopt journal flags and tombstones");

    // Delete only the unique fixture paths generated from this test's app names.
    const QSet<QString> fixtureRoots{original, originalLocal, restored, restoredLocal};
    for (const auto &path : fixtureRoots)
        if (!path.isEmpty() && QFileInfo(path).fileName().endsWith(suffix)) QDir(path).removeRecursively();
    return 0;
}
