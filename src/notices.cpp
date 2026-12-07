#include "notices.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QUuid>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QFuture>
#include <QJniObject>

namespace {
constexpr auto kActivity = "com/saeed/nearlinechat/NearlineActivity";
void platformAlert(const QByteArray &method, const QString &kind = {}, const QString &roomId = {},
                   const QString &title = {}, const QString &body = {}, const QString &key = {}) {
    const auto invoke = [method, kind, roomId, title, body, key]() -> QVariant {
        const QJniObject context = QNativeInterface::QAndroidApplication::context();
        if (!context.isValid()) return {};
        const auto cls = "com/saeed/nearlinechat/NearlineNotifications";
        if (method == "post") {
            const auto payload = QJniObject::fromString(kind);
            const auto room = QJniObject::fromString(roomId);
            const auto heading = QJniObject::fromString(title);
            const auto summary = QJniObject::fromString(body);
            const auto noticeKey = QJniObject::fromString(key);
            QJniObject::callStaticMethod<void>(cls, "post",
                "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
                context.object<jobject>(), payload.object<jstring>(), room.object<jstring>(),
                heading.object<jstring>(), summary.object<jstring>(), noticeKey.object<jstring>());
        } else if (method == "dismissMessage") {
            const auto noticeKey = QJniObject::fromString(key);
            QJniObject::callStaticMethod<void>(cls, "dismissMessage",
                "(Landroid/content/Context;Ljava/lang/String;)V", context.object<jobject>(), noticeKey.object<jstring>());
        } else {
            QJniObject::callStaticMethod<void>(cls, method.constData(),
                "(Landroid/content/Context;)V", context.object<jobject>());
        }
        return {};
    };
    // Permission prompts require the visible Activity. Regular notifications
    // use a Java main-thread Handler independently of Qt's Activity queue so
    // a live room can alert while the app UI is in the background.
    if (method == "requestPermission")
        QNativeInterface::QAndroidApplication::runOnAndroidMainThread(invoke);
    else
        invoke();
}
}
#endif

Notices::Notices(QObject *parent) : QObject(parent) {
    backgroundDelivery_ = settings_.value(QStringLiteral("notices/backgroundDelivery"), true).toBool();
    enabled_ = settings_.value(QStringLiteral("notices/enabled"), true).toBool();
#ifdef Q_OS_ANDROID
    systemAlerts_ = settings_.value(QStringLiteral("notices/androidSystem"), true).toBool();
    deliveryTimer_.setInterval(1100);
    connect(&deliveryTimer_, &QTimer::timeout, this, &Notices::updateAndroidDelivery);
    if (qGuiApp) connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s != Qt::ApplicationActive) return;
        startAndroidDeliveryIfAllowed();
        // Qt can report Active just before Java resumes the visible Activity.
        QTimer::singleShot(400, this, &Notices::startAndroidDeliveryIfAllowed);
    });
    updateAndroidDelivery();
#endif
}

int Notices::unreadCount() const {
    int count = 0;
    for (const auto &entry : entries_) count += !entry.toMap().value(QStringLiteral("read")).toBool();
    return count;
}

void Notices::setEnabled(bool value) {
    if (enabled_ == value) return;
    enabled_ = value;
    settings_.setValue(QStringLiteral("notices/enabled"), value);
    if (!value) clearIncomingCallAlert();
    emit enabledChanged();
}

void Notices::setSystemAlerts(bool value) {
#ifdef Q_OS_ANDROID
    if (value) platformAlert("requestPermission");
    if (systemAlerts_ == value) return;
    systemAlerts_ = value;
    settings_.setValue(QStringLiteral("notices/androidSystem"), value);
    if (!value) clearIncomingCallAlert();
    emit systemAlertsChanged();
#else
    Q_UNUSED(value);
#endif
}

void Notices::setBackgroundDelivery(bool value) {
    if (backgroundDelivery_ == value) return;
    backgroundDelivery_ = value;
    settings_.setValue(QStringLiteral("notices/backgroundDelivery"), value);
    settings_.sync();
#ifdef Q_OS_ANDROID
    // A newer choice in Settings supersedes a pending notification stop action.
    QJniObject::callStaticMethod<void>(kActivity, "clearDeliveryStopPreference", "()V");
    if (value) {
        startAndroidDeliveryIfAllowed();
    } else {
        QJniObject::callStaticMethod<void>(kActivity, "stopDeliveryForeground", "()V");
        updateAndroidDelivery();
        deliveryStatus_.clear();
    }
#endif
    emit androidDeliveryChanged();
}

