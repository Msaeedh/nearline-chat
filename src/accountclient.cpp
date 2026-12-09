#include "accountclient.h"
#include "accountbackup.h"
#include "attachmentpayload.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QImageReader>
#include <QBuffer>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <limits>

namespace {
constexpr int kMaxBody = 4 * 1024 * 1024;
constexpr int kMaxTextBytes = 16 * 1024;
constexpr int kMaxReply = 12 * 1024 * 1024;
constexpr int kMaxJournal = 4000;
constexpr int kPendingLimit = 100;
constexpr int kMaxStorage = 256 * 1024 * 1024;
constexpr qint64 kMaxJournalJson = 64 * 1024 * 1024;
const auto ownerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
const QString outgoing = QStringLiteral("outgoing");
const QString incoming = QStringLiteral("incoming");

static bool privateDirectory(const QString &dir) {
    if (!QDir().mkpath(dir)) return false;
#ifndef Q_OS_WIN
    if (!QFile::setPermissions(dir, ownerOnly | QFileDevice::ExeOwner)) return false;
#endif
    return true;
}
static bool storeBytes(const QString &path, const QByteArray &contents) {
    if (!privateDirectory(QFileInfo(path).absolutePath())) return false;
    QSaveFile target(path);
    target.setDirectWriteFallback(false);
    if (!target.open(QIODevice::WriteOnly)) return false;
#ifndef Q_OS_WIN
    if (!target.setPermissions(ownerOnly)) { target.cancelWriting(); return false; }
#endif
    if (target.write(contents) != contents.size()) { target.cancelWriting(); return false; }
    return target.commit();
}
static QByteArray boundedRead(const QString &path, qint64 max) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() <= 0 || f.size() > max) return {};
    return f.read(max);
}
static QJsonObject readJson(const QString &path, qint64 max) {
    return QJsonDocument::fromJson(boundedRead(path, max)).object();
}
static bool storeJson(const QString &path, const QJsonObject &doc) {
    return storeBytes(path, QJsonDocument(doc).toJson(QJsonDocument::Compact));
}
static QString digest(const QString &value) {
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}
static QString safeStatus(const QString &s) {
    return s == "queued" || s == "pending" || s == "delivered" || s == "failed"
        || s == "timeout" || s == "sending" || s == "sent" || s == "seen" ? s : QStringLiteral("queued");
}
}

AccountClient::AccountClient(QString storageRoot, QString deviceType, QString version, QObject *parent)
    : QObject(parent), root_(std::move(storageRoot)), deviceType_(std::move(deviceType)), version_(std::move(version)) {
    if (!root_.isEmpty()) loadInstall();
    if (authenticated()) loadJournal();
    pulse_.setInterval(2600);
    connect(&pulse_, &QTimer::timeout, this, &AccountClient::refresh);
    pulse_.start();
    QTimer::singleShot(0, this, &AccountClient::refresh);
}

AccountClient::~AccountClient() {
    // Reply handlers are scoped to this object; prevent teardown callbacks
    // from touching already-destroyed session state.
    ++generation_;
    for (auto *reply : network_.findChildren<QNetworkReply *>())
        reply->disconnect(this);
}

qint64 AccountClient::now() { return QDateTime::currentSecsSinceEpoch(); }

qint64 AccountClient::timestamp(const QJsonValue &value) {
    if (value.isDouble()) {
        const auto v = value.toInteger();
        return v > 99'999'999'999LL ? v / 1000 : v;
    }
    const auto text = value.toString();
    bool ok = false;
    const auto number = text.toLongLong(&ok);
    if (ok) return number > 99'999'999'999LL ? number / 1000 : number;
    const auto date = QDateTime::fromString(text, Qt::ISODate);
    return date.isValid() ? date.toSecsSinceEpoch() : 0;
}

bool AccountClient::validId(const QString &id) {
    static const QRegularExpression allowed(QStringLiteral("^[A-Za-z0-9_-]{1,128}$"));
    return allowed.match(id).hasMatch();
}

bool AccountClient::validCredential(const QString &secret) {
    return secret.size() >= 24 && validId(secret);
}

QString AccountClient::normalizedName(const QString &name) {
    auto text = name.trimmed();
    if (text.isEmpty() || text.size() > 80) return {};
    for (const auto c : text)
        if (c.category() == QChar::Other_Control || c.category() == QChar::Separator_Line
            || c.category() == QChar::Separator_Paragraph) return {};
    return text;
}

QString AccountClient::safeAvatar(const QString &data) {
    if (data.isEmpty()) return {};
    const auto index = data.indexOf(',');
    if (index <= 0 || index > 30) return {};
    const auto m = data.left(index);
    if (m != "data:image/png;base64" && m != "data:image/jpeg;base64")
        return {};
    auto bytes = NearlineAttachment::decode(data.mid(index + 1), 128 * 1024);
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&buffer, m == "data:image/png;base64" ? QByteArray("png") : QByteArray("jpeg"));
    const auto size = reader.size();
    if (!size.isValid() || size.width() > 1024 || size.height() > 1024 || !reader.canRead()) return {};
    return data;
}

QUrl AccountClient::normalizedService(const QString &text) {
    const QUrl input(text.trimmed(), QUrl::StrictMode);
    if (!input.isValid() || input.scheme() != "https" || input.host().isEmpty() || !input.userInfo().isEmpty()
        || input.hasQuery() || input.hasFragment() || input.port() == 0) return {};
    auto url = input.adjusted(QUrl::NormalizePathSegments | QUrl::StripTrailingSlash);
    if (url.port() == 443) url.setPort(-1);
    if (url.toEncoded().size() > 2048) return {};
    return url;
}

QString AccountClient::state() const {
    if (service_.isEmpty()) return QStringLiteral("unconfigured");
    if (revoked_) return QStringLiteral("revoked");
    if (!claimId_.isEmpty()) return QStringLiteral("pairing");
    if (!authenticated()) return QStringLiteral("ready");
    return reachable_ ? QStringLiteral("online") : QStringLiteral("offline");
}

bool AccountClient::reject(const QString &message) {
    status_ = message;
    emit changed();
    return false;
}

QString AccountClient::errorText(const Response &response) {
    switch (response.status) {
    case 0: return tr("Could not reach the account service over verified HTTPS.");
    case 400: case 422: return tr("The account service rejected these details.");
    case 401: case 403: return tr("This device is not authorized by the account service.");
    case 404: return tr("The account, device or operation was not found.");
    case 409: return tr("This operation is not ready yet or conflicts with an existing request.");
    case 410: return tr("This request has expired.");
    case 413: return tr("The account service rejected an item that is too large.");
    case 429: return tr("Too many requests. Wait a little and try again.");
    default: return tr("The account service could not complete this request.");
    }
}

bool AccountClient::configure(const QString &url) {
    const auto validated = normalizedService(url);
    if (root_.isEmpty()) return reject(tr("Account storage is unavailable on this device."));
    if (validated.isEmpty()) return reject(tr("Enter a valid HTTPS account server URL."));
    if (validated == service_) return true;
    if (!token_.isEmpty() || !claimId_.isEmpty())
        return reject(tr("Sign out before changing account servers."));
    const auto previous = service_;
    service_ = validated;
    if (!saveInstall()) {
        service_ = previous;
        return reject(tr("Could not save your account server on this device."));
    }
    resetSession();
    status_.clear();
    emit changed();
    return true;
}

void AccountClient::post(const QString &operation, const QJsonObject &payload, bool authorized, Callback done) {
    auto url = service_;
    url.setPath(url.path() + QStringLiteral("/account/v1/") + operation);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    auto tls = QSslConfiguration::defaultConfiguration();
    tls.setProtocol(QSsl::TlsV1_2OrLater);
    tls.setPeerVerifyMode(QSslSocket::VerifyPeer);
    req.setSslConfiguration(tls);
    req.setTransferTimeout(12000);
    if (authorized) req.setRawHeader("Authorization", QByteArray("Bearer ") + token_.toLatin1());

    const auto epoch = generation_;
    auto *reply = network_.post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    reply->setReadBufferSize(64 * 1024);
    struct Accumulator { QByteArray bytes; bool tooLarge = false; };
    const auto result = std::make_shared<Accumulator>();
    const auto drain = [reply, result] {
        while (!result->tooLarge && reply->bytesAvailable() > 0) {
            const auto part = reply->read(qMin<qint64>(64 * 1024, kMaxReply - result->bytes.size() + 1));
            if (part.isEmpty()) break;
            if (result->bytes.size() + part.size() > kMaxReply) {
                result->tooLarge = true;
                reply->abort();
                break;
            }
            result->bytes += part;
        }
    };
    connect(reply, &QIODevice::readyRead, this, drain);
    QTimer::singleShot(25000, reply, [reply] { if (reply->isRunning()) reply->abort(); });
    connect(reply, &QNetworkReply::finished, this, [this, reply, result, drain, epoch, authorized, done = std::move(done)]() {
        drain();
        Response response;
        response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();
        if (epoch != generation_) return;
        QJsonParseError err;
        if (result->tooLarge) {
            response.status = 413;
        } else if (reply->error() != QNetworkReply::NoError
                   && (response.status == 0 || (response.status >= 200 && response.status < 300))) {
            response.status = 0;
        } else {
            const auto json = QJsonDocument::fromJson(result->bytes, &err);
            if (err.error == QJsonParseError::NoError && json.isObject()) response.data = json.object();
            else if (response.ok()) response.status = 502;
        }
        if (authorized) {
            reachable_ = response.status > 0 && response.status < 500 && response.status != 401
                && response.status != 403 && !result->tooLarge;
            if (response.status == 401 && !revoked_) {
                revoked_ = true;
                saveInstall();
                status_ = tr("This device lost access to the account. Pair it again from a trusted device.");
            }
        }
        done(response);
        emit changed();
    });
}

