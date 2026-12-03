# Nearline Chat release packaging

The **Package Nearline Chat** workflow builds both binaries on GitHub-hosted runners. For a build without publication, run it manually from a branch using **Actions → Package Nearline Chat → Run workflow** and download the Windows and Android artifacts. Manual builds use a preview label derived from the source commit.

To publish, commit a new value such as `v0.1.1` in [release-version.txt](release-version.txt) on `master` and update the CMake project version on the same commit. A matching manually pushed tag works too. The publishing job runs only after both platform builds succeed, verifies the downloaded checksums, and creates the release from the exact triggering commit or existing tag. An existing published release is left alone. No personal access token or signing secrets are needed.

## Windows x64 portable ZIP

Uses Qt 6.8.3 for MSVC 2022 (including Qt Multimedia) and Visual Studio 2022's x64 Build Tools. To build locally, set `QT_ROOT_DIR` to the Qt kit (for example `C:\Qt\6.8.3\msvc2022_64`) and run:

```powershell
./packaging/WindowsPortable.ps1 -Version v0.2.0
```

The script uses `windeployqt --qmldir` to stage the app with its Qt libraries and QML imports, includes the app-local MSVC runtime, and runs its QML startup smoke test from the staging folder without the Qt environment. It creates a ZIP plus a SHA-256 sidecar under `out/release/`. Extract the whole folder before opening `NearlineChat.exe`. The app is unsigned.

## Android ARM64 preview APK

Uses Qt 6.8.3 for `android_arm64_v8a` plus the same version of the desktop Linux Qt host kit. Install JDK 17, CMake, Ninja, Android SDK command-line tools, platform tools, API 35, build-tools 35.0.0, and NDK r26b (26.1.10909125). Use an SDK whose required licenses have already been accepted, install Qt Multimedia for the Android kit, and install `patchelf` and Perl on the Linux build host. The Android package builds and includes pinned OpenSSL 3.5.10 for HTTPS.

```bash
export QT_ANDROID_ROOT="$HOME/Qt/6.8.3/android_arm64_v8a"
export QT_HOST_PATH="$HOME/Qt/6.8.3/linux_gcc_64"
export ANDROID_SDK_ROOT="$HOME/Android/Sdk"
export ANDROID_NDK_ROOT="$ANDROID_SDK_ROOT/ndk/26.1.10909125"
export NEARLINE_ANDROID_OPENSSL_DIR="$PWD/out/android-openssl"
bash packaging/AndroidOpenSsl.sh "$NEARLINE_ANDROID_OPENSSL_DIR"
bash packaging/AndroidPreview.sh v0.2.0
```

The APK targets API 35 and requires an ARM64 Android device on API 28 or newer. It is an installable **debug-signed preview**, not a Play Store build. The script verifies signing, package name, ARM64 ABI, launchable activity, Internet permission, Qt libs, and bundled notices. Use the same Wi-Fi network for the desktop and phone, then open Nearline on both devices and select the other device when it appears. A public server is not required. Android device runtime and keyboard behavior have not been verified.

If Android refuses an upgrade because the preview signer's key changed, uninstall the earlier preview before installing the new one; this deletes its local app settings. Build inputs are version-pinned where practical, but the APK and ZIP are not promised to be bit-for-bit reproducible: hosted images, ZIP metadata, and the ephemeral Android debug key may vary.

## Verify a download

From the same directory as the file, run `sha256sum --check FILE.sha256`, or compare the sidecar's first field to `Get-FileHash FILE -Algorithm SHA256` on Windows. The [third-party notices](ThirdPartyNotices.txt) point to the matching upstream Qt sources.
