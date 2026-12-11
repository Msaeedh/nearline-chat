#include "linkedstoragehost.h"
#include "explorerstorageprotocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#ifdef Q_OS_WIN
#include "linkedstorage_windows.h"
#endif
#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace {
const auto ok = QJsonObject{{"ok", true}};
const auto failed = QJsonObject{{"ok", false}};
#ifdef Q_OS_WIN
QJsonObject windowsBrowseFailure(nearline::WindowsLinkedStorage::BrowseError error) {
    using Error = nearline::WindowsLinkedStorage::BrowseError;
    const auto kind = error == Error::Unavailable ? "windows-volume-unavailable"
        : error == Error::Denied ? "windows-browse-denied"
        : error == Error::Identity ? "windows-volume-identity"
        : "windows-enumeration";
    return {{"ok", false}, {"error", QString::fromLatin1(kind)}};
}
#endif
bool safeName(const QString &name) {
    static const QRegularExpression blocked(QStringLiteral(R"([/\\:<>|?*"\x00-\x1f])"));
    return !name.isEmpty() && name.size() <= 180 && name != "." && name != ".."
        && name == name.trimmed() && !name.endsWith(u'.') && !name.contains(blocked);
}
#ifdef Q_OS_ANDROID
constexpr auto api = "com/saeed/nearlinechat/NearlineLinkedStorage";
QJniObject jt(const QString &s) { return QJniObject::fromString(s); }
bool jb(const char *method, const char *sig, jlong session, const QString &handle) {
    const auto name = jt(handle);
    return QJniObject::callStaticMethod<jboolean>(api, method, sig, session, name.object<jstring>());
}
QByteArray takeBytes(const QJniObject &result, int cap) {
    if (!result.isValid()) return {};
    QJniEnvironment jni;
    const auto array = result.object<jbyteArray>();
    const auto n = jni->GetArrayLength(array);
    if (n < 0 || n > cap) return {};
    QByteArray bytes(n, char(0));
    if (n) jni->GetByteArrayRegion(array, 0, n, reinterpret_cast<jbyte *>(bytes.data()));
    return bytes;
}
#endif
}
struct LinkedStorageHost::State {
    struct Entry { QString handle; bool directory = false; qint64 size = -1; };
    QMap<QString, Entry> entries;
    QStringList path, handles;
    QString file;
    QByteArray pendingRead;
    qint64 offset = 0, length = 0, android = 0;
    bool active = false;
    enum Mode { Idle, Reading, Writing } mode = Idle;
#ifdef Q_OS_WIN
    nearline::WindowsLinkedStorage store;
#endif
    QString relative(const QString &name = {}) const {
        const auto withinVolume = path.mid(1);
        return name.isEmpty() ? withinVolume.join(u'/') : (withinVolume + QStringList{name}).join(u'/');
    }
    QString directoryHandle() const { return handles.isEmpty() ? QStringLiteral("root") : handles.last(); }
};

LinkedStorageHost::LinkedStorageHost() : d(std::make_unique<State>()) {}
LinkedStorageHost::~LinkedStorageHost() { stop(); }
bool LinkedStorageHost::begin(qint64 androidSession) {
    stop();
#ifdef Q_OS_WIN
    Q_UNUSED(androidSession);
    d->active = !nearline::WindowsLinkedStorage::localVolumes().empty();
#elif defined(Q_OS_ANDROID)
    d->android = androidSession;
    d->active = androidSession > 0 && QJniObject::callStaticMethod<jint>(api, "state", "(J)I", jlong(androidSession)) == 2;
#else
    Q_UNUSED(androidSession);
#endif
    return d->active;
}

void LinkedStorageHost::stop() {
#ifdef Q_OS_WIN
    d->store.stop();
#elif defined(Q_OS_ANDROID)
    if (d->android) QJniObject::callStaticMethod<void>(api, "revoke", "(J)V", jlong(d->android));
#endif
    d->entries.clear(); d->path.clear(); d->handles.clear(); d->file.clear();
    d->pendingRead.clear(); d->mode = State::Idle;
    d->offset = d->length = d->android = 0; d->active = false;
}

