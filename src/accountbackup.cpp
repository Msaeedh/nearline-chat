#include "accountbackup.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <QUuid>
#include <QtEndian>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <memory>

namespace {
constexpr int kSalt = 16, kNonce = 12, kTag = 16;
constexpr int kPbkdfRounds = 600000;
constexpr int kChunk = 256 * 1024;
constexpr int kMaxRecords = 24000;
constexpr qint64 kMaxBytes = 1536LL * 1024 * 1024;
constexpr int kMaxDirectoryScan = 50000;
constexpr int kMaxSettingBytes = 4 * 1024 * 1024;
const QByteArray kMagic("NLBK\x01", 5);
const QString kPending = QStringLiteral("backup-restore-v1");
const QString kSettings = QStringLiteral("settings.json");
const auto kPrivateFile = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

QString dataRoot() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation); }
QString localRoot() { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation); }
QString at(const QString &directory, const QString &relative) { return QDir(directory).filePath(relative); }
QString normalPath(const QString &path) {
    return path.isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(path));
}
constexpr auto pathCase =
#ifdef Q_OS_WIN
    Qt::CaseInsensitive;
#else
    Qt::CaseSensitive;
#endif
bool samePath(const QString &left, const QString &right) {
    return normalPath(left).compare(normalPath(right), pathCase) == 0;
}
bool underPath(const QString &path, const QString &root) {
    const auto directory = normalPath(root);
    return !directory.isEmpty() && normalPath(path).startsWith(
        directory.endsWith(u'/') ? directory : directory + u'/', pathCase);
}
bool indirection(const QFileInfo &info) {
    return info.isSymLink() || info.isJunction();
}
QString t(const char *msg) { return QCoreApplication::translate("AccountBackup", msg); }
bool regex(const QString &s, const char *pattern) {
    return QRegularExpression(QRegularExpression::anchoredPattern(QString::fromLatin1(pattern))).match(s).hasMatch();
}
bool hashId(const QString &s) { return s.size() == 64 && regex(s, "[a-f0-9]{64}"); }
bool uuid(const QString &s) { return s.size() == 36 && !QUuid(s).isNull()
    && QUuid(s).toString(QUuid::WithoutBraces) == s; }
QString digest(const QString &s) {
    return QString::fromLatin1(QCryptographicHash::hash(s.toUtf8(), QCryptographicHash::Sha256).toHex());
}
QString legacyAccountPath(const QString &service, const QString &id, const QString &device) {
    return QStringLiteral("linked-account/inbox/") + digest(service + u'|' + id + u'|' + device);
}
QString portableAccountPath(const QString &service, const QString &id) {
    return QStringLiteral("linked-account/recovered/") + digest(service + u'|' + id);
}
bool validService(const QString &source) {
    const QUrl url(source, QUrl::StrictMode);
    return url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty()
        && url.userInfo().isEmpty() && !url.hasFragment() && !url.hasQuery()
        && (url.path().isEmpty() || url.path() == QStringLiteral("/")) && source.size() <= 512;
}
QString cleanString(const QJsonValue &v, qsizetype max) { return v.toString().left(max); }
QJsonObject selectFields(const QJsonObject &o, std::initializer_list<const char *> keys) {
    QJsonObject result;
    for (const auto key : keys) {
        const auto v = o.value(QLatin1String(key));
        if (!v.isUndefined()) result.insert(QLatin1String(key), v);
    }
    return result;
}
bool writablePrivateDir(const QString &path) {
    if (!QDir().mkpath(path) || indirection(QFileInfo(path))) return false;
#ifndef Q_OS_WIN
    if (!QFile::setPermissions(path, kPrivateFile | QFileDevice::ExeOwner)) return false;
#endif
    return true;
}
bool safeFile(const QString &root, const QString &path) {
    if (root.isEmpty() || path.isEmpty()) return false;
    const auto canonicalRoot = QFileInfo(root).canonicalFilePath();
    if (canonicalRoot.isEmpty()) return false;
    const auto cleanPath = normalPath(path);
    const auto f = QFileInfo(cleanPath);
    return f.isFile() && !indirection(f) && samePath(f.canonicalFilePath(), cleanPath)
        && underPath(f.canonicalFilePath(), canonicalRoot);
}
QByteArray readBounded(const QString &file, qint64 max) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() <= 0 || f.size() > max) return {};
    return f.read(max + 1);
}
QJsonObject readJson(const QString &file, qint64 max) {
    const auto bytes = readBounded(file, max);
    return bytes.size() <= max ? QJsonDocument::fromJson(bytes).object() : QJsonObject{};
}
bool toFile(const QString &path, const QByteArray &bytes) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QSaveFile target(path);
    target.setDirectWriteFallback(false);
    if (!target.open(QIODevice::WriteOnly)) return false;
#ifndef Q_OS_WIN
    if (!target.setPermissions(kPrivateFile)) return false;
