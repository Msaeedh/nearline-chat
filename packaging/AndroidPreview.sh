#!/usr/bin/env bash
# Build and verify an arm64-v8a debug preview or an unsigned release candidate.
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
kind="${NEARLINE_ANDROID_PACKAGE_KIND:-preview}"
case "$kind" in
    preview) build_type=Debug; gradle_variant=debug ;;
    unsigned)
        [[ "$version" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || {
            echo "Unsigned publication candidates need an exact vX.Y.Z label." >&2; exit 2;
        }
        build_type=Release
        gradle_variant=release ;;
    *) echo "Invalid Android package kind." >&2; exit 2 ;;
esac
build="${NEARLINE_ANDROID_BUILD_DIR:-"$root/build-android"}"
# Avoid packaging stale/multiple outputs. Store local builds per version if needed.
if [[ -d "$build/android-build/build/outputs/apk" ]]; then
    echo "Set NEARLINE_ANDROID_BUILD_DIR to a fresh directory, or remove the previous Android build." >&2
    exit 2
fi
"$QT_ANDROID_ROOT/bin/qt-cmake" -S "$root" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE="$build_type" \
    -DBUILD_TESTING=OFF \
    -DNEARLINE_EXPLORER_EXPERIMENT="${NEARLINE_EXPLORER_EXPERIMENT:-OFF}" \
    -DQT_HOST_PATH="$QT_HOST_PATH" \
    -DANDROID_SDK_ROOT="$ANDROID_SDK_ROOT" \
    -DANDROID_NDK_ROOT="$ndk" \
    -DANDROID_PLATFORM=android-28 \
    -DNEARLINE_ANDROID_OPENSSL_DIR="${NEARLINE_ANDROID_OPENSSL_DIR:?Set the path to the built Android OpenSSL libraries}" \
    -DQT_ANDROID_BUILD_ALL_ABIS=OFF \
    -DQT_ANDROID_SDK_BUILD_TOOLS_REVISION=35.0.0
cmake --build "$build" --target apk --parallel 2

mapfile -t apks < <(find "$build" -type f -path "*/build/outputs/apk/$gradle_variant/*.apk" -print)
if (( ${#apks[@]} != 1 )); then
    printf 'Expected one %s APK, found %s\n' "$gradle_variant" "${#apks[@]}" >&2
    exit 1
fi

apk="${apks[0]}"
# Keep repaired Android shared-library mappings intact in the shipped bytes.
python3 "$root/packaging/android_elf_alignment.py" "$apk" --normalize "$build/nearline-unaligned.apk"
echo 'Aligning the repacked APK ZIP.'
"$build_tools/zipalign" -f -P 16 4 "$build/nearline-unaligned.apk" "$build/nearline-aligned.apk"
apk="$build/nearline-aligned.apk"
if [[ "$kind" == preview ]]; then
    echo 'Creating a temporary debug key for the rebuilt preview APK.'
    (
        private="$(mktemp -d)"
        trap 'rm -rf -- "$private"' EXIT
        chmod 700 "$private"
        debug_key="$private/nearline-debug.p12"
        keytool -genkeypair -noprompt -storetype PKCS12 -keystore "$debug_key" \
            -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 \
            -dname 'CN=Android Debug,O=Android,C=US' -storepass android
        "$build_tools/apksigner" sign --ks "$debug_key" --ks-key-alias androiddebugkey \
            --ks-pass pass:android --key-pass pass:android --out "$build/nearline-debug.apk" "$apk"
    )
    apk="$build/nearline-debug.apk"
fi
python3 "$root/packaging/android_elf_alignment.py" "$apk"
if [[ "$kind" == preview ]]; then
    "$build_tools/apksigner" verify --verbose --print-certs "$apk"
elif "$build_tools/apksigner" verify "$apk" >/dev/null 2>&1; then
    echo "Expected an unsigned release candidate, not an already-signed APK." >&2
    exit 1
fi
badging="$("$build_tools/aapt" dump badging "$apk")"
grep -q "^package: name='com.saeed.nearlinechat'" <<< "$badging"
if [[ "$kind" == unsigned ]] && grep -q '^application-debuggable' <<< "$badging"; then
    echo "The release candidate is debuggable." >&2
    exit 1
fi
grep -q "^uses-permission: name='android.permission.INTERNET'" <<< "$badging"
grep -q "^launchable-activity: " <<< "$badging"
if ! [[ "$badging" == *"versionName='${version#v}'"* ]] && [[ "$version" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo "The APK versionName does not match $version." >&2
    exit 1
fi
resources="$("$build_tools/aapt2" dump resources "$apk")"
grep -Fq 'style/NearlineTheme' <<< "$resources"
grep -Fq 'mipmap/nearline_launcher' <<< "$resources"
grep -Eq "^native-code: 'arm64-v8a'[[:space:]]*$" <<< "$badging"
entries="$(unzip -Z1 "$apk")"
grep -q '^lib/arm64-v8a/libQt6Quick_' <<< "$entries"
grep -q '^lib/arm64-v8a/libQt6Network_' <<< "$entries"
grep -q '^lib/arm64-v8a/libQt6Multimedia_' <<< "$entries"
# Fail before installation if the Qt SQL module or SQLite driver is absent.
grep -q '^lib/arm64-v8a/libQt6Sql_' <<< "$entries" || { echo 'APK missing Qt SQL library' >&2; exit 1; }
grep -Eq '^lib/arm64-v8a/.*sqldrivers.*qsqlite.*\.so$' <<< "$entries" || { echo 'APK missing QSQLITE plug-in' >&2; exit 1; }
grep -Fxq 'lib/arm64-v8a/libssl_3.so' <<< "$entries"
grep -Fxq 'lib/arm64-v8a/libcrypto_3.so' <<< "$entries"
grep -Fxq 'assets/licenses/OpenSSL-3.5.10.txt' <<< "$entries"
grep -q "^uses-permission: name='android.permission.RECORD_AUDIO'" <<< "$badging"
grep -q "^uses-permission: name='android.permission.POST_NOTIFICATIONS'" <<< "$badging"
grep -q '^assets/ThirdPartyNotices.txt$' <<< "$entries"
grep -q '^assets/licenses/LGPL-3.0-only.txt$' <<< "$entries"

mkdir -p "$output"
name="NearlineChat-$version-android-arm64-$kind.apk"
cp "$apk" "$output/$name"
(cd "$output" && sha256sum -- "$name" > "$name.sha256")
printf 'Android arm64 %s package: %s\n' "$kind" "$output/$name"
