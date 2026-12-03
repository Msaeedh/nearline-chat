#!/usr/bin/env bash
# Build and verify an arm64-v8a app preview. Gradle generates its debug signer.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
version="${1:?Usage: AndroidPreview.sh VERSION [OUTPUT_DIRECTORY]}"
output="${2:-"$root/out/release"}"
: "${QT_ANDROID_ROOT:?Path to Qt 6.8.3 android_arm64_v8a}"
: "${QT_HOST_PATH:?Path to Qt 6.8.3 linux_gcc_64}"
: "${ANDROID_SDK_ROOT:?Path to the Android SDK}"

ndk="${ANDROID_NDK_ROOT:-"$ANDROID_SDK_ROOT/ndk/26.1.10909125"}"
build_tools="$ANDROID_SDK_ROOT/build-tools/35.0.0"
if [[ ! "${version}" =~ ^[0-9A-Za-z][0-9A-Za-z.-]*$ ]]; then
    echo "Invalid version label" >&2
    exit 2
fi
build="${NEARLINE_ANDROID_BUILD_DIR:-"$root/build-android"}"
# Avoid packaging stale/multiple outputs. Store local builds per version if needed.
if [[ -d "$build/android-build/build/outputs/apk" ]]; then
    echo "Set NEARLINE_ANDROID_BUILD_DIR to a fresh directory, or remove the previous Android build." >&2
    exit 2
fi
"$QT_ANDROID_ROOT/bin/qt-cmake" -S "$root" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    -DBUILD_TESTING=OFF \
    -DQT_HOST_PATH="$QT_HOST_PATH" \
    -DANDROID_SDK_ROOT="$ANDROID_SDK_ROOT" \
    -DANDROID_NDK_ROOT="$ndk" \
    -DANDROID_PLATFORM=android-28 \
    -DNEARLINE_ANDROID_OPENSSL_DIR="${NEARLINE_ANDROID_OPENSSL_DIR:?Set the path to the built Android OpenSSL libraries}" \
    -DQT_ANDROID_BUILD_ALL_ABIS=OFF \
    -DQT_ANDROID_SDK_BUILD_TOOLS_REVISION=35.0.0
cmake --build "$build" --target apk --parallel 2

mapfile -t apks < <(find "$build" -type f -path '*/build/outputs/apk/debug/*.apk' -print)
if (( ${#apks[@]} != 1 )); then
    printf 'Expected one signed debug APK, found %s\n' "${#apks[@]}" >&2
    exit 1
fi

apk="${apks[0]}"
"$build_tools/apksigner" verify --verbose --print-certs "$apk"
badging="$("$build_tools/aapt" dump badging "$apk")"
grep -q "^package: name='com.saeed.nearlinechat'" <<< "$badging"
grep -q "^uses-permission: name='android.permission.INTERNET'" <<< "$badging"
grep -q "^launchable-activity: " <<< "$badging"
if ! [[ "$badging" == *"versionName='${version#v}'"* ]] && [[ "$version" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo "The APK versionName does not match $version." >&2
    exit 1
fi
resources="$("$build_tools/aapt2" dump resources "$apk")"
grep -Fq 'style/NearlineTheme' <<< "$resources"
grep -Eq "^native-code: 'arm64-v8a'[[:space:]]*$" <<< "$badging"
entries="$(unzip -Z1 "$apk")"
grep -q '^lib/arm64-v8a/libQt6Quick_' <<< "$entries"
grep -q '^lib/arm64-v8a/libQt6Network_' <<< "$entries"
grep -q '^lib/arm64-v8a/libQt6Multimedia_' <<< "$entries"
grep -Fxq 'lib/arm64-v8a/libssl_3.so' <<< "$entries"
grep -Fxq 'lib/arm64-v8a/libcrypto_3.so' <<< "$entries"
grep -Fxq 'assets/licenses/OpenSSL-3.5.10.txt' <<< "$entries"
grep -q "^uses-permission: name='android.permission.RECORD_AUDIO'" <<< "$badging"
grep -q '^assets/ThirdPartyNotices.txt$' <<< "$entries"
grep -q '^assets/licenses/LGPL-3.0-only.txt$' <<< "$entries"

mkdir -p "$output"
name="NearlineChat-$version-android-arm64-preview.apk"
cp "$apk" "$output/$name"
(cd "$output" && sha256sum -- "$name" > "$name.sha256")
printf 'Signed arm64 preview: %s\n' "$output/$name"
