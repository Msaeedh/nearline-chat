# Nearline Chat release packaging

The **Package Nearline Chat** workflow builds both binaries on GitHub-hosted runners. For a test build, run it manually using **Actions → Package Nearline Chat → Run workflow** and leave **Publish** off. Preview artifacts are separate from releases.

## Official release checklist

1. Set the same version in `CMakeLists.txt` and [release-version.txt](release-version.txt). Keep [release-channel.txt](release-channel.txt) set to `stable`: a version bump builds a candidate without publishing it.
2. Run local tests and confirm Windows and Android candidate jobs pass. Check the Invite layout at desktop and small-phone sizes. Test Nearby messages in both directions and room joining on real devices whenever possible, and report any coverage gaps.
3. Complete the [one-time owner signing setup](../docs/android-signing.md). Keep the original encrypted keystore and passphrase in separate secure backups. Do not copy either into issue reports, chat, source, artifacts or logs.
4. On `master`, run **Actions → Package Nearline Chat → Run workflow → Publish**. The official job gates on Windows tests and portable startup, the pinned Android certificate, and install-and-launch of the exact signed APK. It publishes only after verifying both assets against their SHA-256 files.
5. Download both files independently and check their SHA-256 sidecars. Confirm GitHub shows the release as **Latest**, then update the README and issue with exact downloads and the verified pipeline. Preserve existing tags and assets.

A matching version tag also selects permanent signing. To publish a debug-signed GitHub prerelease intentionally, select the `preview` channel and bump the CMake and release version together. A candidate or prerelease must not silently take the place of an official build.

## Windows x64 portable ZIP

Uses Qt 6.8.3 for MSVC 2022 (including Qt Multimedia) and Visual Studio 2022's x64 Build Tools. To build locally, set `QT_ROOT_DIR` to the Qt kit (for example `C:\Qt\6.8.3\msvc2022_64`) and run:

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

Production builds are compiled as unsigned release candidates and then signed in a separate CI job. The same application ID, increasing version code, and pinned signing certificate allow in-place updates. If you have an older debug-signed preview, uninstall it once before installing the first permanently signed release; this deletes its local profile, chats, and app-managed files. Don't install preview artifacts over the release APK.

## Verify a download

From the same directory as the file, run `sha256sum --check FILE.sha256`, or compare the sidecar's first field to `Get-FileHash FILE -Algorithm SHA256` on Windows. The [third-party notices](ThirdPartyNotices.txt) point to the matching upstream Qt sources.
