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
    directMessageAlerts_ = settings_.value(QStringLiteral("notices/directMessageAlerts"), true).toBool();
    roomMentionAlerts_ = settings_.value(QStringLiteral("notices/roomMentionAlerts"), true).toBool();
    enabled_ = settings_.value(QStringLiteral("notices/enabled"), true).toBool();
#ifdef Q_OS_ANDROID
    systemAlerts_ = settings_.value(QStringLiteral("notices/androidSystem"), true).toBool();
    deliveryTimer_.setInterval(1100);
    connect(&deliveryTimer_, &QTimer::timeout, this, &Notices::updateAndroidDelivery);
    if (qGuiApp) connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s != Qt::ApplicationActive) return;
        startAndroidDeliveryIfAllowed();
        // Java also observes Activity resume and window focus, independently
        // of the ordering of Qt's application state and Android's callbacks.
    });
    updateAndroidDelivery();
#endif
}

namespace {
#ifdef Q_OS_WIN
constexpr auto windowsRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto windowsRunName = "NearlineChat";
QString windowsStartupCommand() {
    auto executable = QCoreApplication::applicationFilePath();
    executable.replace(u'/', u'\\');
    return QStringLiteral("\"%1\" --start-in-tray").arg(executable);
}
#endif
}
bool Notices::windowsStartAtSignIn() const {
#ifdef Q_OS_WIN
    if (!windowsStartupAvailable_) return false;
    const QSettings run(QString::fromLatin1(windowsRunKey), QSettings::NativeFormat);
    return run.value(QString::fromLatin1(windowsRunName)).toString() == windowsStartupCommand();
#else
    return false;
#endif
}
bool Notices::windowsStartupChoiceMade() const {
    return settings_.value(QStringLiteral("notices/windowsStartupChoiceMade"), false).toBool();
}
void Notices::setWindowsStartAtSignIn(bool value) {
#ifdef Q_OS_WIN
    if (!windowsStartupAvailable_) return;
    QSettings run(QString::fromLatin1(windowsRunKey), QSettings::NativeFormat);
    const auto key = QString::fromLatin1(windowsRunName);
    if (value) run.setValue(key, windowsStartupCommand());
    else run.remove(key);
    run.sync();
    if (run.status() != QSettings::NoError || windowsStartAtSignIn() != value) {
        windowsStartupStatus_ = tr("Windows startup could not be changed. Try again in Alerts settings.");
    } else {
        settings_.setValue(QStringLiteral("notices/windowsStartupChoiceMade"), true);
        if (value) setBackgroundDelivery(true);
        windowsStartupStatus_.clear();
    }
    emit windowsStartupChanged();
#else
    Q_UNUSED(value);
#endif
}
void Notices::setDirectMessageAlerts(bool value) {
    if (directMessageAlerts_ == value) return;
    directMessageAlerts_ = value;
    settings_.setValue(QStringLiteral("notices/directMessageAlerts"), value);
    emit chatAlertsChanged();
}
void Notices::setRoomMentionAlerts(bool value) {
    if (roomMentionAlerts_ == value) return;
    roomMentionAlerts_ = value;
    settings_.setValue(QStringLiteral("notices/roomMentionAlerts"), value);
    emit chatAlertsChanged();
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
    if (deliveryProfileReady_ == ready) return;
    deliveryProfileReady_ = ready;
    if (ready) startAndroidDeliveryIfAllowed();
#ifdef Q_OS_ANDROID
    else {
        QJniObject::callStaticMethod<void>(kActivity, "stopDeliveryForeground", "()V");
        updateAndroidDelivery();
    }
#endif
}

void Notices::stopBackgroundDeliveryForSession() {
    deliverySessionEnded_ = true;
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>(kActivity, "stopDeliveryForeground", "()V");
    updateAndroidDelivery();
#endif
}

bool Notices::moveAppToBackground(bool keepForPlayback) {
#ifdef Q_OS_ANDROID
    return ((backgroundDelivery_ && deliveryProfileReady_ && !deliverySessionEnded_) || keepForPlayback)
        && QJniObject::callStaticMethod<jboolean>(kActivity, "moveNearlineTaskToBackground", "()Z");
#else
    Q_UNUSED(keepForPlayback)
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
    if (!backgroundDelivery_ || !deliveryProfileReady_ || deliverySessionEnded_) return;
    QJniObject::callStaticMethod<void>(kActivity, "prepareDeliveryForeground", "()V");
    if (!deliveryTimer_.isActive()) deliveryTimer_.start();
#endif
}

void Notices::updateAndroidDelivery() {
#ifdef Q_OS_ANDROID
    if (QJniObject::callStaticMethod<jboolean>(kActivity, "deliveryStopPreferencePending", "()Z")) {
        const bool preferenceChanged = backgroundDelivery_;
        backgroundDelivery_ = false;
        settings_.setValue(QStringLiteral("notices/backgroundDelivery"), false);
        settings_.sync();
        QJniObject::callStaticMethod<void>(kActivity, "stopDeliveryForeground", "()V");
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
    const auto previousStatus = deliveryStatus_;
    deliveryState_ = next;
    fullScreenCalls_ = full;
    if (next == 2) deliveryStatus_ = tr("Background delivery is on for this session.");
    else if (next == 1) deliveryStatus_ = tr("Starting background delivery…");
    else if (backgroundDelivery_ && deliveryProfileReady_ && !deliverySessionEnded_) {
        deliveryStatus_ = !allowed ? tr("Allow Android notifications to start background delivery.")
            : failedStart ? tr("Android could not start background delivery.")
            : tr("Background delivery isn’t running. Check Nearline’s background activity and notifications in Android settings.");
    } else {
        deliveryStatus_.clear();
    }
    if (next == 0 && (!backgroundDelivery_ || !deliveryProfileReady_ || deliverySessionEnded_))
        deliveryTimer_.stop();
    if (changed || previousStatus != deliveryStatus_) emit androidDeliveryChanged();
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
    // Keep routine chat and presence out of the Alerts inbox. This does
    // not opt events in or out of the separate system notification path.
    if (kind != QStringLiteral("message") && kind != QStringLiteral("nearby")) {
        const auto now = QDateTime::currentDateTime();
        for (const auto &entry : entries_) {
            const auto row = entry.toMap();
            if (row.value("kind") == kind && row.value("title") == title &&
                row.value("body") == body && row.value("roomId") == roomId &&
                (kind != QStringLiteral("task") || row.value("messageKey") == messageKey) &&
                row.value("ts").toDateTime().msecsTo(now) < 2800 && kind != QStringLiteral("file") &&
                kind != QStringLiteral("voice")) return;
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
