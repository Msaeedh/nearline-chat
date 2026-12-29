#!/usr/bin/env bash
# Install and launch the exact ARM64 APK on a Google APIs API 35 emulator.
set -euo pipefail
apk="${1:?Usage: android_launch_smoke.sh APK}"
: "${ANDROID_HOME:?Set ANDROID_HOME}"
sdkmanager="$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager"
if [[ ! -x "$sdkmanager" ]]; then
    sdkmanager="$(find -L "$ANDROID_HOME/cmdline-tools" -type f -path '*/bin/sdkmanager' -print | sort -Vr | sed -n '1p')"
fi
avdmanager="$(dirname "$sdkmanager")/avdmanager"
adb="$ANDROID_HOME/platform-tools/adb"
emulator="$ANDROID_HOME/emulator/emulator"
image='system-images;android-35;google_apis;x86_64'
test -c /dev/kvm
sudo chmod a+rw /dev/kvm
"$sdkmanager" --sdk_root="$ANDROID_HOME" --install emulator "$image"
state_dir="$(mktemp -d)"
export ANDROID_USER_HOME="$state_dir"
export ANDROID_EMULATOR_HOME="$state_dir"
export ANDROID_AVD_HOME="$state_dir/avd"
unset ANDROID_SDK_HOME
mkdir -p "$ANDROID_AVD_HOME"
printf 'no\n' | "$avdmanager" create avd --force --name nearline_api35 --package "$image" \
    --path "$ANDROID_AVD_HOME/nearline_api35.avd"
test -f "$ANDROID_AVD_HOME/nearline_api35.ini"
devices="$("$emulator" -list-avds)"
grep -Fxq nearline_api35 <<< "$devices"
log="$state_dir/emulator.log"
device=emulator-5554
"$adb" start-server
"$emulator" -avd nearline_api35 -port 5554 -accel on -gpu swiftshader_indirect \
    -no-window -no-snapshot -no-boot-anim -no-audio -wipe-data > "$log" 2>&1 &
emu=$!
cleanup() {
    local rc=$?
    if (( rc != 0 )); then
        tail -n 100 "$log" >&2
        timeout 10 "$adb" -s "$device" logcat -d -b crash || true
        timeout 10 "$adb" -s "$device" logcat -d -t 350 |
          grep -Ei 'nearline|linker|FATAL EXCEPTION|qt.*qml' | tail -70 || true
    fi
    # The emulator can still write AVD files while shutting down. Reap it
    # before removing its state, and preserve the original smoke-test result.
    timeout 6 "$adb" -s "$device" emu kill >/dev/null 2>&1 || kill "$emu" 2>/dev/null || true
    for _ in {1..20}; do
        kill -0 "$emu" 2>/dev/null || break
        sleep 0.5
    done
    kill -KILL "$emu" 2>/dev/null || true
    wait "$emu" 2>/dev/null || true
    rm -rf -- "$state_dir" || echo '::warning::Could not fully remove temporary Android emulator state.' >&2
    exit "$rc"
}
trap cleanup EXIT
for attempt in $(seq 1 72); do
    if [[ "$("$adb" -s "$device" get-state 2>/dev/null || true)" == device ]] &&
       [[ "$("$adb" -s "$device" shell getprop sys.boot_completed | tr -d '\r')" == 1 ]]; then
        break
    fi
    kill -0 "$emu"
    sleep 5
done
[[ "$("$adb" -s "$device" shell getprop sys.boot_completed | tr -d '\r')" == 1 ]]
"$adb" -s "$device" shell getprop ro.product.cpu.abilist | grep -qw arm64-v8a
"$adb" -s "$device" shell input keyevent 82
"$adb" -s "$device" install "$apk"
"$adb" -s "$device" logcat -c
package=com.saeed.nearlinechat
# Test Android Package Manager resolution of the installed APK, not just
# the source manifest. External shares must reach Nearline's Activity.
for share in SEND SEND_MULTIPLE; do
    targets="$(timeout 10 "$adb" -s "$device" shell cmd package query-activities --brief \
        -a "android.intent.action.$share" -c android.intent.category.DEFAULT -t image/png -p "$package")"
    if ! grep -Fq "$package.NearlineActivity" <<< "$targets" &&
       ! grep -Fq "$package/.NearlineActivity" <<< "$targets"; then
        printf 'Nearline is not registered for %s image/png:\n%s\n' "$share" "$targets" >&2
        exit 1
    fi
