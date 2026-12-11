#include "windowsdriversetup.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
#include <windows.h>
#include <shellapi.h>
#include <softpub.h>
#include <wintrust.h>
#endif

void WindowsDriverSetup::setState(bool busy, const QString &status) {
    busy_ = busy;
    status_ = status;
    emit changed();
}

bool WindowsDriverSetup::available() const {
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return true;
#else
    return false;
#endif
}

#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
namespace {
bool trustedExecutable(const std::wstring &path) {
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = path.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const auto result = WinVerifyTrust(nullptr, &action, &data);
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &data);
    return result == ERROR_SUCCESS;
}
struct InstallJob {
    QTemporaryDir folder;
    HANDLE handle = nullptr;
    ~InstallJob() {
        if (handle) {
            // If Nearline exits during the vendor install, don't remove files
            // that the installer can still need. Otherwise clean up normally.
            if (WaitForSingleObject(handle, 0) != WAIT_OBJECT_0)
                folder.setAutoRemove(false);
            CloseHandle(handle);
        }
    }
};
}
#endif

void WindowsDriverSetup::installVbCable(const QUrl &archive) {
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    if (busy_) return;
    if (!archive.isLocalFile()) {
        setState(false, tr("Choose the official VB-CABLE Pack46 ZIP downloaded from VB-Audio."));
        return;
    }
    const auto path = archive.toLocalFile();
    const QFileInfo original(path);
    QFile file(path);
    if (!original.isFile() || original.isSymLink() || original.size() < 1 ||
        original.size() > 2 * 1024 * 1024 || !file.open(QIODevice::ReadOnly)) {
        setState(false, tr("Could not read the selected driver ZIP."));
        return;
    }
    const auto bytes = file.read(2 * 1024 * 1024 + 1);
    // Exact archive verified independently in CI; never launch a path supplied
    // by the user or accept an updated ZIP simply because it has the same name.
    if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() !=
        QByteArrayLiteral("bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90")) {
        setState(false, tr("This ZIP does not match the reviewed VB-CABLE Pack46. Nothing was run."));
        return;
    }
    auto job = std::make_shared<InstallJob>();
    if (!job->folder.isValid()) {
        setState(false, tr("Could not prepare a temporary installer folder."));
        return;
    }
    const QDir folder(job->folder.path());
    const auto pinnedPath = folder.filePath(QStringLiteral("reviewed.zip"));
    const auto extractPath = folder.filePath(QStringLiteral("vb-audio"));
    QFile pinned(pinnedPath);
    if (!folder.mkdir(QStringLiteral("vb-audio")) ||
        !pinned.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        pinned.write(bytes) != bytes.size() || !pinned.flush()) {
        setState(false, tr("Could not save the verified installer archive."));
        return;
    }
    pinned.close();
    wchar_t systemDir[MAX_PATH]{};
    const auto count = GetSystemDirectoryW(systemDir, MAX_PATH);
    const auto tar = count && count < MAX_PATH
        ? QDir(QString::fromWCharArray(systemDir, count)).filePath(QStringLiteral("tar.exe")) : QString();
    if (tar.isEmpty() || !QFileInfo(tar).isFile()) {
        setState(false, tr("Windows archive extraction is unavailable. Nothing was run."));
        return;
    }
    auto *extract = new QProcess(this);
    auto *timeout = new QTimer(extract);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, extract, &QProcess::kill);
    connect(extract, &QProcess::errorOccurred, this, [this, extract, job](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        setState(false, tr("Windows could not start archive extraction. Nothing was run."));
        extract->deleteLater();
    });
    connect(extract, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
        [this, extract, job, extractPath](int rc, QProcess::ExitStatus result) {
            extract->deleteLater();
            if (rc != 0 || result != QProcess::NormalExit) {
                setState(false, tr("Windows did not finish extracting the reviewed ZIP. Nothing was run."));
                return;
            }
            const auto installer = QDir(extractPath).filePath(QStringLiteral("VBCABLE_Setup_x64.exe"));
            const QFileInfo info(installer);
            const auto nativePath = QDir::toNativeSeparators(installer).toStdWString();
            if (!info.isFile() || info.isSymLink() || !trustedExecutable(nativePath)) {
                setState(false, tr("Windows could not verify the official installer signature. Nothing was run."));
                return;
            }
            const auto nativeDir = QDir::toNativeSeparators(extractPath).toStdWString();
            SHELLEXECUTEINFOW launch{};
            launch.cbSize = sizeof(launch);
            launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
            launch.lpVerb = L"runas";
            launch.lpFile = nativePath.c_str();
            launch.lpDirectory = nativeDir.c_str();
            launch.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&launch) || !launch.hProcess) {
                setState(false, tr("The vendor installer did not start or Windows approval was canceled."));
                return;
            }
            job->handle = launch.hProcess;
            setState(true, tr("VB-Audio setup is open. Complete or cancel it in its own window."));
            auto *watch = new QTimer(this);
            connect(watch, &QTimer::timeout, this, [this, watch, job] {
                if (WaitForSingleObject(job->handle, 0) == WAIT_TIMEOUT) return;
                watch->stop();
                watch->deleteLater();
                setState(false, tr("VB-Audio setup closed. Check for CABLE Input and CABLE Output in Windows Sound settings; restart if the installer asks."));
            });
            watch->start(750);
        });
    setState(true, tr("Checking the reviewed VB-CABLE package…"));
    extract->start(tar, {QStringLiteral("-xf"), pinnedPath, QStringLiteral("-C"), extractPath});
    timeout->start(20000);
#else
    Q_UNUSED(archive)
#endif
}
