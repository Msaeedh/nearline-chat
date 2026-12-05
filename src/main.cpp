#include "attachments.h"
#include "localtransfers.h"
#include "devicehost.h"
#include "sharedavatar.h"
#include "invites.h"
#include "notices.h"
#include "peerhub.h"
#include "preferences.h"
#include "roomhub.h"
#include "voiceclient.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QLockFile>
#include <QStandardPaths>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QInputMethodEvent>
#include <QMetaEnum>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTimer>
#include <QSet>
#ifdef Q_OS_WIN
#include <QApplication>
#include <QIcon>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QSystemTrayIcon>
#endif
#include <QUrl>

#include <algorithm>
#include <memory>

namespace {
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
#endif
#ifdef Q_OS_WIN
    QApplication app(argc, argv);
#else
    QGuiApplication app(argc, argv);
#endif
    const auto args = app.arguments();
    const int captureArg = args.indexOf(QStringLiteral("--capture"));
    const bool capture = captureArg >= 0;
    const bool smoke = args.contains(QStringLiteral("--smoke"));
    const bool profilePreview = capture && args.contains(QStringLiteral("--profile-preview"));
    const bool roomPreview = (capture || smoke) && args.contains(QStringLiteral("--room-preview"));
    QCoreApplication::setOrganizationName(QStringLiteral("SaeedSamples"));
    QCoreApplication::setApplicationName(capture || smoke
        ? QStringLiteral("NearlineChatPreview") : QStringLiteral("NearlineChat"));
    QCoreApplication::setApplicationVersion(QStringLiteral(NEARLINE_APP_VERSION));
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    // All portable copies under one OS user share the persisted Nearby
    // identity and chat files, so only one live desktop owner is safe.
    std::unique_ptr<QLockFile> profileOwner;
    if (!(capture || smoke)) {
        const auto dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (!dataPath.isEmpty() && QDir().mkpath(dataPath)) {
            profileOwner = std::make_unique<QLockFile>(QDir(dataPath).filePath(QStringLiteral("nearline-desktop.lock")));
            profileOwner->setStaleLockTime(0);
        }
        if (!profileOwner || !profileOwner->tryLock(0)) {
            const bool busy = profileOwner && profileOwner->error() == QLockFile::LockFailedError;
            const auto reason = busy
                ? QObject::tr("Nearline is already open for this user. Use that window, or quit Nearline from the system tray before opening another copy.")
                : QObject::tr("Nearline could not open the local profile for safe writing.");
#ifdef Q_OS_WIN
            QMessageBox::information(nullptr, QObject::tr("Nearline Chat"), reason);
#else
            qWarning().noquote() << reason;
#endif
            return busy ? 6 : 7;
        }
    }
#endif
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    PeerHub::DiscoveryOptions options;
    PeerHub::DiscoveryOptions companionOptions;
    if (capture || smoke) {
        QUdpSocket left, right;
        if (!left.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress)
            || !right.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress)) return 3;
        options.bindPort = left.localPort();
        companionOptions.bindPort = right.localPort();
        options.loopbackTargets = {companionOptions.bindPort};
        companionOptions.loopbackTargets = {options.bindPort};
        options.heartbeatMs = companionOptions.heartbeatMs = 80;
        options.savePreferences = companionOptions.savePreferences = false;
    }
    PeerHub mesh(options);
    LocalTransfers localTransfers(&mesh, {}, !(capture || smoke));
    std::unique_ptr<PeerHub> previewPeer;
    if (capture || smoke) {
        if ((capture && !profilePreview) || roomPreview) mesh.setDisplayName(QStringLiteral("Saeed"));
        previewPeer = std::make_unique<PeerHub>(companionOptions);
        previewPeer->setDisplayName(QStringLiteral("Mina"));
    }
    Preferences preferences;
    RoomHub rooms(roomPreview);
    if (!(capture || smoke) && !mesh.displayName().isEmpty())
        rooms.restoreRooms(mesh.displayName());
    const auto updateAvatar = [&] {
        const auto jpeg = preferences.profilePhotoShared()
            ? SharedAvatar::fromLocalPng(preferences.profilePhoto()) : QByteArray();
        mesh.setSharedProfilePhoto(jpeg);
        rooms.setSharedProfilePhoto(jpeg);
    };
    QObject::connect(&preferences, &Preferences::profilePhotoChanged, &mesh, updateAvatar);
    QObject::connect(&preferences, &Preferences::profilePhotoSharedChanged, &mesh, updateAvatar);
    if (!(capture || smoke)) updateAvatar();
    DeviceHost deviceHost(roomPreview);
    QObject::connect(&deviceHost, &DeviceHost::started, &rooms, [&] {
        if (rooms.join(QUrl(deviceHost.address()), deviceHost.room(), deviceHost.key(), mesh.displayName()))
            rooms.active()->setRoomOwnerKey(deviceHost.ownerKey());
    });
    VoiceClient voice;
    Invites invites;
    Notices notices;
    Attachments attachments;
    voice.setRelay(rooms.active());
    QObject::connect(&rooms, &RoomHub::activeChanged, &voice, [&] { voice.setRelay(rooms.active()); });
    const auto notifyMessage = [&](const QString &roomId, const QString &roomName,
                                   const QString &sender, const QString &payloadKind) {
        const auto kind = payloadKind == QStringLiteral("text") ? QStringLiteral("message") : payloadKind;
        const auto title = kind == QStringLiteral("voice") ? QObject::tr("Voice note from %1").arg(sender)
            : kind == QStringLiteral("file") ? QObject::tr("File from %1").arg(sender)
            : QObject::tr("Message from %1").arg(sender);
        notices.post(kind, title, roomName, roomId, true);
    };
    QObject::connect(&mesh, &PeerHub::incomingMessage, &notices, [&](const auto &name, const auto &kind) {
        notifyMessage({}, QObject::tr("Nearby"), name, kind);
    });
    QObject::connect(&mesh, &PeerHub::peerPresenceChanged, &notices, [&](const auto &name, bool online) {
        notices.post(QStringLiteral("room"), online ? QObject::tr("%1 is nearby").arg(name) :
            QObject::tr("%1 is no longer nearby").arg(name), QObject::tr("Nearby"));
    });
    QObject::connect(&mesh, &PeerHub::deliveryFailed, &notices, [&](const auto &name) {
        notices.post(QStringLiteral("connection"), QObject::tr("Message not delivered"),
            QObject::tr("Check the connection to %1.").arg(name), {}, true);
    });
    QObject::connect(&rooms, &RoomHub::incomingMessage, &notices, notifyMessage);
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
            notices.post("room", QObject::tr("Voice call connected"), {});
        if (state == QStringLiteral("idle") && !note.isEmpty() && note != lastVoiceNotice)
            notices.post("room", QObject::tr("Voice call"), note);
        lastVoiceState = state;
        lastVoiceNotice = note;
    });
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("lanMesh"), &mesh);
    engine.rootContext()->setContextProperty(QStringLiteral("localTransfers"), &localTransfers);
    engine.rootContext()->setContextProperty(QStringLiteral("rooms"), &rooms);
    engine.rootContext()->setContextProperty(QStringLiteral("voice"), &voice);
    engine.rootContext()->setContextProperty(QStringLiteral("invites"), &invites);
    engine.rootContext()->setContextProperty(QStringLiteral("notices"), &notices);
    engine.rootContext()->setContextProperty(QStringLiteral("attachments"), &attachments);
    engine.rootContext()->setContextProperty(QStringLiteral("preferences"), &preferences);
    engine.rootContext()->setContextProperty(QStringLiteral("deviceHost"), &deviceHost);