done
assert_launch() {
    local scenario="$1"
    echo "Starting Android launch check: $scenario"
    timeout 35 "$adb" -s "$device" shell am start -W -n "$package/$package.NearlineActivity" --ez nearline_indexed_storage_probe true
    local ready=false crashes runtime_log activities pid
    local tls_ready=false main_window=false task_alarm=false storage_ready=false live_pid=false foreground=false observation='not yet available'
    # ARM translation and first-run initialization can be slow on a busy runner.
    # Require the exact TLS marker, a live process, resumed Activity, and no crash;
    # wait for readiness rather than assuming an eight-second disk/CPU budget.
    for attempt in $(seq 1 24); do
        kill -0 "$emu"
        # Android can briefly interrupt ADB transport while changing radios.
        # Retry an unavailable observation without counting it as a pass.
        if ! crashes="$(timeout 8 "$adb" -s "$device" logcat -d -b crash)" ||
           ! runtime_log="$(timeout 8 "$adb" -s "$device" logcat -d -b main)"; then
            observation="ADB log read unavailable on attempt $attempt"
            echo "ADB temporarily unavailable during $scenario (attempt $attempt)." >&2
            sleep 2
            continue
        fi
        if grep -Fq "$package" <<< "$crashes"; then
            printf '%s\n' "$crashes" >&2
            exit 1
        fi
        if grep -Fq 'Nearline secure transport unavailable' <<< "$runtime_log"; then
            echo 'The installed app reported an unusable TLS backend or identity.' >&2
            exit 1
        fi
        tls_ready=false; main_window=false; task_alarm=false; storage_ready=false; live_pid=false; foreground=false
        if grep -Fq 'Nearline secure transport ready' <<< "$runtime_log"; then tls_ready=true; fi
        if grep -Fq 'Nearline main window created' <<< "$runtime_log"; then main_window=true; fi
        if grep -Fq 'Nearline Android task alarm unavailable' <<< "$runtime_log"; then
            echo 'The installed app could not initialize its Private To-do alarm bridge.' >&2
            exit 1
        fi
        if grep -Fq 'Nearline Android task alarm ready' <<< "$runtime_log"; then task_alarm=true; fi
        if grep -Fq 'Nearline indexed storage unavailable' <<< "$runtime_log"; then
            echo 'The installed APK failed its isolated QSQLITE migration probe.' >&2
            grep -Ei 'Nearline SQL probe failed|Nearline indexed storage|QSQLITE|QSqlDatabase|SQLite' <<< "$runtime_log" | tail -40 >&2 || true
            exit 1
        fi
        if grep -Fq 'Nearline indexed storage ready' <<< "$runtime_log"; then storage_ready=true; fi
        if pid="$(timeout 8 "$adb" -s "$device" shell pidof "$package")" &&
           grep -Eq '[0-9]+' <<< "$pid"; then live_pid=true; fi
        if activities="$(timeout 8 "$adb" -s "$device" shell dumpsys activity activities)" &&
           grep -Ei '(topResumedActivity|mResumedActivity).*com\.saeed\.nearlinechat' <<< "$activities"; then foreground=true; fi
        observation="attempt=$attempt TLS=$tls_ready window=$main_window alarm=$task_alarm storage=$storage_ready PID=$live_pid foreground=$foreground"
        if [[ "$tls_ready $main_window $task_alarm $storage_ready $live_pid $foreground" == "true true true true true true" ]]; then
            ready=true
            break
        fi
        sleep 2
    done
    if [[ "$ready" != true ]]; then
        echo "The installed app did not remain resumed with a ready TLS backend in $scenario ($observation)." >&2
        exit 1
    fi
    echo 'The installed ARM64 APK opened and initialized secure transport, indexed storage and the To-do alarm bridge on Android API 35.'
}

