#pragma once

#include <QByteArray>
#include <QList>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslServer>
#include <QString>

class QHostAddress;
class QNetworkReply;
class QNetworkRequest;
class QSslSocket;

namespace NearlineSecurity {
// The private key stays in the installation's local app-data directory.
// Empty configurations/pins are never a signal to fall back to plaintext.
QSslConfiguration deviceConfiguration();
QByteArray deviceFingerprint();
QByteArray fingerprint(const QSslCertificate &certificate);
QString newDeviceInvite();
QByteArray inviteFingerprint(const QString &invite);

// Ordinary HTTPS uses Qt's platform trust checks. Local HTTPS requires an
// independently received invite pin before the request can send sensitive data.
void configureHttps(QNetworkRequest &request, bool deviceHosted);
void verifyDeviceReply(QNetworkReply *reply, const QByteArray &expectedFingerprint);
bool onlyLocalTrustErrors(const QList<QSslError> &errors);
bool validLocalCertificate(const QSslCertificate &certificate);
QSslSocket *newDirectSocket(QObject *parent, const QByteArray &expectedFingerprint);
bool bindDirectSource(QSslSocket *socket, const QHostAddress &source);
void configureDirectServer(QSslServer &server, QObject *context);

class BoundedTlsServer : public QSslServer {
protected:
    void incomingConnection(qintptr descriptor) override;
};
}
