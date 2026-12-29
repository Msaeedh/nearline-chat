#include "linkedtextjournal.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlQuery>
#include <QSqlError>
#include <QUuid>
#include <QCryptographicHash>
#include <QLockFile>
#include <limits>

static bool run(QSqlDatabase &db,const QString &sql) { QSqlQuery q(db); return q.exec(sql); }
static QJsonObject object(const QByteArray &v){return QJsonDocument::fromJson(v).object();}
static QByteArray bytes(const QJsonObject &v){return QJsonDocument(v).toJson(QJsonDocument::Compact);}

LinkedTextJournal::LinkedTextJournal(QString path,int maxOperations,qsizetype maxBytes,bool longText,bool replies)
    :path_(std::move(path)),maxOperations_(maxOperations),maxBytes_(maxBytes),longText_(longText),replies_(replies) {
    if(path_.isEmpty()){healthy_=false;fail("Journal storage unavailable");return;}
    captureBlocked_=QFileInfo::exists(path_+".capture-failed");
    if(captureBlocked_)error_="Earlier source capture failed; journal recovery required";
    const auto final=path_+".sqlite3", staged=final+".migrating";
    auto bad=[&](const QString &why){healthy_=false;fail(why);close();};
    if(!QDir().mkpath(QFileInfo(path_).absolutePath())){bad("Journal directory unavailable");return;}
    // Serialize the migration switch across processes; ordinary active
    // connections subsequently rely on SQLite transaction locking.
    QLockFile migrationLock(path_+".migration.lock");migrationLock.setStaleLockTime(0);
    if(!migrationLock.tryLock(3000)){bad("Journal migration lock unavailable");return;}
    for(const auto &candidate:QStringList{path_,final,staged,path_+".migrated"})
        if(QFileInfo(candidate).isSymLink()){bad("Journal storage path is a symbolic link");return;}
    if(!QFileInfo::exists(final)){
        if(QFileInfo::exists(path_+".migrated")){bad("Migrated journal missing; stale JSON will not be restored");return;}
        // Only this private staged name can be discarded after an interrupted migration.
        for(const auto &suffix:QStringList{"","-journal","-wal","-shm"})
            if(QFileInfo::exists(staged+suffix)&&!QFile::remove(staged+suffix)){bad("Interrupted migration staging unavailable");return;}
        if(!open(staged)||!initialize()||!verify()){bad(error_.isEmpty()?"Journal migration failed":error_);return;}
        close();
        if(!QFile::rename(staged,final)){bad("Journal atomic migration switch failed");return;}
    }
    if(!open(final)||!verify()||!migrationMarker()){bad(error_.isEmpty()?"Invalid migrated journal":error_);return;}
    QSqlQuery mode(db_);
    if(!mode.exec("PRAGMA journal_mode=WAL")||!mode.next()||mode.value(0).toString().toLower()!="wal"){bad("Journal WAL unavailable");return;}
    mode.finish();
    if(!run(db_,"PRAGMA synchronous=FULL")||!run(db_,"PRAGMA secure_delete=ON")){bad("Journal durability settings failed");return;}
}
LinkedTextJournal::~LinkedTextJournal(){close();}
bool LinkedTextJournal::open(const QString &path){
    connection_=QUuid::createUuid().toString();
    db_=QSqlDatabase::addDatabase("QSQLITE",connection_);
    db_.setDatabaseName(path);
    db_.setConnectOptions("QSQLITE_BUSY_TIMEOUT=3000");
    if(!db_.open())return fail("SQLite journal open failed: "+db_.lastError().text());
    if(!QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::WriteOwner))return fail("Journal permissions failed");
    return run(db_,"PRAGMA synchronous=FULL")&&run(db_,"PRAGMA secure_delete=ON");
}
void LinkedTextJournal::close(){
    if(!connection_.isEmpty()){db_.close();db_=QSqlDatabase();QSqlDatabase::removeDatabase(connection_);connection_.clear();}
}
bool LinkedTextJournal::fail(const QString &message) const {error_=message;return false;}
bool LinkedTextJournal::initialize(){
    QFile legacy(path_); QByteArray legacyBytes; QJsonArray ops; QJsonObject checkpoints;
    if(QFileInfo::exists(path_)){
        if(!legacy.open(QIODevice::ReadOnly)||legacy.size()>32*1024*1024)return fail("Legacy journal cannot be read within historical capacity");
        legacyBytes=legacy.readAll();const auto root=object(legacyBytes);
        ops=root.value("operations").toArray();checkpoints=root.value("checkpoints").toObject();
        if(root.size()!=3||root.value("version").toInt()!=2||!root.value("operations").isArray()||
           !root.value("checkpoints").isObject()||ops.size()>16384||checkpoints.size()>256)
            return fail("Invalid legacy journal");
        for(qsizetype i=0;i<ops.size();++i)if(!envelope(ops.at(i).toObject(),i+1))return fail("Invalid legacy operation");
        for(auto it=checkpoints.begin();it!=checkpoints.end();++it)if(!validScope(it.key())||sequence(it.value().toString())<0)return fail("Invalid legacy checkpoint");
    }
    if(!db_.transaction())return fail("Migration transaction unavailable");
    auto rollback=[&]{db_.rollback();return fail("Journal migration transaction failed");};
    for(const auto &sql:QStringList{
        "CREATE TABLE meta (k TEXT PRIMARY KEY NOT NULL,v TEXT NOT NULL)",
        "CREATE TABLE ops (seq INTEGER PRIMARY KEY CHECK(seq>0),k TEXT,peer TEXT,row BLOB,CHECK((k IS NULL AND peer IS NULL AND row IS NULL) OR (k IS NOT NULL AND peer IS NOT NULL AND row IS NOT NULL)))",
        "CREATE INDEX ops_key ON ops(k,seq DESC)","CREATE INDEX ops_peer ON ops(peer,k)",
        "CREATE TABLE checkpoints (scope TEXT PRIMARY KEY NOT NULL,seq INTEGER NOT NULL CHECK(seq>=0))"})
        if(!run(db_,sql))return rollback();
    QSqlQuery m(db_);m.prepare("INSERT INTO meta VALUES (?,?)");
    for(const auto &entry:QList<QPair<QString,QString>>{{"schema","1"},{"generation",QString::number(longText_)+":"+QString::number(replies_)},{"legacyDigest",QString::fromLatin1(QCryptographicHash::hash(legacyBytes,QCryptographicHash::Sha256).toHex())}}){
        m.bindValue(0,entry.first);m.bindValue(1,entry.second);if(!m.exec())return rollback();
    }
    for(qsizetype i=0;i<ops.size();++i)if(!insert(i+1,ops.at(i).toObject()))return rollback();
    QSqlQuery cp(db_);cp.prepare("INSERT INTO checkpoints VALUES (?,?)");
    for(auto it=checkpoints.begin();it!=checkpoints.end();++it){cp.bindValue(0,it.key());cp.bindValue(1,sequence(it.value().toString()));if(!cp.exec())return rollback();}
    // Verify every migrated operation and exact checkpoint values before switching.
    for(qsizetype i=0;i<ops.size();){auto pageRows=page(i,ops.size(),3);if(pageRows.isEmpty())return rollback();for(const auto &v:pageRows){if(v!=ops.at(i++))return rollback();}}
    for(auto it=checkpoints.begin();it!=checkpoints.end();++it)if(checkpoint(it.key())!=sequence(it.value().toString()))return rollback();
    QSqlQuery count(db_);
    if(!count.exec("SELECT COUNT(*) FROM checkpoints")||!count.next()||count.value(0).toLongLong()!=checkpoints.size())return rollback();
    count.finish();
    // Reject a concurrent in-place legacy writer rather than switching on a
    // different source than the exact file we verified.
    if(legacy.isOpen()){
        if(!legacy.seek(0)||legacy.readAll()!=legacyBytes)return rollback();
    }else if(QFileInfo::exists(path_))return rollback();
    if(!db_.commit())return rollback();
    return true;
}
bool LinkedTextJournal::verify() const {
    QSqlQuery q(db_);if(!q.exec("PRAGMA quick_check")||!q.next()||q.value(0).toString()!="ok")return fail("Journal integrity check failed");
    if(!q.exec("SELECT v FROM meta WHERE k='schema'")||!q.next()||q.value(0).toString()!="1")return fail("Unknown journal schema");
    if(!q.exec("SELECT v FROM meta WHERE k='generation'")||!q.next()||q.value(0).toString()!=QString::number(longText_)+":"+QString::number(replies_))return fail("Journal generation mismatch");
    if(!q.exec("SELECT v FROM meta WHERE k='legacyDigest'")||!q.next()||!validScope(q.value(0).toString()))return fail("Missing migration fingerprint");
    if(!q.exec("SELECT COUNT(*),COALESCE(MAX(seq),0),COALESCE(MIN(seq),0) FROM ops")||!q.next()||q.value(0).toLongLong()!=q.value(1).toLongLong()||
        (q.value(0).toLongLong()>0&&q.value(2).toLongLong()!=1)||cursor(q.value(1).toLongLong()).isEmpty())return fail("Journal sequence gap");
    if(!q.exec("SELECT scope,seq FROM checkpoints"))return fail("Checkpoint integrity check failed");
    while(q.next())if(!validScope(q.value(0).toString())||cursor(q.value(1).toLongLong()).isEmpty())return fail("Invalid checkpoint");
    return true;
}
bool LinkedTextJournal::migrationMarker() const{
    const auto marker=path_+".migrated";if(QFileInfo::exists(marker)){QFile f(marker);return f.open(QIODevice::ReadOnly)&&f.readAll()=="sqlite-v1";}
    // This can be the first open after a crash between final rename and
    // writing the marker; compare against the exact migrated input.
    QFile legacy(path_);QByteArray input;
    if(QFileInfo::exists(path_)){
        if(!legacy.open(QIODevice::ReadOnly)||legacy.size()>32*1024*1024)return fail("Legacy migration source unavailable");
        input=legacy.readAll();
    }
    const auto digest=QString::fromLatin1(QCryptographicHash::hash(input,QCryptographicHash::Sha256).toHex());
    QSqlQuery q(db_);if(!q.exec("SELECT v FROM meta WHERE k='legacyDigest'")||!q.next()||q.value(0).toString()!=digest)
        return fail("Legacy migration source changed; reconcile explicitly");
    q.finish();
    QSaveFile f(marker);f.setDirectWriteFallback(false);
    return f.open(QIODevice::WriteOnly)&&f.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)&&f.write("sqlite-v1")==9&&f.commit();
}
qint64 LinkedTextJournal::head() const{
    if(!healthy_)return -1;QSqlQuery q(db_);
    if(!q.exec("SELECT COALESCE(MAX(seq),0) FROM ops")||!q.next()){healthy_=false;fail("Journal head unavailable");return -1;}
    return q.value(0).toLongLong();
}
qint64 LinkedTextJournal::checkpoint(const QString &scope)const{
    if(!healthy_||!validScope(scope))return -1;QSqlQuery q(db_);q.prepare("SELECT seq FROM checkpoints WHERE scope=?");q.addBindValue(scope);
    if(!q.exec()){healthy_=false;fail("Journal checkpoint unavailable");return -1;}return q.next()?q.value(0).toLongLong():0;
}
QString LinkedTextJournal::cursor(qint64 n) {
    return n >= 0 && n <= 999999999999LL ? QStringLiteral("%1").arg(n, 12, 10, QLatin1Char('0')) : QString{};
}
qint64 LinkedTextJournal::sequence(const QString &value) {
    bool ok = false;
    const auto n = value.toLongLong(&ok);
    return ok && !value.isEmpty() && cursor(n) == value ? n : -1;
}
bool LinkedTextJournal::validScope(const QString &scope) {
    static const QRegularExpression hex(QStringLiteral("^[a-f0-9]{64}$"));
    return hex.match(scope).hasMatch();
}
bool LinkedTextJournal::blockCapture(const QString &message) {
    // Refuse to advertise a complete history after a capture gap. Preserve
    // the existing log; a durable marker makes recovery explicit across restarts.
    captureBlocked_ = true;
    error_ = message;
    QSaveFile marker(path_ + ".capture-failed");
    marker.setDirectWriteFallback(false);
    const QByteArray text("Source capture failed; inspect journal before resuming.");
    if (!QDir().mkpath(QFileInfo(path_).absolutePath()) || !marker.open(QIODevice::WriteOnly)
        || !marker.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || marker.write(text) != text.size() || !marker.commit())
        error_ += QStringLiteral("; recovery marker could not be persisted");
    return false;
}
bool LinkedTextJournal::envelope(const QJsonObject &op, qint64 expected) const {
    if (op.size() != 2 || sequence(op.value("id").toString()) != expected || expected <= 0) return false;
    if (op.value("skip") == QJsonValue(true)) return true;
    const auto row = op.value("row").toObject();
    const auto key = row.value("id").toString();
    // Detailed field checks are done by the PeerHub importer before any ACK.
    return op.value("row").isObject() && (row.size() == 10 || row.size() == 13 || row.size() == 17 || row.size() == 19 || (replies_&&row.size()==21)) && key.size() == 73
        && QJsonDocument(row).toJson(QJsonDocument::Compact).size() <= (longText_?2*1024*1024-4096:20*1024);
}