void Notices::setDeliveryProfileReady(bool ready) {
    deliveryProfileReady_ = ready;
    if (ready) startAndroidDeliveryIfAllowed();
}

void Notices::stopBackgroundDeliveryForSession() {
    deliverySessionEnded_ = true;
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>(kActivity, "stopDeliveryForeground", "()V");
    updateAndroidDelivery();
#endif
}

bool Notices::moveAppToBackground() {
#ifdef Q_OS_ANDROID
    return backgroundDelivery_ && deliveryProfileReady_ && !deliverySessionEnded_
        && QJniObject::callStaticMethod<jboolean>(kActivity, "moveNearlineTaskToBackground", "()Z");
#else
    return false;
#endif
}

void Notices::requestDeliveryNotifications() {
#ifdef Q_OS_ANDROID
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() -> QVariant {
        QJniObject::callStaticMethod<void>(kActivity, "requestDeliveryNotifications", "()V");
        return {};
    });
#endif
}

void Notices::startAndroidDeliveryIfAllowed() {
#ifdef Q_OS_ANDROID
    updateAndroidDelivery();
    if (!backgroundDelivery_ || !deliveryProfileReady_ || deliverySessionEnded_ || deliveryState_ != 0
            || QGuiApplication::applicationState() != Qt::ApplicationActive) return;
    if (!QJniObject::callStaticMethod<jboolean>(kActivity, "startDeliveryForeground", "()Z")) {
        const auto hint = tr("Background delivery could not start. Check Nearline notifications and background activity in Android settings.");
        if (deliveryStatus_ != hint) {
            deliveryStatus_ = hint;
            emit androidDeliveryChanged();
        }
        return;
    }
    deliveryTimer_.start();
    updateAndroidDelivery();
#endif
}

void Notices::updateAndroidDelivery() {
#ifdef Q_OS_ANDROID
    if (QJniObject::callStaticMethod<jboolean>(kActivity, "deliveryStopPreferencePending", "()Z")) {
        const bool preferenceChanged = backgroundDelivery_;
        backgroundDelivery_ = false;
        settings_.setValue(QStringLiteral("notices/backgroundDelivery"), false);
        settings_.sync();
        // Keep the durable Android stop marker until Qt has written its setting.
        if (settings_.status() == QSettings::NoError)
            QJniObject::callStaticMethod<void>(kActivity, "clearDeliveryStopPreference", "()V");
        if (preferenceChanged) emit androidDeliveryChanged();
    }
    const int next = QJniObject::callStaticMethod<jint>(kActivity, "deliveryState", "()I");
    const bool full = QJniObject::callStaticMethod<jboolean>(kActivity, "fullScreenCallPermission", "()Z");
    const bool allowed = QJniObject::callStaticMethod<jboolean>(kActivity, "deliveryNotificationsAllowed", "()Z");
    const bool serviceChanged = next != deliveryState_;
    const bool changed = serviceChanged || full != fullScreenCalls_ || allowed != deliveryNotificationsAllowed_;
    deliveryNotificationsAllowed_ = allowed;
    const bool failedStart = next == 0 && deliveryState_ == 1;
    deliveryState_ = next;
    fullScreenCalls_ = full;
    if (next == 2) deliveryStatus_ = tr("Background delivery is on for this session.");
    else if (next == 1) deliveryStatus_ = tr("Starting background delivery…");
    else if (serviceChanged) {
        deliveryStatus_ = failedStart ? tr("Android could not start background delivery.") : QString();
    }
    if (next == 0) deliveryTimer_.stop();
    if (changed) emit androidDeliveryChanged();
#endif
}

void Notices::openFullScreenCallSettings() {
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<jboolean>(kActivity, "openFullScreenCallSettings", "()Z");
#endif
}

QString Notices::takeOpenedCallRoom() {
#ifdef Q_OS_ANDROID
    return QJniObject::callStaticObjectMethod(kActivity, "takeOpenedCallRoom",
        "()Ljava/lang/String;").toString();
#else
    return {};
#endif
}

