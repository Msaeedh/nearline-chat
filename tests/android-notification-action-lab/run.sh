#!/usr/bin/env bash
# Test Android notification controls on a disposable API 35 emulator.
set -euo pipefail
: "${ANDROID_HOME:?}" "${JAVA_HOME:?}"
dir="$(cd "$(dirname "$0")" && pwd)"
sdk="$ANDROID_HOME/platforms/android-35/android.jar"
tools="$ANDROID_HOME/build-tools/35.0.0"
work="$(mktemp -d)"
sdkmanager="$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager"
if [[ ! -x "$sdkmanager" ]]; then sdkmanager="$(find -L "$ANDROID_HOME/cmdline-tools" -type f -path '*/bin/sdkmanager' -print | sort -Vr | sed -n '1p')"; fi
avdmanager="$(dirname "$sdkmanager")/avdmanager"
adb="$ANDROID_HOME/platform-tools/adb"
emulator="$ANDROID_HOME/emulator/emulator"
image='system-images;android-35;google_apis;x86_64'
test -c /dev/kvm
sudo chmod a+rw /dev/kvm
"$sdkmanager" --sdk_root="$ANDROID_HOME" --install 'platforms;android-35' 'build-tools;35.0.0' emulator "$image"
"$JAVA_HOME/bin/keytool" -genkeypair -keystore "$work/test.jks" -storepass changeit -keypass changeit -alias fixture -keyalg RSA -keysize 2048 -validity 2 -dname CN=NearlineNotificationLab >/dev/null 2>&1
for app in probe source; do
  mkdir -p "$work/$app/classes" "$work/$app/dex"
  "$JAVA_HOME/bin/javac" --release 8 -classpath "$sdk" -d "$work/$app/classes" "$dir/$app/"*.java
  "$JAVA_HOME/bin/jar" cf "$work/$app/classes.jar" -C "$work/$app/classes" .
  "$tools/d8" --min-api 28 --lib "$sdk" --output "$work/$app/dex" "$work/$app/classes.jar"
  "$tools/aapt" package -f -M "$dir/$app/AndroidManifest.xml" -I "$sdk" -F "$work/$app/unaligned.apk"
  (cd "$work/$app/dex" && "$tools/aapt" add "$work/$app/unaligned.apk" classes.dex)
  "$tools/zipalign" -f 4 "$work/$app/unaligned.apk" "$work/$app/aligned.apk"
  "$tools/apksigner" sign --ks "$work/test.jks" --ks-pass pass:changeit --out "$work/$app.apk" "$work/$app/aligned.apk"
done
export ANDROID_USER_HOME="$work/android" ANDROID_EMULATOR_HOME="$work/android" ANDROID_AVD_HOME="$work/android/avd"
unset ANDROID_SDK_HOME
mkdir -p "$ANDROID_AVD_HOME"
printf 'no\n' | "$avdmanager" create avd --force --name notification_lab --package "$image"
"$adb" start-server
"$emulator" -avd notification_lab -port 5554 -accel on -gpu swiftshader_indirect -no-window -no-snapshot -no-boot-anim -no-audio -wipe-data > "$work/emulator.log" 2>&1 &
emu=$!
a=("$adb" -s emulator-5554)
cleanup() {
  local rc=$?
  if (( rc != 0 )); then
    tail -n 40 "$work/emulator.log" >&2
    "${a[@]}" logcat -d -s NearlineActionLab AndroidRuntime >&2 || true
    if [[ -f "$work/ui.xml" ]]; then cat "$work/ui.xml" >&2; fi
  fi
  "${a[@]}" emu kill >/dev/null 2>&1 || kill "$emu" 2>/dev/null || true
  wait "$emu" 2>/dev/null || true
  rm -rf "$work"
  exit "$rc"
}
trap cleanup EXIT
for i in $(seq 1 72); do
  if [[ "$("${a[@]}" get-state 2>/dev/null || true)" == device ]] &&
    [[ "$("${a[@]}" shell getprop sys.boot_completed | tr -d '\r')" == 1 ]]; then break; fi
  kill -0 "$emu"
  sleep 5