#ifdef Q_OS_WIN
    const bool canTray = !capture && !smoke && QSystemTrayIcon::isSystemTrayAvailable();
#else
    const bool canTray = false;
#endif
    engine.rootContext()->setContextProperty(QStringLiteral("canHostInTray"), canTray);
    engine.load(QUrl(QStringLiteral("qrc:/nearline/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!window) return 1;
#ifdef Q_OS_ANDROID
    // The Activity can keep the Qt session alive after its native surface goes
    // away. Do not retain graphics tied to the old surface; request fresh frames
    // on resume and after Android has had a chance to reattach the SurfaceView.
    window->setPersistentGraphics(false);
    window->setPersistentSceneGraph(false);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, window,
        [window](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive) {
                window->requestUpdate();
                for (int delay : {50, 250}) QTimer::singleShot(delay, window, [window] {
                    if (QGuiApplication::applicationState() == Qt::ApplicationActive)
                        window->requestUpdate();
                });
            }
        });
#endif
#ifdef Q_OS_WIN
    QSystemTrayIcon tray;
    QMenu trayMenu;
    if (canTray) {
        QPixmap pix(48, 48);
        pix.fill(Qt::transparent);
        QPainter paint(&pix);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.setPen(Qt::NoPen);
        paint.setBrush(QColor(QStringLiteral("#163d36")));
        paint.drawRoundedRect(QRect(0, 0, 48, 48), 11, 11);
        auto font = paint.font();
        font.setPixelSize(28);
        font.setBold(true);
        paint.setFont(font);
        paint.setPen(QColor(QStringLiteral("#a9e3ca")));
        paint.drawText(pix.rect(), Qt::AlignCenter, QStringLiteral("N"));
        paint.end();
        tray.setIcon(QIcon(pix));
        tray.setContextMenu(&trayMenu);
        const auto open = [window] { window->showNormal(); window->raise(); window->requestActivate(); };
        trayMenu.addAction(QObject::tr("Open Nearline"), window, open);
        trayMenu.addAction(QObject::tr("Stop hosting"), &deviceHost, [&] { open(); deviceHost.stop(); });
        trayMenu.addSeparator();
        trayMenu.addAction(QObject::tr("Quit Nearline"), &app, [&] { deviceHost.stop(); app.quit(); });
        QObject::connect(&tray, &QSystemTrayIcon::activated, window, [&](QSystemTrayIcon::ActivationReason why) {
            if (why == QSystemTrayIcon::Trigger || why == QSystemTrayIcon::DoubleClick) open();
        });
        QObject::connect(&deviceHost, &DeviceHost::changed, &tray, [&] {
            tray.setToolTip(QObject::tr("Nearline · Hosting %1").arg(deviceHost.room()));
            tray.setVisible(deviceHost.active());
            if (!deviceHost.active() && !window->isVisible()) open();
        });
        if (!(capture || smoke)) return app.exec();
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
    if (roomPreview) {
        window->resize(420, 820);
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
                    || !click(QStringLiteral("chooseInternetNetwork"))) {
                    qCritical("Could not start the room workspace fixture");
                    app.exit(7); return;
                }
                id = rooms.roomList().value(0).toMap().value("id").toString();
                ++step;
            } else if (step == 1 && client->roomOwner() && guest.roomChatSupported()) {
                auto *card = control(QStringLiteral("internetRoomCard_") + id);
                if (!card || !card->isVisible()) return;
                if (!click(QStringLiteral("internetRoomCard_") + id)
                    || !client->updateRoomOptions(QStringLiteral("Weekend crew"), QStringLiteral("Plan Saturday’s hike together."))
                    || !guest.sendRoomText(guestText)) { app.exit(8); return; }
                ++step;
            } else if (step == 2 && client->roomMessages().size() == 1) {
                auto *roomInput = control(QStringLiteral("roomMessageInput"));
                if (!roomInput) { app.exit(9); return; }
                if (smoke) {
                    auto *send = control(QStringLiteral("sendRoomTextButton"));
                    if (!send || !roomInput->isEnabled() || send->isEnabled()) { app.exit(9); return; }
                    roomInput->forceActiveFocus();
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
                const auto shot = window->grabWindow();
                app.exit(!shot.isNull() && (!capture || shot.save(path)) ? 0 : 12);
            }
        });
        scenario.start();
        QTimer::singleShot(15000, &app, [&] {
            qCritical("Room workspace smoke timed out at step %d", step);
            app.exit(13);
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
            auto *internet = window->findChild<QObject *>(QStringLiteral("chooseInternetNetwork"));
            if (!internet || !QMetaObject::invokeMethod(internet, "clicked")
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
            return;
        }
        if (!settingsPreview) return;
        auto *button = window->findChild<QObject *>(QStringLiteral("settingsButton"));
        if (!button || !QMetaObject::invokeMethod(button, "clicked")) app.exit(5);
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
