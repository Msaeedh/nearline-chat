#include "transportsecurity.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QLockFile>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QSslKey>
#include <QSslSocket>
#include <QStandardPaths>

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509.h>

#include <memory>

namespace {
constexpr auto identityName = "transport-identity.pem";
constexpr auto invitePrefix = "NL2_";
constexpr qsizetype encodedSize = 43;
constexpr qsizetype certificateLimit = 12 * 1024;
const QByteArray keyHeader = "-----BEGIN PRIVATE KEY-----";
template<class T, void (*Free)(T *)> using OpenSslPtr = std::unique_ptr<T, decltype(Free)>;

QByteArray readIdentity(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > certificateLimit)
        return {};
    return file.readAll();
}

QByteArray makeIdentity() {
    OpenSslPtr<EVP_PKEY, EVP_PKEY_free> key(EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", size_t(2048)), EVP_PKEY_free);
    OpenSslPtr<X509, X509_free> cert(X509_new(), X509_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new(BIO_s_mem()), BIO_free);
    if (!key || !cert || !bio) return {};
    unsigned char unique[16];
    if (RAND_bytes(unique, sizeof(unique)) != 1) return {};
    unique[0] = (unique[0] & 0x7f) | 0x40;
    OpenSslPtr<BIGNUM, BN_free> serial(BN_bin2bn(unique, sizeof(unique), nullptr), BN_free);
    if (!serial || !BN_to_ASN1_INTEGER(serial.get(), X509_get_serialNumber(cert.get()))
        || X509_set_version(cert.get(), 2) != 1
        || !X509_gmtime_adj(X509_getm_notBefore(cert.get()), -86400)
        || !X509_gmtime_adj(X509_getm_notAfter(cert.get()), 60L * 60L * 24L * 365L * 5L)
        || X509_set_pubkey(cert.get(), key.get()) != 1) return {};
    auto *name = X509_get_subject_name(cert.get());
    static const unsigned char commonName[] = "Nearline Device";
    if (!name || X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, commonName, -1, -1, 0) != 1
        || X509_set_issuer_name(cert.get(), name) != 1
        || X509_sign(cert.get(), key.get(), EVP_sha256()) <= 0
        || PEM_write_bio_X509(bio.get(), cert.get()) != 1
        || PEM_write_bio_PrivateKey(bio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1)
        return {};
    char *pem = nullptr;
    const auto length = BIO_get_mem_data(bio.get(), &pem);
    return length > 0 && length <= certificateLimit ? QByteArray(pem, length) : QByteArray{};
}

QByteArray identity() {
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (directory.isEmpty() || !QDir().mkpath(directory)) return {};
    const auto path = QDir(directory).filePath(QString::fromLatin1(identityName));
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(1500)) return {};
    // Never silently rotate a corrupted or expired identity; invite pins and
    // Nearby trust records on other devices refer to this certificate.
    if (QFileInfo::exists(path)) return readIdentity(path);
    const auto pem = makeIdentity();
    if (pem.isEmpty()) return {};
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || file.write(pem) != pem.size() || !file.commit()) return {};
    return pem;
}

QByteArray decodeToken(QByteArray bytes) {
    if (bytes.size() != encodedSize) return {};
    const auto result = QByteArray::fromBase64Encoding(bytes,
        QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    return result && result.decoded.size() == 32
        && result.decoded.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) == bytes
        ? result.decoded : QByteArray{};
}
QByteArray encodeToken(const QByteArray &bytes) {
    return bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}
}

