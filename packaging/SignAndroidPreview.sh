#!/usr/bin/env bash
# Sign a verified unsigned ARM64 package with the dedicated Preview identity.
set -euo pipefail
version="${1:?Usage: SignAndroidPreview.sh vX.Y.Z}"
[[ "$version" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]
: "${ANDROID_HOME:?Android SDK is required}"
: "${NEARLINE_PREVIEW_KEYSTORE_B64:?Missing protected Preview keystore}"
: "${NEARLINE_PREVIEW_KEYSTORE_PASSWORD:?Missing protected Preview password}"
: "${NEARLINE_PREVIEW_CERT_SHA256:?Missing pinned Preview signer fingerprint}"
[[ "$NEARLINE_PREVIEW_CERT_SHA256" =~ ^[0-9A-Fa-f]{64}$ ]] || { echo "Invalid Preview signer fingerprint." >&2; exit 1; }
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tools="$ANDROID_HOME/build-tools/35.0.0"
out="$root/out/release"
unsigned_name="NearlineChat-$version-android-arm64-unsigned.apk"
preview_name="NearlineChat-$version-android-arm64-preview.apk"
(cd "$out" && sha256sum --check --strict -- "$unsigned_name.sha256")
umask 077
private="$(mktemp -d)"
trap 'rm -rf -- "$private"' EXIT
printf '%s' "$NEARLINE_PREVIEW_KEYSTORE_B64" | base64 --decode > "$private/preview.p12"
unset NEARLINE_PREVIEW_KEYSTORE_B64
"$tools/apksigner" sign --ks "$private/preview.p12" --ks-key-alias nearline-preview \
    --ks-pass env:NEARLINE_PREVIEW_KEYSTORE_PASSWORD --key-pass env:NEARLINE_PREVIEW_KEYSTORE_PASSWORD \
    --out "$private/$preview_name" "$out/$unsigned_name"
unset NEARLINE_PREVIEW_KEYSTORE_PASSWORD
verification="$("$tools/apksigner" verify --print-certs "$private/$preview_name")"
actual="$(sed -n 's/^Signer #1 certificate SHA-256 digest: //p' <<< "$verification")"
[[ "${actual,,}" == "${NEARLINE_PREVIEW_CERT_SHA256,,}" ]] || {
    echo 'APK Preview signer does not match the pinned fingerprint.' >&2; exit 1;
}
python3 "$root/packaging/android_elf_alignment.py" "$private/$preview_name"
cp -- "$private/$preview_name" "$out/$preview_name"
(cd "$out" && sha256sum -- "$preview_name" > "$preview_name.sha256")
rm -- "$out/$unsigned_name" "$out/$unsigned_name.sha256"
printf 'Verified Preview signer %s and wrote %s\n' "$actual" "$preview_name"
