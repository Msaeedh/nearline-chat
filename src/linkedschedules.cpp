#include "linkedschedules.h"
#include "devicecompanion.h"
#include "localpairing.h"
#include "peerhub.h"
#include "trusteddeviceaccess.h"

#include <QDateTime>
#include <QDir>
#include <QSettings>
#include <QScopedValueRollback>
#include <utility>

namespace {
qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
QString storageFile(const QString &dir, const QString &file) {
    return dir.isEmpty() ? QString{} : QDir(dir).filePath(file);
}
QByteArray decode(const QJsonValue &v) { return QByteArray::fromHex(v.toString().toLatin1()); }
}

LinkedSchedules::LinkedSchedules(LocalPairing *pairing, PeerHub *hub, DeviceCompanion *companion,
                                 const QString &dir, QObject *parent)
    : QObject(parent), pairing_(pairing), companion_(companion),
      inbox_(storageFile(dir, "linked-schedules-incoming.json")),
      outbox_(storageFile(dir, "linked-schedules-outgoing.json")), sender_(pairing, hub) {
    connect(pairing_, &LocalPairing::changed, this, &LinkedSchedules::reconcilePairing);
    connect(&sender_, &DeviceSessionWire::scheduleReply, this, [this](const QByteArray &pin, const QJsonObject &ack) {
        if (!pairing_->verifiedPeer(pin).isEmpty() && outbox_.recordReply(pin, ack, nowMs())) emit changed();
    });
    connect(&sender_, &DeviceSessionWire::scheduleSubmissionFinished, this, [this] { inFlight_ = false; });
}

LinkedSchedules::~LinkedSchedules() { companion_->setScheduleReceiver({}); }

void LinkedSchedules::start(LinkedScheduleInbox::Execute execute) {
    if (running_) return;
    clock_.start();
    lastTick_ = nowMs();
    inbox_.setExecutor(std::move(execute));
    inbox_.setPermission([this](const QByteArray &pin, const QString &action) { return permits(pin, action); });
    inbox_.setVerifyRevision([this](const QByteArray &pin, const QJsonObject &row) {
        return pin != NearlineSecurity::deviceFingerprint() || outbox_.permitsLocalRevision(pin, row);
    });
    inbox_.start(nowMs());
    running_ = true;
    reconcilePairing();
    companion_->setScheduleReceiver([this](const QByteArray &pin, const QJsonObject &plan) {
        // Loopback submissions never enter the network callback.
        if (pin == NearlineSecurity::deviceFingerprint() || pairing_->verifiedPeer(pin).isEmpty()) return QJsonObject{};
        const auto ack = inbox_.receive(pin, plan, nowMs());
        if (ack.value("code") == QJsonValue("recorded")) emit changed();
        return ack;
    });
}

QString LinkedSchedules::grantKey(const QByteArray &pin, const QString &id) const {
    const auto key = NearlineDeviceAccess::key(NearlineSecurity::deviceFingerprint(), pin, id);
    return key.isEmpty() ? QString{} : key + "-schedule";
}

bool LinkedSchedules::permits(const QByteArray &pin, const QString &) const {
    if (pin.size() != 32) return false;
    if (pin == NearlineSecurity::deviceFingerprint()) return true;
    const auto key = grantKey(pin, pairing_->verifiedPeer(pin));
    return !key.isEmpty() && QSettings().value(key, false).toBool();
}

QByteArray LinkedSchedules::pinFor(const QString &id) const {
    if (id == "local") return NearlineSecurity::deviceFingerprint();
    for (auto it = paired_.cbegin(); it != paired_.cend(); ++it)
        if (it.value() == id && pairing_->verifiedPeer(it.key()) == id) return it.key();
    return {};
}

QString LinkedSchedules::label(const QByteArray &pin) const {
    if (pin == NearlineSecurity::deviceFingerprint()) return tr("This device");
    const auto id = pairing_->verifiedPeer(pin);
    for (const auto &entry : pairing_->devices()) {
        const auto device = entry.toMap();
        if (!id.isEmpty() && device.value("device_id").toString() == id)
            return device.value("device_label", device.value("device_name")).toString();
    }
    return tr("Unpaired device");
}

void LinkedSchedules::reconcilePairing() {
    if (!running_) return;
    QHash<QByteArray, QString> active;
    for (const auto &entry : pairing_->devices()) {
        const auto row = entry.toMap();
        const auto pin = row.value("fingerprint").toByteArray();
        const auto id = row.value("device_id").toString();
        if (!id.isEmpty() && pairing_->verifiedPeer(pin) == id) active.insert(pin, id);
    }
    if (active == paired_) return;
    QSettings settings;
    for (auto it = paired_.cbegin(); it != paired_.cend(); ++it) {
        if (active.value(it.key()) == it.value()) continue;
        const auto key = grantKey(it.key(), it.value());
        if (!key.isEmpty()) settings.remove(key);
        nextAttempt_.remove(it.key());
        inbox_.revoke(it.key(), nowMs());
        outbox_.forgetTarget(it.key(), nowMs());
    }
    settings.sync();
    paired_ = active;
    emit changed();
}

