#include "attachments.h"
#include "peerhub.h"
#include "preferences.h"
#include "relayclient.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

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
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    const int captureArg = args.indexOf(QStringLiteral("--capture"));
    const bool capture = captureArg >= 0;
    const bool smoke = args.contains(QStringLiteral("--smoke"));
    QCoreApplication::setOrganizationName(QStringLiteral("SaeedSamples"));
    QCoreApplication::setApplicationName(capture || smoke
        ? QStringLiteral("NearlineChatPreview") : QStringLiteral("NearlineChat"));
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
    std::unique_ptr<PeerHub> previewPeer;
    if (capture || smoke) {
        mesh.setDisplayName(QStringLiteral("Saeed"));
        previewPeer = std::make_unique<PeerHub>(companionOptions);
        previewPeer->setDisplayName(QStringLiteral("Mina"));
    }
    Preferences preferences;
    RelayClient relay;
    Attachments attachments;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("lanMesh"), &mesh);
    engine.rootContext()->setContextProperty(QStringLiteral("relay"), &relay);
    engine.rootContext()->setContextProperty(QStringLiteral("attachments"), &attachments);
    engine.rootContext()->setContextProperty(QStringLiteral("preferences"), &preferences);
    engine.load(QUrl(QStringLiteral("qrc:/nearline/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!window) return 1;
    if (!(capture || smoke)) return app.exec();

    if (capture && captureArg + 1 >= args.size()) return 2;
    const auto path = capture ? args.at(captureArg + 1) : QString();
    const bool narrow = args.contains(QStringLiteral("--phone-preview"));
    const bool discoveryPreview = args.contains(QStringLiteral("--discovery-preview"));
    const bool settingsPreview = args.contains(QStringLiteral("--settings-preview"));
    window->resize(narrow ? 420 : 1160, narrow ? 820 : 760);
    preferences.setThemeMode(args.contains(QStringLiteral("--light-preview")) || smoke
        ? QStringLiteral("light") : QStringLiteral("dark"));
    preferences.setPaletteName(args.contains(QStringLiteral("--ember-preview")) ? QStringLiteral("ember")
        : (args.contains(QStringLiteral("--iris-preview")) || smoke ? QStringLiteral("iris") : QStringLiteral("aurora")));
    QTimer::singleShot(340, &app, [&] {
        if (discoveryPreview) return;
        mesh.selectPeer(firstOnlinePeer(mesh));
        previewPeer->selectPeer(firstOnlinePeer(*previewPeer));
        if (mesh.selectedPeerId().isEmpty() || previewPeer->selectedPeerId().isEmpty()) {
            app.exit(4);
            return;
        }
        previewPeer->send(QStringLiteral("Hey Saeed, I just opened Nearline. Can you see me?"));
        QTimer::singleShot(100, &app, [&] { mesh.send(QStringLiteral("Yep. You appeared as soon as I opened the app.")); });
        QTimer::singleShot(200, &app, [&] { previewPeer->send(QStringLiteral("That was easy. See you in the lab at 10?")); });
        QTimer::singleShot(300, &app, [&] { mesh.send(QStringLiteral("I’ll be there.")); });
    });
    QTimer::singleShot(780, &app, [&] {
        if (!settingsPreview) return;
        auto *button = window->findChild<QObject *>(QStringLiteral("settingsButton"));
        if (!button || !QMetaObject::invokeMethod(button, "clicked")) app.exit(5);
    });
    QTimer::singleShot(1100, &app, [&, path] {
        const auto shot = window->grabWindow();
        const bool realConversation = discoveryPreview ? !firstOnlinePeer(mesh).isEmpty()
            : mesh.messages().size() == 4 && previewPeer->messages().size() == 4;
        const bool good = !shot.isNull() && realConversation
            && (!capture || shot.save(path));
        app.exit(good ? 0 : 1);
    });
    return app.exec();
}