bool AccountClient::action(const QString &operation, const QJsonObject &payload, bool authorized,
                           std::function<void(const QJsonObject &)> success, const QString &successNotice, std::function<void()> failure) {
    if (busy_) return false;
    if (service_.isEmpty()) return reject(tr("Configure an HTTPS account server first."));
    if (authorized && !authenticated()) return reject(tr("Sign in to your account first."));
    busy_ = true;
    status_.clear();
    emit changed();
    post(operation, payload, authorized, [this, success = std::move(success), successNotice, failure = std::move(failure)](const Response &r) {
        busy_ = false;
        status_ = r.ok() ? successNotice : errorText(r);
        if (r.ok()) success(r.data);
        else if (failure) failure();
    });
    return true;
}

void AccountClient::applyCredential(const QJsonObject &response) {
    const auto account = response.value("account_id").toString();
    const auto device = response.value("device_id").toString();
    const auto token = response.value("token").toString();
    if (!validId(account) || !validId(device) || !validCredential(token)) {
        reject(tr("The account server returned an invalid device credential."));
        return;
    }
    const auto previousAccount = accountId_, previousDevice = deviceId_, previousToken = token_;
    const bool previouslyRevoked = revoked_;
    accountId_ = account;
    deviceId_ = device;
    token_ = token;
    revoked_ = false;
    if (!saveInstall()) {
        accountId_ = previousAccount; deviceId_ = previousDevice; token_ = previousToken; revoked_ = previouslyRevoked;
        reject(tr("Could not save your account credential on this device."));
        return;
    }
    claimId_.clear(); claimSecret_.clear();
    revoked_ = false;
    reachable_ = true;
    loadJournal();
    refresh();
}

bool AccountClient::createAccount(const QString &name, const QString &deviceName) {
    return createAccount(name, deviceName, {});
}

bool AccountClient::createAccount(const QString &name, const QString &deviceName, const QString &enrollmentKey) {
    if (authenticated() || !claimId_.isEmpty()) return reject(tr("This device already has an account or a pending pairing."));
    const auto n = normalizedName(name), d = normalizedName(deviceName);
    if (n.isEmpty() || d.isEmpty()) return reject(tr("Enter a profile name and a device name."));
    if (enrollmentKey.size() > 256) return reject(tr("The enrollment key is too long."));
    QJsonObject data{{"name", n}, {"device_name", d}, {"device_type", deviceType_}, {"version", version_}};
    if (!enrollmentKey.isEmpty()) data.insert("enrollment_key", enrollmentKey);
    return action(QStringLiteral("create"), data, false,
        [this](const QJsonObject &r) { applyCredential(r); }, tr("Account created."));
}

void AccountClient::useNearbyPairing(std::function<QString()> displayName,
                                     std::function<QVariantMap(const QString &)> peer,
                                     std::function<bool(const QString &, const QString &, const QString &, const QString &)> send) {
    nearbyDisplayName_ = std::move(displayName);
    nearbyPeer_ = std::move(peer);
    sendNearbyInvite_ = std::move(send);
}

void AccountClient::nearbyPairingDelivered(const QString &peerId, bool ok) {
    if (nearbyPairingState_ != "sending" || nearbyPairingInfo_.value("id").toString() != peerId) return;
    if (ok) {
        nearbyPairingState_ = QStringLiteral("awaiting-code");
        status_ = tr("Accept on the phone and enter the six-digit code here.");
    } else {
        const auto invite = nearbyInvite_;
        clearNearbyPairing();
        post(QStringLiteral("pair/nearby/cancel"), {{"invite", invite}}, true, [](const Response &) {});
        status_ = tr("Could not reach that phone. Make sure Nearline is open on both devices.");
    }
    emit changed();
}

void AccountClient::clearNearbyPairing() {
    nearbyPairingState_.clear();
    nearbyPairingInfo_.clear();
    nearbyInvite_.clear();
    nearbyPin_.clear();
    nearbyExpires_ = 0;
    claimNearby_ = false;
}

bool AccountClient::startNearbyPairing(const QString &peerId) {
    if (!nearbyDisplayName_ || deviceType_ != "pc" || !authenticated())
        return reject(tr("Sign into this computer's Nearline account first."));
    if (busy_ || !nearbyPairingState_.isEmpty()) return false;
    const auto phone = nearbyPeer_(peerId);
    const auto own = nearbyDisplayName_();
    if (phone.isEmpty() || phone.value("type") != QStringLiteral("mobile"))
        return reject(tr("The selected phone is not ready for secure Nearby pairing."));
    if (own.isEmpty() || phone.value("name").toString() != own || name_ != own)
        return reject(tr("Both Nearby profiles and this account must have the same display name before pairing."));
    busy_ = true;
    nearbyPairingInfo_ = phone;
    nearbyPairingState_ = QStringLiteral("starting");
    status_.clear();
    emit changed();
    post(QStringLiteral("pair/nearby/start"), {{"name", own}}, true, [this, own, peerId](const Response &r) {
        busy_ = false;
        const auto invite = r.data.value("invite").toString();
        if (!r.ok() || !validCredential(invite)) {
            clearNearbyPairing();
            status_ = r.status == 404 ? tr("Update this account server to use Nearby pairing.") : errorText(r);
            return;
        }
        nearbyExpires_ = now() + qBound(10, r.data.value("expires_in").toInt(180), 180);
        nearbyInvite_ = invite;
        nearbyPairingState_ = QStringLiteral("sending");
        if (!sendNearbyInvite_(peerId, serviceUrl(), invite, own)) {
            clearNearbyPairing();
            post(QStringLiteral("pair/nearby/cancel"), {{"invite", invite}}, true, [](const Response &) {});
            status_ = tr("The phone is no longer reachable under the matching Nearby name.");
        }
    });
    return true;
}

void AccountClient::receiveNearbyPairing(const QString &peerId, const QString &name,
                                        const QString &url, const QString &invite) {
    if (!nearbyDisplayName_ || deviceType_ != "phone" || !token_.isEmpty() || !claimId_.isEmpty() || busy_
        || root_.isEmpty() || !nearbyPairingState_.isEmpty() || !validCredential(invite)
        || name != nearbyDisplayName_())
        return;
    const auto service = normalizedService(url);
    if (service.isEmpty()) return;
    const auto computer = nearbyPeer_(peerId);
    if (computer.isEmpty() || computer.value("name").toString() != name
        || computer.value("type") != QStringLiteral("desktop")) return;
    nearbyPairingInfo_ = computer;
    nearbyPairingInfo_.insert("service", service.toString(QUrl::FullyEncoded));
    nearbyPairingInfo_.insert("serviceConflict", !service_.isEmpty() && service != service_);
    nearbyInvite_ = invite;
    nearbyExpires_ = now() + 180;
    nearbyPairingState_ = QStringLiteral("invited");
    status_.clear();
    emit changed();
}

bool AccountClient::acceptNearbyPairing() {
    if (!nearbyDisplayName_ || nearbyPairingState_ != "invited" || busy_ || !token_.isEmpty() || !claimId_.isEmpty())
        return false;
    const auto invitation = nearbyPairingInfo_;
    const auto invite = nearbyInvite_;
    const auto deadline = nearbyExpires_;
    const auto name = nearbyDisplayName_();
    const auto url = invitation.value("service").toString();
    if (now() >= deadline || name != invitation.value("name").toString() ||
        nearbyPeer_(invitation.value("id").toString()).value("name").toString() != name) {
        clearNearbyPairing();
        return reject(tr("The invitation expired or the Nearby names no longer match."));
    }
    if (invitation.value("serviceConflict").toBool())
        return reject(tr("This phone uses a different account service. Configure the shown server manually, then ask for a new invitation."));
    // The phone changes to an unconfigured endpoint only after explicit consent.
    if (!configure(url)) return false;
    nearbyPairingInfo_ = invitation;
    nearbyPairingState_ = QStringLiteral("registering");
    nearbyExpires_ = deadline;
    nearbyInvite_.clear();
    const auto pin = QStringLiteral("%1").arg(QRandomGenerator::system()->bounded(1'000'000), 6, 10, QLatin1Char('0'));
    busy_ = true;
    status_.clear();
    emit changed();
    post(QStringLiteral("pair/nearby/request"), {{"invite", invite}, {"pin", pin}, {"device_name", name},
            {"device_type", deviceType_}, {"version", version_}}, false, [this, pin, deadline](const Response &r) {
        busy_ = false;
        const auto id = r.data.value("request_id").toString(), secret = r.data.value("claim_secret").toString();
        if (!r.ok() || !validId(id) || !validCredential(secret)) {
            clearNearbyPairing();
            status_ = r.status == 404 ? tr("The invitation expired or the profile names do not match.") : errorText(r);
            return;
        }
        nearbyPin_ = pin;
        claimId_ = id;
        claimSecret_ = secret;
        claimExpires_ = deadline;
        claimNearby_ = true;
        nearbyPairingState_ = QStringLiteral("display-code");
        pollClaim();
    });
    return true;
}

