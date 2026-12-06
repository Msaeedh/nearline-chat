# Nearline Chat release packaging

The **Package Nearline Chat** workflow builds both platforms. A manual run builds test artifacts without publishing. On the stable channel, a version bump on `master` builds a candidate unless the same version is explicitly named in `publish-version.txt`. A manual run still never publishes.

## Publish a release from tested packages

1. Write the release notes by hand in `docs/releases/vX.Y.Z.md`: changes for that version, relevant install or upgrade notes, and known limitations. Publishing must use that text, not generated notes.
2. Keep the same version in `CMakeLists.txt` and [release-version.txt](release-version.txt). Verify the Windows regression and portable startup checks and the exact Android APK install-and-launch check.
3. To authorize a stable release on push, explicitly set `publish-version.txt` to match the new release version. Publication then uses the tested bytes at the verified build commit and refuses to replace an existing release. Check both SHA-256 files, include exact download and pipeline links, and preserve older tags and assets. The Android package is debug-signed; do not describe it as permanently signed or promise in-place upgrades.
4. To publish an explicitly prerelease build on push, select the [preview channel](release-channel.txt) and bump the CMake and release version together. The workflow requires the handwritten note and attaches it as written.
5. After a successful release, open a fresh GitHub issue for the next update's requests (or use the dedicated issue already created for the next update). Link it in the handoff alongside the exact downloads and build run. Keep unshipped work open rather than marking it done in the release issue.

## Windows x64 portable ZIP

Uses Qt 6.8.3 for MSVC 2022 (including Qt Multimedia) and Visual Studio 2022's x64 Build Tools. The build also needs an x64 OpenSSL 3 SDK with headers, import libraries, and DLLs. Set `NEARLINE_WINDOWS_OPENSSL_DIR` if it is not installed at `C:\Program Files\OpenSSL`. To build locally, set `QT_ROOT_DIR` to the Qt kit (for example `C:\Qt\6.8.3\msvc2022_64`) and run:

```powershell
./packaging/WindowsPortable.ps1 -Version v1.0.0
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
bash packaging/AndroidPreview.sh v1.0.0
```

The command above makes a debug-signed test APK, not a release. It targets API 35 and requires an ARM64 Android device on API 28 or newer. The packaging script checks the package ID, ABI, launcher icon, permissions, Qt libraries, and bundled notices.

The distribution uses debug signing. APKs signed with different certificates cannot update in place; save important files before uninstalling any existing app.

## Verify a download

From the same directory as the file, run `sha256sum --check FILE.sha256`, or compare the sidecar's first field to `Get-FileHash FILE -Algorithm SHA256` on Windows. The [third-party notices](ThirdPartyNotices.txt) point to the matching upstream Qt sources.
