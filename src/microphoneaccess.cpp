#include "microphoneaccess.h"

#include <QCoreApplication>
#include <QPermissions>
#include <QTimer>
#include <utility>
#ifdef Q_OS_ANDROID
#include <QHash>
#include <QJniEnvironment>
#include <QJniObject>
#include <QPointer>
#endif
#ifdef Q_OS_IOS
bool openNearlineIosSettings();
#endif

namespace MicrophoneAccess {
#ifdef Q_OS_ANDROID
namespace {
constexpr auto Activity = "com/saeed/nearlinechat/NearlineActivity";
struct Pending {
    QPointer<QObject> context;
    Callback callback;
};
QHash<qint64, Pending> requests;
qint64 serial = 0;

void finish(qint64 id, Result result)
{
    const auto pending = requests.take(id);
    if (pending.context && pending.callback) pending.callback(result);
}

void JNICALL completed(JNIEnv *, jclass, jlong id, jint code)
{
    const auto result = code == 0 ? Result::Granted : code == 1 ? Result::RetryableDenial
        : code == 2 ? Result::SettingsRequired : Result::Unavailable;
    if (auto *app = QCoreApplication::instance())
        QMetaObject::invokeMethod(app, [id, result] { finish(id, result); }, Qt::QueuedConnection);
}

bool bindNative()
{
    static const JNINativeMethod methods[] = {
        {const_cast<char *>("microphonePermissionResult"), const_cast<char *>("(JI)V"),
         reinterpret_cast<void *>(completed)}
    };
    static const bool bound = QJniEnvironment().registerNativeMethods(Activity, methods, 1);
    return bound;
}
}
#endif

void request(QObject *context, Callback callback)
{
    auto *app = QCoreApplication::instance();
    if (!app || !context || !callback) return;
#ifdef Q_OS_ANDROID
    if (!bindNative()) {
        callback(Result::Unavailable);
        return;
    }
    const auto id = ++serial;
    requests.insert(id, {context, std::move(callback)});
    if (!QJniObject::callStaticMethod<jboolean>(Activity, "requestNearlineMicrophone", "(J)Z", jlong(id))) {
        finish(id, Result::Unavailable);
        return;
    }
    // A disconnected Activity cannot leave a request alive indefinitely.
    QTimer::singleShot(90000, app, [id] { finish(id, Result::Unavailable); });
#else
    const QMicrophonePermission microphone;
    switch (app->checkPermission(microphone)) {
    case Qt::PermissionStatus::Granted:
        callback(Result::Granted);
        return;
    case Qt::PermissionStatus::Denied:
        callback(Result::SettingsRequired);
        return;
    case Qt::PermissionStatus::Undetermined:
        app->requestPermission(microphone, context, [callback = std::move(callback)](const QPermission &result) {
            callback(result.status() == Qt::PermissionStatus::Granted ? Result::Granted : Result::SettingsRequired);
        });
    }
#endif
}

bool openSettings()
{
#ifdef Q_OS_ANDROID
    return QJniObject::callStaticMethod<jboolean>(Activity, "openNearlinePermissionSettings", "()Z");
#elif defined(Q_OS_IOS)
    return openNearlineIosSettings();
#else
    return false;
#endif
}
}
