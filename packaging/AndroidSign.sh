#!/usr/bin/env bash
# Sign a release candidate with the owner's pinned Android certificate.
set +x
set -euo pipefail

input="${1:?Usage: AndroidSign.sh UNSIGNED_APK VERSION [OUTPUT_DIRECTORY]}"
version="${2:?Usage: AndroidSign.sh UNSIGNED_APK VERSION [OUTPUT_DIRECTORY]}"
output="${3:-out/release}"
: "${ANDROID_SDK_ROOT:?Set ANDROID_SDK_ROOT}"
: "${NEARLINE_ANDROID_KEYSTORE_B64:?Add the owner keystore as an Actions secret}"
: "${NEARLINE_ANDROID_KEYSTORE_PASSWORD:?Add the keystore password as an Actions secret}"
: "${NEARLINE_ANDROID_CERT_SHA256:?Pin the owner certificate SHA-256 in Actions variables}"
build_tools="$ANDROID_SDK_ROOT/build-tools/35.0.0"

if ! [[ "$version" =~ ^v(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})$ ]]; then
    echo 'Expected a vX.Y.Z release version with components 0–999.' >&2
    exit 2
fi
expected_code=$((BASH_REMATCH[1] * 1000000 + BASH_REMATCH[2] * 1000 + BASH_REMATCH[3]))
expected="${NEARLINE_ANDROID_CERT_SHA256//:/}"
expected="${expected,,}"
[[ "$expected" =~ ^[0-9a-f]{64}$ ]] || { echo 'Invalid certificate SHA-256 pin.' >&2; exit 2; }
test -f "$input"
badging="$("$build_tools/aapt" dump badging "$input")"
first_line="${badging%%$'\n'*}"
if [[ "$first_line" != "package: name='com.saeed.nearlinechat'"* ||
      "$first_line" != *"versionCode='$expected_code'"* ||
      "$first_line" != *"versionName='${version#v}'"* ]] ||
        grep -q '^application-debuggable' <<< "$badging"; then
    echo 'Invalid package identity/version or debuggable release candidate.' >&2
    exit 1
fi
if "$build_tools/apksigner" verify "$input" >/dev/null 2>&1; then
    echo 'Refusing to sign an already-signed release candidate.' >&2
    exit 1
fi

umask 077
private="$(mktemp -d)"
trap 'rm -rf -- "$private"' EXIT
base64 -d > "$private/release.p12" <<< "$NEARLINE_ANDROID_KEYSTORE_B64"
unset NEARLINE_ANDROID_KEYSTORE_B64
aligned="$input"
if ! "$build_tools/zipalign" -c -P 16 4 "$input" >/dev/null 2>&1; then
    aligned="$private/aligned.apk"
    "$build_tools/zipalign" -f -P 16 4 "$input" "$aligned"
fi
"$build_tools/apksigner" sign --ks "$private/release.p12" --ks-type PKCS12 \
    --ks-key-alias nearline-release --ks-pass env:NEARLINE_ANDROID_KEYSTORE_PASSWORD \
    --key-pass env:NEARLINE_ANDROID_KEYSTORE_PASSWORD --v1-signing-enabled false \
    --v2-signing-enabled true --v3-signing-enabled true --out "$private/signed.apk" "$aligned"
unset NEARLINE_ANDROID_KEYSTORE_PASSWORD
verification="$("$build_tools/apksigner" verify --verbose --print-certs "$private/signed.apk")"
mapfile -t signers < <(sed -nE 's/^Signer #[0-9]+ certificate SHA-256 digest: ([0-9a-fA-F]+)$/\1/p' <<< "$verification")
if [[ "${#signers[@]}" != 1 || "${signers[0],,}" != "$expected" ]] ||
        ! grep -Fxq 'Verified using v3 scheme (APK Signature Scheme v3): true' <<< "$verification"; then
    echo 'Signed APK did not match the one pinned release certificate.' >&2
    exit 1
fi
"$build_tools/zipalign" -c -P 16 4 "$private/signed.apk" >/dev/null
mkdir -p "$output"
name="NearlineChat-$version-android-arm64.apk"
cp "$private/signed.apk" "$output/$name"
(cd "$output" && sha256sum -- "$name" > "$name.sha256")
printf 'Signed Android arm64 release: %s (signer SHA-256: %s)\n' "$output/$name" "$expected"
