#include "trusteddeviceaccess.h"
#include "windowstaskreminders.h"
#include "taskstore.h"
#include "deviceschedule.h"
#include "linkedschedules.h"
#include "devicecompanion.h"
#include "linkedclipboard.h"
#include "presenterhost.h"
#include "windowsdriversetup.h"
#include "presenterlink.h"
#include "localpairing.h"
#include "localtasksync.h"
#include "accountclient.h"
#include "accountbackup.h"
#include "attachments.h"
#include "localtransfers.h"
#include "devicehost.h"
#include "sharedavatar.h"
#include "invites.h"
#include "notices.h"
#include "peerhub.h"
#include "linkedtextjournal.h"
#include "accountidentityindex.h"
#include "transportsecurity.h"
#include "preferences.h"
#include "preferencestranslator.h"
#include "roomhub.h"
#include "voiceclient.h"

#include <QAction>
#include <QCoreApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QDebug>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLockFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QSettings>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QGuiApplication>
#include <QImage>
#include <QInputMethodEvent>
#include <QMetaEnum>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QSet>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif
#ifdef Q_OS_WIN
#include <QApplication>
#include <QIcon>
#include <QMenu>
#include <QMessageBox>
#include "windowcaption_windows.h"
#include <QSystemTrayIcon>
#include <QQuickImageProvider>
#include <QRegularExpression>
#include <qt_windows.h>
#include <shellapi.h>
#endif
#include <QUrl>

#include <algorithm>
#include <memory>

namespace {
#ifdef Q_OS_ANDROID
// Android recreates the native surface independently of application state.
// Never retain a graphics resource or dismiss the Activity to recover. Request
// a frame on exposure/surface creation, plus bounded retries on activation.
class AndroidWindowResume final : public QObject {
public:
    explicit AndroidWindowResume(QQuickWindow *window) : QObject(window), window_(window) {
        window_->installEventFilter(this);
        retry_.setInterval(100);
        connect(&retry_, &QTimer::timeout, this, [this] {
            if (QGuiApplication::applicationState() != Qt::ApplicationActive || !remaining_--) {
                retry_.stop();
                return;
            }
            if (window_->isExposed()) window_->requestUpdate();
        });
        connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive) refresh();
            else retry_.stop();
        });
        connect(window_, &QQuickWindow::frameSwapped, this, [this] { retry_.stop(); }, Qt::QueuedConnection);
    }
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == window_ && (event->type() == QEvent::Expose ||
            (event->type() == QEvent::PlatformSurface &&
             static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated)))
            QTimer::singleShot(0, this, [this] { refresh(); });
        return QObject::eventFilter(watched, event);
    }
private:
    void refresh() {
        if (QGuiApplication::applicationState() != Qt::ApplicationActive) return;
        remaining_ = 20;
        if (window_->isExposed()) window_->requestUpdate();
        retry_.start();
    }
    QQuickWindow *window_;
    QTimer retry_;
    int remaining_ = 0;
};
#endif
#ifdef Q_OS_WIN
// Resolve by association, not by opening any peer-supplied path. The file name
// here is always synthetic and USEFILEATTRIBUTES avoids file or network IO.
class LinkedStorageIconProvider final : public QQuickImageProvider {
public:
    LinkedStorageIconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override {
        const bool folder = id == QStringLiteral("folder");
        QString name = folder ? QStringLiteral("folder") : QStringLiteral("nearline-item");
        if (!folder && id.startsWith(QStringLiteral("file/"))) {
            const auto ext = id.mid(5);
            static const QRegularExpression allowed(QStringLiteral("^[a-zA-Z0-9_+-]{1,16}$"));
            if (allowed.match(ext).hasMatch()) name += QLatin1Char('.') + ext;
        }
        SHFILEINFOW info{};
        const auto flags = SHGFI_ICON | SHGFI_USEFILEATTRIBUTES
            | (requestedSize.width() >= 32 ? SHGFI_LARGEICON : SHGFI_SMALLICON);
        if (!SHGetFileInfoW(reinterpret_cast<LPCWSTR>(name.utf16()),
                            folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL,
                            &info, sizeof(info), flags) || !info.hIcon) return {};
        const auto image = QImage::fromHICON(info.hIcon);
        DestroyIcon(info.hIcon);
        if (size) *size = image.size();
        return image;
    }
};
#endif

#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
// This endpoint accepts only a fixed-size, argument-free request to activate the
// existing window. In particular it cannot open URLs, files or room invites.
constexpr char activationRequest = 'A';
constexpr char activationReply = 'K';

QString activationEndpoint(const QString &profilePath) {
    auto absolutePath = QDir(profilePath).canonicalPath();
    if (absolutePath.isEmpty()) absolutePath = QDir(profilePath).absolutePath();
#ifdef Q_OS_WIN
    absolutePath = absolutePath.toCaseFolded();
#endif
    // Stay below Unix socket path limits and separate accounts/profiles.
    const auto hash = QCryptographicHash::hash(absolutePath.toUtf8(), QCryptographicHash::Sha256);
    return QStringLiteral("nearline-activate-") + QString::fromLatin1(hash.toHex().left(40));
}

bool requestActivation(const QString &endpoint, const QLockFile &owner) {
    QLocalSocket socket;
    socket.connectToServer(endpoint);
    if (!socket.waitForConnected(120)) return false;
#ifdef Q_OS_WIN
    // Windows normally lets the process launched by the user transfer its
    // foreground permission. Never grant it to every process on the desktop.
    qint64 pid = 0;
    QString hostname, application;
    if (owner.getLockInfo(&pid, &hostname, &application) && pid > 0)
        ::AllowSetForegroundWindow(static_cast<DWORD>(pid));
#else
    Q_UNUSED(owner);
#endif
    if (socket.write(&activationRequest, 1) != 1) return false;
    socket.flush();
    if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(500)) return false;
    return socket.read(1) == QByteArray(1, activationReply);
}

void showExistingWindow(QQuickWindow *window) {
    if (window->windowStates().testFlag(Qt::WindowMinimized))
        window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
    if (!window->isVisible()) window->show();
    window->raise();
    window->requestActivate();
}

void startActivationServer(QLocalServer &server, const QString &endpoint, QQuickWindow *window) {
    server.setSocketOptions(QLocalServer::UserAccessOption);
    server.setMaxPendingConnections(4);
    // Only the profile lock owner can start (or clean up) the endpoint. Unix
    // socket files sometimes survive a crash; a restart must recover them.
    if (!server.listen(endpoint)) {
#ifdef Q_OS_UNIX
        if (server.serverError() == QAbstractSocket::AddressInUseError) {
            QLocalSocket probe;
            probe.connectToServer(endpoint);
            if (!probe.waitForConnected(100) && probe.error() == QLocalSocket::ConnectionRefusedError) {
                QLocalServer::removeServer(endpoint);
                server.listen(endpoint);
            }
        }
#endif
        if (!server.isListening()) {
            qWarning().noquote() << "Nearline window activation unavailable:" << server.errorString();
            return;
        }
    }
    QObject::connect(&server, &QLocalServer::newConnection, window, [&server, window] {
        while (server.hasPendingConnections()) {
            auto *socket = server.nextPendingConnection();
            if (!socket) continue;
            socket->setReadBufferSize(2);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(750, socket, [socket] { socket->abort(); socket->deleteLater(); });
            const auto activate = [window, socket] {
                if (socket->readAll() != QByteArray(1, activationRequest)) {
                    socket->abort();
                    return;
                }
                showExistingWindow(window);
                socket->write(&activationReply, 1);
                socket->flush();
                socket->disconnectFromServer();
            };
            QObject::connect(socket, &QLocalSocket::readyRead, window, activate);
            if (socket->bytesAvailable()) activate();
        }
    });
}
#endif
// Only synthetic disposable data. This probe is invoked explicitly by the
// packaged-app smoke tests, even when account sync is default-off.
bool indexedStorageProbe() {
    auto fail=[](const QString &stage,const QString &detail=QString{}){
        qWarning().noquote()<<"Nearline SQL probe failed:"<<stage<<detail;
        return false;
    };
    if(!QSqlDatabase::isDriverAvailable("QSQLITE"))
        return fail("QSQLITE plugin unavailable",QSqlDatabase::drivers().join(","));
#ifdef Q_OS_ANDROID
    // Exercise the same private app-data filesystem as the real journal,
    // not Android's global temporary directory (which may be inaccessible).
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if(root.isEmpty()||!QDir().mkpath(root))return fail("app-private data directory unavailable");
    QTemporaryDir dir(QDir(root).filePath("indexed-storage-probe-XXXXXX"));
#else
    QTemporaryDir dir;
#endif
    if(!dir.isValid())return fail("temporary synthetic directory unavailable",dir.errorString());
    auto write=[](const QString &path,const QByteArray &bytes){QFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size();};
    auto read=[](const QString &path){QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};};
    const QString peer="00000000-0000-4000-8000-000000000101",mid="00000000-0000-4000-8000-000000000201",scope(64,'a');
    const QJsonObject row{{"id",peer+mid+"0"},{"peer",peer},{"message",mid},{"name","Fixture"},{"outgoing",false},
        {"text","legacy synthetic message"},{"deleted",false},{"read",false},{"at","1790000000000"},{"revision",0}};
    const QJsonObject operation{{"id",LinkedTextJournal::cursor(1)},{"row",row}};
    const auto legacy=QJsonDocument(QJsonObject{{"version",2},{"operations",QJsonArray{operation}},{"checkpoints",QJsonObject{{scope,LinkedTextJournal::cursor(1)}}}}).toJson(QJsonDocument::Compact);
    const auto journal=dir.filePath("journal.json");if(!write(journal,legacy))return fail("write legacy journal");
    {
        LinkedTextJournal storage(journal);if(!storage.healthy()||storage.head()!=1||storage.checkpoint(scope)!=1)return fail("open and migrate legacy journal",storage.lastError());
        const auto page=storage.page(0,1,1);if(page.size()!=1||page.first().toObject()!=operation)return fail("read migrated journal");
        auto edited=row;edited["text"]="new synthetic message";edited["revision"]=1;
        if(!storage.capture({edited})||storage.head()!=2||read(journal)!=legacy)return fail("journal write and legacy preservation",storage.lastError());
    }
    {LinkedTextJournal storage(journal);if(!storage.healthy()||storage.head()!=2||storage.checkpoint(scope)!=1||read(journal)!=legacy)return fail("journal reopen",storage.lastError());}
    using namespace NearlineAccountIdentity;
    const Device owner{QStringLiteral("00000000-0000-4000-8000-000000000010"),QByteArray(32,'p')};
    const Observation observation{owner,peer,QByteArray(32,'r'),mid,false,principal(owner),{}, {},true};
    const auto key=recordKey(owner.id,peer,mid,false);
    QJsonObject identity;
    {Index seed(dir.filePath("seed.json"));if(!seed.healthy()||!seed.observe(observation))return fail("identity seed",seed.lastError());identity=seed.entry(key);}
    const auto oldIndex=QJsonDocument(QJsonObject{{"version",1},{"records",QJsonObject{{key,identity}}}}).toJson(QJsonDocument::Compact);
    const auto index=dir.filePath("legacy-index.json");if(identity.isEmpty()||!write(index,oldIndex))return fail("write legacy identity fixture");
    {Index migrated(index);if(!migrated.healthy()||migrated.entry(key)!=identity||read(index)!=oldIndex)return fail("identity migration",migrated.lastError());}
    {Index reopened(index);if(!reopened.healthy()||reopened.entry(key)!=identity)return fail("identity reopen",reopened.lastError());}
    // Simulate an obstructed migration destination, not actual device-wide ENOSPC.
    const auto blocked=dir.filePath("blocked.json");if(!write(blocked,legacy)||!QDir().mkpath(blocked+".sqlite3.migrating"))return fail("create blocked staging fixture");
    if(!write(QDir(blocked+".sqlite3.migrating").filePath("obstruction"),"fixture"))return fail("write staging obstruction");
    {LinkedTextJournal failed(blocked);if(failed.healthy()||read(blocked)!=legacy)return fail("blocked migration must fail closed",failed.lastError());}
    return true;
}
QString firstOnlinePeer(const PeerHub &hub) {
    for (const auto &row : hub.peers()) {
        const auto peer = row.toMap();
        if (peer.value(QStringLiteral("online")).toBool())
            return peer.value(QStringLiteral("id")).toString();
    }
    return {};
}
}

int main(int argc, char **argv) {
#ifdef Q_OS_ANDROID
    qputenv("ANDROID_OPENSSL_SUFFIX", "_3");
    // Use Qt Quick's single-threaded render loop on Android to avoid a
    // renderer racing a SurfaceView teardown while the Activity is paused.
    // Respect an explicitly configured render loop for diagnostic builds.
    if (!qEnvironmentVariableIsSet("QSG_RENDER_LOOP")) qputenv("QSG_RENDER_LOOP", "basic");
#endif
#ifdef Q_OS_WIN
    QApplication app(argc, argv);
#else
    QGuiApplication app(argc, argv);
#endif
    const auto args = app.arguments();
    if(args.contains(QStringLiteral("--smoke"))&&args.contains(QStringLiteral("--sql-storage-preview"))){
        const bool ok=indexedStorageProbe();qInfo("Nearline indexed storage %s",ok?"ready":"unavailable");return ok?0:254;
    }
#ifdef Q_OS_ANDROID
    if(QJniObject::callStaticMethod<jboolean>("com/saeed/nearlinechat/NearlineActivity","consumeIndexedStorageProbe","()Z")){
        const bool ok=indexedStorageProbe();qInfo("Nearline indexed storage %s",ok?"ready":"unavailable");
    }
#endif

    const bool startInTray = args.contains(QStringLiteral("--start-in-tray"));
    const int captureArg = args.indexOf(QStringLiteral("--capture"));
    const bool capture = captureArg >= 0;
    const bool smoke = args.contains(QStringLiteral("--smoke"));
    const bool schedulePreview = smoke && args.contains(QStringLiteral("--device-schedule-preview"));
    const bool linkedSchedulePreview = smoke && args.contains(QStringLiteral("--linked-schedule-preview"));
    const bool appearancePreview = smoke && args.contains(QStringLiteral("--appearance-preview"));
    const bool persianRoomPreview = smoke && args.contains(QStringLiteral("--persian-room-preview"));
    const bool chatLayoutSmoke = smoke && args.contains(QStringLiteral("--chat-layout-preview"));
    const bool chatMovePreview = smoke && args.contains(QStringLiteral("--chat-move-preview"));
    const bool accountUiPreview = smoke && args.contains(QStringLiteral("--account-ui-preview"));
    const bool unifiedChatPreview = smoke && args.contains(QStringLiteral("--unified-chat-preview"));
    const bool profilePreview = capture && args.contains(QStringLiteral("--profile-preview"));
    const bool fileDropPreview = smoke && args.contains(QStringLiteral("--file-drop-preview"));
    const bool saveAsPreview = smoke && args.contains(QStringLiteral("--save-as-preview"));
    const bool desktopRoomPreview = (capture || smoke) && args.contains(QStringLiteral("--desktop-room-preview"));
    const bool roomPreview = desktopRoomPreview || fileDropPreview
        || ((capture || smoke) && args.contains(QStringLiteral("--room-preview")));
    const bool invitePreview = (capture || smoke) && args.contains(QStringLiteral("--invite-preview"));
    QCoreApplication::setOrganizationName(QStringLiteral("SaeedSamples"));
    // These fixtures assert particular strings or set and persist a test
    // locale. Keep them out of the shared preview profile and each other.
    QCoreApplication::setApplicationName(appearancePreview ? QStringLiteral("NearlineChatAppearanceTest")
        : persianRoomPreview ? QStringLiteral("NearlineChatPersianRoomTest")
        : unifiedChatPreview ? QStringLiteral("NearlineChatUnifiedTest")
        : chatMovePreview ? QStringLiteral("NearlineChatMoveTest")
        : chatLayoutSmoke ? QStringLiteral("NearlineChatLayoutTest")
        : (capture || smoke ? QStringLiteral("NearlineChatPreview") : QStringLiteral("NearlineChat")));
    QCoreApplication::setApplicationVersion(QStringLiteral(NEARLINE_APP_VERSION));
#ifdef Q_OS_WIN
    if (args.value(1) == QStringLiteral("--windows-todo-reminder"))
        return args.size() == 2 ? WindowsTaskReminders::notifyIfDue() : 1;
#endif
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    // All portable copies under one OS user share the persisted Nearby
    // identity and chat files, so only one live desktop owner is safe.
    std::unique_ptr<QLockFile> profileOwner;
    QLocalServer activationServer; // Destroyed before releasing the profile lock.
    QString activationName;
    const int activationPreviewArg = smoke ? args.indexOf(QStringLiteral("--desktop-activation-preview")) : -1;
    const bool activationPreview = activationPreviewArg >= 0;
    const QString previewDirectory = activationPreview ? args.value(activationPreviewArg + 1) : QString();
    const QString previewVisibility = activationPreview ? args.value(activationPreviewArg + 2) : QString();
    if (activationPreview && (!QDir::isAbsolutePath(previewDirectory) || !QDir(previewDirectory).exists()
        || (previewVisibility != QStringLiteral("hidden") && previewVisibility != QStringLiteral("minimized"))))
        return 22;
    if (!(capture || smoke) || activationPreview) {
        const auto dataPath = activationPreview ? previewDirectory
            : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (!dataPath.isEmpty() && QDir().mkpath(dataPath)) {
            profileOwner = std::make_unique<QLockFile>(QDir(dataPath).filePath(QStringLiteral("nearline-desktop.lock")));
            profileOwner->setStaleLockTime(0);
            activationName = activationEndpoint(dataPath);
        }
        bool acquired = profileOwner && profileOwner->tryLock(0);
        if (!acquired && profileOwner && profileOwner->error() == QLockFile::LockFailedError) {
            QElapsedTimer retry;
            retry.start();
            do {
                if (startInTray || requestActivation(activationName, *profileOwner)) return 0;
                // The old instance can quit while we're waiting, or a fresh
                // owner can still be loading its QML window. Don't start a
                // second live owner in either case.
                acquired = profileOwner->tryLock(0);
                if (acquired || profileOwner->error() != QLockFile::LockFailedError) break;
                QThread::msleep(40);
            } while (retry.elapsed() < 2500);
        }
        if (!acquired) {
            const bool busy = profileOwner && profileOwner->error() == QLockFile::LockFailedError;
            const auto reason = busy
                ? QObject::tr("Nearline is already open for this user, but the window could not be activated. Check the taskbar or choose Open Nearline in the system tray.")
                : QObject::tr("Nearline could not open the local profile for safe writing.");
#ifdef Q_OS_WIN
            if (!activationPreview) QMessageBox::information(nullptr, QObject::tr("Nearline Chat"), reason);
            else qWarning().noquote() << reason;
#else
            qWarning().noquote() << reason;
#endif
            return busy ? 6 : 7;
        }
    }
#endif
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    AccountBackup accountBackup(capture || smoke ? QString() : AccountBackup::restoreOnStartup());

    PeerHub::DiscoveryOptions options;
    PeerHub::DiscoveryOptions companionOptions, movePeerOptions;
    if (capture || smoke) {
        QUdpSocket left, right;
        if (!left.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress)
            || !right.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress)) return 3;
        options.bindPort = left.localPort();
        companionOptions.bindPort = right.localPort();
        options.loopbackTargets = {companionOptions.bindPort};
        companionOptions.loopbackTargets = {options.bindPort};
        options.heartbeatMs = companionOptions.heartbeatMs = 80;
        options.savePreferences = unifiedChatPreview;
        companionOptions.savePreferences = false;
        if(chatMovePreview){
            QUdpSocket third;
            if(!third.bind(QHostAddress::LocalHost,0,QUdpSocket::DontShareAddress))return 3;
            movePeerOptions.bindPort=third.localPort();movePeerOptions.loopbackTargets={options.bindPort};
            movePeerOptions.heartbeatMs=80;movePeerOptions.savePreferences=false;
            options.loopbackTargets.append(movePeerOptions.bindPort);
        }
    }
    PeerHub mesh(options);