QSslConfiguration NearlineSecurity::deviceConfiguration() {
    // OpenSSL provides mutual TLS in QueryPeer mode on both release targets.
    // The Schannel backend treats QueryPeer like VerifyNone on the server.
    if (!QSslSocket::supportsSsl() || QSslSocket::activeBackend() != QStringLiteral("openssl")) return {};
    static const auto configuration = [] {
        const auto pem = identity();
        const auto index = pem.indexOf(keyHeader);
        if (index <= 0) return QSslConfiguration{};
        const QSslCertificate certificate(pem.left(index), QSsl::Pem);
        const QSslKey key(pem.mid(index), QSsl::Rsa, QSsl::Pem);
        if (key.isNull() || !validLocalCertificate(certificate)) return QSslConfiguration{};
        auto cfg = QSslConfiguration::defaultConfiguration();
        cfg.setProtocol(QSsl::TlsV1_2OrLater);
        cfg.setLocalCertificate(certificate);
        cfg.setPrivateKey(key);
        cfg.setSslOption(QSsl::SslOptionDisableSessionTickets, true);
        cfg.setSslOption(QSsl::SslOptionDisableSessionSharing, true);
        cfg.setSslOption(QSsl::SslOptionDisableSessionPersistence, true);
        return cfg;
    }();
    return validLocalCertificate(configuration.localCertificate()) ? configuration : QSslConfiguration{};
}

QByteArray NearlineSecurity::fingerprint(const QSslCertificate &certificate) {
    return certificate.isNull() ? QByteArray{} : certificate.digest(QCryptographicHash::Sha256);
}

QByteArray NearlineSecurity::deviceFingerprint() {
    return fingerprint(deviceConfiguration().localCertificate());
}

QString NearlineSecurity::newDeviceInvite() {
    const auto pin = deviceFingerprint();
    QByteArray secret(32, Qt::Uninitialized);
    if (pin.size() != 32 || RAND_bytes(reinterpret_cast<unsigned char *>(secret.data()), 32) != 1) return {};
    return QString::fromLatin1(QByteArray(invitePrefix) + encodeToken(pin) + '_' + encodeToken(secret));
}

QByteArray NearlineSecurity::inviteFingerprint(const QString &invite) {
    const QByteArray value = invite.toLatin1();
    if (value.size() != 4 + encodedSize + 1 + encodedSize || !value.startsWith(invitePrefix)
        || value.at(4 + encodedSize) != '_' || decodeToken(value.right(encodedSize)).isEmpty()) return {};
    return decodeToken(value.mid(4, encodedSize));
}
bool NearlineSecurity::onlyLocalTrustErrors(const QList<QSslError> &errors) {
    for (const auto &error : errors) {
        switch (error.error()) {
        case QSslError::SelfSignedCertificate:
        case QSslError::SelfSignedCertificateInChain:
        case QSslError::HostNameMismatch:
        case QSslError::UnableToGetLocalIssuerCertificate:
        case QSslError::UnableToVerifyFirstCertificate:
        case QSslError::CertificateUntrusted:
            break;
        default: return false;
        }
    }
    return true;
}

void NearlineSecurity::configureHttps(QNetworkRequest &request, bool deviceHosted) {
    if (request.url().scheme() != QStringLiteral("https")) return; // loopback fixtures only
    auto cfg = QSslConfiguration::defaultConfiguration();
    cfg.setProtocol(QSsl::TlsV1_2OrLater);
    cfg.setPeerVerifyMode(QSslSocket::VerifyPeer);
    if (deviceHosted) {
        // Device hosts speak HTTP/1.1. A pin cannot authorize an unrelated
        // origin via HTTP/2 connection reuse, cookies, or redirect semantics.
        cfg.setSslOption(QSsl::SslOptionDisableSessionTickets, true);
        cfg.setSslOption(QSsl::SslOptionDisableSessionSharing, true);
        cfg.setSslOption(QSsl::SslOptionDisableSessionPersistence, true);
        request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        request.setRawHeader("Connection", "close");
    }
    request.setSslConfiguration(cfg);
}

void NearlineSecurity::verifyDeviceReply(QNetworkReply *reply, const QByteArray &expected) {
    const auto matches = [reply, expected] {
        const auto cert = reply->sslConfiguration().peerCertificate();
        return expected.size() == 32 && fingerprint(cert) == expected && validLocalCertificate(cert);
    };
    QObject::connect(reply, &QNetworkReply::sslErrors, reply, [reply, matches](const QList<QSslError> &errors) {
        if (matches() && onlyLocalTrustErrors(errors)) reply->ignoreSslErrors(errors);
        else { reply->setProperty("nearlineTlsRejected", true); reply->abort(); }
    });
    QObject::connect(reply, &QNetworkReply::encrypted, reply, [reply, matches] {
        if (!matches()) { reply->setProperty("nearlineTlsRejected", true); reply->abort(); }
    });
}


