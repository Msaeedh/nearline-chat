#include "linkedattachmentstore.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Linked attachment check failed at %d: %s\n", __LINE__, #x); return 1; } } while (false)
using Store = LinkedAttachmentStore;
using Status = Store::Status;
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString scope(64, 'a'), other(64, 'b');
    const QString archive = tmp.filePath("local-original.wav");
    QByteArray original(3 * Store::ChunkBytes + 117, Qt::Uninitialized);
    for (qsizetype i = 0; i < original.size(); ++i) original[i] = char((i * 193) & 255);
    QFile input(archive);
    CHECK(input.open(QIODevice::WriteOnly) && input.write(original) == original.size());
    input.close();
    Store::Manifest identity;
    identity.peer = "00000000-0000-4000-8000-000000000101";
    identity.message = "00000000-0000-4000-8000-000000000102";
    identity.kind = "voice"; identity.name = "record.wav";
    const auto m = Store::describeLocalArchive(identity, archive);
    CHECK(m.valid() && m.bytes == original.size() && Store::Manifest::parse(m.json()).sha256 == m.sha256);
    auto malformed = m.json(); malformed["path"] = archive;
    CHECK(!Store::Manifest::parse(malformed).valid());
    malformed = m.json(); malformed["name"] = "../bad";
    CHECK(!Store::Manifest::parse(malformed).valid());
    malformed = m.json(); malformed["bytes"] = "0001";
    CHECK(!Store::Manifest::parse(malformed).valid());
    malformed = m.json(); malformed["sha256"] = QString(64, 'X');
    CHECK(!Store::Manifest::parse(malformed).valid());
    bool allowed = true;
    auto auth = [&](const QString &s, const Store::Manifest &record) {
        return allowed && s == scope && record.id() == m.id();
    };
    const auto cache = tmp.filePath("receiver");
    Store sender(tmp.filePath("sender"));
    Store receiver(cache);
    CHECK(receiver.begin(scope,m,auth) == Status::Disabled && !sender.openSource(scope,m,archive,auth));
    sender.setEnabled(true); receiver.setEnabled(true);
    CHECK(receiver.begin(other,m,auth) == Status::Unauthorized);
    CHECK(!sender.openSource(other,m,archive,auth));
    CHECK(receiver.begin(scope,m,auth) == Status::Receiving);
    CHECK(receiver.append(0, original.left(Store::ChunkBytes)));
    CHECK(receiver.verifiedPath(scope,m,auth).isEmpty());
    // Simulate interrupted receive, no partial payload visible or published.
    receiver.abort();
    CHECK(receiver.status(scope,m,auth) == Status::Missing);
    {
        Store restarted(cache); restarted.setEnabled(true);
        CHECK(restarted.begin(scope,m,auth) == Status::Receiving);
        CHECK(!restarted.append(1, original.left(10)));
        CHECK(restarted.status(scope,m,auth) == Status::Missing);
        CHECK(restarted.begin(scope,m,auth) == Status::Receiving);
        CHECK(!restarted.append(0, QByteArray(Store::ChunkBytes+1, 'a')));
        CHECK(restarted.status(scope,m,auth) == Status::Missing);
        CHECK(restarted.begin(scope,m,auth) == Status::Receiving);
        CHECK(restarted.append(0, original.left(Store::ChunkBytes)));
        allowed = false;
        CHECK(!restarted.append(Store::ChunkBytes, original.mid(Store::ChunkBytes,10)));
        CHECK(restarted.status(scope,m,auth) == Status::Unauthorized);
        allowed = true;
        CHECK(restarted.status(scope,m,auth) == Status::Missing);
        // Full correct sender->receiver byte stream, no wire/local paths.
        CHECK(sender.openSource(scope,m,archive,auth));
        CHECK(restarted.begin(scope,m,auth) == Status::Receiving);
        qint64 offset = 0;
        while (!sender.sourceComplete()) {
            auto chunk = sender.nextSourceChunk(offset);
            CHECK(!chunk.isEmpty() && chunk.size() <= Store::ChunkBytes);
            CHECK(restarted.append(offset, chunk));
            offset += chunk.size();
        }
        CHECK(offset == m.bytes && restarted.finish() == Status::Ready);
        auto verified = restarted.verifiedPath(scope,m,auth);
        QFile result(verified);
        CHECK(result.open(QIODevice::ReadOnly) && result.readAll() == original);
        result.close();
        // Completion replay is idempotent and never replaces an existing path.
        CHECK(restarted.begin(scope,m,auth) == Status::Ready);
        CHECK(restarted.verifiedPath(scope,m,auth) == verified);
        allowed = false;
        CHECK(restarted.verifiedPath(scope,m,auth).isEmpty() && QFileInfo::exists(verified));
        CHECK(sender.nextSourceChunk(offset).isEmpty() && !sender.sourceComplete());
    }
    allowed = true;
    Store reopened(cache); reopened.setEnabled(true);
    CHECK(reopened.status(scope,m,auth) == Status::Ready);
    auto conflicting = m; conflicting.sha256[0] ^= 1;
    CHECK(reopened.begin(scope,conflicting,auth) == Status::Failed);
    CHECK(reopened.status(scope,m,auth) == Status::Ready);
    auto otherRecord = m; otherRecord.message = "00000000-0000-4000-8000-000000000103";
    const auto allAuthorized = [&](const QString &s, const Store::Manifest &) { return allowed && s == scope; };
    Store quota(tmp.filePath("quota"), m.bytes, m.bytes - 1); quota.setEnabled(true);
    CHECK(quota.begin(scope,m,auth) == Status::Failed);
    // Same hash, different message ID is isolated, even after corruption.
    CHECK(reopened.begin(scope,otherRecord,allAuthorized) == Status::Receiving);
    for (qint64 offset=0; offset < m.bytes; ) {
        const QByteArray chunk(original.mid(offset, Store::ChunkBytes).size(), 'z');
        CHECK(reopened.append(offset, chunk)); offset += chunk.size();
    }
    CHECK(reopened.finish() == Status::Failed && reopened.status(scope,otherRecord,allAuthorized) == Status::Missing);
    CHECK(reopened.status(scope,m,auth) == Status::Ready);
    // Revocation after all bytes arrived still prevents the atomic commit.
    CHECK(reopened.begin(scope,otherRecord,allAuthorized) == Status::Receiving);
    for (qint64 offset=0; offset < m.bytes; ) {
        const auto chunk = original.mid(offset, Store::ChunkBytes);
        CHECK(reopened.append(offset, chunk)); offset += chunk.size();
    }
    allowed = false;
    CHECK(reopened.finish() == Status::Unauthorized);
    allowed = true;
    CHECK(reopened.status(scope,otherRecord,allAuthorized) == Status::Missing);
    // Open the same existing source, then revoke during a different transfer.
    CHECK(sender.openSource(scope,m,archive,auth));
    CHECK(sender.nextSourceChunk(0).size() == Store::ChunkBytes);
    allowed = false;
    CHECK(sender.nextSourceChunk(Store::ChunkBytes).isEmpty() && !sender.sourceComplete());
    allowed = true;
    CHECK(sender.openSource(scope,m,archive,auth));
    CHECK(sender.nextSourceChunk(0).size() == Store::ChunkBytes);
    CHECK(sender.nextSourceChunk(0).isEmpty() && !sender.sourceComplete());
    // Distinct valid paired scopes never share a payload path, even if an
    // authorization independently exists for both.
    const auto bothScopes = [&](const QString &s, const Store::Manifest &) { return allowed && (s == scope || s == other); };
    CHECK(reopened.status(other,m,bothScopes) == Status::Missing);
    CHECK(reopened.begin(other,m,bothScopes) == Status::Receiving);
    reopened.setEnabled(false);
    CHECK(reopened.verifiedPath(scope,m,bothScopes).isEmpty());
    reopened.setEnabled(true);
    CHECK(reopened.status(other,m,bothScopes) == Status::Missing);
    CHECK(reopened.status(scope,m,bothScopes) == Status::Ready);
    // Zero-length files have a real SHA-256 digest and an atomic completion.
    const auto emptyPath = tmp.filePath("empty");
    QFile empty(emptyPath); CHECK(empty.open(QIODevice::WriteOnly)); empty.close();
    auto emptyIdentity = identity;
    emptyIdentity.message = "00000000-0000-4000-8000-000000000104";
    emptyIdentity.kind = "file"; emptyIdentity.name = "empty";
    const auto zero = Store::describeLocalArchive(emptyIdentity, emptyPath);
    CHECK(zero.valid() && zero.bytes == 0);
    CHECK(sender.openSource(scope,zero,emptyPath,allAuthorized) && sender.sourceComplete());
    CHECK(reopened.begin(scope,zero,allAuthorized) == Status::Receiving);
    CHECK(reopened.finish() == Status::Ready && !reopened.verifiedPath(scope,zero,allAuthorized).isEmpty());
    // Original local source is not modified or removed, even on failure.
    CHECK(input.open(QIODevice::ReadOnly) && input.readAll() == original);
    return 0;
}
