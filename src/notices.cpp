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
void platformAlert(const QByteArray &method, const QString &kind = {}, const QString &roomId = {}) {
    const auto invoke = [method, kind, roomId]() -> QVariant {
        const QJniObject context = QNativeInterface::QAndroidApplication::context();
        if (!context.isValid()) return {};
        const auto cls = "com/saeed/nearlinechat/NearlineNotifications";
        if (method == "post") {
            const auto payload = QJniObject::fromString(kind);
            const auto room = QJniObject::fromString(roomId);
            QJniObject::callStaticMethod<void>(cls, "post",
                "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V",
                context.object<jobject>(), payload.object<jstring>(), room.object<jstring>());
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
    enabled_ = settings_.value(QStringLiteral("notices/enabled"), true).toBool();
#ifdef Q_OS_ANDROID
    systemAlerts_ = settings_.value(QStringLiteral("notices/androidSystem"), false).toBool();
    deliveryTimer_.setInterval(1100);
    connect(&deliveryTimer_, &QTimer::timeout, this, &Notices::updateAndroidDelivery);
    if (qGuiApp) connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s == Qt::ApplicationActive) updateAndroidDelivery();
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
    if (!value) {
        clearIncomingCallAlert();
        setBackgroundDelivery(false);
    }
    emit enabledChanged();
}

void Notices::setSystemAlerts(bool value) {
#ifdef Q_OS_ANDROID
    if (value) platformAlert("requestPermission");
    if (systemAlerts_ == value) return;
    systemAlerts_ = value;
    settings_.setValue(QStringLiteral("notices/androidSystem"), value);
    if (!value) {
        clearIncomingCallAlert();
        setBackgroundDelivery(false);
    }
    emit systemAlertsChanged();
#else
    Q_UNUSED(value);
#endif
}

void Notices::setBackgroundDelivery(bool value) {
#ifdef Q_OS_ANDROID
    if (value) {
        if (!enabled_ || !systemAlerts_) {
            deliveryStatus_ = tr("Turn on in-app alerts and Android system alerts first.");
            emit androidDeliveryChanged();
            return;
        }
        if (!QJniObject::callStaticMethod<jboolean>(kActivity, "startDeliveryForeground", "()Z")) {
            deliveryStatus_ = tr("Allow Nearline notifications in Android settings, then try again here.");
            emit androidDeliveryChanged();
            return;
        }
        deliveryTimer_.start();
    } else {
        QJniObject::callStaticMethod<void>(kActivity, "stopDeliveryForeground", "()V");
        const bool removeStatus = !deliveryStatus_.isEmpty();
        deliveryStatus_.clear();
        if (removeStatus && deliveryState_ == 0) emit androidDeliveryChanged();
    }
    updateAndroidDelivery();
#else
    Q_UNUSED(value);
#endif
}

void Notices::updateAndroidDelivery() {
#ifdef Q_OS_ANDROID
    const int next = QJniObject::callStaticMethod<jint>(kActivity, "deliveryState", "()I");
    const bool full = QJniObject::callStaticMethod<jboolean>(kActivity, "fullScreenCallPermission", "()Z");
    const bool serviceChanged = next != deliveryState_;
    const bool changed = serviceChanged || full != fullScreenCalls_;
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
                   const QString &roomId, bool system) {
    if (!enabled_) return;
    const auto now = QDateTime::currentDateTime();
    for (const auto &entry : entries_) {
        const auto row = entry.toMap();
        if (row.value("kind") == kind && row.value("title") == title &&
            row.value("body") == body && row.value("roomId") == roomId &&
            row.value("ts").toDateTime().msecsTo(now) < 2800 && kind != QStringLiteral("message") &&
            kind != QStringLiteral("file") && kind != QStringLiteral("voice")) return;
    }
    entries_.prepend(QVariantMap{
        {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"title", title.left(90)},
        {"body", body.left(200)}, {"kind", kind}, {"time", now.toString(QStringLiteral("HH:mm"))},
        {"ts", now}, {"read", false}, {"roomId", roomId},
    });
    while (entries_.size() > 80) entries_.removeLast();
    emit changed();
#ifdef Q_OS_ANDROID
    if (system && systemAlerts_) platformAlert("post", kind, roomId);
#else
    Q_UNUSED(system);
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