bool LinkedTextJournal::insert(qint64 n,const QJsonObject &op){
    QSqlQuery q(db_);q.prepare("INSERT INTO ops(seq,k,peer,row) VALUES (?,?,?,?)");q.addBindValue(n);
    const auto row=op.value("row").toObject();
    q.addBindValue(row.isEmpty()?QVariant{}:QVariant(row.value("id").toString()));
    q.addBindValue(row.isEmpty()?QVariant{}:QVariant(row.value("peer").toString()));
    q.addBindValue(row.isEmpty()?QVariant{}:QVariant(bytes(row)));return q.exec();
}
bool LinkedTextJournal::capacity() const{
    if(maxOperations_>0&&head()>maxOperations_)return fail("Journal operation capacity reached");
    if(maxBytes_>0){QSqlQuery q(db_);if(!q.exec("SELECT COALESCE(SUM(length(row)+40),0) FROM ops")||!q.next()||q.value(0).toLongLong()>maxBytes_)return fail("Journal byte capacity reached");}
    return healthy_;
}
bool LinkedTextJournal::capture(const QJsonArray &snapshot){
    return capture([&](const Apply &append){for(const auto &v:snapshot)if(!append(v.toObject()))return false;return true;});
}
bool LinkedTextJournal::capture(const Visit &visit){
    if(!healthy_)return false;if(captureBlocked_)return fail("Earlier source capture failed; journal recovery required");
    if(!visit||!db_.transaction())return blockCapture("Journal transaction unavailable");
    auto n=head();
    QSqlQuery latest(db_),redact(db_);latest.prepare("SELECT row FROM ops WHERE k=? ORDER BY seq DESC LIMIT 1");
    redact.prepare("UPDATE ops SET k=NULL,peer=NULL,row=NULL WHERE k=?");
    const auto append=[&](const QJsonObject &row){
        const auto key=row.value("id").toString();latest.bindValue(0,key);
        if(!latest.exec())return false;
        const bool same=latest.next()&&object(latest.value(0).toByteArray())==row;latest.finish();
        if(same)return true;
        const auto op=QJsonObject{{"id",cursor(n+1)},{"row",row}};
        if(!envelope(op,n+1)){fail("Invalid source history row");return false;}
        if(row.value("deleted").toBool()){redact.bindValue(0,key);if(!redact.exec())return false;}
        return insert(++n,op);
    };
    if(n<0||!visit(append)||!capacity()||!db_.commit()){db_.rollback();return blockCapture(error_.isEmpty()?"Journal capture failed":error_);}
    error_.clear();return true;
}
bool LinkedTextJournal::redact(const QString &peer,const QString &record){
    if(!healthy_)return false;QSqlQuery q(db_);q.prepare(record.isEmpty()?"UPDATE ops SET k=NULL,peer=NULL,row=NULL WHERE peer=?":"UPDATE ops SET k=NULL,peer=NULL,row=NULL WHERE peer=? AND k=?");
    q.addBindValue(peer);if(!record.isEmpty())q.addBindValue(record);
    return q.exec()||fail("Journal redaction commit failed");
}
QJsonArray LinkedTextJournal::page(qint64 after,qint64 through,int limit)const{
    QJsonArray result;if(!healthy_||after<0||through<after||through>head()||limit<=0)return result;
    const auto expected=qMin<qint64>(through-after,qMin(3,limit));
    QSqlQuery q(db_);q.setForwardOnly(true);q.prepare("SELECT seq,k,peer,row FROM ops WHERE seq>? AND seq<=? ORDER BY seq LIMIT ?");q.addBindValue(after);q.addBindValue(through);q.addBindValue(qMin(3,limit));
    if(!q.exec()){healthy_=false;fail("Journal page failed");return {};}
    while(q.next()){
        const auto n=q.value(0).toLongLong();QJsonObject op{{"id",cursor(n)}};
        if(q.value(3).isNull())op["skip"]=true;else {const auto row=object(q.value(3).toByteArray());
            if(row.value("id").toString()!=q.value(1).toString()||row.value("peer").toString()!=q.value(2).toString()){healthy_=false;fail("Corrupt journal row index");return {};}op["row"]=row;}
        if(!envelope(op,++after)){healthy_=false;fail("Corrupt journal page");return {};}result.append(op);
    }
    if(q.lastError().isValid()||result.size()!=expected){healthy_=false;fail("Journal page incomplete");return {};}
    return result;
}
bool LinkedTextJournal::checkpointWrite(const QString &scope,qint64 n){
    QSqlQuery q(db_);q.prepare("INSERT INTO checkpoints(scope,seq) VALUES (?,?) ON CONFLICT(scope) DO UPDATE SET seq=excluded.seq WHERE excluded.seq>checkpoints.seq");q.addBindValue(scope);q.addBindValue(n);
    return q.exec()||fail("Checkpoint commit failed");
}
bool LinkedTextJournal::receive(const QString &scope, const QJsonArray &operations, const Apply &apply) {
    if (!healthy_ || !validScope(scope) || operations.size() > 3 || !apply) return fail(QStringLiteral("Invalid receive page"));
    auto have = checkpoint(scope);
    if(have<0)return fail(QStringLiteral("Checkpoint unavailable"));
    auto previous = qint64(-1);
    // Validate ordering and gaps before any history writes.
    for (const auto &value : operations) {
        const auto op = value.toObject();
        const auto n = sequence(op.value("id").toString());
        if (!envelope(op, n) || (previous < 0 ? n > have+1 : n != previous+1))
            return fail(QStringLiteral("Invalid or noncontiguous operation"));
        previous = n;
    }
    for (const auto &value : operations) {
        const auto op = value.toObject();
        const auto n = sequence(op.value("id").toString());
        if (n <= have) continue;
        // A successful history commit followed by a failed checkpoint can be
        // replayed idempotently, because the history key is stable.
        if (op.value("skip") != QJsonValue(true) && !apply(op.value("row").toObject()))
            return fail(QStringLiteral("History operation was not committed (capacity or disk error)"));
        if (!checkpointWrite(scope,n)) return false;
        have = n;
    }
    return true;
}
