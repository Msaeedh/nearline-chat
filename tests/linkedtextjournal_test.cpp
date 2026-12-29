#include "linkedtextjournal.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <cstdio>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Linked text journal check failed at %d: %s\n", __LINE__, #test); return 1; } } while (false)

static QJsonObject row(int n, const QString &text, int revision = 0, bool deleted = false) {
    const QString peer = "00000000-0000-4000-8000-000000000101";
    const auto mid = QString("00000000-0000-4000-8000-%1").arg(n, 12, 10, QLatin1Char('0'));
    return {{"id", peer + mid + "0"}, {"peer", peer}, {"message", mid}, {"name", "Peer"}, {"outgoing", false},
            {"text", text}, {"deleted", deleted}, {"read", false}, {"at", "1790000000000"}, {"revision", revision}};
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString sourcePath = dir.filePath("source.json"), receiverPath = dir.filePath("receiver.json");
    const QString scope(64, 'a'), otherScope(64, 'b');
    LinkedTextJournal source(sourcePath);
    CHECK(source.healthy() && source.head() == 0);
    CHECK(source.capture({row(1, "one"), row(2, "two")}) && source.head() == 2);
    CHECK(source.capture({row(1, "one"), row(2, "two")}) && source.head() == 2);
    const auto first = source.page(0, 2, 1);
    CHECK(first.size() == 1);
    QSet<QString> committed;
    int calls = 0;
    const auto apply = [&](const QJsonObject &r) {
        ++calls; committed.insert(r.value("id").toString()); return true;
    };
    {
        LinkedTextJournal receive(receiverPath);
        CHECK(receive.receive(scope, first, apply) && receive.checkpoint(scope) == 1 && calls == 1);
    }
    // Lost ACK after durable receipt: reopen from disk and replay old page.
    LinkedTextJournal receive(receiverPath);
    CHECK(receive.checkpoint(scope) == 1 && receive.checkpoint(otherScope) == 0);
    CHECK(receive.receive(scope, first, apply) && calls == 1);
    CHECK(receive.receive(scope, source.page(1, 2, 3), apply) && receive.checkpoint(scope) == 2 && calls == 2);
    // Source process restarts, edits existing row and creates one new row.
    LinkedTextJournal restarted(sourcePath);
    CHECK(restarted.healthy() && restarted.head() == 2);
    CHECK(restarted.capture({row(1, "edited", 1), row(2, "two"), row(3, "three")}) && restarted.head() == 4);
    const auto delta = restarted.page(receive.checkpoint(scope), restarted.head(), 3);
    CHECK(delta.size() == 2 && delta.at(0).toObject().value("id") == LinkedTextJournal::cursor(3)
          && delta.at(1).toObject().value("id") == LinkedTextJournal::cursor(4));
    CHECK(!receive.receive(scope, QJsonArray{delta.at(1)}, apply) && calls == 2 && receive.checkpoint(scope) == 2);
    CHECK(receive.receive(scope, delta, apply) && receive.checkpoint(scope) == 4 && calls == 4 && committed.size() == 3);
    CHECK(restarted.page(4,4,3).isEmpty());
    // Capacity refuses whole capture and never evicts older durable operations.
    const auto limitedPath = dir.filePath("limited.json");
    LinkedTextJournal limited(limitedPath, 2);
    CHECK(limited.capture({row(1, "one"), row(2, "two")}) && limited.head() == 2);
    CHECK(!limited.capture({row(1, "one"), row(2, "two"), row(3, "three")}) && limited.head() == 2);
    LinkedTextJournal limitedRestart(limitedPath, 2);
    CHECK(limitedRestart.head() == 2 && !limitedRestart.capture({row(1, "one")}));
    CHECK(limitedRestart.lastError().contains("recovery"));
    // Interrupted between materialized history and checkpoint commit. Use a
    // SQLite trigger to abort the checkpoint transaction after history apply.
    const auto failurePath = dir.filePath("failure.json");
    LinkedTextJournal failing(failurePath);
    auto fault=QSqlDatabase::addDatabase("QSQLITE","fault");fault.setDatabaseName(failurePath+".sqlite3");CHECK(fault.open());
    QSqlQuery faultQuery(fault);CHECK(faultQuery.exec("CREATE TRIGGER deny_checkpoint BEFORE INSERT ON checkpoints BEGIN SELECT RAISE(ABORT, 'test disk failure'); END"));
    const auto beforeCall = calls;
    CHECK(!failing.receive(scope, first, apply) && failing.checkpoint(scope) == 0 && calls == beforeCall+1);
    CHECK(faultQuery.exec("DROP TRIGGER deny_checkpoint"));faultQuery.finish();fault.close();
    LinkedTextJournal recovered(failurePath);
    CHECK(recovered.receive(scope, first, apply) && recovered.checkpoint(scope) == 1);
    CHECK(committed.size() == 3); // replay had stable message ID
    CHECK(recovered.receive(scope, first, apply) && calls == beforeCall+2);
    CHECK(!recovered.receive("wrong-scope", first, apply));
    // Source removes text for everyone: old bodies become non-disclosing
    // no-ops; an existing replica can apply the new tombstone revision.
    CHECK(restarted.capture({row(1, "", 2, true), row(2, "two"), row(3, "three")}) && restarted.head() == 5);
    CHECK(restarted.page(0,5,3).at(0).toObject().value("skip").toBool());
    CHECK(restarted.page(2,5,3).at(0).toObject().value("skip").toBool());
    CHECK(restarted.page(4,5,3).at(0).toObject().value("row").toObject().value("deleted").toBool());
    CHECK(restarted.redact(row(1, "").value("peer").toString()) && restarted.head() == 5);
    LinkedTextJournal redacted(sourcePath);
    CHECK(redacted.healthy() && redacted.head() == 5);
    for (qint64 n = 0; n < 5; ++n) CHECK(redacted.page(n,5,1).at(0).toObject().value("skip").toBool());
    CHECK(redacted.capture({row(4, "later")}) && redacted.head() == 6);
    // The full-size journal has independent storage/validation. Legacy
    // envelope refuses an oversized row rather than silently accepting it.
    const auto full=row(9,QString(256*1024,u'"'));
    LinkedTextJournal oldCap(dir.filePath("legacy-long-reject.json"));
    CHECK(!oldCap.capture({full})&&oldCap.head()==0);
    const auto longPath=dir.filePath("long.json");
    LinkedTextJournal extended(longPath,16384,32*1024*1024,true);
    CHECK(extended.capture({full})&&extended.head()==1);
    LinkedTextJournal extendedRestart(longPath,16384,32*1024*1024,true);
    CHECK(extendedRestart.healthy()&&extendedRestart.page(0,1,1).first().toObject().value("row").toObject()==full);
    LinkedTextJournal tiny(dir.filePath("long-capacity.json"),16384,65536,true);
    CHECK(!tiny.capture({full})&&!tiny.captureReady()&&tiny.head()==0);
    // Corrupt local state fails closed rather than replacing it with a new log.
    const auto corruptPath = dir.filePath("corrupt.json");
    QFile corrupt(corruptPath);
    CHECK(corrupt.open(QIODevice::WriteOnly) && corrupt.write("broken") == 6);
    corrupt.close();
    LinkedTextJournal corruptJournal(corruptPath);
    CHECK(!corruptJournal.healthy() && !corruptJournal.capture({row(1, "one")}));
    CHECK(corrupt.open(QIODevice::ReadOnly) && corrupt.readAll() == "broken");
    // Exact legacy migration including redacted sequence and receiver checkpoint.
    const auto legacyPath=dir.filePath("legacy.json");
    const auto legacyOps=QJsonArray{QJsonObject{{"id",LinkedTextJournal::cursor(1)},{"row",row(1,"original")}},QJsonObject{{"id",LinkedTextJournal::cursor(2)},{"skip",true}}};
    const auto original=QJsonDocument(QJsonObject{{"version",2},{"operations",legacyOps},{"checkpoints",QJsonObject{{scope,LinkedTextJournal::cursor(19)}}}}).toJson(QJsonDocument::Compact);
    QFile legacy(legacyPath);CHECK(legacy.open(QIODevice::WriteOnly)&&legacy.write(original)==original.size());legacy.close();
    QFile interrupted(legacyPath+".sqlite3.migrating");CHECK(interrupted.open(QIODevice::WriteOnly)&&interrupted.write("partial")==7);interrupted.close();
    {LinkedTextJournal migrated(legacyPath);CHECK(migrated.healthy()&&migrated.head()==2&&migrated.checkpoint(scope)==19&&migrated.page(0,2,3)==legacyOps);
        CHECK(migrated.capture({row(3,"new")})&&migrated.head()==3);}
    CHECK(legacy.open(QIODevice::ReadOnly)&&legacy.readAll()==original);legacy.close();
    {LinkedTextJournal migrated(legacyPath);CHECK(migrated.healthy()&&migrated.head()==3);CHECK(migrated.redact(row(1,"").value("peer").toString()));}
    // Crash after rename but before marker: same legacy bytes complete
    // switch. Changed input must fail closed instead of accepting it.
    CHECK(QFile::remove(legacyPath+".migrated"));
    {LinkedTextJournal afterRename(legacyPath);CHECK(afterRename.healthy()&&afterRename.head()==3);}
    CHECK(QFile::remove(legacyPath+".migrated"));
    CHECK(legacy.open(QIODevice::WriteOnly|QIODevice::Append)&&legacy.write(" ")==1);legacy.close();
    {LinkedTextJournal changedLegacy(legacyPath);CHECK(!changedLegacy.healthy()&&!QFileInfo::exists(legacyPath+".migrated"));}
    CHECK(legacy.open(QIODevice::WriteOnly|QIODevice::Truncate)&&legacy.write(original)==original.size());legacy.close();
    {LinkedTextJournal restoredLegacy(legacyPath);CHECK(restoredLegacy.healthy()&&restoredLegacy.head()==3);}
    CHECK(QFile::remove(legacyPath+".sqlite3"));LinkedTextJournal noRollback(legacyPath);CHECK(!noRollback.healthy());
    // More than both historical limits: streaming producer, bounded reads.
    const auto bigPath=dir.filePath("large.json");
    const auto largeText=QString(2500,u'x');
    {LinkedTextJournal large(bigPath,0,0,true);
        CHECK(large.capture([&](const LinkedTextJournal::Apply &append){for(int i=1;i<=17000;++i)if(!append(row(i,largeText)))return false;return true;}));
        CHECK(large.head()==17000&&large.page(16997,17000,100).size()==3);
        CHECK(large.page(16999,17000,1).first().toObject().value("row").toObject()==row(17000,largeText));}
    CHECK(QFileInfo(bigPath+".sqlite3").size()>32*1024*1024);
    const auto offlinePath=dir.filePath("offline.json");
    // Model a previously fully materialized receiver at the old high cursor.
    // Its durable checkpoint alone matters for this offline catch-up test.
    const auto offlineLegacy=QJsonDocument(QJsonObject{{"version",2},{"operations",QJsonArray{}},{"checkpoints",QJsonObject{{scope,LinkedTextJournal::cursor(17000)}}}}).toJson(QJsonDocument::Compact);
    QFile offlineFile(offlinePath);CHECK(offlineFile.open(QIODevice::WriteOnly)&&offlineFile.write(offlineLegacy)==offlineLegacy.size());offlineFile.close();
    QJsonArray offlineDelta;
    {LinkedTextJournal large(bigPath,0,0,true);CHECK(large.healthy()&&large.head()==17000);
        CHECK(large.capture({row(17000,largeText),row(17001,"offline")})&&large.head()==17001);
        offlineDelta=large.page(17000,17001,3);
        CHECK(offlineDelta.size()==1&&offlineDelta.first().toObject().value("row").toObject()==row(17001,"offline"));}
    int offlineApplies=0;
    const auto applyOffline=[&](const QJsonObject &r){++offlineApplies;return r==row(17001,"offline");};
    {LinkedTextJournal offline(offlinePath,0,0,true);CHECK(offline.healthy()&&offline.checkpoint(scope)==17000);
        CHECK(offline.receive(scope,offlineDelta,applyOffline)&&offline.checkpoint(scope)==17001&&offlineApplies==1);}
    {LinkedTextJournal offline(offlinePath,0,0,true);CHECK(offline.receive(scope,offlineDelta,applyOffline)&&offline.checkpoint(scope)==17001&&offlineApplies==1);}
    // A corrupted migrated DB must not silently regenerate from old JSON.
    const auto damaged=dir.filePath("damaged.json");
    {LinkedTextJournal good(damaged);CHECK(good.capture({row(1,"keep"),row(2,"keep")}));}
    QFile corruptDb(damaged+".sqlite3");CHECK(corruptDb.open(QIODevice::WriteOnly|QIODevice::Truncate)&&corruptDb.write("bad sqlite")==10);corruptDb.close();
    LinkedTextJournal damagedJournal(damaged);CHECK(!damagedJournal.healthy());
    CHECK(corruptDb.open(QIODevice::ReadOnly)&&corruptDb.readAll()=="bad sqlite");
    // Valid SQLite schema but broken sequence must also fail closed.
    const auto gap=dir.filePath("gap.json");
    {LinkedTextJournal good(gap);CHECK(good.capture({row(1,"one"),row(2,"two")}));}
    auto gapDb=QSqlDatabase::addDatabase("QSQLITE","gap");gapDb.setDatabaseName(gap+".sqlite3");CHECK(gapDb.open());
    QSqlQuery gapQuery(gapDb);CHECK(gapQuery.exec("DELETE FROM ops WHERE seq=1"));gapQuery.finish();gapDb.close();
    LinkedTextJournal gapJournal(gap);CHECK(!gapJournal.healthy());
    return 0;
}