assert_alarm_permission() {
    local android_state
    android_state="$(timeout 10 "$adb" -s "$device" shell dumpsys package "$package")"
    if ! grep -Eq 'android\.permission\.POST_NOTIFICATIONS: granted=true, flags=\[[^]]*USER_SET' <<< "$android_state"; then
        echo "Android did not retain the test user's explicit notification permission." >&2
        grep -F 'android.permission.POST_NOTIFICATIONS' <<< "$android_state" >&2 || true
        return 1
    fi
}

if [[ "${NEARLINE_TEST_ANDROID_ALARM:-}" == 1 ]]; then
    # Match the durable "Allow" decision, not a transient pre-grant without
    # USER_SET. This setup touches only the freshly installed emulator APK.
    "$adb" -s "$device" shell pm grant --user 0 "$package" android.permission.POST_NOTIFICATIONS
    "$adb" -s "$device" shell pm set-permission-flags --user 0 "$package" android.permission.POST_NOTIFICATIONS user-set
    assert_alarm_permission
fi
assert_launch online

# A live process and top Activity may still show an empty native window.
# Check the actual screen pixels (not just old startup log lines) after
# repeated Home/Settings round trips on the same live process. Raw screencap
# includes width, height, format plus 0/4 bytes of colour-space metadata.
assert_nonblank_screen() {
    local shot="$state_dir/resume-screen.raw"
    for attempt in $(seq 1 12); do
        if timeout 8 "$adb" -s "$device" exec-out screencap > "$shot" &&
            python3 - "$shot" <<'PYSCREEN'
import struct, sys
data = open(sys.argv[1], "rb").read()
if len(data) < 16:
    sys.exit(1)
w, h, fmt = struct.unpack_from("<III", data)
if not (0 < w <= 8192 and 0 < h <= 8192) or fmt not in (1, 2):
    sys.exit(1)
header = len(data) - w*h*4
if header not in (12, 16):
    sys.exit(1)
# Ignore status/navigation bars. Uniform theme/splash is a failure.
pixels = {data[header + 4*(y*w+x):header + 4*(y*w+x)+3]
          for y in range(h//8, 7*h//8, 3) for x in range(w//12, 11*w//12, 3)}
sys.exit(0 if len(pixels) >= 30 else 1)
PYSCREEN
        then return 0
        fi
        sleep 2
    done
    echo "Nearline resumed but no nonblank content was visible." >&2
    return 1
}
assert_nonblank_screen
original_pid="$("$adb" -s "$device" shell pidof "$package" | tr -d '\r')"
for attempt in $(seq 1 6); do
    if (( attempt % 2 == 0 )); then
        "$adb" -s "$device" shell am start -W -a android.settings.SETTINGS
    else
        "$adb" -s "$device" shell input keyevent KEYCODE_HOME
    fi
    sleep 2
    assert_launch "warm resume $attempt"
    [[ "$("$adb" -s "$device" shell pidof "$package" | tr -d '\r')" == "$original_pid" ]]
    assert_nonblank_screen
done
echo 'Six warm resumes passed with visible screen content and the original app process.'

# Exercise a real cold start with both Internet transports unavailable.
"$adb" -s "$device" shell am force-stop "$package"
"$adb" -s "$device" shell svc wifi disable
"$adb" -s "$device" shell svc data disable
"$adb" -s "$device" logcat -c
assert_launch offline
echo 'Offline cold launch passed with Wi-Fi and mobile data disabled.'

# Use a synthetic private plan on this disposable debug emulator. Do not start
# the Nearline Activity after reboot. This proves native delivery can happen
# without Qt and complements the separate C++ tests of projection mutations.
if [[ "${NEARLINE_TEST_ANDROID_ALARM:-}" == 1 ]]; then
    route="$(timeout 10 "$adb" -s "$device" shell run-as "$package" find files -name nearby-v1.json -type f | tr -d '\r')"
    if ! [[ "$route" =~ ^files/([a-zA-Z0-9._-]+/)*private-tasks/nearby-v1\.json$ ]]; then
        printf 'Expected one app-private task file, got: %s\n' "$route" >&2
        exit 1
    fi
    "$adb" -s "$device" shell input keyevent KEYCODE_HOME
    "$adb" -s "$device" shell am kill "$package"
    # am kill can leave this app alive when it is still foreground-service
    # eligible. On the disposable debug AVD only, terminate the exact app PID
    # as its own UID. Unlike force-stop this does not suppress boot broadcasts.
    for attempt in $(seq 1 10); do
        process_list="$(timeout 8 "$adb" -s "$device" shell ps -A -o PID,NAME | tr -d '\r')"
        launched_pid="$(awk -v app="$package" '$2 == app {print $1}' <<< "$process_list")"
        if [[ -z "$launched_pid" ]]; then break; fi
        if ! [[ "$launched_pid" =~ ^[0-9]+$ ]]; then
            echo "Ambiguous Nearline PID on disposable emulator." >&2
            exit 1
        fi
        if ! timeout 8 "$adb" -s "$device" shell run-as "$package" kill -TERM "$launched_pid"; then
            # The process can disappear between ps and kill.
            process_list="$(timeout 8 "$adb" -s "$device" shell ps -A -o PID,NAME | tr -d '\r')"
            if awk -v app="$package" -v pid="$launched_pid" '$1 == pid && $2 == app {found=1} END{exit !found}' <<< "$process_list"; then
                echo "Could not terminate the identified debug Nearline process." >&2
                exit 1
            fi
        fi
        sleep 1
    done
    if [[ -n "$launched_pid" ]]; then
        echo 'The Nearline process did not exit before seeding the reboot fixture.' >&2
        exit 1
    fi
    assert_alarm_permission
    package_state="$(timeout 10 "$adb" -s "$device" shell dumpsys package "$package")"
    if ! grep -Eq 'User 0:.*stopped=false' <<< "$package_state"; then
        echo "Android marked Nearline stopped before reboot; boot delivery cannot be tested." >&2
        exit 1
    fi
    synthetic_id=bbb27d7d-6605-4429-9366-368d1940d279
    now_s="$(timeout 10 "$adb" -s "$device" shell date +%s | tr -d '\r')"
    [[ "$now_s" =~ ^[0-9]{10}$ ]]
    due_ms="$(( now_s / 60 * 60000 - 60000 ))"
    printf '{"version":1,"replica":"04b9f1fc-75db-4fcc-a8bc-bd453b47f901","rows":[],"pendingSystemReminders":{"%s":%s}}\n' \
        "$synthetic_id" "$due_ms" |
        timeout 10 "$adb" -s "$device" shell -T "run-as $package sh -c 'cat > $route'"
    # Attest the test preconditions before reboot (no titles or real user data).
    timeout 10 "$adb" -s "$device" shell run-as "$package" cat "$route" |
        python3 -c 'import json,sys; assert json.load(sys.stdin)["pendingSystemReminders"] == {sys.argv[1]:int(sys.argv[2])}' "$synthetic_id" "$due_ms"
    timeout 10 "$adb" -s "$device" shell run-as "$package" cat shared_prefs/nearline-task-alarms.xml |
        python3 -c 'import sys,xml.etree.ElementTree as X; cfg={n.get("name"):n for n in X.parse(sys.stdin).getroot()}; assert cfg["enabled"].get("value")=="true"; assert cfg["path"].text.endswith("/"+sys.argv[1])' "$route"
    boot_count="$(timeout 8 "$adb" -s "$device" shell settings get global boot_count | tr -d '\r')"
    [[ "$boot_count" =~ ^[0-9]+$ ]]
    timeout 15 "$adb" -s "$device" reboot
    new_boot=false
    for attempt in $(seq 1 36); do
        observed_boot="$(timeout 5 "$adb" -s "$device" shell settings get global boot_count 2>/dev/null | tr -d '\r' || true)"
        if [[ "$observed_boot" =~ ^[0-9]+$ && "$observed_boot" -gt "$boot_count" &&
              "$(timeout 5 "$adb" -s "$device" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r' || true)" == 1 ]]; then
            new_boot=true
            break
        fi
        kill -0 "$emu"
        sleep 3
    done
    if [[ "$new_boot" != true ]]; then
        echo 'The emulator did not complete a new boot.' >&2
        exit 1
    fi
    # This disposable AVD has no PIN. Unlock its user normally without
    # launching Nearline or injecting a BOOT_COMPLETED broadcast.
    timeout 10 "$adb" -s "$device" shell wm dismiss-keyguard
    unlocked=false
    for attempt in $(seq 1 15); do
        user_state="$(timeout 8 "$adb" -s "$device" shell am get-started-user-state 0 | tr -d '\r' || true)"
        if [[ "$user_state" == RUNNING_UNLOCKED ]]; then unlocked=true; break; fi
        sleep 2
    done
    if [[ "$unlocked" != true ]]; then
        echo "Rebooted emulator user did not unlock (state: $user_state)." >&2
        exit 1
    fi
    assert_alarm_permission
    delivered=false
    for attempt in $(seq 1 45); do
        records="$(timeout 8 "$adb" -s "$device" shell dumpsys notification 2>/dev/null || true)"
        if grep -Eq '^[[:space:]]*NotificationRecord\(.*(pkg=com\.saeed\.nearlinechat.*id=7430\b|key=[0-9]+\|com\.saeed\.nearlinechat\|7430\|)' <<< "$records"; then
            delivered=true
            break
        fi
        sleep 2
    done
    if [[ "$delivered" != true ]]; then
        echo 'No Android-native To-do reminder appeared after reboot with Nearline closed.' >&2
        timeout 10 "$adb" -s "$device" logcat -b all -d -s 'NearlineTaskAlarm:V' 'AndroidRuntime:E' '*:S' >&2 || true
        timeout 10 "$adb" -s "$device" shell dumpsys activity broadcasts |
            grep -iE 'BOOT_COMPLETED|NearlineTaskAlarm' | tail -40 >&2 || true
        timeout 10 "$adb" -s "$device" shell run-as "$package" cat "$route" >&2 || true
        timeout 10 "$adb" -s "$device" shell dumpsys notification |
            grep -iE 'com\.saeed\.nearlinechat|nearline\.task-reminders' | tail -25 >&2 || true
        timeout 10 "$adb" -s "$device" shell run-as "$package" cat shared_prefs/nearline-task-alarm-delivered.xml >&2 || true
        exit 1
    fi
    timeout 10 "$adb" -s "$device" shell run-as "$package" cat shared_prefs/nearline-task-alarm-delivered.xml |
        python3 -c 'import sys,xml.etree.ElementTree as X; assert any(n.get("name")==sys.argv[1] and n.get("value")==sys.argv[2] for n in X.parse(sys.stdin).findall("long"))' "$synthetic_id" "$due_ms"
    activities="$(timeout 8 "$adb" -s "$device" shell dumpsys activity activities)"
    if grep -Eiq '(topResumedActivity|mResumedActivity).*com\.saeed\.nearlinechat' <<< "$activities"; then
        echo 'Reminder delivery unexpectedly launched the Nearline Activity.' >&2
        exit 1
    fi
    echo 'Android posted and recorded a synthetic To-do reminder after reboot with the Nearline Activity closed.'
fi