bool AccountClient::verifyNearbyPairing(const QString &pin) {
    static const QRegularExpression digits(QStringLiteral("^[0-9]{6}$"));
    if (nearbyPairingState_ != "awaiting-code" || busy_ || !authenticated()) return false;
    if (!digits.match(pin).hasMatch()) return reject(tr("Enter exactly six digits."));
    if (!nearbyDisplayName_ || nearbyDisplayName_() != nearbyPairingInfo_.value("name").toString()
        || name_ != nearbyPairingInfo_.value("name").toString()) {
        cancelNearbyPairing();
        return reject(tr("Your display name changed. Start pairing again when both names match."));
    }
    busy_ = true;
    status_.clear();
    emit changed();
    post(QStringLiteral("pair/nearby/approve"), {{"pin", pin}}, true, [this](const Response &r) {
        busy_ = false;
        if (r.ok()) {
            clearNearbyPairing();
            status_ = tr("Code confirmed. The phone can now join your account.");
            lastRoster_ = 0;
            pollRoster();
        } else if (r.status == 410 || r.status == 404) {
            clearNearbyPairing();
            status_ = tr("This pairing expired or is locked. Start a new invitation.");
        } else if (r.status == 422) {
            status_ = tr("That code did not match. Check what the phone displays.");
        } else if (r.status == 409) {
            status_ = tr("The phone has not accepted the invitation yet.");
        } else {
            status_ = errorText(r);
        }
    });
    return true;
}

void AccountClient::cancelNearbyPairing() {
    if (nearbyPairingState_.isEmpty() || busy_) return;
    const auto invite = nearbyInvite_;
    const bool remote = deviceType_ == "pc" && authenticated() && validCredential(invite);
    if (claimNearby_) {
        claimId_.clear(); claimSecret_.clear();
        // Ignore an in-flight reply to this canceled claim.
        ++generation_;
        claimActive_ = false;
    }
    clearNearbyPairing();
    status_ = tr("Nearby pairing canceled.");
    emit changed();
    if (remote) post(QStringLiteral("pair/nearby/cancel"), {{"invite", invite}}, true, [](const Response &) {});
}

bool AccountClient::signOutCurrentDevice() {
    return action(QStringLiteral("signout"), {}, true, [this](const QJsonObject &) {
        signOut();
        if (!authenticated()) status_ = tr("Signed out. Other devices are still linked.");
    });
}

bool AccountClient::startPairing() {
    return action(QStringLiteral("pair/start"), {}, true, [this](const QJsonObject &r) {
        const auto code = r.value("code").toString();
        if (code.size() < 5 || code.size() > 128) {
            reject(tr("The pairing code was invalid."));
            return;
        }
        pairCode_ = code;
        pairCodeExpires_ = now() + qBound(10, r.value("expires_in").toInt(180), 600);
        lastRoster_ = 0;
        pollRoster();
    });
}

bool AccountClient::requestPairing(const QString &code, const QString &deviceName) {
    if (authenticated() || !claimId_.isEmpty()) return reject(tr("This device already has an account or a pending pairing."));
    const auto d = normalizedName(deviceName);
    const auto c = code.trimmed();
    if (c.size() < 5 || c.size() > 128 || d.isEmpty()) return reject(tr("Enter the pairing code and a device name."));
    return action(QStringLiteral("pair/request"), {{"code", c}, {"device_name", d},
        {"device_type", deviceType_}, {"version", version_}}, false, [this](const QJsonObject &r) {
        const auto id = r.value("request_id").toString(), secret = r.value("claim_secret").toString();
        if (!validId(id) || !validCredential(secret)) {
            reject(tr("The pairing server returned an invalid request."));
            return;
        }
        claimId_ = id;
        claimSecret_ = secret;
        claimExpires_ = now() + 310;
        pollClaim();
    }, tr("Approve this device on an already linked device."));
}

bool AccountClient::approvePairing(const QString &requestId) {
    if (!validId(requestId)) return false;
    return action(QStringLiteral("pair/approve"), {{"request_id", requestId}}, true,
        [this, requestId](const QJsonObject &) {
            for (auto i = pendingPairings_.size(); i > 0; --i)
                if (pendingPairings_.at(i - 1).toMap().value("request_id").toString() == requestId)
                    pendingPairings_.removeAt(i - 1);
            pairCode_.clear();
            pollRoster();
        }, tr("Device approved."));
}

void AccountClient::pollClaim() {
    if (!enabled_ || claimActive_ || claimId_.isEmpty()) return;
    if (now() >= claimExpires_) {
        claimId_.clear(); claimSecret_.clear();
        if (claimNearby_) clearNearbyPairing();
        reject(tr("Pairing expired. Start again from a linked device."));
        return;
    }
    claimActive_ = true;
    post(claimNearby_ ? QStringLiteral("pair/nearby/claim") : QStringLiteral("pair/claim"),
        {{"request_id", claimId_}, {"claim_secret", claimSecret_}}, false,
        [this](const Response &r) {
            claimActive_ = false;
            if (r.status == 409 || r.status == 429 || r.status == 0 || r.status >= 500) return;
            if (!r.ok()) {
                claimId_.clear(); claimSecret_.clear();
                if (claimNearby_) clearNearbyPairing();
                status_ = r.status == 404 || r.status == 410 ? tr("Pairing expired. Start again from a linked device.") : errorText(r);
                return;
            }
            if (claimNearby_) clearNearbyPairing();
            status_ = tr("This device is now linked.");
            applyCredential(r.data);
        });
}

namespace {
QString displayAvatar(const QString &raw) {
    if (raw.startsWith(QStringLiteral("iVBORw0KGgo"))) return QStringLiteral("data:image/png;base64,") + raw;
    if (raw.startsWith(QStringLiteral("/9j/"))) return QStringLiteral("data:image/jpeg;base64,") + raw;
    return {};
}
}

bool AccountClient::hasVerifiedLanIdentity(const QByteArray &fingerprint) const {
    return enabled_ && authenticated() && !revoked_ && reachable_ && !fingerprint.isEmpty()
        && lanRosterAge_.isValid() && lanRosterAge_.elapsed() < 25000
        && lanIdentityPins_.value(deviceId_) == fingerprint;
}

QString AccountClient::verifiedLanPeer(const QByteArray &localFingerprint,
                                     const QByteArray &authenticatedPeerFingerprint) const {
    if (!hasVerifiedLanIdentity(localFingerprint)
        || authenticatedPeerFingerprint.size() != 32) return {};
    QString found;
    for (auto it = lanIdentityPins_.cbegin(); it != lanIdentityPins_.cend(); ++it) {
        if (it.value() != authenticatedPeerFingerprint) continue;
        if (!found.isEmpty() || it.key() == deviceId_) return {};
        found = it.key();
    }
    return found;
}

bool AccountClient::registerLanIdentity(const QByteArray &fingerprint) {
    if (!enabled_ || !authenticated() || revoked_ || fingerprint.size() != 32
        || lanIdentityRegistrationActive_) return false;
    lanIdentityRegistrationActive_ = true;
    post(QStringLiteral("device/lan-identity"), {{"fingerprint", QString::fromLatin1(fingerprint.toHex())}},
         true, [this](const Response &r) {
        lanIdentityRegistrationActive_ = false;
        if (r.ok()) applyRoster(r.data);
        else status_ = errorText(r);
        emit changed();
    });
    return true;
}

void AccountClient::applyRoster(const QJsonObject &response) {
    if (response.value("account_id").toString() != accountId_) return;
    const auto revision = response.value("revision").toInteger(-1);
    // A poll starting before revoke can complete after the revoke response.
    // Never let its older roster restore that device's certificate binding.
    if (revision < rosterRevision_) return;
    rosterRevision_ = revision;
    const auto profile = response.value("profile").toObject();
    const auto n = normalizedName(profile.value("name").toString());
    if (!n.isEmpty()) name_ = n;
    avatar_ = safeAvatar(displayAvatar(profile.value("avatar").toString()));
    QVariantList list;
    for (const auto &entry : response.value("devices").toArray()) {
        const auto info = entry.toObject();
        const auto id = info.value("device_id").toString();
        const auto label = normalizedName(info.value("device_name").toString());
        const auto type = info.value("device_type").toString();
        if (!validId(id) || label.isEmpty() || (type != "pc" && type != "phone")) continue;
        list.push_back(QVariantMap{{"device_id", id}, {"device_name", label}, {"device_type", type},
            {"version", info.value("version").toString().left(40)}, {"online", info.value("online").toBool()},
            {"last_seen", timestamp(info.value("last_seen"))}});
        if (list.size() >= 32) break;
    }
    devices_ = list;
    lanIdentityPins_.clear();
    lanRosterAge_.invalidate();
    if (response.value("lan_identities").isObject()) {
        const auto bindings = response.value("lan_identities").toObject();
        QSet<QByteArray> uniquePins;
        bool clean = bindings.size() <= list.size();
        for (const auto &device : list) {
            const auto id = device.toMap().value("device_id").toString();
            if (!bindings.contains(id)) continue;
            const auto hex = bindings.value(id).toString().toLatin1();
            const auto pin = QByteArray::fromHex(hex);
            if (hex.size() != 64 || pin.size() != 32 || pin.toHex() != hex
                || uniquePins.contains(pin)) { clean = false; break; }
            uniquePins.insert(pin);
            lanIdentityPins_.insert(id, pin);
        }
        if (clean && lanIdentityPins_.size() == bindings.size()) lanRosterAge_.start();
        else lanIdentityPins_.clear();
    }
    const auto p = response.value("preferred_device").toString();
    preferredDevice_ = validId(p) ? p : QString{};
}