bool LinkedSchedules::setAllowed(const QString &deviceId, bool allow) {
    if (!running_ || deviceId == "local") return false;
    const auto pin = pinFor(deviceId);
    const auto key = grantKey(pin, deviceId);
    if (key.isEmpty()) return fail(tr("This device is no longer paired."));
    QSettings settings;
    if (allow && !settings.value(key, false).toBool() && !inbox_.revoke(pin, nowMs()))
        return fail(tr("Could not clear previous schedules for this device."));
    settings.setValue(key, allow);
    settings.sync();
    if (settings.status() != QSettings::NoError) return fail(tr("Could not save this device’s permission."));
    if (!allow && !inbox_.revoke(pin, nowMs())) return fail(tr("Permission was turned off, but some saved schedules could not be updated."));
    error_.clear();
    emit changed();
    return true;
}

QVariantList LinkedSchedules::devices() const {
    QVariantList result;
    for (const auto &entry : pairing_->devices()) {
        const auto source = entry.toMap();
        const auto pin = source.value("fingerprint").toByteArray();
        const auto id = source.value("device_id").toString();
        if (!id.isEmpty() && pairing_->verifiedPeer(pin) == id)
            result.append(QVariantMap{{"id", id}, {"label", label(pin)}, {"allowed", permits(pin, {})}});
    }
    return result;
}

QVariantList LinkedSchedules::outgoing() const {
    QVariantList result;
    const auto now = nowMs();
    for (const auto &value : outbox_.rows()) {
        auto row = value.toObject();
        QVariantList devices;
        const auto thisRevision = row.value("revision");
        const auto limit = row.value("at").toInteger();
        const bool withdrawn = row.value("withdrawn").toBool();
        for (const auto &v : row.take("targets").toArray()) {
            const auto t = v.toObject();
            const auto pin = decode(t.value("pin"));
            const bool waiting = t.value("answered") != thisRevision;
            const auto status = waiting ? (limit <= now && !withdrawn ? QStringLiteral("unconfirmed") : QStringLiteral("pending"))
                                        : t.value("reply").toString();
            devices.append(QVariantMap{{"label", label(pin)}, {"status", status}});
        }
        auto display = row.toVariantMap();
        display.insert("targets", devices);
        result.prepend(display);
    }
    return result;
}

QVariantList LinkedSchedules::incoming() const {
    QVariantList result;
    for (const auto &v : inbox_.rows()) {
        auto row = v.toObject();
        const auto pin = decode(row.take("source"));
        auto display = row.toVariantMap();
        display.insert("device", pin == NearlineSecurity::deviceFingerprint() ? QStringLiteral("local") : pairing_->verifiedPeer(pin));
        display.insert("label", label(pin));
        result.prepend(display);
    }
    return result;
}

bool LinkedSchedules::fail(const QString &error) { error_ = error; emit changed(); return false; }

bool LinkedSchedules::save(const QString &action, qint64 at, const QStringList &deviceIds) {
    if (!running_) return fail(tr("Device scheduling is not ready."));
    QList<QByteArray> targets;
    for (const auto &id : deviceIds) {
        const auto pin = pinFor(id);
        if (pin.isEmpty()) return fail(tr("One of the selected devices is no longer paired."));
        targets.append(pin);
    }
    if (outbox_.add(action, at, targets, nowMs()).isEmpty()) return fail(tr("Choose a device and a valid future time."));
    error_.clear();
    tick();
    emit changed();
    return true;
}

bool LinkedSchedules::edit(const QString &id, qint64 at) {
    if (!running_ || !outbox_.edit(id, at, nowMs())) return fail(tr("This schedule could not be updated."));
    error_.clear();
    tick();
    emit changed();
    return true;
}

bool LinkedSchedules::cancel(const QString &id) {
    if (!running_ || !outbox_.cancel(id, nowMs())) return fail(tr("This schedule could not be canceled."));
    error_.clear();
    tick();
    emit changed();
    return true;
}

bool LinkedSchedules::openDeferred(const QString &device, const QString &id) {
    if (!running_ || !inbox_.openDeferred(pinFor(device), id, nowMs()))
        return fail(tr("This scheduled page can no longer be opened."));
    error_.clear();
    emit changed();
    return true;
}

void LinkedSchedules::tick() {
    if (!running_ || ticking_) return;
    const QScopedValueRollback guard(ticking_, true);
    const auto now = nowMs();
    const auto self = NearlineSecurity::deviceFingerprint();
    const auto before = inbox_.rows();
    bool recordedLocal = false;
    for (const auto &submission : outbox_.pending(now)) {
        const auto &pin = submission.target;
        if (pin == self) {
            const auto ack = inbox_.receive(self, submission.plan, now);
            recordedLocal |= outbox_.recordReply(self, ack, now);
            continue;
        }
        const auto id = pairing_->verifiedPeer(pin);
        if (inFlight_ || id.isEmpty() || nextAttempt_.value(pin, 0) > clock_.elapsed()) continue;
        nextAttempt_.insert(pin, clock_.elapsed() + 5000);
        inFlight_ = sender_.submitSchedule(id, pin, submission.plan);
    }
    inbox_.tick(now);
    bool crossedDisplayDeadline = false;
    for (const auto &entry : outbox_.rows()) {
        const auto row = entry.toObject();
        const auto deadline = row.value("at").toInteger();
        if (!row.value("withdrawn").toBool() && ((deadline > lastTick_) != (deadline > now))) {
            crossedDisplayDeadline = true;
            break;
        }
    }
    lastTick_ = now;
    if (recordedLocal || inbox_.rows() != before || crossedDisplayDeadline) emit changed();
}
