#include "windowstaskreminders.h"

#if defined(Q_OS_WIN) && defined(_MSC_VER) && __has_include(<winrt/Windows.UI.Notifications.h>)
#define NEARLINE_WINDOWS_TODO 1
#endif

#ifdef NEARLINE_WINDOWS_TODO
#include "taskstore.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QLockFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <memory>
#include <iterator>
#include <utility>
#define NOMINMAX
#include <windows.h>
#include <string_view>
#include <propkey.h>
#include <propvarutil.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>

namespace {
constexpr auto pref = "taskReminder/windowsBackgroundExecutable";
constexpr auto pendingPref = "taskReminder/windowsCleanupPending";
constexpr auto appId = L"SaeedSamples.NearlineChat.PrivateTasks";
constexpr auto taskSwitch = "--windows-todo-reminder";

QString profilePath() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation); }
QString executablePath() { return QDir::toNativeSeparators(QCoreApplication::applicationFilePath()); }
QString taskName() {
    const auto path = profilePath();
    if (path.isEmpty()) return {};
    return QStringLiteral("Nearline Private Task Reminders ") + QString::fromLatin1(
        QCryptographicHash::hash(path.toCaseFolded().toUtf8(), QCryptographicHash::Sha256).toHex().left(20));
}

class Apartment {
public:
    Apartment() : hr_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~Apartment() { if (SUCCEEDED(hr_)) CoUninitialize(); }
    bool ready() const { return SUCCEEDED(hr_) || hr_ == RPC_E_CHANGED_MODE; }
private:
    HRESULT hr_;
};

bool prepareStartShortcut() {
    const Apartment com;
    if (!com.ready()) return false;
    PWSTR programs = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_DEFAULT, nullptr, &programs))) return false;
    const auto shortcut = QDir(QString::fromWCharArray(programs)).filePath(QStringLiteral("Nearline Private To-do.lnk"));
    CoTaskMemFree(programs);
    const auto path = QDir::toNativeSeparators(shortcut).toStdWString();
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> persist;
    Microsoft::WRL::ComPtr<IPropertyStore> props;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.GetAddressOf())))
        || FAILED(link.As(&persist)) || FAILED(link.As(&props))) return false;
    // Do not replace an unrelated shortcut with the same visible name.
    if (QFileInfo::exists(shortcut)) {
        if (FAILED(persist->Load(path.c_str(), STGM_READ))) return false;
        PROPVARIANT existing;
        PropVariantInit(&existing);
        const auto hr = props->GetValue(PKEY_AppUserModel_ID, &existing);
        const bool same = SUCCEEDED(hr) && existing.vt == VT_LPWSTR && existing.pwszVal
            && std::wstring_view(existing.pwszVal) == appId;
        PropVariantClear(&existing);
        if (!same) return false;
    }
    const auto exe = executablePath().toStdWString();
    if (FAILED(link->SetPath(exe.c_str())) || FAILED(link->SetDescription(L"Open Nearline Chat"))
        || FAILED(link->SetIconLocation(exe.c_str(), 0))) return false;
    PROPVARIANT id;
    PropVariantInit(&id);
    if (FAILED(InitPropVariantFromString(appId, &id))) return false;
    const auto set = props->SetValue(PKEY_AppUserModel_ID, id);
    PropVariantClear(&id);
    return SUCCEEDED(set) && SUCCEEDED(props->Commit()) && SUCCEEDED(persist->Save(path.c_str(), TRUE));
}

// Remove only a shortcut whose application ID AND target match this copy.
bool removeOwnStartShortcut() {
    const Apartment com;
    if (!com.ready()) return false;
    PWSTR programs = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_DEFAULT, nullptr, &programs))) return false;
    const auto shortcut = QDir(QString::fromWCharArray(programs)).filePath(QStringLiteral("Nearline Private To-do.lnk"));
    CoTaskMemFree(programs);
    if (!QFileInfo::exists(shortcut)) return true;
    const auto path = QDir::toNativeSeparators(shortcut).toStdWString();
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> persist;
    Microsoft::WRL::ComPtr<IPropertyStore> props;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.GetAddressOf())))
        || FAILED(link.As(&persist)) || FAILED(link.As(&props))
        || FAILED(persist->Load(path.c_str(), STGM_READ))) return false;
    PROPVARIANT existing;
    PropVariantInit(&existing);
    const auto hr = props->GetValue(PKEY_AppUserModel_ID, &existing);
    const bool ownId = SUCCEEDED(hr) && existing.vt == VT_LPWSTR && existing.pwszVal
        && std::wstring_view(existing.pwszVal) == appId;
    PropVariantClear(&existing);
    if (FAILED(hr)) return false;
    if (!ownId) return true;
    wchar_t target[32768]{};
    if (FAILED(link->GetPath(target, int(std::size(target)), nullptr, SLGP_RAWPATH))) return false;
    if (QString::fromWCharArray(target).compare(executablePath(), Qt::CaseInsensitive) != 0) return true;
    props.Reset(); persist.Reset(); link.Reset();
    return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
}