void AccountClient::pollRoster() {
    if (!enabled_ || rosterActive_ || !authenticated()) return;
    rosterActive_ = true;
    lastRoster_ = now();
    post(QStringLiteral("state"), {{"version", version_}}, true, [this](const Response &r) {
        rosterActive_ = false;
        if (r.ok()) applyRoster(r.data);
    });
    if (pairCode_.isEmpty()) return;
    post(QStringLiteral("pair/pending"), {}, true, [this](const Response &r) {
        if (!r.ok()) return;
        QVariantList list;
        for (const auto &entry : r.data.value("requests").toArray()) {
            const auto o = entry.toObject();
            const auto id = o.value("request_id").toString();
            const auto name = normalizedName(o.value("device_name").toString());
            const auto type = o.value("device_type").toString();
            if (validId(id) && !name.isEmpty() && (type == "pc" || type == "phone"))
                list << QVariantMap{{"request_id", id}, {"device_name", name}, {"device_type", type},
                    {"version", o.value("version").toString().left(40)}};
            if (list.size() >= 16) break;
        }
        pendingPairings_ = list;
    });
}

bool AccountClient::applyContact(const QString &account, const QJsonObject &response) {
    if (response.value("account_id").toString() != account || account == accountId_) return false;
    const auto profile = response.value("profile").toObject();
    const auto n = normalizedName(profile.value("name").toString());
    if (n.isEmpty()) return false;
    const auto avatar = safeAvatar(displayAvatar(profile.value("avatar").toString()));
    const auto previous = contacts_.value(account);
    const auto row = QJsonObject{{"account_id", account}, {"name", n}, {"avatar", avatar}};
    if (row != previous) {
        contacts_.insert(account, row);
        if (!saveJournal()) {
            if (previous.isEmpty()) contacts_.remove(account);
            else contacts_.insert(account, previous);
            return false;
        }
    }
    QVariantList devices;
    for (const auto &entry : response.value("devices").toArray()) {
        const auto d = entry.toObject();
        const auto type = d.value("device_type").toString();
        if (type != "pc" && type != "phone") continue;
        devices << QVariantMap{{"device_name", normalizedName(d.value("device_name").toString())},
            {"device_type", type}, {"online", d.value("online").toBool()},
            {"version", d.value("version").toString().left(40)}, {"last_seen", timestamp(d.value("last_seen"))}};
        if (devices.size() >= 32) break;
    }
    contactDetails_ = {{"account_id", account}, {"name", n}, {"avatar", avatar}, {"devices", devices}};
    return true;
}

void AccountClient::pollContacts() {
    if (!enabled_ || contactActive_ || !authenticated() || selectedAccount_.isEmpty()
        || selectedAccount_ == accountId_ || !contacts_.contains(selectedAccount_)) return;
    const auto contact = selectedAccount_;
    lastContacts_ = now();
    contactActive_ = true;
    post(QStringLiteral("lookup"), {{"account_id", contact}}, true, [this, contact](const Response &r) {
        contactActive_ = false;
        if (r.ok() && selectedAccount_ == contact) applyContact(contact, r.data);
    });
}

bool AccountClient::lookup(const QString &account) {
    const auto id = account.trimmed();
    if (!validId(id) || id == accountId_) return reject(tr("Enter someone else's account ID."));
    if (!contacts_.contains(id) && contacts_.size() >= 250) return reject(tr("This device's account contact list is full."));
    return action(QStringLiteral("lookup"), {{"account_id", id}}, true, [this, id](const QJsonObject &r) {
        if (applyContact(id, r)) selectAccount(id);
        else reject(tr("Could not save this account contact."));
    });
}

bool AccountClient::setProfile(const QString &name, const QString &avatarDataUrl) {
    const auto normalized = normalizedName(name);
    if (normalized.isEmpty()) return reject(tr("Enter a valid profile name."));
    QJsonObject data{{"name", normalized}};
    if (avatarDataUrl.isEmpty()) {
        // Empty means explicit removal; the UI passes the current value when
        // making a name-only edit.
        data.insert("avatar", QString{});
    } else {
        const auto avatar = safeAvatar(avatarDataUrl);
        if (avatar.isEmpty()) return reject(tr("Choose a PNG or JPEG profile photo up to 128 KiB and 1024 px."));
        data.insert("avatar", avatar.mid(avatar.indexOf(',') + 1));
    }
    return action(QStringLiteral("profile"), data, true, [this, normalized, avatarDataUrl](const QJsonObject &) {
        name_ = normalized;
        avatar_ = avatarDataUrl;
        lastRoster_ = 0;
    }, tr("Account profile saved."));
}

bool AccountClient::setPreferredDevice(const QString &id) {
    if (!validId(id)) return reject(tr("Select one of your linked devices."));
    return action(QStringLiteral("route"), {{"preferred_device", id}}, true, [this, id](const QJsonObject &) {
        preferredDevice_ = id;
        lastRoster_ = 0;
    }, tr("Incoming file destination saved."));
}

bool AccountClient::revokeDevice(const QString &id) {
    if (!validId(id) || id == deviceId_) return reject(tr("Select another linked device to remove."));
    return action(QStringLiteral("revoke"), {{"device_id", id}}, true, [this](const QJsonObject &response) {
        applyRoster(response);
        lastRoster_ = 0;
        pollRoster();
    }, tr("Device removed."));
}

bool AccountClient::selectAccount(const QString &account) {
    if (!account.isEmpty() && (account != accountId_ && !contacts_.contains(account))) return false;
    if (account == selectedAccount_) return true;
    selectedAccount_ = account;
    if (contactDetails_.value("account_id").toString() != account) contactDetails_.clear();
    lastContacts_ = 0;
    emit changed();
    if (!selectedAccount_.isEmpty() && contactDetails_.isEmpty()) pollContacts();
    return true;
}

QVariantList AccountClient::contacts() const {
    struct Summary { QJsonObject latest; int unread = 0; };
    QHash<QString, Summary> stats;
    for (const auto &row : journal_) {
        const auto peer = accountFor(row);
        if (!contacts_.contains(peer) || row.value("hidden_local").toBool() || row.value("deleted_remote").toBool()) continue;
        auto &summary = stats[peer];
        const auto time = row.value("created_at").toInteger();
        const auto previous = summary.latest.value("created_at").toInteger();
        if (time > previous || (time == previous
             && row.value("id").toString() > summary.latest.value("id").toString())) summary.latest = row;
        if (row.value("direction").toString() == incoming && !row.value("read").toBool()) ++summary.unread;
    }
    QVariantList result;
    for (auto it = contacts_.cbegin(); it != contacts_.cend(); ++it) {
        auto row = it.value().toVariantMap();
        const auto summary = stats.value(it.key());
        const auto kind = summary.latest.value("kind").toString();
        row.insert("id", it.key());
        row.insert("lastActivity", qMax<qint64>(0, summary.latest.value("created_at").toInteger()) * 1000);
        row.insert("lastKind", kind);
        row.insert("lastText", summary.latest.value(kind == "text" ? "text" : "filename").toString().left(160));
        row.insert("unread", summary.unread);
        result.push_back(row);
    }
    std::sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
        const auto left = a.toMap(), right = b.toMap();
        const auto compared = QString::localeAwareCompare(left.value("name").toString(), right.value("name").toString());
        return compared ? compared < 0 : left.value("account_id").toString() < right.value("account_id").toString();
    });
    return result;
}

QString AccountClient::journalDirectory() const {
    return QDir(root_).filePath(QStringLiteral("inbox/") + digest(serviceUrl() + "|" + accountId_ + "|" + deviceId_));
}
QString AccountClient::bodyPath(const QString &key) const {
    return QDir(journalDirectory()).filePath(QStringLiteral("bodies/") + key);
}
QString AccountClient::keyFor(const QString &id, const QString &from, const QString &direction) const {
    return digest(id + "|" + from + "|" + direction);
}
QString AccountClient::accountFor(const QJsonObject &row) const {
    return row.value(row.value("direction").toString() == incoming ? "from_account" : "to_account").toString();
}
QString AccountClient::findMessage(const QString &id, const QString &direction) const {
    for (auto it = journal_.constBegin(); it != journal_.constEnd(); ++it) {
        const auto &row = it.value();
        if (row.value("id").toString() != id || row.value("direction").toString() != direction) continue;
        if (!selectedAccount_.isEmpty() && selectedAccount_ != accountFor(row)) continue;
        return it.key();
    }
    return {};
}