#endif
    return target.write(bytes) == bytes.size() && target.commit();
}
QByteArray jsonBytes(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

struct Entry {
    QString file;
    QByteArray bytes;
    qint64 size() const { return file.isEmpty() ? bytes.size() : QFileInfo(file).size(); }
};
using Entries = QMap<QString, Entry>;

QString filePath(const QUrl &url) {
    if (url.isLocalFile() && QDir::isAbsolutePath(url.toLocalFile())) return url.toLocalFile();
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content") && !url.host().isEmpty())
        return url.toString(QUrl::FullyEncoded);
#endif
    return {};
}

qint64 allowedSize(const QString &name) {
    if (name == kSettings) return kMaxSettingBytes;
    const auto parts = name.split(u'/');
    if (parts.size() == 2 && parts[0] == QStringLiteral("local")) {
        if (parts[1] == QStringLiteral("profile-photo.png")) return 512 * 1024;
        if (regex(parts[1], "chat-wallpaper-[a-z][a-z0-9-]{0,30}[.]jpg")) return 15 * 1024 * 1024;
    }
    if (parts.size() == 4 && parts[0] == QStringLiteral("history-v1") && hashId(parts[1])
        && (uuid(parts[2]) || parts[2] == QStringLiteral("@room"))) {
        if (parts[3] == QStringLiteral("chat.json") || parts[3] == QStringLiteral("contact.json"))
            return 1024 * 1024;
        if (regex(parts[3], "(in|out)-[a-f0-9-]{36}[.]bin") && uuid(parts[3].mid(parts[3][0] == u'i' ? 3 : 4, 36)))
            return 1024LL * 1024 * 1024;
    }
    if (parts.size() >= 4 && parts[0] == QStringLiteral("linked-account")
        && parts[1] == QStringLiteral("recovered") && hashId(parts[2])) {
        if (parts.size() == 4 && parts[3] == QStringLiteral("messages.json")) return 64 * 1024 * 1024;
        if (parts.size() == 5 && parts[3] == QStringLiteral("bodies") && hashId(parts[4])) return 6 * 1024 * 1024;
    }
    return -1;
}

QJsonObject cleanContact(const QJsonObject &source) {
    return selectFields(source, {"lastSeen", "version", "photo"});
}

QJsonObject cleanChat(const QJsonObject &source, const QString &directory,
                      Entries *exportEntries = nullptr, const QString &absolute = {},
                      int *missing = nullptr) {
    QJsonObject clean = selectFields(source, {"name", "retained", "discarded", "through"});
    QJsonArray rows;
    QSet<QString> seen;
    const auto all = source.value(QStringLiteral("rows")).toArray();
    for (const auto &item : all) {
        if (rows.size() >= 256) break;
        const auto o = item.toObject();
        const auto id = o.value("messageId").toString();
        const auto kind = o.value("kind").toString();
        if (!uuid(id) || !(kind.isEmpty() || kind == QStringLiteral("text") || kind == QStringLiteral("room-text")
            || kind == QStringLiteral("file") || kind == QStringLiteral("voice"))) continue;
        // Never archive Shared Area transactions or file listings.
        if (o.value("sharedFile").toBool()) continue;
        const bool outgoing = o.value("outgoing").toBool();
        const auto basename = (outgoing ? QStringLiteral("out-") : QStringLiteral("in-")) + id + QStringLiteral(".bin");
        if (seen.contains(basename)) continue;
        seen.insert(basename);
        auto row = selectFields(o, {"messageId", "text", "outgoing", "kind", "name", "delivery", "senderName",
            "activityAuthor", "time", "receivedAt", "homeUnread", "_sequence", "_fileSize", "fileRemoved",
            "seenBy", "myReaction", "peerReaction", "reactions", "edited", "editedAt", "replyTo"});
        const auto state = row.value("delivery").toString();
        if (state == QStringLiteral("preparing") || state == QStringLiteral("queued")
            || state == QStringLiteral("sending") || state == QStringLiteral("pending"))
            row.insert("delivery", QStringLiteral("failed")); // snapshots never replay sends
        if ((kind == QStringLiteral("file") || kind == QStringLiteral("voice")) && !row.value("fileRemoved").toBool()) {
            if (exportEntries) {
                auto sourcePath = at(absolute, basename);
                bool present = safeFile(dataRoot(), sourcePath);
                if (!present) {
                    const auto copy = o.value("localCopy").toString();
                    const auto root = at(dataRoot(), QStringLiteral("local-downloads"));
                    // Only managed app-private chat copies; not another folder or a user export.
                    const auto relative = QDir(root).relativeFilePath(copy).split(u'/');
                    present = relative.size() == 2 && uuid(relative[0])
                        && relative[1].startsWith(QStringLiteral("Nearline-")) && safeFile(root, copy)
                        && (!o.contains("localSourceLength") ||
                            (QFileInfo(copy).size() == o.value("localSourceLength").toInteger()
                             && QFileInfo(copy).lastModified().toMSecsSinceEpoch() == o.value("localSourceModified").toInteger()));
                    if (present) sourcePath = copy;
                }
                if (present && QFileInfo(sourcePath).size() <= allowedSize(at(directory, basename))) {
                    exportEntries->insert(at(directory, basename), {sourcePath, {}});
                    row.insert("archived", true);
                } else if (missing) ++*missing;
            } else if (o.value("archived").toBool()) row.insert("archived", true);
        }
        rows.append(row);
    }
    clean.insert(QStringLiteral("rows"), rows);
    return clean;
}

QJsonObject cleanAccount(const QJsonObject &source, QSet<QString> *validBodies = nullptr) {
    QJsonArray messages, contacts;
    for (const auto &i : source.value("contacts").toArray()) {
        if (contacts.size() >= 250) break;
        const auto o = i.toObject();
        contacts.append(selectFields(o, {"account_id", "name", "avatar"}));
    }
    for (const auto &i : source.value("messages").toArray()) {
        if (messages.size() >= 4000) break;
        const auto o = i.toObject();
        const auto direction = o.value("direction").toString();
        const auto kind = o.value("kind").toString();
        if ((direction != QStringLiteral("outgoing") && direction != QStringLiteral("incoming"))
            || (kind != QStringLiteral("text") && kind != QStringLiteral("voice") && kind != QStringLiteral("file"))) continue;
        auto row = selectFields(o, {"id", "from_account", "from_name", "to_account", "to_name", "kind", "filename",
            "text", "size", "created_at", "direction", "status", "read", "attachment_removed",
            "edited", "edited_at", "reply_to", "hidden_local", "pinned_local", "deleted_remote", "mutation_revision"});
        if (o.value("local_pending").toBool() || row.value("status") == QJsonValue(QStringLiteral("sending")))
            row.insert("status", QStringLiteral("failed"));
        row.insert("remote_accepted", true);
        if (row.value("deleted_remote").toBool()) {
            // Keep the tombstone and revision but never copy content it removed.
            row.remove(QStringLiteral("text"));
            row.remove(QStringLiteral("filename"));
            row.remove(QStringLiteral("reply_to"));
            row.insert(QStringLiteral("attachment_removed"), true);
        }
        if (validBodies && kind != QStringLiteral("text") && !row.value("attachment_removed").toBool())
            validBodies->insert(digest(o.value("id").toString() + u'|' + o.value("from_account").toString() + u'|' + direction));
        messages.append(row);
    }
    return {{"messages", messages}, {"contacts", contacts}};
}

const QSet<QString> boolSettings = {
    "input/showMessageTime", "input/compactMessages", "input/sendOnEnter", "appearance/reduceMotion",
    "profile/sharePhoto", "alerts/notifyHostOnline", "notices/enabled", "notices/androidSystem", "notices/backgroundDelivery"
};
QJsonObject cleanPrefs(const QJsonObject &o) {
    QJsonObject clean;
    for (const auto &key : boolSettings)
        if (o.value(key).isBool()) clean.insert(key, o.value(key).toBool());
    for (const auto key : {"appearance/theme", "appearance/palette", "appearance/language"}) {
        const auto v = o.value(QLatin1String(key)).toString();
        if (v.size() <= 32 && regex(v, "[a-z][a-z0-9-]*")) clean.insert(QLatin1String(key), v);
    }
    const auto name = o.value(QStringLiteral("discovery/displayName")).toString().trimmed();
    if (!name.isEmpty() && name.size() <= 40 && !regex(name, ".*[\\x00-\\x1f\\x7f].*"))
        clean.insert(QStringLiteral("discovery/displayName"), name);
    if (o.value("input/chatFontSize").isDouble())
        clean.insert("input/chatFontSize", qBound(12, o.value("input/chatFontSize").toInt(), 24));
    QJsonArray pins;
    for (const auto &item : o.value(QStringLiteral("chat/pins")).toArray()) {
        if (pins.size() >= 192) break;
        const auto id = item.toString();
        if (!id.isEmpty() && id.size() <= 160) pins.append(id);
    }
    if (!pins.isEmpty()) clean.insert(QStringLiteral("chat/pins"), pins);
    QJsonObject conversationState;
    const auto sourceState = o.value(QStringLiteral("chat/conversationState")).toObject();
    int draftBudget = 512 * 1024;
    for (auto i = sourceState.constBegin(); i != sourceState.constEnd(); ++i) {
        if (conversationState.size() >= 512) break;
        if (i.key().size() > 260 || !regex(i.key(), "[A-Za-z0-9_:@-]{3,260}")) continue;
        QJsonObject row;
        const auto candidate = i.value().toObject();
        for (const auto flag : {"unread", "muted"})
            if (candidate.value(QLatin1String(flag)).toBool()) row.insert(QLatin1String(flag), true);
        const auto draft = candidate.value(QStringLiteral("draft")).toString();
        if (!draft.isEmpty() && draft.size() <= 32768 && draft.size() <= draftBudget) {
            row.insert(QStringLiteral("draft"), draft);
            draftBudget -= int(draft.size());
        }
        if (!row.isEmpty()) conversationState.insert(i.key(), row);
    }
    if (!conversationState.isEmpty()) clean.insert(QStringLiteral("chat/conversationState"), conversationState);
    return clean;
}
QJsonArray cleanRooms(const QJsonArray &source) {
    QJsonArray rooms;
    for (const auto &i : source) {
        if (rooms.size() >= 64) break;
        const auto r = i.toObject();
        const auto name = cleanString(r.value("room"), 80);
        auto url = QUrl(r.value("address").toString(), QUrl::StrictMode);
        if (name.isEmpty() || !url.isValid() || url.host().isEmpty()
            || (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https"))) continue;
        url.setUserInfo({});
        url.setQuery({});
        url.setFragment({});
        rooms.append(QJsonObject{{"room", name}, {"title", cleanString(r.value("title"), 100)},
            {"address", url.toString(QUrl::FullyEncoded).left(512)}});
    }
    return rooms;
}
QJsonObject cleanManifest(const QJsonObject &source) {
    if (source.value("schema").toInt() != 1 || !source.value("preferences").isObject()
        || !source.value("rooms").isArray()) return {};
    return {{"schema", 1}, {"preferences", cleanPrefs(source.value("preferences").toObject())},
        {"rooms", cleanRooms(source.value("rooms").toArray())},
        {"missing", qBound(0, source.value("missing").toInt(), kMaxRecords)}};
}

QJsonObject manifest(int missing) {
    QSettings settings;
    settings.sync();
    QJsonObject prefs;
    for (const auto &key : boolSettings)
        if (settings.contains(key)) prefs.insert(key, settings.value(key).toBool());
    for (const auto key : {"discovery/displayName", "appearance/theme", "appearance/palette", "appearance/language"})
        if (settings.contains(QLatin1String(key))) prefs.insert(QLatin1String(key), settings.value(QLatin1String(key)).toString());
    if (settings.contains(QStringLiteral("input/chatFontSize")))
        prefs.insert(QStringLiteral("input/chatFontSize"), settings.value(QStringLiteral("input/chatFontSize")).toInt());
    const auto pins = settings.value(QStringLiteral("chat/pins")).toStringList();
    prefs.insert(QStringLiteral("chat/pins"), QJsonArray::fromStringList(pins));
    prefs.insert(QStringLiteral("chat/conversationState"),
        QJsonObject::fromVariantMap(settings.value(QStringLiteral("chat/conversationState")).toMap()));
    QJsonArray roomList = QJsonArray::fromVariantList(settings.value(QStringLiteral("rooms/v1/joined")).toList());
    for (const auto &room : QJsonArray::fromVariantList(settings.value(QStringLiteral("backup/roomDirectory")).toList()))
        roomList.append(room);
    return cleanManifest({{"schema", 1}, {"preferences", prefs}, {"rooms", roomList}, {"missing", missing}});
}

bool addAccount(Entries &entries, const QString &source, const QString &output, int &missing) {
    const auto journal = at(source, QStringLiteral("messages.json"));
    if (!safeFile(dataRoot(), journal)) return true;
    const auto contents = readJson(journal, allowedSize(at(output, QStringLiteral("messages.json"))));
    if (!contents.value("messages").isArray() || !contents.value("contacts").isArray()) return false;
    QSet<QString> bodyIds;
    const auto cleaned = cleanAccount(contents, &bodyIds);
    entries.insert(at(output, QStringLiteral("messages.json")), {{}, jsonBytes(cleaned)});
    for (const auto &key : std::as_const(bodyIds)) {
        const auto tail = QStringLiteral("bodies/") + key;
        const auto body = at(source, tail);
        if (safeFile(dataRoot(), body) && QFileInfo(body).size() <= allowedSize(at(output, tail)))
            entries.insert(at(output, tail), {body, {}});
        else ++missing;
    }
    return true;
}

bool gather(Entries &entries) {
    int missing = 0, scanned = 0;
    const auto base = dataRoot(), local = localRoot();
    const auto history = at(base, QStringLiteral("history-v1"));
    if (base.isEmpty() || local.isEmpty()) return false;
    if (indirection(QFileInfo(history))) return false;
    for (const auto &scope : QDir(history).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (++scanned > kMaxDirectoryScan) return false;
        if (indirection(scope) || !hashId(scope.fileName())) continue;
        for (const auto &chat : QDir(scope.absoluteFilePath()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
            if (++scanned > kMaxDirectoryScan) return false;
            if (indirection(chat) || (!uuid(chat.fileName()) && chat.fileName() != QStringLiteral("@room"))) continue;
            const auto directory = QStringLiteral("history-v1/") + scope.fileName() + u'/' + chat.fileName();
            const auto index = at(chat.absoluteFilePath(), QStringLiteral("chat.json"));
            if (safeFile(base, index)) {
                const auto object = readJson(index, 1024 * 1024);
                if (object.isEmpty()) return false;
                const auto cleaned = cleanChat(object, directory, &entries, chat.absoluteFilePath(), &missing);
                entries.insert(at(directory, QStringLiteral("chat.json")), {{}, jsonBytes(cleaned)});
            }
            const auto contact = at(chat.absoluteFilePath(), QStringLiteral("contact.json"));
            if (safeFile(base, contact)) {
                const auto o = cleanContact(readJson(contact, 1024 * 1024));
                if (!o.isEmpty()) entries.insert(at(directory, QStringLiteral("contact.json")), {{}, jsonBytes(o)});
            }
        }
    }

    for (const auto &entry : QDir(local).entryInfoList({"profile-photo.png", "chat-wallpaper-*.jpg"},
                                                  QDir::Files | QDir::NoSymLinks)) {
        const auto key = QStringLiteral("local/") + entry.fileName();
        if (safeFile(local, entry.absoluteFilePath()) && entry.size() <= allowedSize(key))
            entries.insert(key, {entry.absoluteFilePath(), {}});
    }
    // Read only identity labels needed to locate the journal. Never serialize install.json.
    const auto install = at(base, QStringLiteral("linked-account/install.json"));
    if (safeFile(base, install)) {
        const auto o = readJson(install, 8192);
        const auto service = o.value("service").toString(), id = o.value("account_id").toString(),
            dev = o.value("device_id").toString();
        if (validService(service) && regex(id, "[A-Za-z0-9_-]{1,128}") && regex(dev, "[A-Za-z0-9_-]{1,128}")
            && !addAccount(entries, at(base, legacyAccountPath(service, id, dev)),
                           portableAccountPath(service, id), missing)) return false;
    }
    const auto previouslyRestored = at(base, QStringLiteral("linked-account/recovered"));
    if (!indirection(QFileInfo(previouslyRestored))) {
        for (const auto &entry : QDir(previouslyRestored).entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
            const auto path = QStringLiteral("linked-account/recovered/") + entry.fileName();
            if (++scanned > kMaxDirectoryScan) return false;
            if (hashId(entry.fileName()) && !entries.contains(at(path, QStringLiteral("messages.json")))
                && !addAccount(entries, entry.absoluteFilePath(), path, missing)) return false;
        }
    }
    entries.insert(kSettings, {{}, jsonBytes(manifest(missing))});
    return true;
}

struct Key {
    unsigned char value[32]{};
    ~Key() { OPENSSL_cleanse(value, sizeof(value)); }
};
struct BackupPassword {
    QByteArray bytes;
    ~BackupPassword() { if (!bytes.isEmpty()) OPENSSL_cleanse(bytes.data(), bytes.size()); }
};
bool derive(Key &key, const QByteArray &password, const QByteArray &header) {
    return PKCS5_PBKDF2_HMAC(password.constData(), int(password.size()),
        reinterpret_cast<const unsigned char *>(header.constData() + kMagic.size()), kSalt,
        kPbkdfRounds, EVP_sha256(), sizeof(key.value), key.value) == 1;
}
using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

bool beginCipher(Cipher &ctx, const QByteArray &password, const QByteArray &header, int encrypt) {
    Key key;
    if (!ctx || !derive(key, password, header)) return false;
    const auto *nonce = reinterpret_cast<const unsigned char *>(header.constData() + kMagic.size() + kSalt);
    int ignored = 0;
    // The complete versioned header is authenticated (AAD).
    return EVP_CipherInit_ex2(ctx.get(), EVP_aes_256_gcm(), key.value, nonce, encrypt, nullptr) == 1
        && EVP_CipherUpdate(ctx.get(), nullptr, &ignored,
            reinterpret_cast<const unsigned char *>(header.constData()), int(header.size())) == 1;
}
bool cipherWrite(Cipher &ctx, QIODevice &target, const QByteArray &bytes) {
    // All callers pass fixed-size chunks or small record headers.
    if (bytes.size() > kChunk) return false;
    QByteArray transformed(bytes.size() + EVP_MAX_BLOCK_LENGTH, Qt::Uninitialized);
    int n = 0;
    if (EVP_CipherUpdate(ctx.get(), reinterpret_cast<unsigned char *>(transformed.data()), &n,
            reinterpret_cast<const unsigned char *>(bytes.constData()), int(bytes.size())) != 1)
        return false;
    return target.write(transformed.constData(), n) == n;
}
QByteArray recordHeader(quint32 nameLength, quint64 length) {
    QByteArray wire(12, Qt::Uninitialized);
    qToBigEndian(nameLength, wire.data());
    qToBigEndian(length, wire.data() + 4);
    return wire;
}

bool encryptTo(QIODevice &target, const Entries &entries, const QByteArray &password) {
    QByteArray header = kMagic;
    header.resize(kMagic.size() + kSalt + kNonce);
    if (RAND_bytes(reinterpret_cast<unsigned char *>(header.data() + kMagic.size()), kSalt + kNonce) != 1)
        return false;
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    if (!beginCipher(ctx, password, header, 1) || target.write(header) != header.size()) return false;
    qint64 written = 0;
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        const auto key = it.key().toUtf8();
        const auto &e = it.value();
        const auto size = e.size();
        if (key.isEmpty() || key.size() > 300 || size < 0 || size > allowedSize(it.key())
            || written + key.size() + 12 + size > kMaxBytes) return false;
        written += key.size() + 12 + size;
        if (!cipherWrite(ctx, target, recordHeader(quint32(key.size()), quint64(size)) + key)) return false;
        if (e.file.isEmpty()) {
            for (qsizetype offset = 0; offset < e.bytes.size(); offset += kChunk)
                if (!cipherWrite(ctx, target, e.bytes.mid(offset, kChunk))) return false;
            continue;
        }
        QFile input(e.file);
        if (!input.open(QIODevice::ReadOnly) || input.size() != size) return false;
        for (auto remaining = size; remaining > 0;) {
            const auto part = input.read(qMin(qint64(kChunk), remaining));
            if (part.isEmpty() || !cipherWrite(ctx, target, part)) return false;
            remaining -= part.size();
        }
        if (!input.atEnd() || input.error() != QFileDevice::NoError) return false;
    }
    if (!cipherWrite(ctx, target, recordHeader(0, 0))) return false;
    QByteArray extra(EVP_MAX_BLOCK_LENGTH, Qt::Uninitialized), tag(kTag, Qt::Uninitialized);
    int n = 0;
    return EVP_CipherFinal_ex(ctx.get(), reinterpret_cast<unsigned char *>(extra.data()), &n) == 1
        && target.write(extra.constData(), n) == n
        && EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_GET_TAG, kTag, tag.data()) == 1
        && target.write(tag) == tag.size();
}

bool decryptTo(QFile &input, QTemporaryFile &plain, const QByteArray &password) {
    const auto header = input.read(kMagic.size() + kSalt + kNonce);
    if (!header.startsWith(kMagic) || header.size() != kMagic.size() + kSalt + kNonce) return false;
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    if (!beginCipher(ctx, password, header, 0)) return false;
    QByteArray tail;
    qint64 read = 0;
    while (!input.atEnd()) {
        auto block = input.read(kChunk - kTag);
        if (block.isEmpty()) return false;
        read += block.size();
        if (read > kMaxBytes + kTag + 12) return false;
        block.prepend(tail);
        if (block.size() <= kTag) { tail = block; continue; }
        tail = block.last(kTag);
        block.chop(kTag);
        if (!cipherWrite(ctx, plain, block)) return false;
    }
    QByteArray final(EVP_MAX_BLOCK_LENGTH, Qt::Uninitialized);
    int n = 0;
    return input.error() == QFileDevice::NoError && tail.size() == kTag
        && EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_SET_TAG, kTag, tail.data()) == 1
        && EVP_CipherFinal_ex(ctx.get(), reinterpret_cast<unsigned char *>(final.data()), &n) == 1
        && plain.write(final.constData(), n) == n && plain.flush() && plain.seek(0);
}

bool copyBytes(QIODevice &input, QIODevice &out, qint64 size) {
    while (size > 0) {
        const auto bytes = input.read(qMin(qint64(kChunk), size));
        if (bytes.isEmpty() || out.write(bytes) != bytes.size()) return false;
        size -= bytes.size();
    }
    return true;
}

bool unpack(QTemporaryFile &plain, const QString &stage, QSet<QString> &names) {
    for (;;) {
        const auto header = plain.read(12);
        if (header.size() != 12) return false;
        const auto nameLen = qFromBigEndian<quint32>(header.constData());
        const auto size = qFromBigEndian<quint64>(header.constData() + 4);
        if (nameLen == 0) return size == 0 && plain.atEnd() && names.contains(kSettings);
        if (nameLen > 300 || size > quint64(kMaxBytes) || names.size() >= kMaxRecords) return false;
        const auto wireName = plain.read(nameLen);
        const auto name = QString::fromUtf8(wireName);
        const auto cap = allowedSize(name);
        if (wireName.size() != nameLen || wireName != name.toUtf8() || names.contains(name)
            || cap < 0 || size > quint64(cap)) return false;
        names.insert(name);
        // File paths have a fixed portable grammar; no user-controlled directory separators.
        const auto path = at(stage, name);
        if (!writablePrivateDir(QFileInfo(path).absolutePath())) return false;
        if (name.endsWith(QStringLiteral(".json"))) {
            const auto payload = plain.read(qint64(size));
            if (payload.size() != qint64(size)) return false;
            QJsonParseError err{};
            const auto doc = QJsonDocument::fromJson(payload, &err);
            if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
            auto clean = doc.object();
            if (name == kSettings) {
                clean = cleanManifest(clean);
                if (clean.isEmpty()) return false;
            } else if (name.endsWith(QStringLiteral("/chat.json"))) {
                if (!clean.value("rows").isArray()) return false;
                clean = cleanChat(clean, QFileInfo(name).path());
            } else if (name.endsWith(QStringLiteral("/contact.json"))) {
                clean = cleanContact(clean);
            } else {
                if (!clean.value("messages").isArray() || !clean.value("contacts").isArray()) return false;
                clean = cleanAccount(clean);
            }
            if (!toFile(path, jsonBytes(clean))) return false;
        } else {
            QSaveFile out(path);
            out.setDirectWriteFallback(false);
            if (!out.open(QIODevice::WriteOnly)) return false;
#ifndef Q_OS_WIN
            if (!out.setPermissions(kPrivateFile)) return false;
#endif
            if (!copyBytes(plain, out, qint64(size)) || !out.commit()) return false;
            if (name.startsWith(QStringLiteral("local/"))) {
                QImageReader imageReader(path);
                imageReader.setDecideFormatFromContent(true);
                const auto supported = name.endsWith(QStringLiteral(".png")) ? QByteArrayLiteral("png") : QByteArrayLiteral("jpeg");
                const auto bound = supported == "png" ? 256 : 1920;
                const auto dimensions = imageReader.size();
                if (imageReader.format() != supported || !dimensions.isValid() || dimensions.width() > bound
                    || dimensions.height() > bound || imageReader.read().isNull()) return false;
            }
        }
    }
}

QString writeArchive(const QUrl &to, const QByteArray &password) {
    const auto path = filePath(to);
    if (path.isEmpty()) return t("Choose a destination for the backup.");
    const auto base = dataRoot();
    if (base.isEmpty() || !writablePrivateDir(base)) return t("Backup storage is not available.");
    if (to.isLocalFile()) {
        const auto folder = QFileInfo(QFileInfo(path).absolutePath()).canonicalFilePath();
        const auto root = QFileInfo(base).canonicalFilePath(), local = QFileInfo(localRoot()).canonicalFilePath();
        if (folder.isEmpty() || samePath(folder, root) || underPath(folder, root)
            || (!local.isEmpty() && (samePath(folder, local) || underPath(folder, local))))
            return t("Save the backup outside Nearline’s private data folder.");
        if (QFileInfo::exists(path) || indirection(QFileInfo(path)))
            return t("A file already exists there. Choose a new backup name.");
    }
    Entries entries;
    if (!gather(entries)) return t("Could not read all recoverable Nearline data safely. No backup was written.");
    if (entries.size() > kMaxRecords) return t("There are too many records for this backup format.");

    QTemporaryFile out(at(to.isLocalFile() ? QFileInfo(path).absolutePath() : base,
                          QStringLiteral(".nearline-encrypted-XXXXXX")));
    if (!out.open() || !encryptTo(out, entries, password) || !out.flush())
        return t("The backup could not be completed. Check free space and the 1.5 GiB backup limit.");
    if (to.isLocalFile()) {
        // QTemporaryFile retains its native handle across close(). Rename
        // through its owner so Qt can release that handle on Windows before
        // publishing. QTemporaryFile::rename does not overwrite or copy.
        if (!out.rename(path)) return t("Could not save the backup without overwriting an existing file.");
        out.setAutoRemove(false);
    } else {
#ifdef Q_OS_ANDROID
        QFile destination(path);
        // ACTION_CREATE_DOCUMENT supplies an empty document. A provider returning
        // existing content or an unknown size must not let us overwrite it.
        if (!destination.open(QIODevice::ReadOnly) || destination.size() != 0 || !destination.atEnd())
            return t("The selected Android document is not empty. Choose a new backup name.");
        destination.close();
        if (!out.seek(0) || !destination.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || !copyBytes(out, destination, out.size()) || !destination.flush())
            return t("The selected Android storage provider could not save the backup.");
#else
        return t("Choose a local file.");
#endif
    }
    return t("Encrypted backup saved. Keep its password separately; Nearline cannot recover it.");
}

bool cleanInstall() {
    const auto base = dataRoot(), local = localRoot();
    if (base.isEmpty() || local.isEmpty()) return false;
    QSettings settings;
    settings.sync();
    if (!settings.value("discovery/displayName").toString().isEmpty()
        || !settings.value("rooms/v1/joined").toList().isEmpty()
        || !settings.value("localFiles/shares").toList().isEmpty()
        || !settings.value("localFiles/downloads").toList().isEmpty()
        || !settings.value("backup/roomDirectory").toList().isEmpty()
        || QFileInfo::exists(at(base, QStringLiteral("linked-account/install.json")))
        || QDir(at(base, QStringLiteral("linked-account/recovered"))).count() > 2
        || !QDir(local).entryList({"profile-photo.png", "chat-wallpaper-*.jpg"}, QDir::Files | QDir::Hidden).isEmpty())
        return false;
    QDirIterator chats(at(base, QStringLiteral("history-v1")), {"chat.json","contact.json"},
                   QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    return !chats.hasNext();
}

bool isWithin(const QString &root, const QString &relative) {
    // Existing root and path segments must never lead out via symlink/reparse point.
    QString p(root);
    for (const auto &part : relative.split(u'/')) {
        p = at(p, part);
        const QFileInfo f(p);
        if (indirection(f) || (f.exists() && !samePath(f.canonicalFilePath(), f.absoluteFilePath())))
            return false;
    }
    return true;
}
} // namespace

AccountBackup::AccountBackup(QString startupStatus, QObject *parent)
    : QObject(parent), status_(std::move(startupStatus)) {}
AccountBackup::~AccountBackup() {
    if (thread_) {
        thread_->wait();
        delete thread_;
    }
    cancelPreview();
}
bool AccountBackup::pending() const {
    const auto root = dataRoot();
    return !root.isEmpty() && QFileInfo(at(root, kPending)).isDir();
}
QStringList AccountBackup::roomsToRejoin() const {
    QStringList names;
    const auto rooms = QSettings().value(QStringLiteral("backup/roomDirectory")).toList();
    for (const auto &raw : rooms) {
        const auto room = raw.toMap();
        const auto name = room.value("room").toString(), title = room.value("title").toString();
        if (!name.isEmpty())
            names.append((title.isEmpty() || title == name ? name : title + QStringLiteral(" (") + name + u')')
                         + QStringLiteral(" · ") + room.value("address").toString());
    }
    return names;
}
void AccountBackup::exportBackup(const QUrl &to, const QString &password) { start(to, password, false); }
void AccountBackup::previewBackup(const QUrl &from, const QString &password) { start(from, password, true); }
void AccountBackup::cancelPreview() {
    if (busy() || staged_.isEmpty()) return;
    QDir(staged_).removeRecursively(); // the exact private staging directory created below
    staged_.clear();
    summary_.clear();
    emit changed();
}
void AccountBackup::cancelPendingRestore() {
    if (busy() || !pending()) return;
    const auto path = at(dataRoot(), kPending);
    if (indirection(QFileInfo(path)) || !QDir(path).removeRecursively())
        status_ = t("Could not remove the pending restore.");
    else status_ = t("Pending restore canceled. Your backup file was kept.");
    emit changed();
}
void AccountBackup::start(const QUrl &url, const QString &password, bool importing) {
    if (busy() || pending()) return;
    cancelPreview();
    if (password.size() < 12 || password.size() > 128) {
        status_ = t("Use a password of 12 to 128 characters.");
        emit changed();
        return;
    }
    if (!importing && QSettings().value("discovery/displayName").toString().isEmpty()) {
        status_ = t("Set up your profile before saving a backup.");
        emit changed();
        return;
    }
    auto secret = std::make_shared<BackupPassword>();
    secret->bytes = password.toUtf8();
    status_ = importing ? t("Opening the encrypted backup…") : t("Creating an encrypted backup…");
    struct Result { QString status, stage, summary; };
    auto result = std::make_shared<Result>();
    auto *thread = QThread::create([=] {
        if (!importing) {
            result->status = writeArchive(url, secret->bytes);
            return;
        }
        const auto base = dataRoot();
        if (base.isEmpty() || !writablePrivateDir(base)) {
            result->status = t("Backup storage is not available.");
            return;
        }
        QFile input(filePath(url));
        QTemporaryFile plain(at(base, QStringLiteral(".nearline-private-XXXXXX")));
        if (!input.open(QIODevice::ReadOnly) || !plain.open()) {
            result->status = t("Could not open the selected backup or staging storage.");
            return;
        }
        if (!decryptTo(input, plain, secret->bytes)) {
            result->status = t("Could not authenticate this backup. The password may be wrong, or the file may be incomplete.");
            return;
        }
        QTemporaryDir stage(at(base, QStringLiteral(".nearline-restore-XXXXXX")));
        if (!stage.isValid()) {
            result->status = t("Could not prepare private restore storage.");
            return;
        }
        QSet<QString> contents;
        if (!unpack(plain, stage.path(), contents)) {
            result->status = t("This backup is not supported or could not be staged. Existing data was not changed.");
            return;
        }

        const auto meta = readJson(at(stage.path(), kSettings), kMaxSettingBytes);
        int chats = 0, attachments = 0, linked = 0;
        for (const auto &entry : contents) {
            if (entry.endsWith(QStringLiteral("/chat.json"))) ++chats;
            else if (entry.endsWith(QStringLiteral("/messages.json"))) ++linked;
            else if (entry.endsWith(QStringLiteral(".bin")) || entry.contains(QStringLiteral("/bodies/"))) ++attachments;
        }
        const auto display = meta.value("preferences").toObject().value("discovery/displayName").toString();
        result->summary = t("Profile: %1\nLocal conversations: %2 · Rooms to rejoin: %3\nAvailable attachments: %4 · Linked journals: %5")
            .arg(display.isEmpty() ? t("unnamed") : display).arg(chats).arg(meta.value("rooms").toArray().size())
            .arg(attachments).arg(linked);
        const auto absent = meta.value("missing").toInt();
        if (absent > 0)
            result->summary += u'\n' + t("Attachment copies not available to back up: %1").arg(absent);
        result->stage = stage.path();
        result->status = t("Backup verified. Review the contents before restoring.");
        stage.setAutoRemove(false);
    });
    thread_ = thread;
    connect(thread, &QThread::finished, this, [this, thread, result] {
        thread_ = nullptr;
        thread->deleteLater();
        staged_ = result->stage;
        status_ = result->status;
        summary_ = result->summary;
        emit changed();
    });
    // If the app exits mid-operation, unused private staging is removed by Result cleanup.
    connect(thread, &QObject::destroyed, this, [this, result] {
        if (!result->stage.isEmpty() && busy()) QDir(result->stage).removeRecursively();
    }, Qt::DirectConnection);
    thread->start();
    emit changed();
}
bool AccountBackup::confirmRestore() {
    if (busy() || staged_.isEmpty() || pending()) return false;
    if (!cleanInstall()) {
        status_ = t("This installation already has Nearline data. Use a fresh installation to restore without replacing it.");
        emit changed();
        return false;
    }
    if (!QDir().rename(staged_, at(dataRoot(), kPending))) {
        status_ = t("Could not prepare the restore. No existing data was modified.");
        emit changed();
        return false;
    }
    staged_.clear();
    summary_.clear();
    status_ = t("Restore ready. Quit and reopen Nearline to apply it.");
    emit changed();
    return true;
}

QString AccountBackup::restoreOnStartup() {
    const auto base = dataRoot(), local = localRoot(), stage = at(base, kPending);
    if (base.isEmpty() || local.isEmpty() || !QFileInfo(stage).isDir()) return {};
    if (!cleanInstall() || indirection(QFileInfo(stage)))
        return t("Backup restore was not applied because Nearline already has local data.");
    const auto meta = cleanManifest(readJson(at(stage, kSettings), kMaxSettingBytes));
    if (meta.isEmpty()) return t("Backup restore was not applied because its staging data is invalid.");

    QStringList names;
    QDirIterator files(stage, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const auto source = files.next();
        const auto name = QDir(stage).relativeFilePath(source);
        if (name == kSettings) continue;
        if (names.size() >= kMaxRecords || allowedSize(name) < 0
            || QFileInfo(source).size() > allowedSize(name) || !safeFile(stage, source))
            return t("Backup restore was not applied because its staging data is invalid.");
        names.append(name);
    }
    QVector<QPair<QString, QString>> moved;
    bool ok = true;
    for (const auto &name : std::as_const(names)) {
        const bool localFile = name.startsWith(QStringLiteral("local/"));
        const auto tail = localFile ? name.mid(6) : name;
        const auto root = localFile ? local : base;
        const auto dest = at(root, tail), original = at(stage, name);
        if (!isWithin(root, tail) || QFileInfo::exists(dest) || !QDir().mkpath(QFileInfo(dest).absolutePath())
            || !QFile::rename(original, dest)) { ok = false; break; }
        moved.append({dest, original});
    }
    if (!ok) {
        bool rolledBack = true;
        for (auto it = moved.crbegin(); it != moved.crend(); ++it)
            if (!QFile::rename(it->first, it->second)) rolledBack = false;
        return rolledBack ? t("Could not restore the files safely; the pending backup was kept.")
                          : t("Some backup files could not be moved back. Existing files were not overwritten.");
    }
    const auto preferences = meta.value("preferences").toObject();
    QSettings settings;
    for (auto i = preferences.constBegin(); i != preferences.constEnd(); ++i) {
        if (i.key() == QStringLiteral("chat/pins")) {
            QStringList v;
            for (const auto &p : i.value().toArray()) v.append(p.toString());
            settings.setValue(i.key(), v);
        } else settings.setValue(i.key(), i.value().toVariant());
    }
    settings.setValue(QStringLiteral("backup/roomDirectory"), meta.value("rooms").toArray().toVariantList());
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return t("Backup files were restored, but the settings could not be saved.");
    QDir(stage).removeRecursively();
    return t("Nearline backup restored. Rejoin Rooms and link this device again where needed.");
}

void AccountBackup::adoptAccountJournal(const QString &root, const QString &service,
                                        const QString &account, const QString &target) {
    if (root.isEmpty() || !validService(service) || account.isEmpty() || target.isEmpty()) return;
    const auto relative = QStringLiteral("recovered/") + digest(service + u'|' + account);
    const auto source = at(root, relative);
    if (!isWithin(root, relative) || !safeFile(root, at(source, QStringLiteral("messages.json")))
        || QFileInfo::exists(target) || !isWithin(root, QDir(root).relativeFilePath(target))) return;
    if (writablePrivateDir(QFileInfo(target).absolutePath())) QDir().rename(source, target);
}