QJsonObject LinkedStorageHost::command(const QJsonObject &request) {
    if (!d->active || request.size() > 5) return failed;
    const auto action = request.value("action").toString();
    const auto name = request.value("name").toString();
#if defined(Q_OS_ANDROID) && defined(NEARLINE_EXPLORER_EXPERIMENT)
    // Explorer calls are stateless: they do not change the in-app browser's
    // working directory or take ownership of its existing transfer handle.
    if (action.startsWith("explorer-")) {
        using Kind = nearline::explorer::Request::Kind;
        const auto operation = nearline::explorer::decode(request);
        if (operation.kind == Kind::Invalid || d->mode != State::Idle) return failed;
        const auto path = jt(operation.path);
        if (operation.kind >= Kind::Create) {
            QJniEnvironment jni;
            const auto payload = jni->NewByteArray(jsize(operation.data.size()));
            if (!payload) return failed;
            if (!operation.data.isEmpty())
                jni->SetByteArrayRegion(payload, 0, jsize(operation.data.size()),
                    reinterpret_cast<const jbyte *>(operation.data.constData()));
            const auto wrote = QJniObject::callStaticMethod<jboolean>(api, "explorerMutation",
                "(JLjava/lang/String;IJ[B)Z", jlong(d->android), path.object<jstring>(),
                jint(operation.kind), jlong(operation.offset), payload);
            jni->DeleteLocalRef(payload);
            return wrote ? ok : failed;
        }
        const auto result = QJniObject::callStaticObjectMethod(api, "explorerQuery",
            "(JLjava/lang/String;IJI)[B", jlong(d->android), path.object<jstring>(),
            jint(operation.kind), jlong(operation.offset), jint(operation.count));
        if (operation.kind == Kind::Read && result.isValid()) {
            const auto payload = takeBytes(result, operation.count);
            return {{"ok", true}, {"data", QString::fromLatin1(payload.toBase64())}};
        }
        auto json = QJsonDocument::fromJson(takeBytes(result, nearline::explorer::ListingReplyLimit)).object();
        if (json.isEmpty()) return failed;
        json.insert("ok", true);
        return json;
    }
#endif
    if (action == "list" || action == "enter" || action == "back") {
        if (d->mode != State::Idle) return failed;
        const auto previousPath = d->path;
        const auto previousHandles = d->handles;
        if (action == "enter") {
            if (!safeName(name) || !d->entries.contains(name) || !d->entries.value(name).directory || d->path.size() >= 24)
                return failed;
            d->path.append(name);
            d->handles.append(d->entries.value(name).handle);
        } else if (action == "back" && !d->path.isEmpty()) {
            d->path.removeLast();
            d->handles.removeLast();
        }
        QMap<QString, State::Entry> listed;
        QJsonObject browseFailure = failed;
        bool success = false;
        bool truncated = false;
#ifdef Q_OS_WIN
        if (d->path.isEmpty()) {
            d->store.stop();
            for (const auto letter : nearline::WindowsLinkedStorage::localVolumes()) {
                const auto volume = QString(QChar::fromLatin1(letter));
                listed.insert(QStringLiteral("Drive ") + volume, {volume, true, -1});
            }
            success = true;
        } else {
            const auto enteredVolume = previousPath.isEmpty();
            const auto root = d->handles.constFirst();
            if (!enteredVolume || (root.size() == 1 && d->store.startVolume(root.at(0).toLatin1()))) {
                std::vector<nearline::WindowsLinkedStorage::Entry> entries;
                success = d->store.list(d->relative().toUtf8().toStdString(), entries, &truncated);
                for (const auto &row : entries) {
                    const auto leaf = QString::fromUtf8(row.name.data(), qsizetype(row.name.size()));
                    if (!safeName(leaf)) continue;
                    if (listed.size() >= 120) { truncated = true; break; }
                    listed.insert(leaf, {leaf, row.directory, qint64(row.size)});
                }
            }
            if (!success) {
                browseFailure = windowsBrowseFailure(d->store.browseError());
                if (enteredVolume) d->store.stop();
            }
        }
#elif defined(Q_OS_ANDROID)
        const auto parent = jt(d->directoryHandle());
        auto reply = QJniObject::callStaticObjectMethod(api, "list", "(JLjava/lang/String;I)[B",
            jlong(d->android), parent.object<jstring>(), jint(0));
        auto json = QJsonDocument::fromJson(takeBytes(reply, 256 * 1024)).object();
        success = json.value("entries").isArray();
        truncated = json.value("nextOffset").toInt(-1) >= 0;
        QSet<QString> duplicates;
        for (const auto &item : json.value("entries").toArray()) {
            const auto row = item.toObject();
            const auto leaf = row.value("name").toString();
            if (!safeName(leaf) || duplicates.contains(leaf)) continue;
            if (listed.contains(leaf)) { listed.remove(leaf); duplicates.insert(leaf); continue; }
            if (listed.size() >= 120) { truncated = true; break; }
            listed.insert(leaf, {row.value("handle").toString(), row.value("directory").toBool(),
                                 row.value("size").toInteger(-1)});
        }
#endif
        if (!success) {
            d->path = previousPath;
            d->handles = previousHandles;
            return browseFailure;
        }
        d->entries = listed;
        QJsonArray rows;
        for (auto it = listed.cbegin(); it != listed.cend(); ++it)
            rows.append(QJsonObject{{"name", it.key()}, {"directory", it->directory}, {"size", it->size}});
        return {{"ok", true}, {"rows", rows}, {"location", QStringLiteral("/") + d->path.join(u'/')},
                {"back", !d->path.isEmpty()}, {"truncated", truncated}, {"volumes", d->path.isEmpty()}};
    }

    if (action == "mkdir" || action == "remove" || action == "read-open" || action == "write-open") {
        if (d->mode != State::Idle || d->path.isEmpty() || !safeName(name)) return failed;
        const bool exists = d->entries.contains(name);
        const auto entry = d->entries.value(name);
        if (action == "mkdir" || action == "write-open") {
            if (exists) return failed;
        } else if (!exists) return failed;
        const auto size = request.value("size").toInteger(-1);
        if (action == "read-open" && entry.directory) return failed;
        if ((action == "write-open" && size < 0) || (action == "read-open" && entry.size < 0))
            return {{"ok", false}, {"error", "invalid-file-length"}};

#ifdef Q_OS_WIN
        const auto relative = d->relative(name).toUtf8().toStdString();
        if (action == "mkdir") return d->store.makeDirectory(relative) ? ok : failed;
        if (action == "remove") return d->store.remove(relative, entry.directory) ? ok : failed;
        if (action == "write-open" && !d->store.beginWrite(relative, std::uint64_t(size))) return failed;
#elif defined(Q_OS_ANDROID)
        const auto id = jlong(d->android);
        if (action == "remove")
            return jb("delete", "(JLjava/lang/String;)Z", id, entry.handle) ? ok : failed;
        if (action == "mkdir" || action == "write-open") {
            const auto parent = jt(d->directoryHandle()), leaf = jt(name);
            const auto created = QJniObject::callStaticObjectMethod(api, "create",
                "(JLjava/lang/String;Ljava/lang/String;Z)Ljava/lang/String;",
                id, parent.object<jstring>(), leaf.object<jstring>(), jboolean(action == "mkdir"));
            if (!created.isValid()) return failed;
            if (action == "mkdir") return ok;
            if (!QJniObject::callStaticMethod<jboolean>(api, "openTransfer", "(JLjava/lang/String;Z)Z",
                                                           id, created.object<jstring>(), JNI_TRUE))
                return failed;
        } else {
            const auto handle = jt(entry.handle);
            if (!QJniObject::callStaticMethod<jboolean>(api, "openTransfer", "(JLjava/lang/String;Z)Z",
                                                           id, handle.object<jstring>(), JNI_FALSE)) return failed;
        }
#else
        return failed;
#endif
        d->file = name;
        d->offset = 0;
        d->length = action == "read-open" ? entry.size : size;
        d->pendingRead.clear();
        d->mode = action == "read-open" ? State::Reading : State::Writing;
        return {{"ok", true}, {"size", d->length}};
    }

    if (action == "read" && d->mode == State::Reading) {
        QByteArray bytes;
        if (d->offset < d->length) {
#ifdef Q_OS_WIN
            std::vector<unsigned char> chunk;
            if (!d->store.read(d->relative(d->file).toUtf8().toStdString(), std::uint64_t(d->offset), Chunk, chunk))
                return failed;
            bytes = QByteArray(reinterpret_cast<const char *>(chunk.data()), qsizetype(chunk.size()));
#elif defined(Q_OS_ANDROID)
            if (d->pendingRead.isEmpty())
                d->pendingRead = takeBytes(QJniObject::callStaticObjectMethod(api, "readChunk", "(J)[B",
                                                                   jlong(d->android)), 65536);
            bytes = d->pendingRead.left(Chunk);
            d->pendingRead.remove(0, bytes.size());
#endif
            if (bytes.isEmpty() || bytes.size() > d->length - d->offset) return failed;
        }
        d->offset += bytes.size();
        const bool done = d->offset == d->length;
        if (done) {
#ifdef Q_OS_ANDROID
            if (!QJniObject::callStaticMethod<jboolean>(api, "endTransfer", "(J)Z", jlong(d->android))) return failed;
#endif
            d->mode = State::Idle;
            d->pendingRead.clear();
        }
        return {{"ok", true}, {"data", QString::fromLatin1(bytes.toBase64())}, {"done", done}};
    }
    if (action == "write" && d->mode == State::Writing) {
        const auto payload = QByteArray::fromBase64Encoding(request.value("data").toString().toLatin1(),
                                            QByteArray::AbortOnBase64DecodingErrors);
        if (!payload || payload.decoded.isEmpty() || payload.decoded.size() > Chunk
            || payload.decoded.size() > d->length - d->offset) return failed;
        const auto &bytes = payload.decoded;
#ifdef Q_OS_WIN
        if (!d->store.append(reinterpret_cast<const unsigned char *>(bytes.constData()), std::size_t(bytes.size()))) return failed;
#elif defined(Q_OS_ANDROID)
        QJniEnvironment jni;
        const auto data = jni->NewByteArray(jsize(bytes.size()));
        if (!data) return failed;
        jni->SetByteArrayRegion(data, 0, jsize(bytes.size()), reinterpret_cast<const jbyte *>(bytes.constData()));
        const auto wrote = QJniObject::callStaticMethod<jboolean>(api, "writeChunk", "(J[B)Z", jlong(d->android), data);
        jni->DeleteLocalRef(data);
        if (!wrote) return failed;
#endif
        d->offset += bytes.size();
        return ok;
    }
    if (action == "write-close" && d->mode == State::Writing && d->offset == d->length) {
#ifdef Q_OS_WIN
        if (!d->store.finishWrite()) return failed;
#elif defined(Q_OS_ANDROID)
        if (!QJniObject::callStaticMethod<jboolean>(api, "endTransfer", "(J)Z", jlong(d->android))) return failed;
#endif
            d->mode = State::Idle;
        return ok;
    }
    return failed;
}