bool AccountClient::loadInstall() {
    const auto stored = readJson(QDir(root_).filePath(QStringLiteral("install.json")), 8192);
    service_ = normalizedService(stored.value("service").toString());
    if (service_.isEmpty()) return false;
    const auto account = stored.value("account_id").toString(), dev = stored.value("device_id").toString();
    const auto secret = stored.value("token").toString();
    if (validId(account) && validId(dev) && validCredential(secret)) {
        accountId_ = account; deviceId_ = dev; token_ = secret;
        revoked_ = stored.value("revoked").toBool();
    }
    return true;
}

bool AccountClient::saveInstall() const {
    return storeJson(QDir(root_).filePath(QStringLiteral("install.json")),
        QJsonObject{{"service", serviceUrl()}, {"account_id", accountId_}, {"device_id", deviceId_},
            {"token", token_}, {"revoked", revoked_}});
}

void AccountClient::loadJournal() {
    contacts_.clear();
    journal_.clear();
    const auto directory = journalDirectory();
    AccountBackup::adoptAccountJournal(root_, serviceUrl(), accountId_, directory);
    const auto journalPath = QDir(directory).filePath(QStringLiteral("messages.json"));
    const auto doc = readJson(journalPath, kMaxJournalJson);
    if (QFile::exists(journalPath) && (!doc.value("contacts").isArray() || !doc.value("messages").isArray())) {
        status_ = tr("The local account journal is unreadable. It has not been overwritten.");
        journalUsable_ = false;
        return;
    }
    journalUsable_ = true;
    for (const auto &entry : doc.value("contacts").toArray()) {
        const auto row = entry.toObject();
        const auto id = row.value("account_id").toString();
        const auto n = normalizedName(row.value("name").toString());
        if (validId(id) && id != accountId_ && !n.isEmpty())
            contacts_.insert(id, QJsonObject{{"account_id", id}, {"name", n},
                {"avatar", safeAvatar(row.value("avatar").toString())}});
        if (contacts_.size() >= 250) break;
    }
    for (const auto &entry : doc.value("messages").toArray()) {
        auto row = entry.toObject();
        const auto id = row.value("id").toString(), from = row.value("from_account").toString();
        const auto to = row.value("to_account").toString(), direction = row.value("direction").toString();
        if (validId(id) && validId(from) && validId(to) && ((direction == incoming && to == accountId_)
            || (direction == outgoing && from == accountId_))) {
            if (row.value("local_pending").toBool() && row.value("status").toString() == "sending")
                row.insert("status", "queued");
            journal_.insert(keyFor(id, from, direction), row);
        }
        if (journal_.size() >= kMaxJournal) break;
    }
    // Recover a cleanup interrupted between moving bytes and committing the
    // metadata. Never drop any body based on an unreadable journal.
    const QDir bodies(QDir(journalDirectory()).filePath(QStringLiteral("bodies")));
    static const QRegularExpression trashPattern(
        QStringLiteral("^([a-f0-9]{64})[.]trash-[a-f0-9-]{36}$"));
    for (const auto &entry : bodies.entryInfoList(QDir::Files | QDir::Hidden | QDir::NoSymLinks)) {
        const auto trash = trashPattern.match(entry.fileName());
        if (!trash.hasMatch()) continue;
        const auto key = trash.captured(1);
        const auto row = journal_.value(key);
        if (!row.isEmpty() && !row.value("attachment_removed").toBool() && !QFile::exists(bodyPath(key)))
            QFile::rename(entry.absoluteFilePath(), bodyPath(key));
        else
            QFile::remove(entry.absoluteFilePath());
    }

}

bool AccountClient::saveJournal() const {
    if (!journalUsable_) return false;
    QJsonArray rows, addresses;
    for (const auto &row : journal_) rows.append(row);
    for (const auto &row : contacts_) addresses.append(row);
    const auto bytes = QJsonDocument(QJsonObject{{"messages", rows}, {"contacts", addresses}}).toJson(QJsonDocument::Compact);
    return bytes.size() <= kMaxJournalJson
        && storeBytes(QDir(journalDirectory()).filePath(QStringLiteral("messages.json")), bytes);
}

QVariantMap AccountClient::visibleRow(const QJsonObject &row) const {
    auto result = row.toVariantMap();
    result.remove("target_device");
    result.remove("local_pending");
    result.remove("local_deadline");
    result.remove("remote_accepted");
    result.remove("read_pending");
    result.remove("hidden_local");
    result.remove("deleted_remote");
    result.remove("mutation_revision");
    result.insert("pinnedLocal", row.value("pinned_local").toBool());
    result.remove("pinned_local");
    result.insert("messageEdited", row.value("mutation_revision").toInteger() > 0 && !row.value("deleted_remote").toBool());
    result.insert("name", row.value("filename").toString());
    const auto key = keyFor(row.value("id").toString(), row.value("from_account").toString(),
        row.value("direction").toString());
    result.insert("attachmentAvailable", !row.value("attachment_removed").toBool() && QFile::exists(bodyPath(key)));
    return result;
}

QVariantList AccountClient::messages() const {
    QVariantList list;
    if (selectedAccount_.isEmpty()) return list;
    for (const auto &row : journal_)
        if (accountFor(row) == selectedAccount_ && !row.value("hidden_local").toBool()
            && !row.value("deleted_remote").toBool()) list.push_back(visibleRow(row));
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        const auto left = a.toMap(), right = b.toMap();
        const auto first = left.value("created_at").toLongLong(), second = right.value("created_at").toLongLong();
        return first == second ? left.value("id").toString() < right.value("id").toString() : first < second;
    });
    return list;
}

bool AccountClient::setMessageViewFlag(const QString &id, const QString &flag, bool value) {
    if (!authenticated() || selectedAccount_.isEmpty() || !validId(id)) return false;
    auto key = findMessage(id, incoming);
    if (key.isEmpty()) key = findMessage(id, outgoing);
    const auto original = journal_.value(key);
    if (original.isEmpty() || original.value("hidden_local").toBool() || original.value("deleted_remote").toBool())
        return false;
    auto row = original;
    row.insert(flag, value);
    journal_.insert(key, row);
    if (!saveJournal()) {
        journal_.insert(key, original);
        return reject(tr("Could not save your local message change."));
    }
    emit changed();
    return true;
}

bool AccountClient::setMessagePinnedHere(const QString &id, bool pinned) {
    return setMessageViewFlag(id, QStringLiteral("pinned_local"), pinned);
}

bool AccountClient::hideMessageHere(const QString &id) {
    return setMessageViewFlag(id, QStringLiteral("hidden_local"), true);
}

bool AccountClient::editMessageForEveryone(const QString &id, const QString &text) {
    const auto trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.toUtf8().size() > kMaxTextBytes)
        return reject(tr("Enter a non-empty account message up to 16 KiB."));
    return sendMessageMutation(id, false, trimmed);
}

bool AccountClient::deleteMessageForEveryone(const QString &id) {
    return sendMessageMutation(id, true, {});
}

bool AccountClient::sendMessageMutation(const QString &id, bool deleting, const QString &text) {
    if (!messageMutationSupported()) return reject(tr("The account server does not support message changes."));
    if (selectedAccount_.isEmpty() || !validId(id)) return false;
    const auto row = journal_.value(keyFor(id, accountId_, outgoing));
    if (row.isEmpty() || accountFor(row) != selectedAccount_ || row.value("deleted_remote").toBool()
        || row.value("hidden_local").toBool() || (!deleting && row.value("kind").toString() != "text"))
        return reject(tr("Only your own available messages can be changed."));
    if (row.value("local_pending").toBool())
        return reject(tr("Wait for this message to reach the account server."));
    return action(QStringLiteral("mutate"), {{"id", id}, {"operation", deleting ? "delete" : "edit"},
        {"revision", row.value("mutation_revision").toInteger()}, {"text", text}}, true,
        [this, id, deleting](const QJsonObject &event) {
            const bool ok = event.value("id").toString() == id && event.value("deleted").toBool() == deleting
                && applyMessageMutation(event);
            if (deleting) emit messageDeleteFinished(id, ok);
        }, {}, [this, id, deleting] { if (deleting) emit messageDeleteFinished(id, false); });
}