#if defined(Q_OS_ANDROID)
    // The packaged-app check verifies the shipped TLS backend and writable
    // app-private identity, not merely that the Activity process stays alive.
    if (!NearlineSecurity::deviceFingerprint().isEmpty())
        qInfo("Nearline secure transport ready");
    else
        qWarning("Nearline secure transport unavailable");
#endif
    LocalTransfers localTransfers(&mesh, {}, !(capture || smoke));
    std::unique_ptr<PeerHub> previewPeer, movePreviewPeer;
    if (capture || smoke) {
        if (chatMovePreview) mesh.setDisplayName(QStringLiteral("Move fixture"));
        else if (unifiedChatPreview) mesh.setDisplayName(QStringLiteral("Fixture PC"));
        else if (appearancePreview) mesh.setDisplayName(QStringLiteral("مینا — Mina"));
        else if (saveAsPreview || invitePreview || schedulePreview) mesh.setDisplayName(QStringLiteral("Alex"));
        else if ((capture && !profilePreview) || roomPreview) mesh.setDisplayName(QStringLiteral("Saeed"));
        previewPeer = std::make_unique<PeerHub>(companionOptions);
        previewPeer->setDisplayName(QStringLiteral("Mina"));
        if(chatMovePreview){movePreviewPeer=std::make_unique<PeerHub>(movePeerOptions);movePreviewPeer->setDisplayName(QStringLiteral("Reorder target"));}
    }
    Preferences preferences;
    RoomHub rooms(roomPreview);
    if (!(capture || smoke) && !mesh.displayName().isEmpty())
        rooms.restoreRooms(mesh.displayName());
    const auto updateAvatar = [&] {
        const auto jpeg = preferences.profilePhotoShared()
            ? SharedAvatar::fromLocalPng(preferences.profilePhoto()) : QByteArray();
        mesh.setSharedProfilePhoto(jpeg);
    };
    QObject::connect(&mesh, &PeerHub::effectiveProfileChanged, &rooms, [&] {
        rooms.setSharedProfilePhoto(mesh.effectiveProfilePhoto());
        rooms.setDisplayName(mesh.displayName());
    });
    QObject::connect(&preferences, &Preferences::profilePhotoChanged, &mesh, updateAvatar);
    QObject::connect(&preferences, &Preferences::profilePhotoSharedChanged, &mesh, updateAvatar);
    if (!(capture || smoke)) updateAvatar();
    DeviceHost deviceHost(roomPreview);
    QObject::connect(&deviceHost, &DeviceHost::started, &rooms, [&] {
        const auto room = deviceHost.room();
        if (rooms.join(QUrl(deviceHost.address()), room, deviceHost.key(), mesh.displayName()))
            rooms.active()->setRoomOwnerKey(deviceHost.ownerKey());
        else
            deviceHost.abortNewRoom(room, rooms.statusText());
    });
    VoiceClient voice;
    Invites invites;
    Notices notices;
    if (!(capture || smoke)) {
        const auto refreshDeliveryProfile = [&] { notices.setDeliveryProfileReady(!mesh.displayName().isEmpty()); };
        QObject::connect(&mesh, &PeerHub::displayNameChanged, &notices, refreshDeliveryProfile);
        refreshDeliveryProfile();
    }
    Attachments attachments;
    const auto accountDirectory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    AccountClient accountClient((capture || smoke || accountDirectory.isEmpty()) ? QString()
        : QDir(accountDirectory).filePath(QStringLiteral("linked-account")),
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
        QStringLiteral("phone"),
#else
        QStringLiteral("pc"),
#endif
        QCoreApplication::applicationVersion());
    // Keep old account data on disk but stop network sync. Nearby linking
    // and device operations no longer depend on this service.
    accountClient.setSyncEnabled(false);

    voice.setRelay(rooms.active());
    QObject::connect(&rooms, &RoomHub::activeChanged, &voice, [&] { voice.setRelay(rooms.active()); });
    const auto notifyMessage = [&](const QString &roomId, const QString &roomName,
                                   const QString &sender, const QString &payloadKind, const QString &body = {},
                                   const QString &messageKey = {}, bool fullPreview = false,
                                   bool system = true) {
        const auto kind = payloadKind == QStringLiteral("text") ? QStringLiteral("message") : payloadKind;
        const auto title = kind == QStringLiteral("voice") ? QObject::tr("Voice note from %1").arg(sender)
            : kind == QStringLiteral("file") ? QObject::tr("File from %1").arg(sender)
            : kind == QStringLiteral("shared-request") ? QObject::tr("%1 requested a shared file").arg(sender)
            : kind == QStringLiteral("shared-offer") ? QObject::tr("%1 offered a shared file").arg(sender)
            : QObject::tr("Message from %1").arg(sender);
        const auto preview = body.trimmed().isEmpty() ? roomName : body;
        notices.post(kind.startsWith(QStringLiteral("shared-")) ? QStringLiteral("file") : kind,
                     title, preview, roomId, system, messageKey, fullPreview);
    };
    const auto linkedNoticeKey = [&](const QString &sender, const QString &id) {
        return QStringLiteral("account:") + accountClient.accountId() + ':' + sender + ':' + id;
    };
    QObject::connect(&accountClient, &AccountClient::receivedMessage, &notices, [&](const QVariantMap &msg) {
        const auto from = msg.value(QStringLiteral("from_account")).toString();
        if (preferences.conversationMuted(QStringLiteral("account:") + from)) return;
        const auto sender = msg.value(QStringLiteral("from_name")).toString();
        const auto kind = msg.value(QStringLiteral("kind")).toString();
        notifyMessage({}, QObject::tr("Linked account"), sender.isEmpty() ? QObject::tr("a contact") : sender,
                      kind, msg.value(kind == QStringLiteral("text") ? "text" : "filename").toString(),
                      linkedNoticeKey(from, msg.value("id").toString()), true, notices.directMessageAlerts());
    });
    QObject::connect(&accountClient, &AccountClient::receivedMessageRead, &notices,
                     [&](const QString &from, const QString &id) { notices.dismissMessage(linkedNoticeKey(from, id)); });
    QObject::connect(&accountClient, &AccountClient::deliveryFailed, &notices, [&](const QString &, const QString &) {
        notices.post(QStringLiteral("connection"), QObject::tr("Delivery timed out"),
                     QObject::tr("Open the linked conversation to retry."), {}, true);
    });
    QObject::connect(&mesh, &PeerHub::incomingMessageDetail, &notices,
                     [&](const auto &peer, const auto &name, const auto &kind, const auto &body) {
        if (!preferences.conversationMuted(QStringLiteral("peer:") + peer))
            notifyMessage({}, QObject::tr("Nearby"), name, kind, body, {}, true, notices.directMessageAlerts());
    });
    QObject::connect(&mesh, &PeerHub::deliveryFailed, &notices, [&](const auto &name) {
        notices.post(QStringLiteral("connection"), QObject::tr("Message not delivered"),
            QObject::tr("Check the connection to %1.").arg(name), {}, true);
    });
    QObject::connect(&rooms, &RoomHub::incomingMessage, &notices,
                     [&](const auto &roomId, const auto &title, const auto &name, const auto &kind) {
        if (kind.startsWith(QStringLiteral("shared-"))) notifyMessage(roomId, title, name, kind);
    });
    QObject::connect(&rooms, &RoomHub::incomingMessageDetail, &notices,
                     [&](const auto &roomId, const auto &title, const auto &peer, const auto &name,
                         const auto &kind, const auto &body) {
        if (peer != QStringLiteral("@room")
            && preferences.conversationMuted(QStringLiteral("roomPeer:") + roomId + ':' + peer)) return;
        const bool alert = peer == QStringLiteral("@room")
            ? notices.roomMentionAlerts() && kind == QStringLiteral("text")
                && RoomHub::mentionsName(body, mesh.displayName())
            : notices.directMessageAlerts();
        notifyMessage(roomId, title, name, kind, body, {}, true, alert);
    });
    QSet<QString> offlineRooms;
    QObject::connect(&rooms, &RoomHub::connectionChanged, &notices, [&](const auto &id, const auto &room, const auto &state) {
        if (state == QStringLiteral("offline")) {
            offlineRooms.insert(id);
            if (offlineRooms.size() > 64) offlineRooms.erase(offlineRooms.begin());
        } else if (state == QStringLiteral("online") && offlineRooms.remove(id)) {
            if (preferences.notifyHostOnline())
                notices.post("host-online", QObject::tr("%1 is back online").arg(room),
                             QObject::tr("The room is available again."), id, true);
        } else if (state == QStringLiteral("retrying")) notices.post("connection", QObject::tr("Connection interrupted"),
            QObject::tr("Reconnecting to %1.").arg(room), id, true);
        else if (state == QStringLiteral("rejected")) notices.post("connection", QObject::tr("Could not join %1").arg(room),
            QObject::tr("Check the address and invite key."), id, true);
        else if (state == QStringLiteral("online")) notices.post("room", QObject::tr("Connected to %1").arg(room), {}, id);
    });
    QObject::connect(&rooms, &RoomHub::memberPresenceChanged, &notices,
        [&](const auto &id, const auto &room, const auto &person, bool online) {
            notices.post("room", online ? QObject::tr("%1 came online").arg(person) :
                QObject::tr("%1 went offline").arg(person), room, id);
        });
    QObject::connect(&rooms, &RoomHub::incomingCall, &notices,
        [&](const auto &id, const auto &room, const auto &person) {
            notices.post("call", QObject::tr("Incoming call from %1").arg(person), room, id, true);
        });
    QObject::connect(&rooms, &RoomHub::groupCallStarted, &notices,
        [&](const auto &id, const auto &room) {
            notices.post("room", QObject::tr("Group call started"), room, id, true);
        });
    QString lastVoiceState, lastVoiceNotice;
    QObject::connect(&voice, &VoiceClient::changed, &notices, [&] {
        const auto state = voice.state();
        const auto note = voice.statusText();
        if (lastVoiceState == QStringLiteral("incoming") && state != lastVoiceState)
            notices.clearIncomingCallAlert();
        if (state == QStringLiteral("active") && lastVoiceState != state)
            notices.post("room", voice.videoCall() ? QObject::tr("Video call connected")
                                                       : QObject::tr("Voice call connected"), {});
        if (state == QStringLiteral("idle") && !note.isEmpty() && note != lastVoiceNotice)
            notices.post("room", QObject::tr("Voice call"), note);
        lastVoiceState = state;
        lastVoiceNotice = note;
    });
    QAction quitNearlineAction;
    bool quitting = false;
    PreferencesTranslator translator;
    TaskStore privateTaskStore(&accountClient);
    WindowsTaskReminders windowsTaskReminders(!(capture || smoke));
    const auto scheduleBase = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const auto scheduleFixture = schedulePreview || linkedSchedulePreview ? std::make_unique<QTemporaryDir>() : nullptr;
    DeviceSchedule deviceSchedule(scheduleFixture && scheduleFixture->isValid()
        ? scheduleFixture->filePath(QStringLiteral("device-schedules-fixture.json"))
        : scheduleBase.isEmpty() || capture || smoke ? QString()
        : QDir(scheduleBase).filePath(QStringLiteral("local-device-schedules.json")));
    QTimer privateTaskReminders;
#ifdef Q_OS_ANDROID
    // Android owns the delivery ledger when the alarm bridge is available.
    // The fallback timer is never active at the same time as that ledger.
    constexpr auto androidTaskAlarm = "com/saeed/nearlinechat/NearlineTaskAlarm";
    bool nativeTaskReminders = false;
    QString nativeTaskReminderPath;
    const auto configureTaskAlarm = [&] {
        const auto ctx = QNativeInterface::QAndroidApplication::context();
        nativeTaskReminders = ctx.isValid()
            && QJniObject::callStaticMethod<jboolean>(androidTaskAlarm, "configure",
                "(Landroid/content/Context;Ljava/lang/String;Z)Z", ctx.object<jobject>(),
                QJniObject::fromString(nativeTaskReminderPath).object<jstring>(),
                jboolean(!quitting && notices.enabled() && notices.systemAlerts()));
    };
    const auto refreshTaskAlarm = [&] {
        const auto ctx = QNativeInterface::QAndroidApplication::context();
        if (nativeTaskReminders && ctx.isValid())
            QJniObject::callStaticMethod<void>(androidTaskAlarm, "changed", "(Landroid/content/Context;)V",
                ctx.object<jobject>());
    };
    if (!(capture || smoke)) {
        nativeTaskReminderPath = privateTaskStore.prepareSystemReminderStore();
        configureTaskAlarm();
        if (nativeTaskReminders) qInfo("Nearline Android task alarm ready");
        else qWarning("Nearline Android task alarm unavailable");
        QObject::connect(&privateTaskStore, &TaskStore::changed, &notices, refreshTaskAlarm);
        QObject::connect(&notices, &Notices::enabledChanged, &privateTaskStore, configureTaskAlarm);
        QObject::connect(&notices, &Notices::systemAlertsChanged, &privateTaskStore, configureTaskAlarm);
        QObject::connect(&app, &QGuiApplication::applicationStateChanged, &privateTaskStore,
            [&](Qt::ApplicationState state) { if (state == Qt::ApplicationActive) refreshTaskAlarm(); });
    }