bool NearlineSecurity::validLocalCertificate(const QSslCertificate &certificate) {
    const auto now = QDateTime::currentDateTimeUtc();
    return !certificate.isNull() && certificate.effectiveDate().isValid() && certificate.expiryDate().isValid()
        && certificate.effectiveDate() <= now && certificate.expiryDate() > now && !certificate.isBlacklisted();
}

QSslSocket *NearlineSecurity::newDirectSocket(QObject *parent, const QByteArray &expected) {
    auto cfg = deviceConfiguration();
    if (expected.size() != 32 || cfg.localCertificate().isNull()) return nullptr;
    auto *socket = new QSslSocket(parent);
    socket->setProxy(QNetworkProxy::NoProxy);
    cfg.setPeerVerifyMode(QSslSocket::VerifyPeer);
    socket->setSslConfiguration(cfg);
    const auto matches = [socket, expected] {
        const auto cert = socket->peerCertificate();
        return validLocalCertificate(cert) && fingerprint(cert) == expected;
    };
    QObject::connect(socket, &QSslSocket::sslErrors, socket, [socket, matches](const QList<QSslError> &errors) {
        if (matches() && onlyLocalTrustErrors(errors)) socket->ignoreSslErrors(errors);
        else { socket->setProperty("nearlineTlsRejected", true); socket->abort(); }
    });
    QObject::connect(socket, &QSslSocket::encrypted, socket, [socket, matches] {
        const auto source = socket->property("nearlineDirectSource").toString();
        const bool ok = matches() && (source.isEmpty() || socket->localAddress() == QHostAddress(source));
        socket->setProperty("nearlineTlsVerified", ok);
        if (!ok) { socket->setProperty("nearlineTlsRejected", true); socket->abort(); }
    });
    return socket;
}

bool NearlineSecurity::bindDirectSource(QSslSocket *socket, const QHostAddress &source) {
    if (source.isNull()) return false;
    socket->setProperty("nearlineDirectSource", source.toString());
    // Qt 6.8's QSslSocket::bind creates an internal QTcpSocket before applying
    // this socket's NoProxy setting. Pre-binding can therefore select an
    // application's global SOCKS proxy. When a proxy is configured, let the
    // direct connect select the route and check its actual source before any
    // Nearline bytes are sent. connectToHostEncrypted propagates NoProxy.
    if (QNetworkProxy::applicationProxy().type() != QNetworkProxy::NoProxy) return true;
    return socket->bind(source, 0, QAbstractSocket::DontShareAddress);
}

void NearlineSecurity::configureDirectServer(QSslServer &server, QObject *context) {
    auto cfg = deviceConfiguration();
    cfg.setPeerVerifyMode(QSslSocket::QueryPeer);
    server.setSslConfiguration(cfg);
    server.setProxy(QNetworkProxy::NoProxy);
    server.setHandshakeTimeout(5000);
    QObject::connect(&server, &QSslServer::sslErrors, context,
        [](QSslSocket *socket, const QList<QSslError> &errors) {
            // The UUID-to-certificate association is checked after TLS and
            // before receiving any application payload or returning data.
            if (validLocalCertificate(socket->peerCertificate()) && onlyLocalTrustErrors(errors))
                socket->ignoreSslErrors(errors);
            else socket->abort();
        });
}

void NearlineSecurity::BoundedTlsServer::incomingConnection(qintptr descriptor) {
    if (findChildren<QSslSocket *>(QString(), Qt::FindDirectChildrenOnly).size() >= maxPendingConnections()) {
        QTcpSocket rejected;
        if (rejected.setSocketDescriptor(descriptor)) rejected.abort();
        return;
    }
    QSslServer::incomingConnection(descriptor);
}
