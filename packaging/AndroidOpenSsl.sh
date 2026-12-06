#!/usr/bin/env bash
# Build the pinned upstream OpenSSL shared libraries for this project's Android ARM64 preview.
set -euo pipefail
out="${1:?Usage: AndroidOpenSsl.sh OUTPUT_DIRECTORY}"
: "${ANDROID_NDK_ROOT:?Set ANDROID_NDK_ROOT to the Qt-compatible NDK}"
command -v patchelf >/dev/null || { echo 'Install patchelf first.' >&2; exit 2; }
version=3.5.10
digest=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
mkdir -p "$out"
out="$(cd "$out" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
cd "$work"
archive="openssl-$version.tar.gz"
curl --fail --silent --show-error --location --retry 3 --output "$archive" \
    "https://github.com/openssl/openssl/releases/download/openssl-$version/$archive"
printf '%s  %s\n' "$digest" "$archive" | sha256sum --strict --check -
tar -xzf "$archive"
cd "openssl-$version"
export ANDROID_NDK_HOME="$ANDROID_NDK_ROOT"
export PATH="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH"
./Configure android-arm64 -D__ANDROID_API__=28 shared no-tests \
    -Wl,-z,max-page-size=16384
make -j"${NEARLINE_OPENSSL_JOBS:-2}" build_libs
mkdir -p "$out/include"
cp -R include/openssl "$out/include/"
test -f "$out/include/openssl/configuration.h"
cp "libcrypto.so" "$out/libcrypto_3.so"
cp "libssl.so" "$out/libssl_3.so"
patchelf --set-soname libcrypto_3.so "$out/libcrypto_3.so"
patchelf --set-soname libssl_3.so --replace-needed libcrypto.so libcrypto_3.so "$out/libssl_3.so"
test "$(patchelf --print-soname "$out/libcrypto_3.so")" = libcrypto_3.so
test "$(patchelf --print-soname "$out/libssl_3.so")" = libssl_3.so
patchelf --print-needed "$out/libssl_3.so" | grep -Fx libcrypto_3.so