void Notices::post(const QString &kind, const QString &title, const QString &body,
                   const QString &roomId, bool system, const QString &messageKey, bool fullPreview) {
    if (!enabled_) return;
    // A routine chat message belongs to the conversation and can still
    // generate its system notification. Reserve Alerts for actionable events.
    if (kind != QStringLiteral("message")) {
        const auto now = QDateTime::currentDateTime();
        for (const auto &entry : entries_) {
            const auto row = entry.toMap();
            if (row.value("kind") == kind && row.value("title") == title &&
                row.value("body") == body && row.value("roomId") == roomId &&
                row.value("ts").toDateTime().msecsTo(now) < 2800 && kind != QStringLiteral("file") &&
                kind != QStringLiteral("voice") && kind != QStringLiteral("nearby")) return;
        }
        entries_.prepend(QVariantMap{
            {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"title", title.left(90)},
            {"body", body.left(200)}, {"kind", kind}, {"time", now.toString(QStringLiteral("HH:mm"))},
            {"ts", now}, {"read", false}, {"roomId", roomId}, {"messageKey", messageKey},
        });
        while (entries_.size() > 80) entries_.removeLast();
        emit changed();
    }
#ifdef Q_OS_ANDROID
    if (system && systemAlerts_) platformAlert("post", kind, roomId,
        fullPreview ? title.left(90) : QString{}, fullPreview ? body.left(200) : QString{}, messageKey);
#elif defined(Q_OS_WIN)
    if (system && fullPreview) emit systemPreviewRequested(title.left(90), body.left(200));
    else if (system) emit systemNotificationRequested(kind);
#else
    Q_UNUSED(system);
    Q_UNUSED(fullPreview);
#endif
}

void Notices::noteNearbyPresence(const QString &peerId, const QString &name, bool online, int graceMs) {
    if (peerId.isEmpty()) return;
    if (online) {
        if (auto existing = nearbyPresence_.find(peerId); existing != nearbyPresence_.end()) {
            if (auto *pending = existing.value()) {
                pending->stop();
                pending->deleteLater();
                existing.value() = nullptr;
            }
            return;
        }
        nearbyPresence_.insert(peerId, nullptr);
        post(QStringLiteral("nearby"), tr("%1 is nearby").arg(name), tr("Nearby"));
    } else {
        const auto existing = nearbyPresence_.find(peerId);
        if (existing == nearbyPresence_.end() || existing.value()) return;
        auto *pending = new QTimer(this);
        existing.value() = pending;
        pending->setSingleShot(true);
        connect(pending, &QTimer::timeout, this, [this, peerId, name, pending] {
            nearbyPresence_.remove(peerId);
            pending->deleteLater();
            post(QStringLiteral("nearby"), tr("%1 is no longer nearby").arg(name), tr("Nearby"));
        });
        pending->start(graceMs);
    }
}

void Notices::dismissMessage(const QString &messageKey) {
    if (messageKey.isEmpty()) return;
    bool modified = false;
    for (auto &entry : entries_) {
        auto row = entry.toMap();
        if (row.value("messageKey") != messageKey || row.value("read").toBool()) continue;
        row.insert("read", true);
        entry = row;
        modified = true;
    }
    if (modified) emit changed();
#ifdef Q_OS_ANDROID
    platformAlert("dismissMessage", {}, {}, {}, {}, messageKey);
#endif
}

void Notices::clearIncomingCallAlert() {
#ifdef Q_OS_ANDROID
    platformAlert("clearCalls");
#endif
}

void Notices::markRead(const QString &id) {
    for (auto &entry : entries_) {
        auto row = entry.toMap();
        if (row.value("id") != id || row.value("read").toBool()) continue;
        row.insert("read", true);
        entry = row;
        emit changed();
        break;
    }
}

void Notices::markAllRead() {
    bool modified = false;
    for (auto &entry : entries_) {
        auto row = entry.toMap();
        if (row.value("read").toBool()) continue;
        row.insert("read", true);
        entry = row;
        modified = true;
    }
    if (modified) emit changed();
}

void Notices::clear() {
    if (entries_.isEmpty()) return;
    entries_.clear();
    clearIncomingCallAlert();
    emit changed();
}

void Notices::copyText(const QString &text) {
    if (text.isEmpty() || text.size() > 4096) return;
    if (auto *clipboard = QGuiApplication::clipboard()) clipboard->setText(text);
}
