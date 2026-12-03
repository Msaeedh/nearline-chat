# Nearline Chat release packaging

The **Package Nearline Chat** workflow builds both binaries on GitHub-hosted runners. For a test build, run it manually using **Actions → Package Nearline Chat → Run workflow** and leave **Publish** off. Preview artifacts are separate from releases.

Before publishing Android, complete the [one-time owner signing setup](../docs/android-signing.md). To publish the current version after setup, manually run the workflow on `master` with **Publish** on. To publish a debug-signed GitHub prerelease, update [release-version.txt](release-version.txt) on `master` and the CMake project version in the same commit. A matching version tag or an explicit manual Publish run selects permanent signing instead. The publishing job runs only after both platform builds succeed and the Android APK is signed with the pinned release certificate. Missing credentials block publication rather than shipping a different signing key.

## Windows x64 portable ZIP

Uses Qt 6.8.3 for MSVC 2022 (including Qt Multimedia) and Visual Studio 2022's x64 Build Tools. To build locally, set `QT_ROOT_DIR` to the Qt kit (for example `C:\Qt\6.8.3\msvc2022_64`) and run:

```powershell
./packaging/WindowsPortable.ps1 -Version v0.3.0
```

The script uses `windeployqt --qmldir` to stage the app with its Qt libraries and QML imports, includes the app-local MSVC runtime, and runs its QML startup smoke test from the staging folder without the Qt environment. It creates a ZIP plus a SHA-256 sidecar under `out/release/`. Extract the whole folder before opening `NearlineChat.exe`. The app is unsigned.

## Android ARM64 APK

Uses Qt 6.8.3 for `android_arm64_v8a` plus the same version of the desktop Linux Qt host kit. Install JDK 17, CMake, Ninja, Android SDK command-line tools, platform tools, API 35, build-tools 35.0.0, and NDK r26b (26.1.10909125). Use an SDK whose required licenses have already been accepted, install Qt Multimedia for the Android kit, and install `patchelf` and Perl on the Linux build host. The Android package builds and includes pinned OpenSSL 3.5.10 for HTTPS.

```bash
export QT_ANDROID_ROOT="$HOME/Qt/6.8.3/android_arm64_v8a"
export QT_HOST_PATH="$HOME/Qt/6.8.3/linux_gcc_64"
export ANDROID_SDK_ROOT="$HOME/Android/Sdk"
export ANDROID_NDK_ROOT="$ANDROID_SDK_ROOT/ndk/26.1.10909125"
export NEARLINE_ANDROID_OPENSSL_DIR="$PWD/out/android-openssl"
bash packaging/AndroidOpenSsl.sh "$NEARLINE_ANDROID_OPENSSL_DIR"
bash packaging/AndroidPreview.sh v0.3.0
```

The command above makes a debug-signed test APK, not a release. It targets API 35 and requires an ARM64 Android device on API 28 or newer. The packaging script checks the package ID, ABI, launcher icon, permissions, Qt libraries, and bundled notices.

Production builds are compiled as unsigned release candidates and then signed in a separate CI job. The same application ID, increasing version code, and pinned signing certificate allow in-place updates. If you have an older debug-signed preview, uninstall it once before installing the first permanently signed release; this deletes its local settings. Don't install preview artifacts over the release APK.

## Verify a download

From the same directory as the file, run `sha256sum --check FILE.sha256`, or compare the sidecar's first field to `Get-FileHash FILE -Algorithm SHA256` on Windows. The [third-party notices](ThirdPartyNotices.txt) point to the matching upstream Qt sources.