done
[[ "$("${a[@]}" shell getprop sys.boot_completed | tr -d '\r')" == 1 ]]
"${a[@]}" shell input keyevent 82
"${a[@]}" shell settings put global window_animation_scale 0
"${a[@]}" shell settings put global transition_animation_scale 0
"${a[@]}" shell settings put global animator_duration_scale 0
"${a[@]}" install -r -g "$work/probe.apk"
"${a[@]}" install -r "$work/source.apk"
"${a[@]}" logcat -c
probe=com.nearline.notificationlab
source=com.nearline.notificationlabsource
wait_log() {
  for i in $(seq 1 20); do
    if "${a[@]}" logcat -d -s NearlineActionLab | grep -F "$1"; then return 0; fi
    sleep 1
  done
  echo "Missing marker $1" >&2; return 1
}
assert_source() {
  for i in $(seq 1 15); do
    if "${a[@]}" shell dumpsys activity activities | grep -Ei '(topResumedActivity|mResumedActivity).*com\.nearline\.notificationlabsource'; then return 0; fi
    sleep 1
  done
  echo "Source app was not restored" >&2; return 1
}
dump() {
  timeout 12 "${a[@]}" shell uiautomator dump /sdcard/nearline-notification-lab.xml >/dev/null 2>&1 &&
    "${a[@]}" exec-out cat /sdcard/nearline-notification-lab.xml > "$work/ui.xml"
}
coords() {
  python3 - "$work/ui.xml" "$1" <<'PY'
import re,sys,xml.etree.ElementTree as ET
for n in ET.parse(sys.argv[1]).iter("node"):
    if sys.argv[2].casefold() in (n.get("text","").casefold(),n.get("content-desc","").casefold()):
        x1,y1,x2,y2=map(int,re.findall(r"\d+",n.get("bounds","")))
        if x2>x1 and y2>y1:
            print((x1+x2)//2,(y1+y2)//2)
            break
PY
}
tap_action() {
  "${a[@]}" shell cmd statusbar expand-notifications
  for i in $(seq 1 12); do
    if dump; then
      xy="$(coords "$1")"
      if [[ -n "$xy" ]]; then read -r x y <<< "$xy"; "${a[@]}" shell input tap "$x" "$y"; return 0; fi
      xy="$(coords 'Nearline Device controls')"
      if [[ -n "$xy" ]] && [[ "$i" == 2 || "$i" == 5 ]]; then
        read -r x y <<< "$xy"; "${a[@]}" shell input swipe "$x" "$y" "$x" "$((y+180))" 350
      fi
    fi
    sleep 1
  done
  echo "Notification action not found: $1" >&2; return 1
}
"${a[@]}" shell am start -W -n "$probe/.SetupActivity"
wait_log CARD_POSTED
"${a[@]}" shell am start -W -n "$source/.SourceActivity"
wait_log SOURCE_CLIP_COPIED
sleep 3
assert_source
tap_action 'Lock other device'
wait_log LOCK_RECEIVER_DISPATCHED
wait_log BACKGROUND_CLIP_BLOCKED
"${a[@]}" shell cmd statusbar collapse
assert_source
tap_action 'Share clipboard'
wait_log CLIP_FRESH_MATCH
assert_source
# Verify URI-backed image copied by a distinct package, as a screenshot would be.
"${a[@]}" logcat -c
"${a[@]}" shell am force-stop "$source"
"${a[@]}" shell am start -W -n "$source/.SourceActivity" --ez image true
wait_log SOURCE_CLIP_COPIED
sleep 3
tap_action 'Share clipboard'
wait_log CLIP_IMAGE_MATCH
assert_source
# Repeat with a sensitive clipboard entry; the action must not read/send it.
"${a[@]}" logcat -c
"${a[@]}" shell am force-stop "$source"
"${a[@]}" shell am start -W -n "$source/.SourceActivity" --ez sensitive true
wait_log SOURCE_CLIP_COPIED
sleep 3
tap_action 'Share clipboard'
wait_log SENSITIVE_REJECTED
assert_source
if "${a[@]}" logcat -d -s NearlineActionLab | grep -Fq CLIP_FRESH_MATCH; then
  echo 'Sensitive clipboard was processed' >&2; exit 1
fi
echo 'PASS: notification action receiver stayed background, clipboard read required focus, one tap read fresh text and image, returned to prior app, sensitive data rejected.'
