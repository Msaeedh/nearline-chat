#!/usr/bin/env bash
# Full external-URI → preview regression on an already configured test device.
# Requires a disposable install with an existing English profile, no peers,
# and the screen unlocked. Optional argument: ADB device serial.
set -euo pipefail
: "${ANDROID_HOME:?Set ANDROID_HOME}"
: "${JAVA_HOME:?Set JAVA_HOME to a JDK}"
dir="$(cd "$(dirname "$0")" && pwd)"
sdk="$ANDROID_HOME/platforms/android-35/android.jar"
tools="$ANDROID_HOME/build-tools/35.0.0"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
sender=com.nearline.testsharesender
receiver=com.saeed.nearlinechat
adb=("$ANDROID_HOME/platform-tools/adb")
if [[ -n "${1:-}" ]]; then adb+=(-s "$1"); fi
mkdir "$work/classes" "$work/dex"
"$JAVA_HOME/bin/javac" --release 8 -classpath "$sdk" -d "$work/classes" "$dir/android-share-sender/"*.java
"$JAVA_HOME/bin/jar" cf "$work/classes.jar" -C "$work/classes" .
"$tools/d8" --min-api 28 --lib "$sdk" --output "$work/dex" "$work/classes.jar"
"$tools/aapt" package -f -M "$dir/android-share-sender/AndroidManifest.xml" -I "$sdk" -F "$work/unaligned.apk"
(cd "$work/dex" && "$tools/aapt" add "$work/unaligned.apk" classes.dex)
"$tools/zipalign" -f 4 "$work/unaligned.apk" "$work/aligned.apk"
"$JAVA_HOME/bin/keytool" -genkeypair -keystore "$work/test.jks" -storepass changeit -keypass changeit \
    -alias fixture -keyalg RSA -keysize 2048 -validity 2 -dname CN=NearlineTest >/dev/null 2>&1
"$tools/apksigner" sign --ks "$work/test.jks" --ks-pass pass:changeit --out "$work/sender.apk" "$work/aligned.apk"
"${adb[@]}" install -r "$work/sender.apk"
send_fixture() {
    "${adb[@]}" shell am start -W -n "$sender/.ShareActivity" --es fixture "$1"
}
dump() {
    timeout 15 "${adb[@]}" shell uiautomator dump /sdcard/nearline-share-test.xml >/dev/null 2>&1 &&
        "${adb[@]}" exec-out cat /sdcard/nearline-share-test.xml > "$work/ui.xml"
}
showing() {
    for attempt in $(seq 1 16); do
        if dump && grep -Fq "$1" "$work/ui.xml"; then return 0; fi
        sleep 1
    done
    printf 'Android Share UI did not show %s. Verify Nearline has an English profile and the test device is unlocked.\n' "$1" >&2
    return 1
}
cancel() {
    mapfile -t xy < <(python3 - "$work/ui.xml" <<'PY'
import re, sys, xml.etree.ElementTree as ET
for node in ET.parse(sys.argv[1]).iter("node"):
    if "Cancel" in (node.get("text"), node.get("content-desc")):
        x1, y1, x2, y2 = map(int, re.findall(r"\d+", node.get("bounds", "")))
        print((x1 + x2) // 2, (y1 + y2) // 2, sep="\n")
        break
PY
)
    [[ "${#xy[@]}" == 2 ]]
    "${adb[@]}" shell input tap "${xy[0]}" "${xy[1]}"
}
# Cold launch, then a second share queued while that preview is open.
"${adb[@]}" shell am force-stop "$receiver"
send_fixture handoff-first.zip
showing 'handoff-first.zip'
showing 'No eligible destination'
send_fixture handoff-second.zip
showing 'handoff-first.zip'
if grep -Fq 'handoff-second.zip' "$work/ui.xml"; then
    echo 'The first preview was overwritten or mixed with the next share.' >&2
    exit 1
fi
cancel
showing 'handoff-second.zip'
cancel
# Warm launch with a revoked/unreadable payload should show an actionable error.
send_fixture handoff-missing.zip
showing 'Nearline could not read the shared file'
cancel
printf '%s\n' 'Cold preview, queued share, and warm error all passed.'