#endif
    const auto checkTaskReminders = [&] {
        if (!notices.enabled()) return;
        const auto now = QDateTime::currentMSecsSinceEpoch();
#ifdef Q_OS_ANDROID
        const auto ctx = QNativeInterface::QAndroidApplication::context();
        if (nativeTaskReminders && ctx.isValid() && notices.systemAlerts()
            && notices.deliveryNotificationsAllowed()) {
            QJniObject::callStaticMethod<void>(androidTaskAlarm, "tick", "(Landroid/content/Context;)V",
                ctx.object<jobject>());
            return;
        }
        // If Android system alerts are disabled or denied, keep in-app reminders.
        // Consume an already-posted OS occurrence without showing it again.
        const auto due = privateTaskStore.takeDueReminders(now, [&](const QString &id, qint64 at) {
            return ctx.isValid() && QJniObject::callStaticMethod<jboolean>(androidTaskAlarm, "wasDelivered",
                "(Landroid/content/Context;Ljava/lang/String;J)Z", ctx.object<jobject>(),
                QJniObject::fromString(id).object<jstring>(), jlong(at));
        });
#else
        const auto due = privateTaskStore.takeDueReminders(now);
#endif
        for (const auto &id : due)
            notices.post(QStringLiteral("task"), QObject::tr("Private To-do reminder"),
                         QObject::tr("Open Private To-do to review the task."), {}, true,
                         QStringLiteral("todo:") + id);
    };
    QObject::connect(&privateTaskReminders, &QTimer::timeout, &notices, checkTaskReminders);
    if (!(capture || smoke)) privateTaskReminders.start(5000);
    LocalPairing localPairing;
    localPairing.useNearby(&mesh);
    const auto refreshLinkedMembers = [&] { mesh.setLinkedProfileMembers(localPairing.knownDevices()); };
    QObject::connect(&localPairing, &LocalPairing::changed, &mesh, refreshLinkedMembers);
    refreshLinkedMembers();
    LinkedAttachmentStore accountAttachmentCache(accountDirectory.isEmpty()?QString{}:QDir(accountDirectory).filePath("linked-attachment-cache-v2"));
    LocalTaskSync nearbyTasks(&privateTaskStore, &localPairing);
    // Experimental fixture-only integration until history migration, clear
    // tombstones and attachment/read state are ready for a public update.
    if (unifiedChatPreview || QSettings().value("experimental/linkedTextHistory", false).toBool()) {
        mesh.setAccountMemberEvidenceEnabled(QSettings().value("experimental/accountMemberEvidence",false).toBool());
        nearbyTasks.useLinkedTextHistory(&mesh);
        mesh.setExperimentalUnifiedUi(unifiedChatPreview || QSettings().value("experimental/unifiedChatUi",false).toBool());
        if(QSettings().value("experimental/linkedAttachmentHistory",false).toBool()&&!accountDirectory.isEmpty())
            nearbyTasks.useAccountAttachmentHistory(&accountAttachmentCache);
    }
    const auto refreshTaskNotificationState = [&] {
#ifdef Q_OS_ANDROID
        const auto ctx = QNativeInterface::QAndroidApplication::context();
        const auto canNotify = ctx.isValid()
            && QJniObject::callStaticMethod<jboolean>(androidTaskAlarm, "notificationsAllowed",
                "(Landroid/content/Context;)Z", ctx.object<jobject>());
        nearbyTasks.setNotificationState(!notices.enabled() || !notices.systemAlerts()
            || (ctx.isValid() && !canNotify) ? 1 : (nativeTaskReminders && canNotify ? 2 : 0));
#else
        nearbyTasks.setNotificationState(!notices.enabled() ? 1 : (windowsTaskReminders.enabled() ? 2 : 0));
#endif
    };
    QObject::connect(&notices, &Notices::enabledChanged, &nearbyTasks, refreshTaskNotificationState);
    QObject::connect(&notices, &Notices::systemAlertsChanged, &nearbyTasks, refreshTaskNotificationState);
#ifdef Q_OS_ANDROID
    QObject::connect(&notices, &Notices::androidDeliveryChanged, &nearbyTasks, refreshTaskNotificationState);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &nearbyTasks,
        [&](Qt::ApplicationState state) { if (state == Qt::ApplicationActive) refreshTaskNotificationState(); });
#else
    QObject::connect(&windowsTaskReminders, &WindowsTaskReminders::changed, &nearbyTasks, refreshTaskNotificationState);
#endif
    refreshTaskNotificationState();
    DeviceCompanion companion(&localPairing, &mesh);
    LinkedClipboard linkedClipboard(&localPairing, &mesh,
        [&companion] { return companion.clipboardEnabled(); },
        [&companion](const QString &id) { return companion.accessPermissions(id); },
        [] {
#ifdef Q_OS_WIN
            return DeviceCompanion::localLockState() == NearlineDeviceLock::State::Unlocked;
#else
            return true;
#endif
        },
#ifdef Q_OS_ANDROID
        false,
#else
        true,
#endif
        [&localPairing] {
            auto owner = QSettings().value(QStringLiteral("linkedDevices/profileOwner")).toString();
            QString first;
            for (const auto &item : localPairing.devices()) {
                const auto row = item.toMap();
                if (row.value("device_type") != "pc") continue;
                const auto id = row.value("device_id").toString();
                if (id == owner) return id;
                if (first.isEmpty() || id < first) first = id;
            }
            return first;
        });
    QObject::connect(&companion, &DeviceCompanion::changed, &linkedClipboard, &LinkedClipboard::syncPolicy);
    LinkedSchedules linkedSchedules(&localPairing, &mesh, &companion,
        linkedSchedulePreview && scheduleFixture && scheduleFixture->isValid() ? scheduleFixture->path()
        : capture || smoke ? QString() : scheduleBase);
    const auto setPairingIdentity = [&] {
        localPairing.setSelf(mesh.localTransferIdentity(), mesh.savedDisplayName(),
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
                             QStringLiteral("phone")
#else
                             QStringLiteral("pc")
#endif
        );
    };
    QObject::connect(&mesh, &PeerHub::savedDisplayNameChanged, &localPairing, setPairingIdentity);
    setPairingIdentity();
    const auto refreshNearbyServices = [&] {
        localPairing.setRoutes(mesh.offlinePairingRoutes());
        nearbyTasks.setRoutes(mesh.nearbyTaskRoutes());
        nearbyTasks.setEnabled(!(capture || smoke) && mesh.active());
    };
    QObject::connect(&mesh, &PeerHub::peersChanged, &localPairing, refreshNearbyServices);
    QObject::connect(&mesh, &PeerHub::activeChanged, &localPairing, refreshNearbyServices);
    QObject::connect(&nearbyTasks, &LocalTaskSync::portChanged, &mesh, [&] {
        mesh.setNearbyTaskPort(nearbyTasks.port());
    });
    refreshNearbyServices();
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    constexpr bool linkedProfilePhone = true;
#else
    constexpr bool linkedProfilePhone = false;
#endif
    if (linkedProfilePhone && !(capture || smoke)) {
        const auto refreshLinkedProfile = [&] {
            auto owner = QSettings().value(QStringLiteral("linkedDevices/profileOwner")).toString();
            const auto links = localPairing.devices();
            QVariantMap selected;
            QVariantMap first;
            for (const auto &link : links) {
                const auto row = link.toMap();
                if (row.value("device_type") != QStringLiteral("pc")) continue;
                const auto id = row.value("device_id").toString();
                if (id.isEmpty()) continue;
                if (id == owner) selected = row;
                if (first.isEmpty() || id < first.value("device_id").toString()) first = row;
            }
            if (selected.isEmpty()) {
                selected = first;
                const auto next = selected.value("device_id").toString();
                if (next != owner) QSettings().setValue(QStringLiteral("linkedDevices/profileOwner"), next);
                owner = next;
            }
            const auto pin = selected.value("fingerprint").toByteArray();
            if (owner.isEmpty() || localPairing.verifiedPeer(pin) != owner
                || !mesh.borrowLinkedProfile(owner, pin))
                mesh.clearLinkedProfile();
        };
        // Refresh after the freshest authenticated Nearby proof; also check
        // its monotonic expiry when a disconnect produces no final packet.
        auto *profileTimer = new QTimer(&mesh);
        profileTimer->setInterval(500);
        QObject::connect(profileTimer, &QTimer::timeout, &mesh, refreshLinkedProfile);
        QObject::connect(&mesh, &PeerHub::activeChanged, &localPairing, refreshLinkedProfile);
        QObject::connect(&mesh, &PeerHub::peersChanged, &localPairing, refreshLinkedProfile);
        QObject::connect(&localPairing, &LocalPairing::changed, &mesh, refreshLinkedProfile);
        profileTimer->start();
        refreshLinkedProfile();
    }
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &companion, &DeviceCompanion::disable);
    QObject::connect(&companion, &DeviceCompanion::changed, &notices, [&, lastStorage = false, lastControl = false]() mutable {
        const auto *storage = companion.deviceStorageLane();
        const bool sharingStorage = storage && storage->state() == QStringLiteral("storageSharing");
        const auto state = companion.state();
        const bool sharingControl = companion.servingRemoteTool()
            && (state == QStringLiteral("sharing") || state == QStringLiteral("pointerSharing"));
        const bool newStorage = sharingStorage && !lastStorage;
        const bool newControl = sharingControl && !lastControl;
        lastStorage = sharingStorage;
        lastControl = sharingControl;
        if (newStorage)
            notices.post(QStringLiteral("tool-access"), QObject::tr("Device storage in use"),
                         QObject::tr("A linked device has access. You can stop this in Device Tools."), {}, true);
        if (newControl)
            notices.post(QStringLiteral("tool-access"), QObject::tr("Remote screen session in use"),
                         QObject::tr("A linked device is using your screen or input. You can stop this in Device Tools."), {}, true);
    });
    WindowsDriverSetup driverSetup;
    NearlinePresenter::Host localPresenter;
    NearlinePresenter::Link presenterRemote(&localPairing, &mesh, &localPresenter);
    presenterRemote.setPhonePermissionCheck([&companion](const QString &id) {
        return NearlineDeviceAccess::allowsPresentation(companion.accessPermissions(id));
    });
    QObject::connect(&companion, &DeviceCompanion::changed, &presenterRemote,
                     &NearlinePresenter::Link::checkPhonePermission);
    QQmlApplicationEngine engine;
#ifdef Q_OS_WIN
    engine.addImageProvider(QStringLiteral("linkedstorageicons"), new LinkedStorageIconProvider);
#endif
    bool persianInstalled = false;
    const auto applyLanguage = [&] {
        const bool persianRequested = preferences.language() == QStringLiteral("fa");
        if (persianRequested == persianInstalled) return;
        if (persianRequested)
            persianInstalled = app.installTranslator(&translator);
        else {
            app.removeTranslator(&translator);
            persianInstalled = false;
        }
        engine.retranslate();
    };
    QObject::connect(&preferences, &Preferences::languageChanged, &engine, applyLanguage);
    applyLanguage();
    engine.rootContext()->setContextProperty(QStringLiteral("privateTaskStore"), &privateTaskStore);
    engine.rootContext()->setContextProperty(QStringLiteral("privateTaskSync"), &nearbyTasks);
    engine.rootContext()->setContextProperty(QStringLiteral("deviceSchedule"), &deviceSchedule);
    engine.rootContext()->setContextProperty(QStringLiteral("linkedSchedules"), &linkedSchedules);
    engine.rootContext()->setContextProperty(QStringLiteral("localPairing"), &localPairing);
    engine.rootContext()->setContextProperty(QStringLiteral("deviceCompanion"), &companion);
    engine.rootContext()->setContextProperty(QStringLiteral("linkedClipboard"), &linkedClipboard);
    engine.rootContext()->setContextProperty(QStringLiteral("localPresenter"), &localPresenter);
    engine.rootContext()->setContextProperty(QStringLiteral("windowsDriverSetup"), &driverSetup);
    engine.rootContext()->setContextProperty(QStringLiteral("presenterRemote"), &presenterRemote);
    engine.rootContext()->setContextProperty(QStringLiteral("quitNearlineAction"), &quitNearlineAction);
    engine.rootContext()->setContextProperty(QStringLiteral("lanMesh"), &mesh);
    engine.rootContext()->setContextProperty(QStringLiteral("localTransfers"), &localTransfers);
    engine.rootContext()->setContextProperty(QStringLiteral("rooms"), &rooms);
    engine.rootContext()->setContextProperty(QStringLiteral("voice"), &voice);
    engine.rootContext()->setContextProperty(QStringLiteral("invites"), &invites);
    engine.rootContext()->setContextProperty(QStringLiteral("notices"), &notices);
    engine.rootContext()->setContextProperty(QStringLiteral("attachments"), &attachments);
    engine.rootContext()->setContextProperty(QStringLiteral("accountClient"), &accountClient);
    engine.rootContext()->setContextProperty(QStringLiteral("accountBackup"), &accountBackup);
    engine.rootContext()->setContextProperty(QStringLiteral("preferences"), &preferences);
    engine.rootContext()->setContextProperty(QStringLiteral("deviceHost"), &deviceHost);
#ifdef Q_OS_WIN
    const bool canTray = !capture && !smoke && QSystemTrayIcon::isSystemTrayAvailable();
#else
    const bool canTray = false;
#endif
    notices.setWindowsStartupAvailable(canTray);
    const bool launchInTray = startInTray && canTray && notices.windowsStartAtSignIn()
        && notices.backgroundDelivery() && !mesh.displayName().isEmpty();
    engine.rootContext()->setContextProperty(QStringLiteral("canHostInTray"), canTray);
    engine.rootContext()->setContextProperty(QStringLiteral("launchInTray"), launchInTray);
    engine.rootContext()->setContextProperty(QStringLiteral("windowsTaskReminderOptions"), &windowsTaskReminders);
    engine.load(QUrl(QStringLiteral("qrc:/nearline/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
#ifdef Q_OS_ANDROID
    if (window) qInfo("Nearline main window created");
#endif
    if (!window) return 1;
#ifdef Q_OS_WIN
    const QIcon nearlineIcon(QStringLiteral(":/nearline/qml/nearline-launcher.png"));
    app.setWindowIcon(nearlineIcon);
    window->setIcon(nearlineIcon);
    new NearlineWindowsCaption(window);
#endif
    QTimer deviceScheduleTimer;
    deviceScheduleTimer.setTimerType(Qt::PreciseTimer);
    const auto quitNearline = [&] {
        if (quitting) return;
        quitting = true;
        quitNearlineAction.setEnabled(false);
        deviceScheduleTimer.stop();
        privateTaskReminders.stop();
        // Preserve the saved account, rooms, chat history and downloads.
        // Quiesce workers before releasing the desktop instance lock.
        voice.suspend();
        attachments.cancelRecording();
        attachments.stopPlayback();
        accountClient.setSyncEnabled(false);
        localPairing.cancel();
        companion.disable();
        presenterRemote.disconnectPc();
        localPresenter.closeOutput();
        rooms.stopForQuit();
        driverSetup.stopForQuit();
        mesh.setActive(false);
        deviceHost.stop();
        notices.stopBackgroundDeliveryForSession();
        notices.clearIncomingCallAlert();
#ifdef Q_OS_ANDROID
        if (!(capture || smoke)) configureTaskAlarm();
        QJniObject::callStaticMethod<void>("com/saeed/nearlinechat/NearlineActivity",
                                          "finishNearline", "()V");
#endif
#ifdef Q_OS_WIN
        // Explicit Quit also removes this copy's opt-in relaunch hooks.
        // Ordinary Close keeps the original tray/reminder behavior.
        if (notices.windowsStartAtSignIn()) notices.setWindowsStartAtSignIn(false);
        const bool startupRemoved = !notices.windowsStartAtSignIn();
#endif
        windowsTaskReminders.stopForQuit([&app
#ifdef Q_OS_WIN
            , startupRemoved
#endif
        ](bool removed) {
#ifdef Q_OS_WIN
            if (!removed || !startupRemoved) QMessageBox::warning(nullptr, QObject::tr("Nearline"),
                QObject::tr("Nearline stopped its activity, but Windows did not confirm removal of this copy’s background startup, reminder task or shortcut. Reopen this copy and retry Quit before deleting its folder."));
#else
            Q_UNUSED(removed)
#endif
            app.exit(0);
        });
    };
    QObject::connect(&quitNearlineAction, &QAction::triggered, &app, quitNearline);
    const auto executeSchedule = [&](const QString &action) -> QString {
        if (quitting) return QStringLiteral("blocked");
        if (action == "reminder") {
            notices.post(QStringLiteral("scheduled-reminder"), QObject::tr("Nearline reminder"),
                         QObject::tr("Your scheduled Nearline reminder is due."), {}, true);
            return QStringLiteral("completed");
        }
        if (action == "lock") {
#ifdef Q_OS_WIN
            using namespace NearlineDeviceSession;
            if (WindowsDeviceControl::lockState() == WindowsDeviceControl::LockState::Locked) return QStringLiteral("completed");
            WindowsDeviceControl approvedLocalLock;
            if (approvedLocalLock.start(false, false, true) && approvedLocalLock.lock()) return QStringLiteral("requested");
#elif defined(Q_OS_ANDROID)
            const auto context = QNativeInterface::QAndroidApplication::context();
            constexpr auto admin = "com/saeed/nearlinechat/NearlineLockAdmin";
            if (context.isValid()) {
                const auto localState = QJniObject::callStaticMethod<jint>(admin, "state",
                    "(Landroid/content/Context;)I", context.object<jobject>());
                if (localState == 1) return QStringLiteral("completed");
                if (QJniObject::callStaticMethod<jboolean>(admin, "requestLock",
                    "(Landroid/content/Context;)Z", context.object<jobject>())) return QStringLiteral("requested");
            }
#endif
            return QStringLiteral("blocked");
        }
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
        if (QGuiApplication::applicationState() != Qt::ApplicationActive) {
            notices.post(QStringLiteral("scheduled-page"), QObject::tr("Scheduled Nearline page"),
                         QObject::tr("Open Schedules in Nearline to continue."), {}, true);
            return QStringLiteral("deferred");
        }
#else
        showExistingWindow(window);
#endif
        QVariant opened;
        const bool called = QMetaObject::invokeMethod(window, "openScheduledPage",
            Q_RETURN_ARG(QVariant, opened), Q_ARG(QVariant, QVariant(action)));
        return called && opened.toBool() ? QStringLiteral("completed") : QStringLiteral("blocked");
    };
    deviceSchedule.setExecutor(executeSchedule);
    QObject::connect(&deviceScheduleTimer, &QTimer::timeout, &deviceSchedule, [&] {
        deviceSchedule.tick(QDateTime::currentMSecsSinceEpoch());
        linkedSchedules.tick();
    });
    if (!(capture || smoke)) {
        deviceSchedule.start(QDateTime::currentMSecsSinceEpoch());
        if (!schedulePreview && !scheduleBase.isEmpty()) linkedSchedules.start(executeSchedule);
        deviceScheduleTimer.start(1000);
    }
    // Network workers and their timers remain live after hiding the UI.
    // On OS resume, check connections immediately instead of waiting for a
    // visual/QML timer that may not have been running while suspended.
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, window,
        [&](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive && !(capture || smoke) && !quitting) {
                mesh.refresh();
                rooms.refreshRooms();
            }
        });
#ifdef Q_OS_ANDROID
    // The Activity can keep the Qt session alive after its native surface goes
    // away. Do not retain graphics tied to the old surface; request fresh frames
    // on resume and after Android has had a chance to reattach the SurfaceView.
    window->setPersistentGraphics(false);
    window->setPersistentSceneGraph(false);
    new AndroidWindowResume(window);
#endif
#ifdef Q_OS_WIN
    QSystemTrayIcon tray;
    QMenu trayMenu;
    if (canTray) {
        tray.setIcon(nearlineIcon);
        tray.setContextMenu(&trayMenu);
        const auto open = [window] { showExistingWindow(window); };
        trayMenu.addAction(QObject::tr("Open Nearline"), window, open);
        trayMenu.addAction(QObject::tr("Stop hosting all local rooms"), &deviceHost, [&] { open(); deviceHost.stop(); });
        auto *stopPlayback = trayMenu.addAction(QObject::tr("Stop Playback Audio"), &companion, &DeviceCompanion::stopPlayback);
        auto *stopMicrophone = trayMenu.addAction(QObject::tr("Stop Phone Microphone"), &companion, &DeviceCompanion::stopMicrophone);
        trayMenu.addSeparator();
        trayMenu.addAction(QObject::tr("Quit Nearline"), &app, quitNearline);
        QObject::connect(&tray, &QSystemTrayIcon::activated, window, [&](QSystemTrayIcon::ActivationReason why) {
            if (why == QSystemTrayIcon::Trigger || why == QSystemTrayIcon::DoubleClick) open();
        });
        const auto updateTray = [&, open, stopPlayback, stopMicrophone] {
            const auto count = deviceHost.roomNames().size();
            tray.setToolTip(!count ? QObject::tr("Nearline · Receiving in background")
                : count > 1 ? QObject::tr("Nearline · Hosting %n local room(s)", nullptr, int(count))
                            : QObject::tr("Nearline · Hosting %1").arg(deviceHost.room()));
            const bool background = notices.backgroundDelivery() && !mesh.displayName().isEmpty();
            const bool playbackActive = companion.playbackState() != QStringLiteral("idle");
            const bool micActive = companion.microphoneState() != QStringLiteral("idle");
            stopPlayback->setVisible(playbackActive);
            stopMicrophone->setVisible(micActive);
            tray.setVisible(!quitting && (deviceHost.active() || background || playbackActive || micActive));
            if (!quitting && !tray.isVisible() && !window->isVisible()) open();
        };
        QObject::connect(&companion, &DeviceCompanion::changed, &tray, [&, updateTray,
                playbackState = companion.playbackState(), microphoneState = companion.microphoneState()]() mutable {
            if (playbackState == companion.playbackState() && microphoneState == companion.microphoneState()) return;
            playbackState = companion.playbackState();
            microphoneState = companion.microphoneState();
            updateTray();
        });
        QObject::connect(&deviceHost, &DeviceHost::changed, &tray, updateTray);
        QObject::connect(&notices, &Notices::androidDeliveryChanged, &tray, updateTray);
        QObject::connect(&mesh, &PeerHub::displayNameChanged, &tray, updateTray);
        QObject::connect(&tray, &QSystemTrayIcon::messageClicked, window, open);
        QObject::connect(&notices, &Notices::systemNotificationRequested, &tray, [&](const QString &kind) {
            if (!tray.isVisible() || window->isActive()) return;
            // Do not leak chat content or sender names on shared desktops.
            const auto hint = kind == QStringLiteral("call") ? QObject::tr("Incoming Nearline call")
                : kind == QStringLiteral("task") ? QObject::tr("Private To-do reminder")
                : kind == QStringLiteral("connection") ? QObject::tr("Check your Nearline connection")
                : QObject::tr("New Nearline activity");
            tray.showMessage(QObject::tr("Nearline"), hint);
        });
        QObject::connect(&notices, &Notices::systemPreviewRequested, &tray,
                         [&](const QString &title, const QString &body) {
            Q_UNUSED(title);
            Q_UNUSED(body);
            if (tray.isVisible() && !window->isActive())
                tray.showMessage(QObject::tr("Nearline"), QObject::tr("New Nearline activity"));
        });
        updateTray();
    }
#endif
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    if (profileOwner) startActivationServer(activationServer, activationName, window);
    if (activationPreview) {
        if (!activationServer.isListening()) return 23;
        if (previewVisibility == QStringLiteral("hidden")) window->hide();
        else window->showMinimized();
        const auto windowRestored = [window] {
            return window->isVisible() && !window->windowStates().testFlag(Qt::WindowMinimized);
        };
        if (windowRestored()) return 24;
        const auto writeMarker = [&](const QString &name) {
            QFile file(QDir(previewDirectory).filePath(name));
            return file.open(QIODevice::WriteOnly);
        };
        if (!writeMarker(QStringLiteral("ready"))) return 25;
        QTimer poll;
        poll.setInterval(30);
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!windowRestored()) return;
            if (!writeMarker(QStringLiteral("restored"))) app.exit(26);
            poll.stop();
        });
        poll.start();
        QTimer::singleShot(20000, &app, [&] { app.exit(27); });
        return app.exec();
    }