bool AccountClient::applyMessageMutation(const QJsonObject &event) {
    if (!journalUsable_) return false;
    const auto id = event.value("id").toString(), from = event.value("from_account").toString();
    const auto to = event.value("to_account").toString(), content = event.value("text").toString();
    const auto revision = event.value("revision").toInteger();
    const auto deleting = event.value("deleted").toBool();
    if (!validId(id) || !validId(from) || !validId(to) || (from != accountId_ && to != accountId_)
        || revision <= 0 || revision > 1000000 || !event.value("deleted").isBool()
        || (!deleting && (content.trimmed().isEmpty() || content.toUtf8().size() > kMaxTextBytes))) return false;
    QHash<QString, QJsonObject> original;
    for (const auto &direction : {incoming, outgoing}) {
        if ((direction == incoming && to != accountId_) || (direction == outgoing && from != accountId_)) continue;
        const auto key = keyFor(id, from, direction);
        auto it = journal_.find(key);
        if (it == journal_.end() || it->value("to_account").toString() != to) continue;
        if (it->value("deleted_remote").toBool() || it->value("mutation_revision").toInteger() >= revision) continue;
        if (!deleting && it->value("kind").toString() != "text") continue;
        original.insert(key, it.value());
        it->insert("mutation_revision", revision);
        it->insert("text", deleting ? QString{} : content);
        it->insert("local_pending", false);
        it->insert("remote_accepted", true);
        if (deleting) {
            it->insert("deleted_remote", true);
            it->insert("pinned_local", false);
            it->insert("attachment_removed", true);
            it->insert("filename", QString{});
            it->remove("read_pending");
        }
    }
    // A missing row is safe to acknowledge: subsequent sync returns edited
    // bodies with their revision and never returns deleted originals.
    if (original.isEmpty()) return true;
    if (!saveJournal()) {
        for (auto it = original.cbegin(); it != original.cend(); ++it) journal_.insert(it.key(), it.value());
        status_ = tr("Could not save the synchronized message change.");
        return false;
    }
    if (deleting)
        for (const auto &key : original.keys()) QFile::remove(bodyPath(key));
    emit changed();
    return true;
}

bool AccountClient::stagePayload(const QString &account, const QString &target, const QVariantMap &payload) {
    const auto kind = payload.value("kind").toString();
    const auto name = payload.value("name").toString();
    const auto body = payload.value("data").toString();
    if (kind != "file" && kind != "voice") return reject(tr("Choose a supported file or voice note."));
    if (!NearlineAttachment::validName(name) || !NearlineAttachment::decodedSize(body, kMaxBody))
        return reject(tr("Choose a non-empty account attachment up to 4 MiB."));
    if (kind == "voice" && !NearlineAttachment::voiceContainerMatches(name, NearlineAttachment::decode(body, kMaxBody)))
        return reject(tr("This voice note has an unsupported format."));
    return stageOutgoing(account, target, kind, body, name);
}

bool AccountClient::sendText(const QString &account, const QString &text) {
    const auto trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.toUtf8().size() > kMaxTextBytes)
        return reject(tr("Enter a non-empty account message up to 16 KiB."));
    return stageOutgoing(account, {}, QStringLiteral("text"), trimmed);
}

bool AccountClient::sendReply(const QString &account, const QString &text, const QString &replyId) {
    if (!accountReplySupported()) return reject(tr("The account server does not support quoted replies."));
    const auto trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.toUtf8().size() > kMaxTextBytes)
        return reject(tr("Enter a non-empty account message up to 16 KiB."));
    if (account != selectedAccount_ || !validId(replyId))
        return reject(tr("Choose a message from this conversation to reply to."));
    const auto inbound = journal_.value(findMessage(replyId, incoming));
    const auto outbound = journal_.value(findMessage(replyId, outgoing));
    if (!inbound.isEmpty() && !outbound.isEmpty()) return reject(tr("The quoted message is not available."));
    const auto quoted = inbound.isEmpty() ? outbound : inbound;
    if (quoted.isEmpty() || quoted.value("hidden_local").toBool() || quoted.value("deleted_remote").toBool()
        || quoted.value("local_pending").toBool() || !quoted.value("target_device").toString().isEmpty())
        return reject(tr("The quoted message is not available."));
    return stageOutgoing(account, {}, QStringLiteral("text"), trimmed, {}, replyId);
}

bool AccountClient::sendPayload(const QString &account, const QVariantMap &payload) {
    return stagePayload(account, {}, payload);
}

bool AccountClient::sendToDevice(const QString &id, const QVariantMap &payload) {
    if (id == deviceId_ || !validId(id) || payload.value("kind").toString() != "file")
        return reject(tr("Select another linked device and a file."));
    const auto item = std::find_if(devices_.cbegin(), devices_.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("device_id").toString() == id;
    });
    if (item == devices_.cend()) return reject(tr("This device is no longer linked."));
    return stagePayload(accountId_, id, payload);
}

bool AccountClient::stageOutgoing(const QString &account, const QString &target, const QString &kind,
                                  const QString &body, const QString &filename, const QString &replyId) {
    if (!authenticated() || (account != accountId_ && !contacts_.contains(account)) || !validId(account))
        return reject(tr("Select an account contact first."));
    if (!journalUsable_) return reject(tr("The local account journal is unreadable and has not been overwritten."));
    if (journal_.size() >= kMaxJournal) return reject(tr("This device's account message store is full."));
    const auto pending = std::count_if(journal_.cbegin(), journal_.cend(), [](const QJsonObject &o) {
        const auto status = o.value("status").toString();
        return o.value("direction").toString() == outgoing
            && (status == "queued" || status == "pending" || status == "sending");
    });
    if (pending >= kPendingLimit) return reject(tr("The account send queue is full."));
    const auto time = now();
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto key = keyFor(id, accountId_, outgoing);
    const bool binary = kind != "text";
    const auto size = binary ? NearlineAttachment::decodedSize(body, kMaxBody) : 0;
    if (binary) {
        qint64 occupied = 0;
        for (const auto &f : QDir(QDir(journalDirectory()).filePath(QStringLiteral("bodies")))
                                 .entryInfoList(QDir::Files | QDir::Hidden | QDir::NoSymLinks))
            occupied += f.size();
        if (occupied + body.size() > kMaxStorage || !storeBytes(bodyPath(key), body.toLatin1()))
            return reject(tr("Could not save this attachment in the local account queue."));
    }
    const auto toName = account == accountId_ ? name_ : contacts_.value(account).value("name").toString();
    const bool saved = account == accountId_ && target.isEmpty();
    journal_.insert(key, QJsonObject{{"id", id}, {"from_account", accountId_}, {"from_name", name_},
        {"to_account", account}, {"to_name", toName}, {"kind", kind}, {"filename", filename},
        {"text", binary ? QString{} : body}, {"size", double(size)}, {"created_at", time},
        {"direction", outgoing}, {"status", "queued"}, {"local_pending", true},
        {"target_device", target}, {"local_deadline", kind == "file" && !saved ? time + 120 : 0},
        {"reply_to", replyId}});
    if (!saveJournal()) {
        journal_.remove(key);
        if (binary) QFile::remove(bodyPath(key));
        return reject(tr("Could not save the account send queue."));
    }
    status_.clear();
    emit changed();
    flushOutgoing();
    return true;
}

void AccountClient::flushOutgoing() {
    if (!enabled_ || !authenticated() || uploadActive_ || now() < nextUploadAt_) return;
    QString key;
    qint64 oldest = std::numeric_limits<qint64>::max();
    for (auto it = journal_.constBegin(); it != journal_.constEnd(); ++it) {
        if (it->value("direction").toString() != outgoing || !it->value("local_pending").toBool()) continue;
        const auto time = it->value("created_at").toInteger();
        if (time < oldest) { oldest = time; key = it.key(); }
    }
    if (key.isEmpty()) return;
    auto row = journal_.value(key);
    const auto id = row.value("id").toString();
    const auto kind = row.value("kind").toString();
    const auto deadline = row.value("local_deadline").toInteger();
    auto fail = [this, key, id](const QString &reason) {
        auto after = journal_.value(key);
        after.insert("status", "failed");
        after.insert("local_pending", false);
        const auto before = journal_.value(key);
        journal_.insert(key, after);
        if (!saveJournal()) { journal_.insert(key, before); return; }
        emit deliveryFailed(id, reason);
        emit changed();
    };
    if (deadline > 0 && deadline < now()) {
        fail(tr("The account file could not be uploaded before the timeout. You can retry it."));
        return;
    }
    const auto bytes = kind == "text" ? QByteArray{} : boundedRead(bodyPath(key), NearlineAttachment::maxEncodedFor(kMaxBody));
    const auto body = kind == "text" ? row.value("text").toString() : QString::fromLatin1(bytes);
    if (body.isEmpty()) {
        fail(tr("The local copy of this attachment is unavailable."));
        return;
    }
    QJsonObject data{{"to_account", row.value("to_account")}, {"id", id}, {"kind", kind}, {"body", body}};
    if (kind != "text") data.insert("filename", row.value("filename"));
    if (!row.value("target_device").toString().isEmpty()) data.insert("target_device", row.value("target_device"));
    if (kind == "text" && validId(row.value("reply_to").toString()))
        data.insert("reply_to", row.value("reply_to"));
    uploadActive_ = true;
    row.insert("status", "sending");
    journal_.insert(key, row);
    emit changed();
    post(QStringLiteral("send"), data, true, [this, key, id, fail](const Response &r) {
        uploadActive_ = false;
        if (!journal_.contains(key)) return;
        auto row = journal_.value(key);
        if (r.ok()) {
            uploadBackoff_ = 1;
            nextUploadAt_ = 0;
            const auto prior = row;
            const auto stored = row.value("status").toString();
            const auto status = safeStatus(r.data.value("status").toString());
            if (stored != "seen" && stored != "delivered") row.insert("status", status);
            row.insert("local_pending", false);
            row.insert("remote_accepted", true);
            journal_.insert(key, row);
            if (!saveJournal()) { journal_.insert(key, prior); return; }
            if (status == "failed") emit deliveryFailed(id, tr("The account file could not be delivered. You can retry it."));
            QTimer::singleShot(0, this, &AccountClient::flushOutgoing);
        } else if (r.status == 0 || r.status == 429 || r.status >= 500) {
            row.insert("status", "queued");
            journal_.insert(key, row);
            nextUploadAt_ = now() + uploadBackoff_;
            uploadBackoff_ = qMin(30, uploadBackoff_ * 2);
        } else {
            fail(errorText(r));
        }
    });
}