bool scheduler(const QStringList &arguments) {
    wchar_t system[MAX_PATH]{};
    const auto n = GetSystemDirectoryW(system, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(QDir(QString::fromWCharArray(system)).filePath(QStringLiteral("schtasks.exe")), arguments);
    if (!process.waitForFinished(4500)) {
        process.kill();
        process.waitForFinished(300);
        return false;
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

bool showToast(const QStringList &due) {
    const Apartment com;
    if (!com.ready()) return false;
    try {
        using namespace winrt::Windows::UI::Notifications;
        auto notifier = ToastNotificationManager::CreateToastNotifier(appId);
        if (notifier.Setting() != NotificationSetting::Enabled) return false;
        winrt::Windows::Data::Xml::Dom::XmlDocument xml;
        xml.LoadXml(L"<toast><visual><binding template=\"ToastGeneric\">"
                    L"<text>Nearline Private To-do</text><text>Open Private To-do to review your reminders.</text>"
                    L"</binding></visual></toast>");
        ToastNotification toast(xml);
        const auto tag = QCryptographicHash::hash(due.join(u',').toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
        toast.Tag(winrt::hstring(QString::fromLatin1(tag).toStdWString()));
        notifier.Show(toast);
        return true;
    } catch (...) { return false; }
}
}
#endif

WindowsTaskReminders::WindowsTaskReminders(bool realProfile, QObject *parent)
    : QObject(parent), realProfile_(realProfile) {
#ifdef NEARLINE_WINDOWS_TODO
    const auto previous = realProfile_ ? QSettings().value(QLatin1String(pref)).toString() : QString();
    if (!previous.isEmpty() && previous.compare(executablePath(), Qt::CaseInsensitive) != 0)
        status_ = tr("Nearline moved. Re-enable Windows reminders from this copy.");
#endif
}

bool WindowsTaskReminders::available() const {
#ifdef NEARLINE_WINDOWS_TODO
    return realProfile_;
#else
    return false;
#endif
}

bool WindowsTaskReminders::enabled() const {
#ifdef NEARLINE_WINDOWS_TODO
    return available() && !QSettings().value(QLatin1String(pendingPref), false).toBool()
        && QSettings().value(QLatin1String(pref)).toString()
        .compare(executablePath(), Qt::CaseInsensitive) == 0;
#else
    return false;
#endif
}

void WindowsTaskReminders::setEnabled(bool value) {
#ifdef NEARLINE_WINDOWS_TODO
    if (!available() || taskName().isEmpty() || cleanupRunning_) return;
    QSettings opts;
    if (value) {
        const auto exe = executablePath();
        if (exe.isEmpty() || !QFileInfo(exe).isFile() || exe.startsWith(QStringLiteral("\\\\"))
            || exe.contains(u'"') || exe.contains(u'%') || (exe.size() + 2 + 1 + QLatin1String(taskSwitch).size() >= 260)) {
            status_ = tr("Windows needs a short, local Nearline installation path for background reminders.");
        } else if (!prepareStartShortcut() ||
                !scheduler({QStringLiteral("/Create"), QStringLiteral("/SC"), QStringLiteral("MINUTE"),
                    QStringLiteral("/MO"), QStringLiteral("1"), QStringLiteral("/IT"),
                    QStringLiteral("/RL"), QStringLiteral("LIMITED"), QStringLiteral("/TN"), taskName(),
                    QStringLiteral("/TR"), u'"' + exe + QStringLiteral("\" ") + QLatin1String(taskSwitch),
                    QStringLiteral("/F")})) {
            status_ = tr("Windows couldn’t enable background reminders. Nearline still reminds you while it’s open.");
        } else {
            opts.setValue(QLatin1String(pref), exe);
            opts.remove(QLatin1String(pendingPref));
            opts.sync();
            status_ = opts.status() == QSettings::NoError
                ? tr("Windows reminders are enabled while you’re signed in.")
                : tr("Windows reminders could not save this preference.");
        }
    } else {
        stopForQuit([this](bool removed) {
            status_ = removed ? tr("Windows background reminders are off.")
                              : tr("Background reminders are off. Windows did not confirm removal of this copy’s task. Retry before deleting the app.");
            emit changed();
        });
        return;
    }
    emit changed();
#else
    Q_UNUSED(value)
#endif
}

void WindowsTaskReminders::stopForQuit(std::function<void(bool)> completed) {
#ifdef NEARLINE_WINDOWS_TODO
    if (cleanupRunning_) {
        cleanupCallbacks_.push_back(std::move(completed));
        return;
    }
    const auto name = taskName();
    QSettings opts;
    const auto owner = opts.value(QLatin1String(pref)).toString();
    // An alternate portable copy must not remove another copy's hooks.
    if (available() && !name.isEmpty() && owner.compare(executablePath(), Qt::CaseInsensitive) == 0) {
        // Disable the helper logically immediately, but retain ownership until
        // Windows confirms the exact task is gone. A later Quit can retry.
        opts.setValue(QLatin1String(pendingPref), true);
        opts.sync();
        if (opts.status() != QSettings::NoError) { completed(false); return; }
        wchar_t system[MAX_PATH]{};
        const auto n = GetSystemDirectoryW(system, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) { completed(false); return; }

        cleanupRunning_ = true;
        cleanupCallbacks_.push_back(std::move(completed));
        auto *process = new QProcess(this);
        auto *deadline = new QTimer(process);
        deadline->setSingleShot(true);
        auto done = std::make_shared<bool>(false);
        const auto finish = [this, process, deadline, done, owner](bool removed) {
            if (std::exchange(*done, true)) return;
            deadline->stop();
            if (removed) removed = removeOwnStartShortcut();
            QSettings current;
            if (removed && current.value(QLatin1String(pref)).toString().compare(owner, Qt::CaseInsensitive) == 0) {
                current.remove(QLatin1String(pref));
                current.remove(QLatin1String(pendingPref));
                current.sync();
                removed = current.status() == QSettings::NoError;
            }
            if (!removed) qWarning("Windows did not confirm removal of this copy’s Nearline reminder task or shortcut");
            cleanupRunning_ = false;
            auto callbacks = std::exchange(cleanupCallbacks_, {});
            emit changed();
            process->deleteLater();
            for (auto &callback : callbacks) callback(removed);
        };
        connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
            finish(status == QProcess::NormalExit && code == 0);
        });
        connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) finish(false);
        });
        connect(deadline, &QTimer::timeout, process, [process, finish] {
            process->kill();
            finish(false);
        });
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("NEARLINE_TASK_NAME"), name);
        environment.insert(QStringLiteral("NEARLINE_TASK_EXE"), owner);
        environment.insert(QStringLiteral("NEARLINE_TASK_ARGS"), QLatin1String(taskSwitch));
        process->setProcessEnvironment(environment);
        // Task metadata is read before mutating anything. A missing task is
        // success, whereas access failure or a foreign action is not.
        const auto script = QString::fromLatin1(R"PS(
$ErrorActionPreference = 'Stop'
try {
  function FindTask {
    @(Get-ScheduledTask -TaskPath '\' -ErrorAction Stop | Where-Object { $_.TaskName -ceq $env:NEARLINE_TASK_NAME })
  }
  function VerifyTask($t) {
    $a = @($t.Actions)
    if ($a.Count -ne 1 -or $a[0].Execute.Trim('"') -ine $env:NEARLINE_TASK_EXE -or
        $a[0].Arguments.Trim() -cne $env:NEARLINE_TASK_ARGS) { throw 'Task action does not match this copy' }
  }
  $tasks = @(FindTask)
  if ($tasks.Count -eq 0) { exit 0 }
  if ($tasks.Count -ne 1) { throw 'Ambiguous task identity' }
  $t = $tasks[0]
  VerifyTask $t
  Disable-ScheduledTask -InputObject $t -ErrorAction Stop | Out-Null
  $tasks = @(FindTask)
  if ($tasks.Count -eq 0) { exit 0 }
  if ($tasks.Count -ne 1) { throw 'Ambiguous task identity' }
  $t = $tasks[0]
  VerifyTask $t
  # Disable first to prevent another trigger during cleanup. Stopping an
  # idle task is harmless; stop only this verified scheduled task.
  Stop-ScheduledTask -InputObject $t -ErrorAction Stop
  Unregister-ScheduledTask -InputObject $t -Confirm:$false -ErrorAction Stop
  if (@(FindTask).Count -ne 0) { throw 'Task remains registered' }
  exit 0
} catch { Write-Error $_; exit 1 }
)PS");
        // Windows PowerShell expects UTF-16LE for EncodedCommand. This
        // avoids Windows command-line escaping ambiguities in the script.
        const auto encoded = QByteArray(reinterpret_cast<const char *>(script.utf16()),
                                        script.size() * qsizetype(sizeof(char16_t))).toBase64();
        process->start(QDir(QString::fromWCharArray(system, n)).filePath(
            QStringLiteral("WindowsPowerShell/v1.0/powershell.exe")),
            {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-EncodedCommand"),
             QString::fromLatin1(encoded)});
        deadline->start(12000);
        return;
    }
#endif
    completed(true);
}

int WindowsTaskReminders::notifyIfDue() {
#ifdef NEARLINE_WINDOWS_TODO
    const QSettings opts;
    if (opts.value(QLatin1String(pendingPref), false).toBool()
            || opts.value(QLatin1String(pref)).toString().compare(executablePath(), Qt::CaseInsensitive) != 0
            || !opts.value(QStringLiteral("notices/enabled"), true).toBool()) return 0;
    const auto root = profilePath();
    if (root.isEmpty() || !QDir(root).exists()) return 0;
    QLockFile lock(QDir(root).filePath(QStringLiteral("nearline-desktop.lock")));
    lock.setStaleLockTime(0);
    // The foreground app owns this lock and already delivers due reminders.
    // When closed, exclusively own the same profile until both toast and
    // occurrence receipt are handled. Never start discovery or an app window.
    if (!lock.tryLock(0)) return 0;
    TaskStore store(QDir(root).filePath(QStringLiteral("private-tasks/nearby-v1.json")));
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto due = store.dueReminders(now);
    if (!due.isEmpty() && showToast(due)) store.takeDueReminders(now);
#endif
    return 0;
}
