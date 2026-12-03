#!/usr/bin/env bash
# Requires SDK Platform 35, Build Tools 35.0.0, GNU coreutils and a JDK.
# Uses only temporary keys and tiny Android APK fixtures, never the owner's signer.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
: "${ANDROID_SDK_ROOT:?Set ANDROID_SDK_ROOT}"
bt="$ANDROID_SDK_ROOT/build-tools/35.0.0"
jar="$ANDROID_SDK_ROOT/platforms/android-35/android.jar"
test -f "$jar"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
cd "$work"
umask 077
export NEARLINE_ANDROID_KEYSTORE_PASSWORD="$(python3 -c 'import secrets; print(secrets.token_urlsafe(24))')"
keytool -genkeypair -storetype PKCS12 -keystore test.p12 \
    -storepass:env NEARLINE_ANDROID_KEYSTORE_PASSWORD -alias nearline-release \
    -keyalg RSA -keysize 2048 -validity 365 -dname 'CN=Nearline Ephemeral Signing Test' >/dev/null 2>&1
export NEARLINE_ANDROID_KEYSTORE_B64="$(base64 -w 0 test.p12)"
export NEARLINE_ANDROID_CERT_SHA256="$(keytool -exportcert -storetype PKCS12 -keystore test.p12 \
    -storepass:env NEARLINE_ANDROID_KEYSTORE_PASSWORD -alias nearline-release | sha256sum | cut -d ' ' -f 1)"

make_apk() {
    local version="$1" code="$2" pkg="${3:-com.saeed.nearlinechat}" debug="${4:-false}"
    cat > AndroidManifest.xml <<XML
<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="$pkg" android:versionCode="$code" android:versionName="$version">
    <uses-sdk android:minSdkVersion="28" android:targetSdkVersion="35" />
    <application android:hasCode="false" android:debuggable="$debug" />
</manifest>
XML
    "$bt/aapt2" link -I "$jar" --manifest AndroidManifest.xml -o "fixture-$version.apk"
}

sign() { bash "$root/packaging/AndroidSign.sh" "$@"; }
expect_rejected() {
    if sign "$1" "$2" rejected >reject.log 2>&1; then
        echo "Unexpected acceptance of $1 ($2)" >&2; exit 1
    fi
    test ! -e rejected
}

make_apk 0.3.0 3000
make_apk 0.3.1 3001
sign fixture-0.3.0.apk v0.3.0 out
sign fixture-0.3.1.apk v0.3.1 out
(cd out && sha256sum --strict -c ./*.sha256)
for apk in out/*.apk; do
    "$bt/apksigner" verify --print-certs "$apk" |
        grep -Fx "Signer #1 certificate SHA-256 digest: $NEARLINE_ANDROID_CERT_SHA256"
done

( unset NEARLINE_ANDROID_KEYSTORE_B64; expect_rejected fixture-0.3.0.apk v0.3.0 )
NEARLINE_ANDROID_CERT_SHA256="$(printf '%064d' 0)" expect_rejected fixture-0.3.0.apk v0.3.0
expect_rejected fixture-0.3.0.apk v0.3.1
expect_rejected out/NearlineChat-v0.3.0-android-arm64.apk v0.3.0
make_apk 0.3.2 3002 com.saeed.nearlinechat true
expect_rejected fixture-0.3.2.apk v0.3.2
make_apk 0.3.3 3003 com.example.other
expect_rejected fixture-0.3.3.apk v0.3.3
echo 'APK signer and negative tests passed.'
