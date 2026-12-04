#pragma once

#include <functional>

class QObject;

namespace MicrophoneAccess {
enum class Result { Granted, RetryableDenial, SettingsRequired, Unavailable };
using Callback = std::function<void(Result)>;
void request(QObject *context, Callback callback);
bool openSettings();
}