void AccountClient::acceptMessage(const QJsonObject &wire) {
    const auto id = wire.value("id").toString(), from = wire.value("from_account").toString();
    const auto to = wire.value("to_account").toString(), direction = wire.value("direction").toString();
    const auto kind = wire.value("kind").toString(), filename = wire.value("filename").toString();
    if (!validId(id) || !validId(from) || !validId(to) || (kind != "text" && kind != "file" && kind != "voice")
        || !((direction == incoming && to == accountId_) || (direction == outgoing && from == accountId_))) return;
    if (!journalUsable_) return;
    const auto key = keyFor(id, from, direction);
    const auto ack = [this, id, from, direction] {
        post(QStringLiteral("ack"), {{"id", id}, {"from_account", from}, {"direction", direction}},
             true, [](const Response &) {});
    };
    if (journal_.contains(key)) {
        // ACK a duplicate only if its earlier copy is durable. Locally
        // staged rows have already been committed before upload starts.
        if (direction == outgoing && journal_.value(key).value("local_pending").toBool()) {
            auto row = journal_.value(key);
            const auto previous = row;
            row.insert("remote_accepted", true);
            row.insert("local_pending", false);
            row.insert("status", "queued");
            journal_.insert(key, row);
            if (!saveJournal()) { journal_.insert(key, previous); return; }
        }
        ack();
        return;
    }
    if (journal_.size() >= kMaxJournal) {
        status_ = tr("This device's account message store is full; new items remain on the server.");
        return;
    }
    const auto other = direction == incoming ? from : to;
    if (other != accountId_ && contacts_.size() >= 250 && !contacts_.contains(other)) {
        status_ = tr("The local account contact list is full; new conversations remain on the server.");
        return;
    }

    const auto body = wire.value("body").toString();
    const auto binary = kind != "text";
    const bool metadataOnly = direction == outgoing && kind == "file" && body.isEmpty();
    const auto size = binary ? NearlineAttachment::decodedSize(body, kMaxBody) : 0;
    if (!binary && (body.trimmed().isEmpty() || body.toUtf8().size() > kMaxTextBytes)) return;
    if (binary && (!NearlineAttachment::validName(filename) || (!metadataOnly && !size))) return;
    if (kind == "voice" && !NearlineAttachment::voiceContainerMatches(filename, NearlineAttachment::decode(body, kMaxBody)))
        return;

    if (binary && !metadataOnly) {
        qint64 occupied = 0;
        for (const auto &f : QDir(QDir(journalDirectory()).filePath(QStringLiteral("bodies")))
                                 .entryInfoList(QDir::Files | QDir::Hidden | QDir::NoSymLinks))
            occupied += f.size();
        if (occupied + body.size() > kMaxStorage || !storeBytes(bodyPath(key), body.toLatin1())) {
            status_ = tr("Could not save an incoming account attachment. It has not been acknowledged.");
            return;
        }
    }
    auto created = timestamp(wire.value("created_at"));
    if (created <= 0) created = now();
    const auto fromName = normalizedName(wire.value("from_name").toString());
    const auto toName = normalizedName(wire.value("to_name").toString());
    const auto contactName = direction == incoming ? fromName : toName;
    const bool newContact = other != accountId_ && !contacts_.contains(other) && contacts_.size() < 250;
    if (newContact) contacts_.insert(other, {{"account_id", other},
        {"name", contactName.isEmpty() ? other : contactName}, {"avatar", QString{}}});
    const auto metadataSize = qBound(qint64(0), wire.value("bytes").toInteger(), qint64(kMaxBody));
    auto row = QJsonObject{{"id", id}, {"from_account", from}, {"from_name", fromName},
        {"to_account", to}, {"to_name", toName}, {"kind", kind}, {"filename", filename},
        {"text", binary ? QString{} : body}, {"size", metadataOnly ? metadataSize : size}, {"created_at", created},
        {"direction", direction}, {"status", direction == incoming ? "delivered" : "queued"},
        {"read", wire.value("read").toBool()}, {"remote_accepted", true},
        {"mutation_revision", qBound(qint64(0), wire.value("mutation_revision").toInteger(), qint64(1000000))}};
    const auto replyId = wire.value("reply_to").toString();
    if (kind == "text" && validId(replyId) && replyId != id) row.insert("reply_to", replyId);
    journal_.insert(key, row);
    if (!saveJournal()) {
        journal_.remove(key);
        if (newContact) contacts_.remove(other);
        if (binary && !metadataOnly) QFile::remove(bodyPath(key));
        status_ = tr("Could not save an account message. It has not been acknowledged.");
        return;
    }
    ack();
    if (direction == incoming && !row.value("read").toBool()) emit receivedMessage(visibleRow(row));
}

void AccountClient::applyReceipt(const QJsonObject &r) {
    const auto id = r.value("id").toString(), to = r.value("to_account").toString();
    if (!validId(id)) return;
    const auto key = keyFor(id, accountId_, outgoing);
    auto row = journal_.value(key);
    if (row.isEmpty() || (!to.isEmpty() && row.value("to_account").toString() != to)) return;
    const auto status = safeStatus(r.value("status").toString());
    const auto before = row.value("status").toString();
    if (before == status || (before == "seen" && status != "seen")
        || (before == "delivered" && status != "seen")) return;
    const auto previous = row;
    row.insert("status", status);
    row.insert("local_pending", false);
    row.insert("remote_accepted", true);
    journal_.insert(key, row);
    if (!saveJournal()) { journal_.insert(key, previous); return; }
    if (status == "failed" && before != "failed") emit deliveryFailed(id,
        tr("The recipient's devices did not accept the file in time. You can retry it."));
}

void AccountClient::pollSync() {
    if (!enabled_ || syncActive_ || !authenticated()) return;
    syncActive_ = true;
    post(QStringLiteral("sync"), {{"version", version_}, {"mutations", true}}, true, [this](const Response &r) {
        syncActive_ = false;
        if (!r.ok()) return;
        int n = 0;
        for (const auto &row : r.data.value("messages").toArray()) {
            if (++n > 24) break;
            acceptMessage(row.toObject());
        }
        n = 0;
        for (const auto &receipt : r.data.value("receipts").toArray()) {
            if (++n > 2000) break;
            applyReceipt(receipt.toObject());
        }
        applyReadReceipts(r.data.value("read_receipts").toArray());
        messageMutationSupported_ = r.data.value("message_mutation_supported").toBool();
        accountReplySupported_ = r.data.value("account_reply_supported").toBool();
        QJsonArray acknowledged;
        for (const auto &event : r.data.value("mutations").toArray()) {
            if (acknowledged.size() >= 12) break;
            const auto update = event.toObject();
            if (applyMessageMutation(update))
                acknowledged.append(QJsonObject{{"id", update.value("id")}, {"from_account", update.value("from_account")},
                    {"revision", update.value("revision")}});
        }
        if (!acknowledged.isEmpty()) post(QStringLiteral("mutation/ack"), {{"items", acknowledged}}, true,
                                         [](const Response &) {});
    });
}

bool AccountClient::retry(const QString &id) {
    if (!authenticated()) return reject(tr("Sign in to your account first."));
    const auto key = keyFor(id, accountId_, outgoing);
    auto row = journal_.value(key);
    const auto current = row.value("status").toString();
    if (current != "failed" && current != "timeout") return reject(tr("Only failed account messages can be retried."));
    if (!row.value("remote_accepted").toBool()) {
        const auto previous = row;
        row.insert("status", "queued");
        row.insert("local_pending", true);
        const bool saved = row.value("to_account").toString() == accountId_
            && row.value("target_device").toString().isEmpty();
        row.insert("local_deadline", row.value("kind").toString() == "file" && !saved ? now() + 120 : 0);
        journal_.insert(key, row);
        if (!saveJournal()) {
            journal_.insert(key, previous);
            return reject(tr("Could not save this retry."));
        }
        nextUploadAt_ = 0;
        status_.clear();
        emit changed();
        flushOutgoing();
        return true;
    }
    return action(QStringLiteral("retry"), {{"id", id}}, true,
        [this, id, row](const QJsonObject &r) {
            applyReceipt(QJsonObject{{"id", id}, {"to_account", row.value("to_account")}, {"status", r.value("status")}});
        }, tr("Retry requested."));
}