#endif
    if (!(capture || smoke)) return app.exec();

    if (capture && captureArg + 1 >= args.size()) return 2;
    const auto path = capture ? args.at(captureArg + 1) : QString();
    const bool narrow = args.contains(QStringLiteral("--phone-preview"));
    const bool discoveryPreview = args.contains(QStringLiteral("--discovery-preview"));
    const bool settingsPreview = args.contains(QStringLiteral("--settings-preview"));
    const bool sharedFilesPreview = args.contains(QStringLiteral("--shared-files-preview"));
    const bool hackerPreview = args.contains(QStringLiteral("--hacker-preview"));
    // Test/capture fixtures can emulate a phone without changing the shipped
    // desktop window's enforced minimum.
    if (narrow || roomPreview) {
        window->setMinimumWidth(320);
        window->setMinimumHeight(480);
    }
    window->resize(narrow ? 420 : 1160, narrow ? 820 : 760);
    preferences.setThemeMode(hackerPreview ? QStringLiteral("hacker")
        : (args.contains(QStringLiteral("--light-preview")) || smoke
            ? QStringLiteral("light") : QStringLiteral("dark")));
    preferences.setPaletteName(args.contains(QStringLiteral("--ember-preview")) ? QStringLiteral("ember")
        : (args.contains(QStringLiteral("--iris-preview")) || (smoke && !hackerPreview)
            ? QStringLiteral("iris") : QStringLiteral("aurora")));
    if (linkedSchedulePreview) {
        QTimer::singleShot(200, &app, [&] {
            auto *sheet = window->findChild<QObject *>(QStringLiteral("deviceSchedulesSheet"));
            auto *linked = window->findChild<QObject *>(QStringLiteral("linkedSchedulesSheet"));
            auto *open = window->findChild<QObject *>(QStringLiteral("openLinkedSchedules"));
            auto *add = window->findChild<QObject *>(QStringLiteral("addLinkedSchedule"));
            auto *when = window->findChild<QObject *>(QStringLiteral("linkedScheduleTime"));
            auto *save = window->findChild<QObject *>(QStringLiteral("saveLinkedSchedule"));
            if (!sheet || !linked || !open || !add || !when || !save) { app.exit(85); return; }
            linkedSchedules.start([](const QString &) { return QStringLiteral("completed"); });
            if (!QMetaObject::invokeMethod(sheet, "open") || !QMetaObject::invokeMethod(open, "clicked")
                || !QMetaObject::invokeMethod(add, "clicked")) { app.exit(86); return; }
            when->setProperty("text", QDateTime::currentDateTime().addSecs(3600).toString("yyyy-MM-dd HH:mm"));
            QTimer::singleShot(100, &app, [&, linked, save] {
                if (!linked->property("opened").toBool() || !save->property("enabled").toBool() ||
                    !QMetaObject::invokeMethod(save, "clicked")) { app.exit(87); return; }
                const auto row = linkedSchedules.outgoing().value(0).toMap();
                const auto recipients = row.value("targets").toList();
                const auto incoming = linkedSchedules.incoming().value(0).toMap();
                if (recipients.size() != 1 || recipients.first().toMap().value("status") != QStringLiteral("recorded") ||
                    incoming.value("state") != QStringLiteral("scheduled") ||
                    incoming.value("id") != row.value("id")) { app.exit(88); return; }
                if (!linkedSchedules.cancel(row.value("id").toString()) ||
                    linkedSchedules.incoming().value(0).toMap().value("state") != QStringLiteral("canceled")) {
                    app.exit(89); return;
                }
                app.exit(0);
            });
        });
        return app.exec();
    }
    if (schedulePreview) {
        QTimer::singleShot(200, &app, [&] {
            auto *sheet = window->findChild<QObject *>(QStringLiteral("deviceSchedulesSheet"));
            auto *todo = window->findChild<QObject *>(QStringLiteral("privateTasksSheet"));
            if (!sheet || !todo) { app.exit(85); return; }
            const auto now = QDateTime::currentMSecsSinceEpoch();
            deviceSchedule.start(now);
            if (!deviceSchedule.save({}, QStringLiteral("todo"), now + 60000)) { app.exit(86); return; }
            deviceSchedule.tick(now + 60000);
            QTimer::singleShot(250, &app, [&, todo] {
                const auto row = deviceSchedule.entries().value(0).toMap();
                if (row.value("status").toString() != QStringLiteral("completed")
                        || !todo->property("opened").toBool()) {
                    qCritical("The scheduled To-do action did not open the actual app page.");
                    app.exit(87); return;
                }
                app.exit(0);
            });
        });
        return app.exec();
    }
    if (appearancePreview) {
        // Real-window regression: follow the same controls as the user, check
        // live translation/RTL, then verify private wallpaper import and reset.
        window->setMinimumSize(QSize(320, 480));
        window->resize(360, 640);
        QSettings fixtureSettings;
        fixtureSettings.remove(QStringLiteral("appearance/theme"));
        if (Preferences().themeMode() != QStringLiteral("light")) {
            qCritical("Fresh preferences must use the original Light theme.");
            return 61;
        }
        preferences.setLanguage(QStringLiteral("en"));
        preferences.setThemeMode(QStringLiteral("light"));
        preferences.resetChatWallpaper();
        preferences.setThemeMode(QStringLiteral("dark"));
        preferences.resetChatWallpaper();
        preferences.setThemeMode(QStringLiteral("light"));
        QTemporaryDir fixture;
        const auto firstImage = fixture.filePath(QStringLiteral("نمونه wallpaper.png"));
        QImage sample(280, 180, QImage::Format_RGB32);
        sample.fill(QColor(QStringLiteral("#ab3e5e")));
        if (!fixture.isValid() || !sample.save(firstImage)) return 61;
        const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
            if (!parent->isVisible()) return nullptr;
            if (parent->objectName() == name) return parent;
            for (auto *child : parent->childItems())
                if (auto *item = self(self, child, name)) return item;
            return nullptr;
        };
        const auto visibleControl = [&](const char *name) {
            return findVisual(findVisual, window->contentItem(), QString::fromLatin1(name));
        };
        auto click = [&](const char *name) {
            auto *item = visibleControl(name);
            return item && QMetaObject::invokeMethod(item, "clicked");
        };

        const auto chooseTheme = [&](int index) {
            auto *dropdown = visibleControl("themeDropdown");
            return dropdown && QMetaObject::invokeMethod(dropdown, "activated", Q_ARG(int, index));
        };

        const auto hasSelectedTheme = [&](const QString &mode, int index) {
            auto *dropdown = visibleControl("themeDropdown");
            return dropdown && dropdown->property("currentIndex").toInt() == index
                && dropdown->property("currentValue").toString() == mode
                && !dropdown->property("currentText").toString().isEmpty()
                && Preferences().themeMode() == mode;
        };

        QTimer scenario;
        scenario.setInterval(125);
        int step = 0;
        int reads = 0;
        qreal englishBefore = 0;
        QObject::connect(&scenario, &QTimer::timeout, &app, [&] {
            auto fail = [&] {
                qCritical("Appearance scenario failed at step %d", step);
                app.exit(62);
            };
            if (step == 0) {
                if (!click("mainNavigationButton") || !click("drawerSettingsButton")) return fail();
            } else if (step == 1) {
                if (!visibleControl("selectEnglish") && !click("appearanceSettingsTab")) return fail();
            } else if (step == 2) {
                auto *english = visibleControl("selectEnglish");
                auto *wallpaper = visibleControl("settingsWallpaperSwatch");
                if (!english || !wallpaper || !hasSelectedTheme(QStringLiteral("light"), 0) || window->title() != QStringLiteral("Nearline Chat")
                    || !wallpaper->property("defaultSource").toUrl().path().endsWith(QStringLiteral("/light.png")))
                    return fail();
                englishBefore = english->mapToScene({0, 0}).x();
                if (!click("selectPersian")) return fail();
            } else if (step == 3) {
                auto *english = visibleControl("selectEnglish");
                if (!english || english->mapToScene({0, 0}).x() <= englishBefore
                    || window->title() != QStringLiteral("چت Nearline")
                    || !window->property("rtl").toBool()
                    || Preferences().language() != QStringLiteral("fa") || !hasSelectedTheme(QStringLiteral("light"), 0)) return fail();
                if (!preferences.chooseChatWallpaper(QUrl::fromLocalFile(firstImage))
                    || preferences.chooseChatWallpaper(QUrl::fromLocalFile(fixture.filePath(QStringLiteral("missing.jpeg")))))
                    return fail();
            } else if (step == 4) {
                auto *wallpaper = visibleControl("settingsWallpaperSwatch");
                if (!wallpaper) return fail();
                if (!wallpaper->property("customReady").toBool() && reads++ < 10) return;
                if (!wallpaper->property("customReady").toBool() || Preferences().chatWallpaper().isEmpty()
                    || !chooseTheme(5)) return fail();
            } else if (step == 5) {
                auto *wallpaper = visibleControl("settingsWallpaperSwatch");
                if (!wallpaper || !hasSelectedTheme(QStringLiteral("dark"), 5) || !preferences.chatWallpaper().isEmpty()
                    || !wallpaper->property("defaultSource").toUrl().path().endsWith(QStringLiteral("/dark.png"))
                    || !chooseTheme(0)) return fail();
            } else if (step == 6) {
                if (preferences.chatWallpaper().isEmpty() || !click("resetChatBackground")
                    || !preferences.chatWallpaper().isEmpty() || !click("selectEnglish")) return fail();
            } else if (step == 7) {
                if (window->property("rtl").toBool() || window->title() != QStringLiteral("Nearline Chat")
                    || Preferences().language() != QStringLiteral("en") || !chooseTheme(1)) return fail();
            } else if (step < 12) {
                const QStringList modes{QStringLiteral("daylight"), QStringLiteral("peach"), QStringLiteral("violet"), QStringLiteral("chrome")};
                const QStringList canvases{QStringLiteral("#eef5fa"), QStringLiteral("#fcf4e8"), QStringLiteral("#151221"), QStringLiteral("#101a2b")};
                const int theme = step - 8;
                auto *wallpaper = visibleControl("settingsWallpaperSwatch");
                if (!hasSelectedTheme(modes.at(theme), 1 + theme)
                    || window->property("canvas").value<QColor>() != QColor(canvases.at(theme))
                    || !wallpaper || !wallpaper->property("defaultSource").toUrl().path().endsWith(
                        QStringLiteral("/") + modes.at(theme) + QStringLiteral(".png"))) return fail();
                if (theme == 3) {
                    if (!chooseTheme(6)) return fail();
                } else if (!chooseTheme(2 + theme)) return fail();
            } else if (step == 12) {
                if (!hasSelectedTheme(QStringLiteral("hacker"), 6) || !click("closeSettings")) return fail();
            } else if (step == 13) {
                if (!click("mainNavigationButton") || !click("drawerSettingsButton")) return fail();
            } else if (step == 14) {
                if (!visibleControl("selectEnglish") && !click("appearanceSettingsTab")) return fail();
            } else if (step == 15) {
                if (!hasSelectedTheme(QStringLiteral("hacker"), 6) || !click("closeSettings")) return fail();
                preferences.setThemeMode(QStringLiteral("dark"));
                window->resize(840, 620);
                preferences.setLanguage(QStringLiteral("fa"));
                if (!click("homeRoomsTab") || !window->setProperty("selectingHomeChats", true)) return fail();
            } else if (step == 16 || step == 17) {
                auto *pane = visibleControl("peoplePane");
                auto *pin = visibleControl("homePinActions");
                auto *read = visibleControl("homeReadActions");
                auto *shared = visibleControl("profileSharedFilesShortcut");
                auto *join = visibleControl("roomJoinOrCreate");
                const auto inside = [pane](QQuickItem *item) {
                    if (!item || !pane || item->width() < 1) return false;
                    const auto rect = item->mapRectToItem(pane, item->boundingRect());
                    return rect.left() >= 0 && rect.right() <= pane->width() + 1;
                };
                if (!inside(shared) || !pin || !read || (step == 16 && !inside(join))) return fail();
                for (auto *group : {pin, read})
                    for (auto *action : group->childItems())
                        if (action->isVisible() && !inside(action)) return fail();
                if (step == 16) {
                    if (!click("homeNearbyTab") || !window->setProperty("selectingHomeChats", true)) return fail();
                } else {
                    if (!click("homeEndSelection")) return fail();
                    preferences.setLanguage(QStringLiteral("en"));
                    window->resize(360, 640);
                    if (!click("mainNavigationButton")) return fail();
                }
            } else if (step == 18) {
                if (!companion.supported()) {
                    if (visibleControl("drawerDeviceConnectionsButton")) return fail();
                    app.exit(0);
                    return;
                }
                if (!click("drawerDeviceConnectionsButton")) return fail();
            } else {
                auto *page = visibleControl("deviceConnectionsPanel");
                if (!page || page->width() < window->width() - 3 || page->height() < window->height() - 3
                    || visibleControl("linkedClipboardToggle") || !click("deviceConnectionsBack"))
                    return fail();
                if (visibleControl("deviceConnectionsPanel")) return fail();
                app.exit(0);
            }
            ++step;
        });
        scenario.start();
        QTimer::singleShot(10000, &app, [&] { app.exit(63); });
        return app.exec();
    }
    if (invitePreview) {
        // Exercise the real popup using a synthetic local-only test target. Do
        // not load or share saved settings/invitations from the user's profile.
        const QUrl server(QStringLiteral("https://127.0.0.1:9"));
        const QString testRoom(QStringLiteral("weekend-planning"));
        const QString testKey(QStringLiteral("FixtureOnly_").repeated(6));
        const auto expected = invites.makeInvite(server, testRoom, testKey);
        const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
            if (parent->objectName() == name) return parent;
            for (auto *child : parent->childItems()) if (auto *item = self(self, child, name)) return item;
            return nullptr;
        };
        const auto control = [&](const QString &name) { return findVisual(findVisual, window->contentItem(), name); };
        const auto sceneRect = [](const QQuickItem *item) {
            return item && item->isVisible() ? item->mapRectToScene(item->boundingRect()) : QRectF{};
        };
        const QSize sizes[] = {{1160, 760}, {320, 480}, {720, 360}};
        const int count = capture ? 1 : 3;
        const int first = capture && narrow ? 1 : 0;
        int step = 0;
        QTimer scenario;
        scenario.setInterval(180);
        window->setMinimumSize(QSize(320, 300));
        window->resize(sizes[first]);
        if (expected.isEmpty() || !rooms.join(server, testRoom, testKey, QStringLiteral("Preview user"))
            || !rooms.showInvite(QString{})) {
            qCritical("Could not stage synthetic invite");
            return 25;
        }
        QObject::connect(&scenario, &QTimer::timeout, &app, [&] {
            auto *sheet = window->findChild<QObject *>(QStringLiteral("roomInviteSheet"));
            const auto body = sceneRect(sheet ? sheet->property("contentItem").value<QQuickItem *>() : nullptr);
            const auto *image = control(QStringLiteral("roomInviteQrImage"));
            if (body.isEmpty() || !image || image->property("status").toInt() != 1) return;
            const auto qr = sceneRect(image);
            const auto key = sceneRect(control(QStringLiteral("copyInviteKey")));
            const auto link = sceneRect(control(QStringLiteral("copyInviteLink")));
            const auto share = sceneRect(control(QStringLiteral("shareInviteQr")));
            const auto *details = control(QStringLiteral("roomInviteDetailsScroll"));
            const auto *field = control(QStringLiteral("selectableInviteLink"));
            if (qr.isEmpty() || key.isEmpty() || link.isEmpty() || share.isEmpty()
                || !body.adjusted(-1, -1, 1, 1).contains(qr)
                || !body.adjusted(-1, -1, 1, 1).contains(key)
                || !body.adjusted(-1, -1, 1, 1).contains(link)
                || !body.adjusted(-1, -1, 1, 1).contains(share)
                || qr.intersects(key) || qr.intersects(link) || qr.intersects(share)
                || !details || !field || field->property("text").toString() != expected
                || (first + step == 0 && details->property("contentHeight").toDouble() > details->height() + 1)) {
                qCritical("Invite layout did not fit visible QR and controls at %dx%d (step %d)",
                          window->width(), window->height(), first + step);
                app.exit(26); return;
            }
            const auto shot = window->grabWindow();
            const auto pixels = shot.isNull() ? 1.0 : qreal(shot.width()) / window->width();
            const auto rasterRect = QRectF(qr.x() * pixels, qr.y() * pixels,
                                          qr.width() * pixels, qr.height() * pixels).toAlignedRect();
            if (shot.isNull() || invites.decodeQrImage(shot.copy(rasterRect)) != expected
                || (capture && !shot.save(path))) {
                qCritical("Rendered invite QR did not scan at %dx%d", window->width(), window->height());
                app.exit(27); return;
            }
            if (++step == count) { app.exit(0); return; }
            window->resize(sizes[first + step]);
        });
        scenario.start();
        QTimer::singleShot(6500, &app, [&] {
            qCritical("Invite layout check timed out at step %d", step);
            app.exit(28);
        });
        return app.exec();
    }
    if (saveAsPreview) {
        QTemporaryDir fixture;
        const auto label = QStringLiteral("گزارش نهایی.txt");
        const auto payload = QVariantMap{{"name", label}, {"kind", "file"}, {"size", 5},
            {"data", QString::fromLatin1(QByteArray("draft").toBase64())}};
        auto *dialog = window->findChild<QObject *>(QStringLiteral("saveFileDialog"));
        if (!dialog || !fixture.isValid() || !dialog->setProperty("currentFolder", QUrl::fromLocalFile(fixture.path()))
            || !QMetaObject::invokeMethod(window, "saveAttachment", Q_ARG(QVariant, payload))) return 74;
        QTimer::singleShot(300, &app, [&] {
            auto proposed = dialog->property("selectedFile").toUrl();
            if (!dialog->property("visible").toBool() || !proposed.isLocalFile()
                || QFileInfo(proposed.toLocalFile()).fileName() != label
                || QFileInfo(proposed.toLocalFile()).absolutePath() != fixture.path()
                || QFileInfo::exists(proposed.toLocalFile()) || attachments.displaySize(payload).isEmpty()) {
                qCritical().noquote() << "Save As did not prefill a Unicode file name:" << proposed;
                app.exit(75);
                return;
            }
            if (!QMetaObject::invokeMethod(dialog, "accepted")) { app.exit(76); return; }
            QFile saved(proposed.toLocalFile());
            app.exit(saved.open(QIODevice::ReadOnly) && saved.readAll() == QByteArray("draft") ? 0 : 77);
        });
        return app.exec();
    }

    if (fileDropPreview) {
        QTemporaryDir fixture;
        const QByteArray contents("Nearline drag-and-drop regression\n");
        const auto firstFile = fixture.filePath(QStringLiteral("first file.txt"));
        const auto otherFile = fixture.filePath(QStringLiteral("other file.txt"));
        for (const auto &path : {firstFile, otherFile}) {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) return 32;
        }
        QList<QUrl> tenFiles;
        for (int i = 0; i < 10; ++i) {
            const auto path = fixture.filePath(QStringLiteral("staged-%1.txt").arg(i));
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) return 32;
            tenFiles.append(QUrl::fromLocalFile(path));
        }
        LocalTransfers recipient(previewPeer.get(), fixture.filePath(QStringLiteral("received")), false);
        RelayClient guest(true);
        const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
            if (parent->objectName() == name) return parent;
            for (auto *child : parent->childItems()) if (auto *item = self(self, child, name)) return item;
            return nullptr;
        };
        const auto control = [&](const QString &name) { return findVisual(findVisual, window->contentItem(), name); };
        const auto click = [&](const QString &name) {
            auto *item = control(name);
            return item && item->isVisible() && item->isEnabled() && QMetaObject::invokeMethod(item, "clicked");
        };
        const auto drop = [&](const QList<QUrl> &urls, Qt::DropActions actions = Qt::CopyAction, const QString &targetName = QStringLiteral("conversationFileDrop")) {
            auto *target = control(targetName);
            if (!target || !target->isVisible() || target->boundingRect().isEmpty()) return false;
            const auto point = target->mapToScene(target->boundingRect().center());
            QMimeData mime;
            mime.setUrls(urls);
            QDragLeaveEvent leave;
            QCoreApplication::sendEvent(window, &leave);
            QDragEnterEvent enter(point.toPoint(), actions, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &enter);
            if (!enter.isAccepted()) return false;
            QDropEvent event(point, actions, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &event);
            return event.isAccepted() && event.dropAction() == Qt::CopyAction;
        };
        const auto draft = [&] { return window->property("fileDraft").toMap(); };
        const auto peerId = [](const QVariantList &peers) {
            for (const auto &entry : peers) {
                const auto peer = entry.toMap();
                if (peer.value("online").toBool()) return peer.value("id").toString();
            }
            return QString{};
        };
        const auto first = QUrl::fromLocalFile(firstFile), other = QUrl::fromLocalFile(otherFile);
        int step = 0;
        QTimer scenario;
        scenario.setInterval(40);
        QObject::connect(&scenario, &QTimer::timeout, &app, [&] {
            auto fail = [&](QStringView what) {
                qCritical().noquote() << "File-drop fixture:" << what;
                app.exit(33);
            };
            auto *client = rooms.active();
            if (step == 0) {
                if (drop({first}) || !draft().isEmpty()) return fail(u"no selection accepted a file");
                const auto selected = firstOnlinePeer(mesh);
                if (selected.isEmpty() || !mesh.localTransferAvailable(selected)) return;
                mesh.selectPeer(selected);
                ++step;
            } else if (step == 1) {
                if (!window->property("canAttach").toBool()) return;
                if (!click(QStringLiteral("conversationActions"))) return fail(u"could not open themed conversation options");
                step = 15;
            } else if (step == 15) {
                auto *menu = window->findChild<QObject *>(QStringLiteral("conversationOverflowMenu"));
                if (!menu || !menu->property("opened").toBool()) return;
                if (menu->property("count").toInt() != 7 || !QMetaObject::invokeMethod(menu, "close"))
                    return fail(u"conversation overflow did not expose all seven actions");
                step = 16;
            } else if (step == 16) {
                auto *menu = window->findChild<QObject *>(QStringLiteral("conversationOverflowMenu"));
                if (menu && menu->property("visible").toBool()) return;
                if (drop(tenFiles + QList<QUrl>{first})
                    || !drop(tenFiles) || window->property("fileBatchCount").toInt() != 10
                    || !click(QStringLiteral("expandStagedFiles")))
                    return fail(u"attachment staging did not enforce ten files or open review");
                step = 17;
            } else if (step == 17) {
                auto *checkbox = control(QStringLiteral("selectStagedFile_0"));
                auto *firstRow = control(QStringLiteral("reviewFile_0"));
                if (!checkbox || !firstRow || !checkbox->isVisible()) return;
                if (firstRow->property("sizeLabel").toString().isEmpty()
                    || !checkbox->setProperty("checked", true) || !QMetaObject::invokeMethod(checkbox, "toggled")
                    || !click(QStringLiteral("removeStagedFiles"))
                    || window->property("fileBatchCount").toInt() != 9
                    || draft().value("name").toString() != QStringLiteral("staged-1.txt")
                    || !localTransfers.tasks().isEmpty() || !recipient.downloads().isEmpty()
                    || !click(QStringLiteral("cancelBatchSend")))
                    return fail(u"removing one staged file did not keep the other nine unsent");
                step = 18;
            } else if (step == 18) {
                auto *close = control(QStringLiteral("cancelBatchSend"));
                if (close && close->isVisible()) return;
                if (!click(QStringLiteral("discardAttachmentButton"))) return fail(u"could not discard remaining staged files");
                if (drop({QUrl(QStringLiteral("https://example.invalid/file"))})
                    || drop({QUrl::fromLocalFile(fixture.path())})
                    || drop({first, QUrl::fromLocalFile(fixture.path())})
                    || drop({first, first})
                    || drop({first}, Qt::MoveAction)
                    || !draft().isEmpty()) return fail(u"an invalid, duplicate, folder or move-only drop staged files");
                if (!drop({first, other}) || draft().value("name").toString() != QStringLiteral("first file.txt")
                    || !draft().contains("localSource") || window->property("fileBatchCount").toInt() != 2)
                    return fail(u"a Nearby drop did not stage both streamed files");
                if (drop({other}) || window->property("fileBatchCount").toInt() != 2
                    || !localTransfers.tasks().isEmpty() || !recipient.downloads().isEmpty())
                    return fail(u"drop replaced a pending list or sent before confirmation");
                if (!click(QStringLiteral("discardAttachmentButton")) || !draft().isEmpty()
                    || !drop({first, other}) || !click(QStringLiteral("sendButton")))
                    return fail(u"could not explicitly discard and then send both files");
                step = 10;
            } else if (step == 10) {
                auto *firstRow = control(QStringLiteral("reviewFile_0"));
                auto *secondRow = control(QStringLiteral("reviewFile_1"));
                if (!firstRow || !secondRow) return;
                if (firstRow->property("name").toString() != QStringLiteral("first file.txt")
                    || secondRow->property("name").toString() != QStringLiteral("other file.txt")
                    || !localTransfers.tasks().isEmpty() || !recipient.downloads().isEmpty())
                    return fail(u"review must list both filenames without starting transfers");
                if (!click(QStringLiteral("cancelBatchSend")))
                    return fail(u"could not cancel batch confirmation");
                step = 11;
            } else if (step == 11) {
                auto *confirm = control(QStringLiteral("confirmBatchSend"));
                if (confirm && confirm->isVisible()) return;
                if (!recipient.downloads().isEmpty() || window->property("fileBatchCount").toInt() != 2
                    || !click(QStringLiteral("sendButton")))
                    return fail(u"canceling confirmation did not preserve the unsent draft");
                step = 12;
            } else if (step == 12) {
                if (!click(QStringLiteral("confirmBatchSend"))) return;
                step = 2;
            } else if (step == 2) {
                if (recipient.downloads().size() < 2) return;
                QSet<QString> names;
                for (const auto &entry : recipient.downloads()) {
                    const auto row = entry.toMap();
                    QFile received(recipient.copyUrl(row.value("id").toString()).toLocalFile());
                    if (!received.open(QIODevice::ReadOnly) || received.readAll() != contents)
                        return fail(u"Nearby recipient did not get matching bytes");
                    names.insert(row.value("name").toString());
                }
                if (names != QSet<QString>{QStringLiteral("first file.txt"), QStringLiteral("other file.txt")})
                    return fail(u"Nearby filenames changed");
                auto *drawer = window->findChild<QObject *>(QStringLiteral("localFilesSheet"));
                if (drawer) QMetaObject::invokeMethod(drawer, "close");
                if (!deviceHost.start(QStringLiteral("file-drop-fixture"))
                    || !guest.connectToRelay(QUrl(deviceHost.address()), deviceHost.room(), deviceHost.key(),
                                              QStringLiteral("File-drop guest"))
                    || !QMetaObject::invokeMethod(window, "openRooms"))
                    return fail(u"could not start the test room");
                ++step;
            } else if (step == 3) {
                const auto member = peerId(client->peers());
                const auto owner = peerId(guest.peers());
                if (member.isEmpty() || owner.isEmpty()) return;
                client->selectPeer(member);
                guest.selectPeer(owner);
                if (!window->setProperty("internetDirect", true))
                    return fail(u"could not open a room direct message");
                ++step;
            } else if (step == 4) {
                if (!window->property("canAttach").toBool()) return;
                if (!drop({other}) || draft().value("name").toString() != QStringLiteral("other file.txt")
                    || draft().contains("localSource") || !guest.messages().isEmpty())
                    return fail(u"room direct drop did not stage the inline file without sending");
                if (!click(QStringLiteral("sendButton")))
                    return fail(u"could not explicitly send the room direct file");
                ++step;
            } else if (step == 5 && !guest.messages().isEmpty()) {
                const auto received = guest.messages().last().toMap();
                if (received.value("kind").toString() != QStringLiteral("file")
                    || received.value("name").toString() != QStringLiteral("other file.txt")
                    || QByteArray::fromBase64(received.value("data").toString().toLatin1()) != contents)
                    return fail(u"room direct recipient did not get matching file bytes");
                const auto room = rooms.roomList().value(0).toMap().value("id").toString();
                if (room.isEmpty() || !window->setProperty("internetDirect", false)
                    || !click(QStringLiteral("sidebarRoomCard_") + room))
                    return fail(u"could not select the public room feed");
                ++step;
            } else if (step == 6) {
                if (!client->roomFilesSupported()) return;
                const auto groupTarget = QStringLiteral("roomFileDropTarget");
                if (drop({first, QUrl::fromLocalFile(fixture.path())}, Qt::CopyAction, groupTarget))
                    return fail(u"room feed accepted a selection containing a folder");
                if (!drop({first, other}, Qt::CopyAction, groupTarget))
                    return fail(u"room feed did not stage multiple files");
                if (!guest.roomMessages().isEmpty())
                    return fail(u"room feed sent a drop without confirmation");
                if (!click(QStringLiteral("sendRoomTextButton")))
                    return fail(u"room feed did not enable explicit send");
                step = 13;
            } else if (step == 13) {
                if (!guest.roomMessages().isEmpty())
                    return fail(u"room feed sent a drop before review confirmation");
                if (!click(QStringLiteral("confirmBatchSend"))) return;
                step = 7;
            } else if (step == 7 && guest.roomMessages().size() >= 2) {
                QSet<QString> names;
                for (const auto &entry : guest.roomMessages()) {
                    const auto row = entry.toMap();
                    if (row.value("kind").toString() != QStringLiteral("file")
                        || QByteArray::fromBase64(row.value("data").toString().toLatin1()) != contents)
                        return fail(u"room feed recipient did not get matching file bytes");
                    names.insert(row.value("name").toString());
                }
                if (names != QSet<QString>{QStringLiteral("first file.txt"), QStringLiteral("other file.txt")})
                    return fail(u"room feed filenames changed");
                app.exit(0);
            }
        });
        scenario.start();
        QTimer::singleShot(22000, &app, [&] {
            qCritical("File drop fixture timed out at step %d", step);
            app.exit(34);
        });
        return app.exec();
    }
    if (roomPreview) {
        if (persianRoomPreview) preferences.setLanguage(QStringLiteral("fa"));
        window->resize(desktopRoomPreview ? 1120 : 420, 820);
        RelayClient guest(true);
        QTimer scenario;
        scenario.setInterval(60);
        int step = 0;
        QString id;
        const QString guestText = QStringLiteral("Meet at the trailhead at nine?");
        const QString answer = QStringLiteral("Nine works. I’ll bring an extra map.");
        const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
            if (parent->objectName() == name) return parent;
            for (auto *child : parent->childItems()) if (auto *item = self(self, child, name)) return item;
            return nullptr;
        };
        const auto control = [&](const QString &name) { return findVisual(findVisual, window->contentItem(), name); };
        const auto click = [&](const QString &name) {
            const auto *item = control(name);
            return item && item->isVisible() && QMetaObject::invokeMethod(const_cast<QQuickItem *>(item), "clicked");
        };
        QObject::connect(&scenario, &QTimer::timeout, &app, [&] {
            auto *client = rooms.active();
            if (step == 0) {
                if (!deviceHost.start(QStringLiteral("weekend-plan"))
                    || !guest.connectToRelay(QUrl(deviceHost.address()), deviceHost.room(), deviceHost.key(),
                                             QStringLiteral("Mina"))
                    || !click(QStringLiteral("homeRoomsTab"))
                    || (!desktopRoomPreview && !QMetaObject::invokeMethod(window, "openRooms"))) {
                    qCritical("Could not start the room workspace fixture");
                    app.exit(7); return;
                }
                id = rooms.roomList().value(0).toMap().value("id").toString();
                if (desktopRoomPreview && (!control(QStringLiteral("roomDesktopEmpty"))
                        || !control(QStringLiteral("roomDesktopEmpty"))->isVisible()
                        || control(QStringLiteral("internetRoomDirectory"))->isVisible()
                        || window->property("homeTab").toInt() != 1)) {
                    qCritical("The desktop Rooms tab did not switch both panes.");
                    app.exit(7); return;
                }
                ++step;
            } else if (step == 1 && client->roomOwner() && guest.roomChatSupported()) {
                const auto cardName = (desktopRoomPreview ? QStringLiteral("sidebarRoomCard_") : QStringLiteral("internetRoomCard_")) + id;
                auto *card = control(cardName);
                if (!card || !card->isVisible()) return;
                if (persianRoomPreview) {
                    const auto *home = control(QStringLiteral("homePages"));
                    const auto current = home ? home->property("currentItem").value<QObject *>() : nullptr;
                    const auto *bar = control(QStringLiteral("homeRoomsScrollbar"));
                    if (!window->property("rtl").toBool() || !current
                        || current->objectName() != QStringLiteral("homeRoomsPage") || !bar || !bar->parentItem()
                        || qAbs(bar->x() + bar->width() - bar->parentItem()->width()) > 1) {
                        qCritical() << "Persian Rooms geometry:" << window->property("rtl") << current << (current ? current->objectName() : QString())
                                    << bar << (bar ? bar->x() : -1) << (bar ? bar->width() : -1)
                                    << (bar && bar->parentItem() ? bar->parentItem()->width() : -1);
                        app.exit(7); return;
                    }
                }
                if (!click(cardName)
                    || !client->updateRoomOptions(QStringLiteral("Weekend crew"), QStringLiteral("Plan Saturday’s hike together."))
                    || !guest.sendRoomText(guestText)) { app.exit(8); return; }
                ++step;
            } else if (step == 2 && client->roomMessages().size() == 1) {
                if (desktopRoomPreview) {
                    const auto *nearbyPane = control(QStringLiteral("conversationPane"));
                    const auto *roomPane = control(QStringLiteral("roomWorkspace"));
                    const auto *roomChat = control(QStringLiteral("roomChatTimeline"));
                    if (!nearbyPane || !roomPane || !roomChat || !roomChat->isVisible()
                        || !click(QStringLiteral("homeNearbyTab")) || !nearbyPane->isVisible() || roomPane->isVisible()
                        || !click(QStringLiteral("homeRoomsTab")) || nearbyPane->isVisible() || !roomChat->isVisible()
                        || window->property("openRoomId").toString() != id) {
                        qCritical("Switching desktop tabs did not restore the room chat.");
                        app.exit(9); return;
                    }
                }
                auto *roomInput = control(QStringLiteral("roomMessageInput"));
                if (!roomInput) { app.exit(9); return; }
                if (smoke) {
                    auto *send = control(QStringLiteral("sendRoomTextButton"));
                    if (!send || !roomInput->isEnabled() || send->isEnabled()) { app.exit(9); return; }
                    preferences.setSendOnEnter(true);
                    roomInput->forceActiveFocus();
                    roomInput->setProperty("text", QStringLiteral("room draft"));
                    roomInput->setProperty("cursorPosition", 10);
                    QKeyEvent roomNewline(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier, QStringLiteral("\r"));
                    QCoreApplication::sendEvent(window, &roomNewline);
                    if (roomInput->property("text").toString() != QStringLiteral("room draft\n")
                            || client->roomMessages().size() != 1) {
                        qCritical("Room composer: Shift+Enter did not preserve the multiline draft");
                        app.exit(9); return;
                    }
                    roomInput->setProperty("text", QString());
                    QInputMethodEvent preedit(answer, {});
                    QCoreApplication::sendEvent(roomInput, &preedit);
                    if (!send->isEnabled() || !roomInput->property("text").toString().isEmpty()
                        || !click(QStringLiteral("sendRoomTextButton"))) { app.exit(9); return; }
                    QTimer::singleShot(60, roomInput, [roomInput, answer] {
                        QInputMethodEvent commit;
                        commit.setCommitString(answer);
                        QCoreApplication::sendEvent(roomInput, &commit);
                    });
                } else if (!roomInput->setProperty("text", answer)
                    || !click(QStringLiteral("sendRoomTextButton"))) { app.exit(9); return; }
                ++step;
            } else if (step == 3 && guest.roomMessages().size() == 2 && client->roomTitle() == "Weekend crew") {
                if (guest.roomMessages().last().toMap().value("text") != answer
                    || !control(QStringLiteral("joinRoomVoiceButton"))
                    || !control(QStringLiteral("joinRoomVoiceButton"))->isVisible()) { app.exit(10); return; }
                if (args.contains(QStringLiteral("--room-list-preview"))) {
                    if (!click(QStringLiteral("roomDirectoryBack"))) { app.exit(11); return; }
                }
                ++step;
            } else if (step == 4) {
                if (smoke && !capture && !args.contains(QStringLiteral("--room-list-preview"))) {
                    if (!click(QStringLiteral("roomOptionsButton"))) {
                        qCritical("Could not open room options");
                        app.exit(12); return;
                    }
                    ++step;
                } else {
                    const auto shot = window->grabWindow();
                    app.exit(!shot.isNull() && (!capture || shot.save(path)) ? 0 : 12);
                }
            } else if (step == 5) {
                auto *notes = control(QStringLiteral("roomVoiceNotesCheck"));
                auto *calls = control(QStringLiteral("roomGroupCallsCheck"));
                if (!notes || !calls || !notes->isVisible() || !calls->isVisible()) return;
                const auto indicator = [](const QObject *box) {
                    return box->property("indicator").value<QObject *>();
                };
                auto *mark = indicator(calls);
                if (!mark || !indicator(notes) || !calls->property("checked").toBool()) {
                    qCritical("Room options lack visible voice permission indicators");
                    app.exit(12); return;
                }
                const auto checkedColor = mark->property("color").value<QColor>();
                calls->setProperty("checked", false);
                if (!checkedColor.isValid() || checkedColor == mark->property("color").value<QColor>()
                    || !click(QStringLiteral("closeRoomOptions"))
                    || !click(QStringLiteral("roomDirectoryBack"))) {
                    qCritical("Room options did not distinguish a checked voice permission");
                    app.exit(12); return;
                }
                ++step;
            } else if (step == 6) {
                auto *join = control(QStringLiteral("roomJoinOrCreate"));
                if (!join || !join->isVisible() || !join->parentItem()
                    || join->parentItem()->objectName() != (desktopRoomPreview
                         ? QStringLiteral("roomsSidebarHeader") : QStringLiteral("roomsWorkspaceHeader"))
                    || !click(QStringLiteral("roomJoinOrCreate"))) {
                    qCritical("The Rooms directory must show its single Join / Create action in the correct pane.");
                    app.exit(12); return;
                }
                ++step;
            } else if (step == 7) {
                auto *host = control(QStringLiteral("settingsHostLocalRoom"));
                auto *create = control(QStringLiteral("settingsCreateInternetRoom"));
                if (!host || !create || !host->isVisible() || !create->isVisible()) return;
                if (!click(QStringLiteral("settingsHostLocalRoom"))
                    || !control(QStringLiteral("createHostedRoomButton"))
                    || !control(QStringLiteral("createHostedRoomButton"))->isVisible()) {
                    qCritical("Connection cards did not open the corresponding host form");
                    app.exit(12); return;
                }
                ++step;
            } else if (step == 8) {
                const auto *network = control(QStringLiteral("hostNetworkInput"));
                const auto *chevron = control(QStringLiteral("privateNetworkChevron"));
                if (!network || !chevron || !network->isVisible() || !chevron->isVisible()) return;
                // The indicator must not depend on a font containing a chevron
                // glyph. Keep both drawn strokes inside the selector.
                const auto strokes = chevron->childItems();
                if (strokes.size() != 2 || strokes[0]->rotation() * strokes[1]->rotation() >= 0
                    || !network->mapRectToScene(network->boundingRect()).contains(
                        chevron->mapRectToScene(chevron->boundingRect()))) {
                    qCritical("The private-network selector has a missing or misaligned chevron");
                    app.exit(12); return;
                }
                ++step;
                if (desktopRoomPreview) {
                    QKeyEvent press(QEvent::KeyPress, Qt::Key_Left, Qt::AltModifier);
                    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Left, Qt::AltModifier);
                    QCoreApplication::sendEvent(window, &press);
                    QCoreApplication::sendEvent(window, &release);
                } else if (!QMetaObject::invokeMethod(window, "goBack")) {
                    app.exit(12); return;
                }
            } else if (step == 9) {
                const auto *host = control(QStringLiteral("settingsHostLocalRoom"));
                if (!host || !host->isVisible()) {
                    qCritical("Back from the room hosting form must show the connection choices.");
                    app.exit(12); return;
                }
                if (!click(QStringLiteral("settingsBackButton"))) {
                    qCritical("Room setup has no usable Back action.");
                    app.exit(12); return;
                }
                ++step;
            } else if (step == 10) {
                const auto *sheet = control(QStringLiteral("settingsHostLocalRoom"));
                if ((sheet && sheet->isVisible()) || !window->property("internetMode").toBool()) {
                    qCritical("Back from room setup must return to Rooms, not Nearby.");
                    app.exit(12); return;
                }
                app.exit(window->grabWindow().isNull() ? 12 : 0);
            }
        });
        scenario.start();
        QTimer::singleShot(15000, &app, [&] {
            qCritical("Room workspace smoke timed out at step %d", step);
            app.exit(13);
        });
        return app.exec();
    }
    if (smoke && args.contains(QStringLiteral("--quit-preview"))) {
        QTimer::singleShot(0, &app, [&] {
            auto *name = window->findChild<QObject *>(QStringLiteral("displayNameInput"));
            auto *save = window->findChild<QObject *>(QStringLiteral("saveDisplayName"));
            auto *settings = window->findChild<QObject *>(QStringLiteral("drawerSettingsButton"));
            auto *navigation = window->findChild<QObject *>(QStringLiteral("mainNavigationButton"));
            auto *settingsSheet = window->findChild<QObject *>(QStringLiteral("settingsSheet"));
            auto *quit = window->findChild<QObject *>(QStringLiteral("quitNearlineSettings"));
            auto *prompt = window->findChild<QObject *>(QStringLiteral("quitNearlineConfirm"));
            auto *confirm = window->findChild<QObject *>(QStringLiteral("confirmQuitNearline"));
            const auto joined = rooms.join(QUrl(QStringLiteral("https://127.0.0.1:9")),
                QStringLiteral("quit-fixture"), QStringLiteral("QuitFixtureOnly_").repeated(4),
                QStringLiteral("Preview user"));
            auto *relay = rooms.active();
            if (!joined || rooms.roomList().size() != 1
                || relay->state() == QStringLiteral("disconnected")
                || !name || !save || !settings || !navigation || !settingsSheet || !quit || !prompt || !confirm
                || !name->setProperty("text", QStringLiteral("Preview user"))
                || !QMetaObject::invokeMethod(save, "clicked")
                || !mesh.active()
                || !QMetaObject::invokeMethod(navigation, "clicked")
                || !QMetaObject::invokeMethod(settings, "clicked")
                || !settingsSheet->property("visible").toBool()
                || !QMetaObject::invokeMethod(quit, "clicked")
                || !prompt->property("visible").toBool()
                || !QMetaObject::invokeMethod(confirm, "clicked")
                || !quitting || mesh.active() || companion.listening() || deviceHost.active()
                || privateTaskReminders.isActive() || deviceScheduleTimer.isActive()
                || relay->state() != QStringLiteral("disconnected") || rooms.roomList().size() != 1) {
                qCritical("Settings confirmation did not quit the Nearline session");
                app.exit(20);
            }
        });
        QTimer::singleShot(4000, &app, [&] { app.exit(21); });
        return app.exec();
    }
    if (unifiedChatPreview) {
        // This smoke profile is seeded exclusively from the two-process
        // synthetic pairing fixture; never use the live user's data folder.
        window->resize(340, 640);
        const bool restart=args.contains(QStringLiteral("--unified-chat-restart"));
        const bool pinPreview=args.contains(QStringLiteral("--unified-pin-preview"));
        const bool longPreview=args.contains(QStringLiteral("--unified-long-preview"));
        const auto sentBody=longPreview?QStringLiteral("UI fixture routed long message\nسلام\n")+QString(4096,u'س')+QStringLiteral("\nEnd of message"):QStringLiteral("UI fixture routed message");
        const auto findVisual=[&](auto &&self,QQuickItem *parent,const QString &name)->QQuickItem*{
            if(parent->objectName()==name)return parent;
            for(auto *child:parent->childItems())if(auto *item=self(self,child,name))return item;
            return nullptr;
        };
        QTimer scenario;
        scenario.setInterval(120);
        int step=0;
        QString conversation;
        QObject::connect(&scenario,&QTimer::timeout,&app,[&]{
            const auto groups=mesh.experimentalUnifiedGroups();
            if(groups.size()!=1)return;
            const auto group=groups.first().toMap();
            conversation=group.value("conversationId").toString();
            const auto peer=group.value("representative").toString();
            if(step==0){
                auto *row=findVisual(findVisual,window->contentItem(),QStringLiteral("peerRow_")+peer);
                if(!row||!row->isVisible())return;
                if(!QMetaObject::invokeMethod(row,"clicked")){app.exit(201);return;}
                ++step;return;
            }
            auto *pane=findVisual(findVisual,window->contentItem(),QStringLiteral("unifiedAccountConversationPane"));
            auto *timeline=findVisual(findVisual,window->contentItem(),QStringLiteral("unifiedAccountTimeline"));
            auto *input=findVisual(findVisual,window->contentItem(),QStringLiteral("unifiedAccountComposer"));
            auto *send=findVisual(findVisual,window->contentItem(),QStringLiteral("unifiedAccountSend"));
            if(!pane||!pane->isVisible()||!timeline||!input||!send)return;
            int restored=0,pending=0; QString pendingKey;
            for(const auto &value:group.value("messages").toList()){
                const auto message=value.toMap();
                if(message.value("_linkedHistoryOrigin").toString().size()&&message.value("kind")=="text")++restored;
                if(message.value("pendingOnly").toBool()&&message.value("text")==sentBody){++pending;pendingKey=message.value("sourceRecordKey").toString();}
            }
            if(pane->property("conversationId")!=conversation||restored!=2){app.exit(202);return;}
            if(pinPreview){
                QString pinnedKey; bool pinPending=false, pinEnabled=false;
                for(const auto &value:group.value("messages").toList()){
                    const auto row=value.toMap();
                    if(row.value("accountPinKnown").toBool()&&row.value("accountPinned").toBool()){
                        if(!pinnedKey.isEmpty()){app.exit(206);return;}
                        pinnedKey=row.value("sourceRecordKey").toString();
                        pinPending=row.value("pinPending").toBool(); pinEnabled=row.value("pinEnabled").toBool();
                    }
                }
                if(pinnedKey.isEmpty()){app.exit(207);return;}
                if(restart){
                    if(!pinPending||pinEnabled){app.exit(208);return;}
                    scenario.stop();app.exit(window->grabWindow().isNull()?209:0);return;
                }
                if(step==1){
                    if(pinPending||!pinEnabled||!QMetaObject::invokeMethod(pane,"openPinned")){app.exit(210);return;}
                    ++step;return;
                }
                if(step==2){
                    auto *original=findVisual(findVisual,window->contentItem(),QStringLiteral("conversationResult_")+pinnedKey);
                    if(!original||!original->isVisible())return;
                    if(!QMetaObject::invokeMethod(original,"clicked")){app.exit(211);return;}
                    ++step;return;
                }
                if(step==3){
                    if(pane->property("highlightedKey")!=pinnedKey)return;
                    if(!QMetaObject::invokeMethod(pane,"openPinned")){app.exit(212);return;}
                    ++step;return;
                }
                if(step==4){
                    auto *unpin=findVisual(findVisual,window->contentItem(),QStringLiteral("unpinLocal_")+pinnedKey);
                    if(!unpin||!unpin->isVisible())return;
                    if(!QMetaObject::invokeMethod(unpin,"clicked")){app.exit(213);return;}
                    ++step;return;
                }
                if(!pinPending||pinEnabled)return;
                scenario.stop();app.exit(window->grabWindow().isNull()?214:0);return;
            }
            if(step==1&&!restart){
                if(pending||timeline->property("count").toInt()!=2||!input->setProperty("text",sentBody)
                    ||!QMetaObject::invokeMethod(send,"clicked")){app.exit(203);return;}
                ++step;return;
            }
            if(pending!=1||timeline->property("count").toInt()!=3)return;
            if(longPreview&&!restart){
                auto *expand=findVisual(findVisual,window->contentItem(),QStringLiteral("expandMessage_")+pendingKey);
                auto *label=findVisual(findVisual,window->contentItem(),QStringLiteral("messageText_")+pendingKey);
                if(!expand||!label||!expand->isVisible())return;
                const auto shown=label->property("text").toString();
                if(step==2){
                    if(shown.size()>205||shown==sentBody||!QMetaObject::invokeMethod(expand,"clicked")){app.exit(215);return;}
                    ++step;return;
                }
                if(step==3){
                    if(shown!=sentBody)return;
                    if(!QMetaObject::invokeMethod(expand,"clicked")){app.exit(216);return;}
                    ++step;return;
                }
                if(shown.size()>205||shown==sentBody)return;
            }
            if(window->grabWindow().isNull()){app.exit(204);return;}
            scenario.stop();app.exit(0);
        });
        scenario.start();
        QTimer::singleShot(8000,&app,[&]{qCritical("Unified real chat pane did not show restored history/pending send");app.exit(205);});
        return app.exec();
    }
    if (accountUiPreview) {
        window->resize(340, 640);
        QTimer::singleShot(200, &app, [&] {
            auto *devices = window->findChild<QQuickItem *>(QStringLiteral("homeMyDevices"));
            if (!devices || !devices->isVisible() || !QMetaObject::invokeMethod(devices, "clicked")) {
                app.exit(54); return;
            }
            QTimer::singleShot(400, &app, [&] {
                auto *nearbyPane = window->findChild<QObject *>(QStringLiteral("nearbyPairingPanel"));
                auto *legacy = window->findChild<QQuickItem *>(QStringLiteral("accountServiceUrlInput"));
                app.exit(nearbyPane && nearbyPane->property("opened").toBool()
                         && (!legacy || !legacy->isVisible())
                         && privateTaskStore.authenticated() && !window->grabWindow().isNull() ? 0 : 55);
            });
        });
        QTimer::singleShot(5000, &app, [&] { app.exit(58); });
        return app.exec();
    }
    if(chatMovePreview){
        window->resize(340,640);
        const auto findVisual=[&](auto &&self,QQuickItem *parent,const QString &name)->QQuickItem*{
            if(parent->objectName()==name)return parent;
            for(auto *child:parent->childItems())if(auto *item=self(self,child,name))return item;
            return nullptr;
        };
        const auto control=[&](const QString &name){return findVisual(findVisual,window->contentItem(),name);};
        QTimer scenario;scenario.setInterval(100);int step=0,from=-1,to=-1;QString source,target;
        QObject::connect(&scenario,&QTimer::timeout,&app,[&]{
            if(source.isEmpty()||target.isEmpty())for(const auto &value:mesh.peers()){
                const auto row=value.toMap();if(!row.value("online").toBool())continue;
                if(row.value("name")=="Mina")source=row.value("id").toString();
                if(row.value("name")=="Reorder target")target=row.value("id").toString();
            }
            if(source.isEmpty()||target.isEmpty())return;
            auto *a=control("peerRow_"+source),*b=control("peerRow_"+target);
            if(!a||!b||!a->isVisible()||!b->isVisible())return;
            if(step==0){
                if(!window->setProperty("selectingHomeChats",true)||!QMetaObject::invokeMethod(a,"clicked")){app.exit(247);return;}
                ++step;return;
            }
            if(step==1){
                auto *move=control("homeMoveToPosition");
                if(!a->property("chosen").toBool()||!move||!move->isVisible()||!move->isEnabled())return;
                from=a->property("index").toInt();to=b->property("index").toInt();
                if(from==to||!QMetaObject::invokeMethod(move,"clicked")){app.exit(248);return;}
                ++step;return;
            }
            if(step==2){
                if(window->property("moveHomeChatId").toString()!=source||!b->property("moveDestination").toBool())return;
                if(!QMetaObject::invokeMethod(b,"clicked")){app.exit(249);return;}
                ++step;return;
            }
            if(step==3){
                if(!window->property("moveHomeChatId").toString().isEmpty()||a->property("index").toInt()!=to||b->property("index").toInt()!=from)return;
                auto *pin=control("homePinSelected");if(!pin||!QMetaObject::invokeMethod(pin,"clicked")){app.exit(250);return;}
                ++step;return;
            }
            if(step==4){
                // Re-select the pinned source if the existing pin action clears selection.
                if(!a->property("pinned").toBool())return;
                if(!a->property("chosen").toBool()&&!QMetaObject::invokeMethod(a,"clicked")){app.exit(251);return;}
                ++step;return;
            }
            auto *move=control("homeMoveToPosition");if(!a->property("chosen").toBool()||!move||!move->isVisible())return;
            if(move->isEnabled()){app.exit(252);return;} // pinned singleton has no destination
            scenario.stop();app.exit(0);
        });
        scenario.start();QTimer::singleShot(10000,&app,[&]{qCritical("No-drag move fixture timed out at step %d",step);app.exit(253);});return app.exec();
    }
    if (args.contains(QStringLiteral("--chat-layout-preview"))) {
        window->setMinimumSize(QSize(320, 480));
        window->resize(320, 640);
        QImage photo(84, 56, QImage::Format_RGB32);
        photo.fill(QColor(232, 60, 110));
        previewPeer->setSharedProfilePhoto(SharedAvatar::encode(photo));
        auto *setup = window->findChild<QObject *>(QStringLiteral("nameSheet"));
        auto *drawer = window->findChild<QObject *>(QStringLiteral("mainNavigationDrawer"));
        auto *nav = window->findChild<QQuickItem *>(QStringLiteral("mainNavigationButton"));
        if (!setup || !drawer || !nav) return 36;
        if (setup->property("visible").toBool()) {
            // --smoke starts without a profile, unlike --capture. Go through
            // first-run UI so its modal dimmer is actually dismissed.
            auto *name = window->findChild<QObject *>(QStringLiteral("displayNameInput"));
            auto *save = window->findChild<QObject *>(QStringLiteral("saveDisplayName"));
            if (!name || !save || !name->setProperty("text", QStringLiteral("Saeed"))
                || !QMetaObject::invokeMethod(save, "clicked") || !mesh.active())
                return 36;
        }
        QTimer scenario;
        scenario.setInterval(120);
        int step = 0;
        QElapsedTimer photoReadySince;
        QPointer<QQuickItem> nearbyRow;
        QElapsedTimer holdTimer;
        QPointF holdPoint;
        QString heldPeer;
        QPointer<QQuickItem> holdGrab;
        const auto holdEvent = [&](bool down) {
            const QPointF global = window->mapToGlobal(holdPoint.toPoint());
            QMouseEvent event(down ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease,
                              holdPoint, global, Qt::LeftButton, down ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &event);
        };
        const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
            if (parent->objectName() == name) return parent;
            for (auto *child : parent->childItems()) if (auto *item = self(self, child, name)) return item;
            return nullptr;
        };
        const auto findNearbyRow = [&](const QString &peer) {
            return findVisual(findVisual, window->contentItem(), QStringLiteral("peerRow_") + peer);
        };
        const auto clickAt = [&](QPointF local, Qt::MouseButton button) {
            const QPointF global = window->mapToGlobal(local.toPoint());
            QMouseEvent down(QEvent::MouseButtonPress, local, global, button, button, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &down);
            QMouseEvent up(QEvent::MouseButtonRelease, local, global, button, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &up);
        };
        QObject::connect(&scenario, &QTimer::timeout, &app, [&] {
            if (step == 0) {
                if (setup->property("visible").toBool()) return;
                if (!nav->isVisible() || !nav->isEnabled() || !QMetaObject::invokeMethod(nav, "clicked")) {
                    qCritical("Chat layout: left menu opener is not usable on the home screen");
                    app.exit(36); return;
                }
                ++step;
                return;
            }
            if (step == 1) {
                if (!drawer->property("opened").toBool()) return;
                auto *close = drawer->findChild<QQuickItem *>(QStringLiteral("closeNavigationDrawer"));
                if (!close) close = window->findChild<QQuickItem *>(QStringLiteral("closeNavigationDrawer"));
                if (!close || !close->isVisible()) {
                    qCritical("Chat layout: drawer did not expose a close action");
                    app.exit(36); return;
                }
                clickAt(QPointF(window->width() - 3, window->height() / 2), Qt::LeftButton);
                ++step;
                return;
            }
            if (step == 2) {
                if (drawer->property("visible").toBool()) return;
                const auto peer = firstOnlinePeer(mesh);
                const auto other = firstOnlinePeer(*previewPeer);
                if (peer.isEmpty() || other.isEmpty()) return;
                nearbyRow = findNearbyRow(peer);
                if (!nearbyRow) return;
                // Trigger the same model property notification as a metadata
                // refresh. It must not recreate a row whose identity is stable.
                emit mesh.peersChanged();
                step = 21;
                return;
            }
            if (step == 21) {
                const auto peer = firstOnlinePeer(mesh);
                const auto other = firstOnlinePeer(*previewPeer);
                if (!nearbyRow || findNearbyRow(peer) != nearbyRow.data()) {
                    qCritical("Chat layout: a Nearby refresh recreated an unchanged avatar row");
                    app.exit(37); return;
                }
                if (!capture) {
                    heldPeer = peer;
                    holdGrab = findVisual(findVisual, nearbyRow, QStringLiteral("nearbyReorderGrab_") + heldPeer);
                    if (!holdGrab || !holdGrab->isVisible()) return;
                    holdPoint = holdGrab->mapToScene(QPointF(holdGrab->width() * 0.55, holdGrab->height()/2));
                    holdEvent(true);
                    holdTimer.start();
                    step = 22;
                    return;
                }
                step = 25;
            }
            if (step == 22) {
                // Wait for the real first hold, not a platform-specific timer
                // guess. The selected toolbar may relayout the list.
                if (!window->property("selectingHomeChats").toBool() || !nearbyRow ||
                    !nearbyRow->property("chosen").toBool()) {
                    if (holdTimer.elapsed() < 2500) return;
                    holdEvent(false);
                    qCritical("Chat layout: first Nearby long press did not enter selected mode");
                    app.exit(37); return;
                }
                holdEvent(false);
                holdTimer.restart();
                step = 24;
                return;
            }
            if (step == 24) {
                // A distinct second gesture begins only after the release,
                // layout polish and selected-row geometry have settled.
                if (holdTimer.elapsed() < 300) return;
                nearbyRow = findNearbyRow(heldPeer);
                holdGrab = nearbyRow ? findVisual(findVisual, nearbyRow, QStringLiteral("nearbyReorderGrab_") + heldPeer) : nullptr;
                if (!nearbyRow || !holdGrab || !holdGrab->isVisible() ||
                    !nearbyRow->property("chosen").toBool() || holdGrab->width()<=0 || holdGrab->height()<=0) {
                    if (holdTimer.elapsed() < 2500) return;
                    qCritical("Chat layout: selected Nearby row not ready for a second press");
                    app.exit(37); return;
                }
                // Only a point intersecting the clipped list viewport is
                // a real user-reachable hit, regardless of platform font metrics.
                auto *list = window->findChild<QQuickItem *>(QStringLiteral("peerList"));
                if (!list) { app.exit(37); return; }
                const QRectF viewport(list->mapToScene(QPointF(0,0)), QSizeF(list->width(),list->height()));
                const QRectF rowRect(holdGrab->mapToScene(QPointF(0,0)), QSizeF(holdGrab->width(),holdGrab->height()));
                const QRectF reachable = rowRect.intersected(viewport).intersected(QRectF(0,0,window->width(),window->height()));
                if (reachable.width() < 12 || reachable.height() < 12) {
                    if (holdTimer.elapsed() < 2500) return;
                    qCritical() << "Chat layout: selected row clipped out of viewport" << rowRect << viewport;
                    app.exit(37); return;
                }
                holdPoint = QPointF(reachable.left()+reachable.width()*0.55, reachable.center().y());
                holdEvent(true);
                if (!holdGrab->property("pressed").toBool() || !holdGrab->property("wasChosen").toBool()) {
                    qCritical() << "Chat layout: second pointer press not delivered to selected row"
                                << holdPoint << rowRect << viewport;
                    holdEvent(false); app.exit(37); return;
                }
                holdTimer.restart();
                step = 23;
                return;
            }
            if (step == 23) {
                auto *list = window->findChild<QQuickItem *>(QStringLiteral("peerList"));
                if (!list || list->property("dragId").toString() != heldPeer) {
                    if (holdTimer.elapsed() < 2500) return;
                    qCritical()<<"Chat layout: second Nearby long press did not arm drag; pressed"
                               <<(holdGrab && holdGrab->property("pressed").toBool())
                               <<"wasChosen"<<(holdGrab && holdGrab->property("wasChosen").toBool())
                               <<"didHold"<<(holdGrab && holdGrab->property("didHold").toBool())
                               <<"scrolling"<<(holdGrab && holdGrab->property("scrolling").toBool());
                    holdEvent(false);
                    app.exit(37); return;
                }
                holdEvent(false);
                if (!list->property("dragId").toString().isEmpty()) {
                    qCritical("Chat layout: Nearby drop did not clear drag mode");
                    app.exit(37); return;
                }
                auto *cancel = window->findChild<QQuickItem *>(QStringLiteral("homeEndSelection"));
                if (!cancel || !QMetaObject::invokeMethod(cancel, "clicked")) {
                    app.exit(37); return;
                }
                step=25;
            }
            if (step == 25) {
                const auto peer = firstOnlinePeer(mesh);
                const auto other = firstOnlinePeer(*previewPeer);
                mesh.selectPeer(peer);
                previewPeer->selectPeer(other);
                previewPeer->send(QStringLiteral("A short first message"));
                previewPeer->send(QStringLiteral("And another one"));
                step = 3;
                return;
            }
            const auto control = [&](const char *name) { return window->findChild<QQuickItem *>(QString::fromLatin1(name)); };
            const auto frame = [](QQuickItem *item) {
                return item && item->isVisible() ? item->mapRectToScene(QRectF(0, 0, item->width(), item->height())) : QRectF{};
            };
            auto *input = control("messageInput");
            auto *clip = control("attachFileButton");
            auto *mic = control("recordVoiceButton");
            auto *send = control("sendButton");
            auto *photoItem = control("chatHeaderProfileImage");
            auto *toolbar = control("mainAppToolbar");
            auto *profileHeader = control("chatHeaderProfile");
            auto *profileSheet = window->findChild<QObject *>(QStringLiteral("peerProfileSheet"));
            if (step == 3 && mesh.messages().size() >= 2 && photoItem && photoItem->isVisible()
                && photoItem->property("imageReady").toBool() && toolbar && !toolbar->isVisible()) {
                auto *profile = control("editNameButton");
                if (!profile || profile->isVisible()) {
                    qCritical("Chat layout: the compact chat exposes the desktop profile shortcut");
                    app.exit(37); return;
                }
            }
            if (step == 4) {
                auto *profile = control("editNameButton");
                if (!toolbar || !toolbar->isVisible() || !nav->isVisible() || !profile || !profile->isVisible()
                    || !profileHeader || !profileHeader->isVisible()
                    || frame(toolbar).bottom() >= frame(profileHeader).top()) {
                    qCritical("Chat layout: the desktop shell did not keep its toolbar and profile beside the chat");
                    app.exit(37); return;
                }
                if (!capture) {
#ifdef Q_OS_ANDROID
                    Q_UNUSED(clickAt);
#else
                    if (profileSheet && profileSheet->property("visible").toBool()) return;
                    const auto directPeerId = mesh.selectedPeerId();
                    const QPointF chatPoint(window->width() * 0.72, window->height() * 0.5);
                    clickAt(chatPoint, Qt::BackButton);
                    if (directPeerId.isEmpty() || !mesh.selectedPeerId().isEmpty()
                        || !window->property("canGoForward").toBool()) {
                        qCritical("Chat layout: mouse Back did not leave the current conversation");
                        app.exit(87); return;
                    }
                    clickAt(chatPoint, Qt::ForwardButton);
                    if (mesh.selectedPeerId() != directPeerId || window->property("canGoForward").toBool()) {
                        qCritical("Chat layout: mouse Forward did not reopen the same conversation");
                        app.exit(87); return;
                    }
                    QCoreApplication::processEvents();
#endif
                    const auto draftKey = QStringLiteral("peer:") + mesh.selectedPeerId();
                    preferences.setSendOnEnter(true);
                    if (!input || !input->setProperty("text", QStringLiteral("first sent draft"))) { app.exit(85); return; }
                    input->setProperty("cursorPosition", 16);
                    input->forceActiveFocus();
                    const auto countBeforeNewline = mesh.messages().size();
                    QKeyEvent newline(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier, QStringLiteral("\r"));
                    QCoreApplication::sendEvent(window, &newline);
                    if (input->property("text").toString() != QStringLiteral("first sent draft\n")
                            || mesh.messages().size() != countBeforeNewline) {
                        qCritical("Chat composer: Shift+Enter should insert a newline without sending");
                        app.exit(85); return;
                    }
                    QKeyEvent letters(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
                    QCoreApplication::sendEvent(window, &letters);
                    QKeyEvent submit(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
                    QCoreApplication::sendEvent(window, &submit);
                    if (!input->property("text").toString().isEmpty()
                        || !preferences.conversationState().value(draftKey).toMap().value("draft").toString().isEmpty()
                        || mesh.messages().size() != countBeforeNewline + 1
                        || mesh.messages().last().toMap().value("text") != QStringLiteral("first sent draft\nx")) {
                        qCritical("Chat composer: Enter did not send the multiline draft and clear the editor");
                        app.exit(85); return;
                    }
                    const auto sentCount = mesh.messages().size();
                    if (!input->setProperty("text", QStringLiteral("preserve this draft"))) {
                        app.exit(85); return;
                    }
                    input->forceActiveFocus();
                    QGuiApplication::clipboard()->setImage(photo);
                    QKeyEvent paste(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier, QStringLiteral("v"));
                    QCoreApplication::sendEvent(window, &paste);
                    QGuiApplication::clipboard()->clear();
                    if (window->property("fileBatchCount").toInt() != 1
                        || input->property("text").toString() != QStringLiteral("preserve this draft")
                        || mesh.messages().size() != sentCount) {
                        qCritical("Chat composer: Ctrl+V did not preview an image without sending or altering the draft");
                        app.exit(86); return;
                    }
                }
                if (!capture) {
                    auto *presence = control("chatHeaderPresence");
                    if (!presence || presence->property("text").toString() != QStringLiteral("Online")) {
                        qCritical() << "Chat header: an online peer should only show Online"
                                    << (presence ? presence->property("text").toString() : QString());
                        app.exit(88); return;
                    }
                    const auto lastSeen = mesh.nearbyLastSeenMilliseconds(mesh.selectedPeerId());
                    mesh.setActive(false);
                    QCoreApplication::processEvents();
                    const auto subtitle = presence->property("text").toString();
                    if (lastSeen <= 0 || !subtitle.startsWith(QStringLiteral("Last online: "))
                            || subtitle == QStringLiteral("Last online: unknown")) {
                        qCritical() << "Chat header: an offline peer should show its known last online time" << subtitle << lastSeen;
                        app.exit(88); return;
                    }
                }
                app.exit(capture && !window->grabWindow().save(path) ? 39 : 0);
                return;
            }
            if (mesh.messages().size() < 2 || !photoItem || !photoItem->isVisible()
                || !photoItem->property("imageReady").toBool()) return;
            if (!photoReadySince.isValid()) photoReadySince.start();
            if (!input || !clip || !mic || !send || clip->parentItem() != mic->parentItem() || nav->isVisible()
                    || !toolbar || toolbar->isVisible() || !profileHeader || !profileHeader->isVisible()
                    || !profileSheet || frame(profileHeader).width() <= frame(photoItem).width() + 50
                    || !clip->isEnabled() || !mic->isEnabled()
                    || frame(clip).width() < 44 || frame(mic).width() < 44
                    || frame(send).right() > window->width() || frame(input).width() < 120) {
                qCritical() << "Chat layout: composer controls do not fit a 320 px viewport"
                            << frame(input) << frame(clip) << frame(mic) << frame(send)
                            << "window" << window->width() << "nav visible" << nav->isVisible()
                            << "can attach/record" << (clip && clip->isEnabled()) << (mic && mic->isEnabled())
                            << "composer parents" << (input ? input->parentItem() : nullptr)
                            << (clip ? clip->parentItem() : nullptr) << (mic ? mic->parentItem() : nullptr);
                if (capture) window->grabWindow().save(path);
                app.exit(37); return;
            }
            const auto shot = window->grabWindow();
            if (shot.isNull()) { app.exit(38); return; }
            const auto region = frame(photoItem);
            const auto colorAt = [&](const QPointF &point) {
                const auto p = (point * shot.devicePixelRatio()).toPoint();
                return shot.rect().contains(p) ? shot.pixelColor(p) : QColor();
            };
            const auto center = colorAt(region.center());
            const auto corner = colorAt(region.topLeft() + QPointF(1, 1));
            const auto bar = colorAt(QPointF(3, region.center().y()));
            const auto expectedBar = window->property("sidebar").value<QColor>();
            // Drawer.visible can become false before the scene graph removes
            // the modal dimmer. Compare a clear part of the chat header to its
            // undimmed theme color before testing the actual photo pixels.
            if (bar.rgb() != expectedBar.rgb()) return;
            const auto photoColor = [](const QColor &c) { return c.red() > 200 && c.green() < 90 && c.blue() > 70; };
            if (!photoColor(center) || photoColor(corner)) {
                // Canvas may still be committing the first paint after its
                // imageLoaded notification. Keep the final pixel check strict.
                if (photoReadySince.elapsed() < 500) return;
                qCritical() << "Chat layout: avatar image missing or not circular" << region << center << corner;
                app.exit(38); return;
            }
            if (!QMetaObject::invokeMethod(profileHeader, "clicked")
                || !profileSheet->property("visible").toBool()) {
                qCritical("Chat layout: the contact header did not open the peer profile");
                app.exit(38); return;
            }
            if (capture) { app.exit(shot.save(path) ? 0 : 39); return; }
            if (!QMetaObject::invokeMethod(profileSheet, "close")) { app.exit(38); return; }
            window->resize(1160, 760);
            ++step;
        });
        scenario.start();
        QTimer::singleShot(7000, &app, [&] {
            qCritical() << "Chat layout smoke timed out at step" << step
                        << "drawer visible" << drawer->property("visible")
                        << "online IDs" << firstOnlinePeer(mesh) << firstOnlinePeer(*previewPeer)
                        << "messages" << mesh.messages().size() << "photo bytes"
                        << window->property("nearbyHeaderPhoto").toUrl().toEncoded().size();
            if (const auto *photo = window->findChild<QQuickItem *>(QStringLiteral("chatHeaderProfileImage")))
                qCritical() << "Photo state" << photo->isVisible() << photo->property("imageReady")
                            << photo->property("available") << photo->property("cachedPhoto").toUrl().toEncoded().size();
            app.exit(40);
        });
        return app.exec();
    }
    if (profilePreview) {
        QTimer::singleShot(250, &app, [&, path] {
            auto *sheet = window->findChild<QObject *>(QStringLiteral("nameSheet"));
            app.exit(sheet && sheet->property("opened").toBool() && window->grabWindow().save(path) ? 0 : 6);
        });
        return app.exec();
    }
    if (smoke) {
        QTimer::singleShot(0, &app, [&] {
            auto *sheet = window->findChild<QObject *>(QStringLiteral("nameSheet"));
            auto *input = window->findChild<QObject *>(QStringLiteral("displayNameInput"));
            auto *save = window->findChild<QObject *>(QStringLiteral("saveDisplayName"));
            if (!sheet || !input || !save || !sheet->property("opened").toBool() || mesh.active()
                    || !QMetaObject::invokeMethod(save, "clicked")
                    || !sheet->property("opened").toBool()
                    || sheet->property("fieldError").toString().isEmpty()) {
                app.exit(6);
                return;
            }
            if (!input->setProperty("text", QStringLiteral("  Saeed  "))
                    || !QMetaObject::invokeMethod(save, "clicked")
                    || sheet->property("opened").toBool()
                    || mesh.displayName() != QStringLiteral("Saeed") || !mesh.active()) {
                app.exit(6);
                return;
            }
            if (!QMetaObject::invokeMethod(window, "selectHomeTab", Q_ARG(QVariant, QVariant(1)))
                || !window->property("internetMode").toBool() || !mesh.active()
                || !window->setProperty("lanPaused", true) || mesh.active()
                || !window->setProperty("lanPaused", false) || !mesh.active()
                || !QMetaObject::invokeMethod(window, "goBack") || window->property("internetMode").toBool()
                || !mesh.active())
                app.exit(18);
        });
    }
    QTimer::singleShot(340, &app, [&] {
        if (discoveryPreview) return;
        mesh.selectPeer(firstOnlinePeer(mesh));
        previewPeer->selectPeer(firstOnlinePeer(*previewPeer));
        if (mesh.selectedPeerId().isEmpty() || previewPeer->selectedPeerId().isEmpty()) {
            app.exit(4);
            return;
        }
        previewPeer->send(QStringLiteral("Hey Saeed, I just opened Nearline. Can you see me?"));
        QTimer::singleShot(100, &app, [&] {
            const auto response = QStringLiteral("Yep. You appeared as soon as I opened the app.");
            if (!smoke) { mesh.send(response); return; }
            // Exercise the real composer when a mobile-style IME still owns the
            // visible text. The offscreen input method can't commit on demand,
            // so simulate an asynchronous platform commit after activating Send.
            auto *input = window->findChild<QQuickItem *>(QStringLiteral("messageInput"));
            auto *send = window->findChild<QQuickItem *>(QStringLiteral("sendButton"));
            if (!input || !send || !input->isEnabled() || send->isEnabled()) { app.exit(19); return; }
            input->forceActiveFocus();
            QInputMethodEvent preedit(response, {});
            QCoreApplication::sendEvent(input, &preedit);
            if (!input->property("text").toString().isEmpty() || !send->isEnabled()) {
                qCritical("Nearby Send was disabled while the IME composed text");
                app.exit(19); return;
            }
            if (!QMetaObject::invokeMethod(send, "clicked") || !input->property("text").toString().isEmpty()) {
                app.exit(19); return;
            }
            QTimer::singleShot(60, input, [input, response] {
                QInputMethodEvent commit;
                commit.setCommitString(response);
                QCoreApplication::sendEvent(input, &commit);
            });
        });
        QTimer::singleShot(200, &app, [&] { previewPeer->send(QStringLiteral("That was easy. See you in the lab at 10?")); });
        QTimer::singleShot(300, &app, [&] { mesh.send(QStringLiteral("I’ll be there.")); });
    });
    const auto shareFixture = sharedFilesPreview ? std::make_unique<QTemporaryDir>() : nullptr;
    QTimer::singleShot(780, &app, [&] {
        if (sharedFilesPreview) {
            auto *sheet = window->findChild<QObject *>(QStringLiteral("localFilesSheet"));
            auto *picker = window->findChild<QObject *>(QStringLiteral("sharedFilesPicker"));
            if (!sheet || !picker || !shareFixture->isValid()
                || !QMetaObject::invokeMethod(window, "openMySharedFiles")) {
                app.exit(14); return;
            }
            const auto *meta = picker->metaObject();
            const int modeIndex = meta->indexOfEnumerator("FileMode");
            if (modeIndex < 0 || picker->property("fileMode").toInt() != meta->enumerator(modeIndex).keyToValue("OpenFiles")) {
                app.exit(15); return;
            }
            const auto notes = shareFixture->filePath(QStringLiteral("Project notes.txt"));
            QFile noteFile(notes);
            if (!noteFile.open(QIODevice::WriteOnly) || noteFile.write("Nearline shared file preview\n") <= 0) {
                app.exit(16); return;
            }
            noteFile.close();
            const auto sketch = shareFixture->filePath(QStringLiteral("Layout sketch.png"));
            QImage sketchImage(32, 32, QImage::Format_RGB32);
            sketchImage.fill(Qt::darkGreen);
            if (!sketchImage.save(sketch) || !localTransfers.addShares({QUrl::fromLocalFile(notes), QUrl::fromLocalFile(sketch)})
                || localTransfers.shares().size() != 2) {
                app.exit(17); return;
            }
            if (smoke && !capture) {
                auto *add = sheet->findChild<QObject *>(QStringLiteral("addSharedFiles"));
                auto *all = sheet->findChild<QObject *>(QStringLiteral("bulkFileAll"));
                auto *remove = sheet->findChild<QObject *>(QStringLiteral("bulkFileDelete"));
                auto *confirm = sheet->findChild<QObject *>(QStringLiteral("bulkFileConfirm"));
                auto ids = [&] { return sheet->property("selection").toList(); };
                const auto firstId = localTransfers.shares().first().toMap().value("id");
                if (!add || !all || !remove || !confirm || !add->property("visible").toBool()
                    || all->property("visible").toBool()
                    || !QMetaObject::invokeMethod(sheet, "toggleSelection", Q_ARG(QVariant, firstId), Q_ARG(QVariant, QVariant(true)))
                    || ids().size() != 1
                    || !QMetaObject::invokeMethod(all, "clicked") || ids().size() != 2
                    || !QMetaObject::invokeMethod(all, "clicked") || !ids().isEmpty()
                    || !QMetaObject::invokeMethod(sheet, "toggleSelection", Q_ARG(QVariant, firstId), Q_ARG(QVariant, QVariant(true)))
                    || !QMetaObject::invokeMethod(remove, "clicked")
                    || !QMetaObject::invokeMethod(confirm, "accept")
                    || localTransfers.shares().size() != 1 || !ids().isEmpty()
                    || !QFileInfo::exists(notes) || !QFileInfo::exists(sketch)) {
                    qCritical("Shared Area selection, All toggle, or original preservation failed");
                    app.exit(18); return;
                }
                QTimer::singleShot(90, &app, [&, sheet] {
                    const auto findVisual = [&](auto &&self, QQuickItem *parent, const QString &name) -> QQuickItem * {
                        if (parent->objectName() == name && parent->isVisible()) return parent;
                        for (auto *child : parent->childItems())
                            if (auto *item = self(self, child, name)) return item;
                        return nullptr;
                    };
                    auto *name = findVisual(findVisual, window->contentItem(), QStringLiteral("sharedFileName"));
                    auto *size = findVisual(findVisual, window->contentItem(), QStringLiteral("sharedFileSize"));
                    auto *menu = findVisual(findVisual, window->contentItem(), QStringLiteral("sharedFileActions"));
                    auto *heading = sheet->findChild<QObject *>(QStringLiteral("localFilesHeading"));
                    if (!name || !size || !menu || !heading
                        || heading->property("text").toString() != QStringLiteral("My shared files")
                        || qAbs(name->mapToScene({0, 0}).x() - size->mapToScene({0, 0}).x()) > 1
                        || menu->mapToScene({0, 0}).x() < name->mapToScene({0, 0}).x()
                        || !QMetaObject::invokeMethod(menu, "clicked")) {
                        qCritical("Compact Shared Area name/status alignment or actions menu failed");
                        app.exit(19); return;
                    }
                    QTimer::singleShot(60, &app, [&, sheet, findVisual] {
                        auto *removeAction = findVisual(findVisual, window->contentItem(), QStringLiteral("removeSharedFile"));
                        if (!removeAction) {
                            qCritical("Shared Area actions menu did not expose Remove");
                            app.exit(20); return;
                        }
                        if (!QMetaObject::invokeMethod(sheet, "close")
                            || !QMetaObject::invokeMethod(window, "openLocalDownloads")
                            || sheet->property("page").toString() != "downloads") {
                            qCritical("Separate Downloads entry failed");
                            app.exit(21);
                        }
                    });
                });

            }
            return;
        }
        if (!settingsPreview) return;
        auto *navigation = window->findChild<QObject *>(QStringLiteral("mainNavigationButton"));
        auto *button = window->findChild<QObject *>(QStringLiteral("drawerSettingsButton"));
        if (!navigation || !button || !QMetaObject::invokeMethod(navigation, "clicked")
            || !QMetaObject::invokeMethod(button, "clicked")) app.exit(5);
    });
    QTimer::singleShot(1100, &app, [&, path] {
        const auto shot = window->grabWindow();
        const bool realConversation = discoveryPreview ? !firstOnlinePeer(mesh).isEmpty()
            : mesh.messages().size() == 4 && previewPeer->messages().size() == 4;
        const auto received = previewPeer->messages();
        const bool sentFromComposer = !smoke || std::any_of(received.cbegin(), received.cend(), [](const auto &row) {
            const auto entry = row.toMap();
            return !entry.value("outgoing").toBool()
                && entry.value("text") == QStringLiteral("Yep. You appeared as soon as I opened the app.");
        });
        const bool good = !shot.isNull() && realConversation && sentFromComposer
            && (!capture || shot.save(path));
        app.exit(good ? 0 : 1);
    });
    return app.exec();
}
