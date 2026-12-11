#include "attachments.h"
#include "microphoneaccess.h"
#include "relayclient.h"
#include "voiceclient.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QHostAddress>
#include <QImage>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>

#include <functional>

namespace {
using MicrophoneAccess::Result;
Result nextPermissionResult = Result::RetryableDenial;
int permissionRequests = 0, permissionCallbacks = 0, settingsOpened = 0;
}

// Keep the real Qt voice clients and the real HTTP relay in this test, but
// emulate native permission callbacks so every authorization branch can run
// on CI without a microphone or OS dialog.
void MicrophoneAccess::request(QObject *context, Callback callback) {
    ++permissionRequests;
    const auto result = nextPermissionResult;
    QTimer::singleShot(0, context, [callback = std::move(callback), result] {
        ++permissionCallbacks;
        callback(result);
    });
}

bool MicrophoneAccess::openSettings() {
    ++settingsOpened;
    return true;
}

namespace {
bool await(const std::function<bool()> &condition, int timeout = 10000) {
    QElapsedTimer clock;
    clock.start();
    while (!condition()) {
        QCoreApplication::processEvents();
        if (clock.elapsed() > timeout) return false;
        QThread::msleep(10);
    }
    return true;
}
QString peer(const RelayClient &relay, const QString &name) {
    for (const auto &row : relay.peers()) {
        const auto m = row.toMap();
        if (m.value("name").toString() == name && m.value("online").toBool()) return m.value("id").toString();
    }
    return {};
}
}

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    const bool video = args.size() == 4 && args.at(3) == "--video-tls";
    if (args.size() != 3 && !video) return 2;
    Attachments notes;
    notes.startRecording();
    if (!await([&] { return notes.statusText().contains("denied"); }) || notes.microphoneNeedsSettings()
        || notes.recording()) return 20;
    nextPermissionResult = Result::SettingsRequired;
    notes.startRecording();
    if (!await([&] { return notes.microphoneNeedsSettings(); }) || notes.recording()) return 21;
    notes.openMicrophoneSettings();
    if (settingsOpened != 1) return 22;
    nextPermissionResult = Result::Granted;
    const auto beforeNoteRetry = permissionCallbacks;
    notes.startRecording();
    if (!await([&] { return permissionCallbacks > beforeNoteRetry; }) || notes.microphoneNeedsSettings())
        return 30;
    // Permission recovery is exercised even on hosts without an audio input.
    // Discard any recording a host with a microphone did start.
    notes.cancelRecording();
    nextPermissionResult = Result::Unavailable;
    notes.startRecording();
    if (!await([&] { return notes.statusText().contains("could not finish"); })
        || notes.microphoneNeedsSettings() || notes.recording()) return 31;
    nextPermissionResult = Result::RetryableDenial;
    notes.startRecording();
    if (!await([&] { return !notes.microphoneNeedsSettings() && notes.statusText().contains("denied"); })) return 23;
    notes.startRecording();
    notes.cancelRecording();
    const auto previousNote = notes.statusText();
    QCoreApplication::processEvents();
    if (notes.statusText() != previousNote || notes.recording()) return 24;
    QTemporaryDir tmp;
    QFile config(tmp.filePath(QStringLiteral("rooms.json")));
    if (!tmp.isValid() || !config.open(QIODevice::WriteOnly)) return 3;
    const QString key = QStringLiteral("integration_47Pz8vYng20Gm6sCRaF91OwD");
    config.write(QStringLiteral("{\"test-room\":\"%1\"}").arg(key).toUtf8());
    config.close();
    QTcpServer reserve;
    if (!reserve.listen(QHostAddress::LocalHost, 0)) return 4;
    const QString port = QString::number(reserve.serverPort());
    const QUrl url((video ? QStringLiteral("https://127.0.0.1:") : QStringLiteral("http://127.0.0.1:")) + port);
    reserve.close();
    QStringList serverArgs = {args.at(2), QStringLiteral("--config"), config.fileName(),
                              QStringLiteral("--port"), port};
    if (video) {
        const auto openssl = QStandardPaths::findExecutable("openssl");
        if (openssl.isEmpty() || !QSslSocket::supportsSsl()) return 77;
        const auto certPath = tmp.filePath("fixture.pem"), keyPath = tmp.filePath("fixture.key");
        QProcess gen;
        gen.start(openssl, {"req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                  "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
                  "-keyout", keyPath, "-out", certPath});
        if (!gen.waitForFinished(7000) || gen.exitCode()) return 33;
        auto ssl = QSslConfiguration::defaultConfiguration();
        const auto certs = QSslCertificate::fromPath(certPath);
        if (certs.size() != 1) return 34;
        ssl.addCaCertificates(certs);
        QSslConfiguration::setDefaultConfiguration(ssl);
        const auto wrapper = QStringLiteral(
            "import json,ssl,sys; from pathlib import Path;"
            "sys.path.insert(0,str(Path(sys.argv[1]).parent)); from nearline_relay import Relay,Server;"
            "s=Server(('127.0.0.1',int(sys.argv[3])),Relay(json.load(open(sys.argv[2]))));"
            "ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(sys.argv[4],sys.argv[5]);"
            "s.socket=ctx.wrap_socket(s.socket,server_side=True);"
            "print('Nearline relay listening',flush=True); s.serve_forever()");
        serverArgs = {QStringLiteral("-c"), wrapper, args.at(2), config.fileName(), port, certPath, keyPath};
    }
    QProcess server;
    const auto exercise = [&] {
        server.start(args.at(1), serverArgs);
        if (!server.waitForStarted(2000) || !server.waitForReadyRead(2000)
            || !server.readAllStandardOutput().contains("Nearline relay listening")) return 5;
        RelayClient a(true), b(true), c(true);
        const auto room = QStringLiteral("test-room");
        if (!a.connectToRelay(url, room, key, QStringLiteral("Mina"))
            || !b.connectToRelay(url, room, key, QStringLiteral("Saeed"))
            || !c.connectToRelay(url, room, key, QStringLiteral("Niloofar"))
            || !await([&] { return !peer(a, QStringLiteral("Saeed")).isEmpty()
                                && !peer(b, QStringLiteral("Mina")).isEmpty()
                                && !peer(c, QStringLiteral("Mina")).isEmpty(); })) return 6;
        VoiceClient av, bv, cv;
        av.setMuted(true); bv.setMuted(true); cv.setMuted(true);
        av.setRelay(&a); bv.setRelay(&b); cv.setRelay(&c);
        if (video) {
            if (!await([&] { return av.videoSupported() && bv.videoSupported() && cv.videoSupported(); })) return 35;
            av.dialVideo(peer(a, QStringLiteral("Saeed")));
            if (!await([&] { return av.state() == "outgoing" && bv.state() == "incoming"; })
                || !av.videoCall() || !bv.videoCall() || cv.state() != "idle") return 36;
            // A UI action invoking the camera while ringing cannot start native capture.
            av.setCameraOn(true); bv.setCameraOn(true);
            if (av.cameraOn() || bv.cameraOn() || !av.localVideo().isEmpty() || !bv.localVideo().isEmpty()) return 37;
            bv.accept();
            if (!await([&] { return av.state() == "active" && bv.state() == "active"; })
                || av.cameraOn() || bv.cameraOn() || cv.state() != "idle"
                || !cv.remoteVideo().isEmpty()) return 38;
            if (!await([&] { return av.remoteVideo().size() == 1 && bv.remoteVideo().size() == 1; })) return 39;
            av.leave();
            if (!await([&] { return av.state() == "idle" && bv.state() == "idle"; })) return 40;
            av.joinGroupVideo();
            if (!await([&] { return av.state() == "active" && bv.groupVideoActive() && cv.groupVideoActive(); })) return 41;
            bv.joinGroupVideo(); cv.joinGroupVideo();
            if (!await([&] { return av.remoteVideo().size() == 2 && bv.remoteVideo().size() == 2
                                  && cv.remoteVideo().size() == 2; })) return 42;
            bv.leave();
            if (!await([&] { return av.remoteVideo().size() == 1 && cv.remoteVideo().size() == 1
                                  && bv.state() == "idle" && bv.remoteVideo().isEmpty(); })) return 43;
            // Simulate a dedicated Windows audience window with a generated picture only;
            // exercise the real TLS relay and Qt receiver without requesting any camera/capture.
            RelayClient presenter(true);
            if (!presenter.connectToRelay(url, room, key, QStringLiteral("Presenter"))
                || !await([&] { return presenter.state() == "online"; })) return 45;
            QNetworkAccessManager share;
            const auto post = [&](QJsonObject extra) {
                QNetworkRequest request(presenter.voiceEndpoint());
                request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
                auto body = presenter.voiceCredentials();
                body.insert("videoCapable", true);
                body.insert("presentationCapable", true);
                for (auto it = extra.begin(); it != extra.end(); ++it) body.insert(it.key(), it.value());
                auto *reply = share.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
                const bool finished = await([&] { return reply->isFinished(); }, 2000);
                if (!finished) reply->abort();
                const auto response = finished && reply->error() == QNetworkReply::NoError
                    ? QJsonDocument::fromJson(reply->readAll()).object() : QJsonObject{};
                reply->deleteLater();
                QElapsedTimer limiter;
                limiter.start();
                await([&] { return limiter.elapsed() >= 70; }, 250);
                return response;
            };
            if (post({{"action", "join-group-video"}}).value("state").toString() != "active") return 46;
            QImage slide(160, 120, QImage::Format_RGB32);
            slide.fill(Qt::magenta);
            QByteArray jpeg;
            QBuffer buffer(&jpeg);
            buffer.open(QIODevice::WriteOnly);
            if (!slide.save(&buffer, "JPEG")) return 47;
            const auto live = QJsonObject{{"action", "poll"}, {"presentation", "live"},
                {"slides", QString::fromLatin1(jpeg.toBase64())}};
            if (post(live).isEmpty()
                || !await([&] { return av.presentationStage() == "live" && cv.presentationStage() == "live"
                                     && !av.presentationImage().isEmpty() && !cv.presentationImage().isEmpty(); }, 1800)
                || av.presenterName() != "Presenter" || bv.presentationStage() != "off"
                || av.canPresentWindow() || !bv.presentationImage().isEmpty()) return 48;
            if (post({{"action", "poll"}, {"presentation", "paused"}}).isEmpty()
                || !await([&] { return av.presentationStage() == "paused" && av.presentationImage().isEmpty()
                                     && cv.presentationStage() == "paused" && cv.presentationImage().isEmpty(); }, 1800)) return 49;
            if (post(live).isEmpty() || !await([&] { return !av.presentationImage().isEmpty(); }, 1800)) return 50;
            if (post({{"action", "poll"}}).isEmpty()
                || !await([&] { return av.presentationStage() == "off" && av.presentationImage().isEmpty()
                                     && cv.presentationStage() == "off"; }, 1800)) return 51;
            av.leave(); cv.leave();
            return 0;
        }
        if (av.videoSupported() || av.videoCall()) return 44;
        av.dial(peer(a, QStringLiteral("Saeed")));
        if (!await([&] { return av.state() == QStringLiteral("outgoing")
                                && bv.state() == QStringLiteral("incoming"); })) return 7;
        if (bv.peerName() != QStringLiteral("Mina") || cv.state() != QStringLiteral("idle")) return 8;
        bv.accept();
        if (!await([&] { return av.state() == QStringLiteral("active")
                                && bv.state() == QStringLiteral("active"); })) return 9;
        if (av.mode() != QStringLiteral("direct") || av.participants().size() != 1) return 10;
        nextPermissionResult = Result::RetryableDenial;
        bv.setMuted(false);
        if (!await([&] { return bv.canRetryMicrophone(); }) || bv.state() != QStringLiteral("active")
            || bv.microphoneNeedsSettings()) return 25;
        nextPermissionResult = Result::SettingsRequired;
        bv.retryMicrophone();
        if (!await([&] { return bv.microphoneNeedsSettings(); }) || bv.canRetryMicrophone()) return 26;
        bv.openMicrophoneSettings();
        if (settingsOpened != 2) return 27;
        bv.setMuted(true);
        av.leave();
        if (!await([&] { return av.state() == QStringLiteral("idle")
                                && bv.state() == QStringLiteral("idle"); })) return 11;
        av.joinGroup();
        if (!await([&] { return av.state() == QStringLiteral("active")
                                && bv.groupActive() && cv.groupActive(); })) return 12;
        bv.joinGroup(); cv.joinGroup();
        if (!await([&] { return av.participants().size() == 2 && bv.participants().size() == 2
                                && cv.participants().size() == 2; })) return 13;
        if (av.mode() != QStringLiteral("group") || !av.muted()) return 14;
        nextPermissionResult = Result::SettingsRequired;
        av.setMuted(false);
        if (!await([&] { return av.microphoneNeedsSettings(); }) || av.state() != QStringLiteral("active")) return 28;
        av.setMuted(true);
        nextPermissionResult = Result::Granted;
        const int beforeRecovery = permissionRequests;
        av.setMuted(false);
        if (!await([&] { return !av.microphoneNeedsSettings() && permissionRequests > beforeRecovery; })
            || av.state() != QStringLiteral("active")) return 29;
        av.setMuted(true);
        bv.suspend();
        if (!await([&] { return av.participants().size() == 1 && bv.state() == QStringLiteral("idle"); })) return 15;
        bv.resume();
        if (!await([&] { return bv.groupActive(); }) || bv.state() != QStringLiteral("idle")) return 16;
        cv.setRelay(nullptr);
        if (!await([&] { return av.participants().isEmpty(); })) return 17;
        av.leave();
        if (!await([&] { return av.state() == QStringLiteral("idle") && !bv.groupActive(); })) return 18;
        return 0;
    };
    const int status = exercise();
    if (server.state() != QProcess::NotRunning) {
        server.kill();
        server.waitForFinished(2000);
    }
    if (status) qCritical("Voice integration failed at check %d", status);
    return status;
}