QVariantMap AccountClient::receivedPayload(const QString &id) const {
    if (!authenticated() || !validId(id)) return {};
    auto key = findMessage(id, incoming);
    if (key.isEmpty()) key = findMessage(id, outgoing);
    if (key.isEmpty()) return {};
    const auto row = journal_.value(key);
    const auto kind = row.value("kind").toString(), file = row.value("filename").toString();
    if ((kind != "file" && kind != "voice") || row.value("attachment_removed").toBool()
        || row.value("deleted_remote").toBool()) return {};
    const auto body = QString::fromLatin1(boundedRead(bodyPath(key), NearlineAttachment::maxEncodedFor(kMaxBody)));
    const auto bytes = NearlineAttachment::decodedSize(body, kMaxBody);
    if (!bytes) return {};
    return {{"kind",kind}, {"name",file}, {"size",bytes}, {"data",body}};
}

bool AccountClient::forgetReceivedFiles(const QString &peer, const QStringList &ids) {
    if (!authenticated() || !validId(peer) || ids.isEmpty()) return false;
    QHash<QString, QJsonObject> originals;
    for (const auto &id : ids) {
        if (!validId(id)) return false;
        const auto key = keyFor(id, peer, incoming);
        const auto row = journal_.value(key);
        const auto kind = row.value("kind").toString();
        if (row.isEmpty() || row.value("from_account").toString() != peer || (kind != "file" && kind != "voice"))
            return false;
        originals.insert(key, row);
    }
    QHash<QString, QString> moved;
    const auto rollback = [&] {
        for (auto it = moved.cbegin(); it != moved.cend(); ++it) QFile::rename(it.value(), bodyPath(it.key()));
        for (auto it = originals.cbegin(); it != originals.cend(); ++it) journal_.insert(it.key(), it.value());
    };
    for (auto it = originals.cbegin(); it != originals.cend(); ++it) {
        const auto filename = bodyPath(it.key());
        if (QFile::exists(filename)) {
            const auto tombstone = filename + QStringLiteral(".trash-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (!QFile::rename(filename, tombstone)) {
                rollback();
                return reject(tr("Could not remove all selected account attachments."));
            }
            moved.insert(it.key(), tombstone);
        }
        auto row = it.value();
        row.insert("attachment_removed", true);
        journal_.insert(it.key(), row);
    }
    if (!saveJournal()) {
        rollback();
        return reject(tr("Could not save the account attachment changes."));
    }
    for (const auto &trash : moved) QFile::remove(trash);
    emit changed();
    return true;
}

bool AccountClient::removeReceived(const QString &id) {
    return !selectedAccount_.isEmpty() && forgetReceivedFiles(selectedAccount_, {id});
}

bool AccountClient::clearReceived(const QString &peer) {
    if (!authenticated() || !validId(peer)) return false;
    QStringList ids;
    for (const auto &row : journal_) {
        const auto kind = row.value("kind").toString();
        if ((kind == "file" || kind == "voice") && row.value("direction").toString() == incoming
            && row.value("from_account").toString() == peer && !row.value("attachment_removed").toBool())
            ids << row.value("id").toString();
    }
    return ids.isEmpty() || forgetReceivedFiles(peer, ids);
}

void AccountClient::setSyncEnabled(bool enabled) {
    if (enabled == enabled_) return;
    enabled_ = enabled;
    if (!enabled_) pulse_.stop();
    else {
        pulse_.start();
        refresh();
    }
}

void AccountClient::refresh() {
    if (!enabled_) return;
    if (!nearbyPairingState_.isEmpty() && nearbyExpires_ > 0 && nearbyExpires_ <= now()
        && !claimNearby_ && !busy_) {
        clearNearbyPairing();
        reject(tr("Nearby pairing expired. Ask the computer for a new invitation."));
    }
    if (!claimId_.isEmpty()) { pollClaim(); return; }
    if (!authenticated()) return;
    if (!pairCode_.isEmpty() && pairCodeExpires_ <= now()) {
        pairCode_.clear();
        pendingPairings_.clear();
        emit changed();
    }
    if (now() - lastRoster_ >= (pairCode_.isEmpty() ? 9 : 2)) pollRoster();
    if (now() - lastContacts_ >= 12) pollContacts();
    pollSync();
    flushReadAcks();
    flushOutgoing();
}

void AccountClient::resetSession() {
    ++generation_;
    for (auto *reply : network_.findChildren<QNetworkReply *>())
        if (reply->isRunning()) reply->abort();
    accountId_.clear(); deviceId_.clear(); token_.clear();
    name_.clear(); avatar_.clear(); preferredDevice_.clear(); selectedAccount_.clear();
    pairCode_.clear(); claimId_.clear(); claimSecret_.clear();
    clearNearbyPairing();
    messageMutationSupported_ = accountReplySupported_ = false;
    pairCodeExpires_ = claimExpires_ = 0;
    lanIdentityPins_.clear(); lanRosterAge_.invalidate(); lanIdentityRegistrationActive_ = false; rosterRevision_ = -1;
    devices_.clear(); pendingPairings_.clear(); contactDetails_.clear(); contacts_.clear(); journal_.clear();
    activeReadAcks_.clear();
    lastRoster_ = lastContacts_ = nextUploadAt_ = 0;
    uploadBackoff_ = 1;
    busy_ = reachable_ = revoked_ = rosterActive_ = contactActive_ = syncActive_ = claimActive_ = uploadActive_ = false;
    journalUsable_ = true;
}

void AccountClient::signOut() {
    if (busy_ || root_.isEmpty()) return;
    const auto account = accountId_, dev = deviceId_, token = token_;
    accountId_.clear(); deviceId_.clear(); token_.clear();
    const bool wasRevoked = revoked_;
    revoked_ = false;
    if (!saveInstall()) {
        accountId_ = account; deviceId_ = dev; token_ = token; revoked_ = wasRevoked;
        reject(tr("Could not remove the local account credential."));
        return;
    }
    resetSession();
    status_ = tr("Signed out on this device. Remove it from another linked device to revoke its access.");
    emit changed();
}

bool AccountClient::markRead(const QString &account) {
    return markReadRows(account, {}, false, true);
}

bool AccountClient::markMessageRead(const QString &account, const QString &id) {
    if (!validId(id)) return false;
    return markReadRows(account, {id}, false, false);
}

bool AccountClient::markVisibleRead(const QString &account, const QStringList &ids) {
    return markReadRows(account, ids, false, false);
}

bool AccountClient::markAllChatsRead() { return markReadRows({}, {}, true, true); }

bool AccountClient::markReadRows(const QString &account, const QStringList &ids, bool allAccounts, bool allMessages) {
    if (!authenticated() || (!allAccounts && !validId(account))) return false;
    if (!allMessages && ids.isEmpty()) return true;
    const QSet<QString> selected(ids.cbegin(), ids.cend());
    QHash<QString, QJsonObject> original;
    for (auto it = journal_.begin(); it != journal_.end(); ++it) {
        auto &row = it.value();
        if (row.value("direction").toString() != incoming || row.value("read").toBool()
            || row.value("hidden_local").toBool() || row.value("deleted_remote").toBool()
            || (!allAccounts && row.value("from_account").toString() != account)
            || (!allMessages && !selected.contains(row.value("id").toString()))) continue;
        original.insert(it.key(), row);
        row.insert("read", true);
        row.insert("read_pending", true);
    }
    if (original.isEmpty()) return true;
    if (!saveJournal()) {
        for (auto it = original.cbegin(); it != original.cend(); ++it) journal_.insert(it.key(), it.value());
        return false;
    }
    for (const auto &row : original)
        emit receivedMessageRead(row.value("from_account").toString(), row.value("id").toString());
    emit changed();
    flushReadAcks();
    return true;
}

void AccountClient::flushReadAcks() {
    if (!enabled_ || !authenticated()) return;
    for (auto it = journal_.constBegin(); it != journal_.constEnd(); ++it) {
        const auto key = it.key();
        if (activeReadAcks_.size() >= 4) break;
        if (!it->value("read_pending").toBool() || activeReadAcks_.contains(key)) continue;
        activeReadAcks_.insert(key);
        post(QStringLiteral("ack"), {{"id", it->value("id")}, {"from_account", it->value("from_account")},
            {"direction", incoming}, {"read", true}}, true, [this, key](const Response &r) {
            activeReadAcks_.remove(key);
            if ((!r.ok() && r.status != 404) || !journal_.contains(key)) return;
            auto current = journal_.value(key);
            current.remove("read_pending");
            journal_.insert(key, current);
            if (!saveJournal()) {
                current.insert("read_pending", true);
                journal_.insert(key, current);
            }
        });
    }
}

void AccountClient::applyReadReceipts(const QJsonArray &receipts) {
    QHash<QString, QJsonObject> original;
    int count = 0;
    for (const auto &entry : receipts) {
        if (++count > 2000) break;
        const auto r = entry.toObject();
        const auto id = r.value("id").toString(), from = r.value("from_account").toString();
        if (!validId(id) || !validId(from)) continue;
        const auto key = keyFor(id, from, incoming);
        auto it = journal_.find(key);
        if (it == journal_.end() || (it->value("read").toBool() && !it->value("read_pending").toBool())) continue;
        original.insert(key, it.value());
        it->insert("read", true);
        it->remove("read_pending");
    }
    if (original.isEmpty()) return;
    if (!saveJournal()) {
        for (auto it = original.cbegin(); it != original.cend(); ++it) journal_.insert(it.key(), it.value());
        return;
    }
    for (const auto &row : original)
        emit receivedMessageRead(row.value("from_account").toString(), row.value("id").toString());
}
