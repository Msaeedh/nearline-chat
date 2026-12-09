# Nearline Android projection backend integration

The standalone backend is **view-only**. The project still needs its authenticated LAN transport and Device Connections UI before it can expose this feature. Enabling this class does not implement full control.

## Android manifest additions

Add the following to the application manifest:

    <uses-permission android:name="android.permission.FOREGROUND_SERVICE_MEDIA_PROJECTION" />

Inside application add:

    <service android:name="com.saeed.nearlinechat.NearlineProjection"
             android:exported="false"
             android:foregroundServiceType="mediaProjection"
             android:stopWithTask="true" />

Keep the existing foreground-service and notification permissions. If Android notifications are disabled, the backend refuses to start rather than hiding the Stop affordance.

## Android Activity and authenticated session

Wire the existing NearlineActivity.onActivityResult before other request code handlers:

    if (NearlineProjection.handleResult(this, requestCode, resultCode, data)) return;

Preserve the Activity superclass result-handling conventions already used by the app. A call to NearlineProjection.request(activity, sessionId) is made **only** on the Android UI thread and in consequence of a local, prominent Approve action identifying the verified peer. It starts the separate Android consent dialog. Session ID must be positive and unique for the process lifetime; use an internal monotonic ID rather than an untrusted ID supplied by the peer. The ID is not a network credential. Never call request from a received packet or automatically retry denied permissions.

On the authenticated C++ session call state(long): 0 = denied/ended, 1 = consent/start pending, 2 = sharing. In state 2, takeFrame(Context,long) retrieves/consumes the most recent JPEG or null, never more than 768 KiB. Only one frame is retained in RAM. Polling should be paced and the sender's network queue bounded; drop stale frames rather than queueing them. Do not retain, log, or send frames after either side ends the session. Call stop(Context,long) on disconnect, account unlink/removal, permission revocation, timeout, application quit or user Stop. A new approved session needs a new Android consent result. Do not call stop after requesting a new session with a reused ID.

## Verification required on real Android

* Consent dismissal and lock during approval must not start capture.
* A fresh accepted system prompt must start only one virtual display. Verify UI/foreground notification and Stop action.
* Verify portrait, landscape, apps using FLAG_SECURE, and Android 14+ single-app capture with visible letterboxing. This backend currently uses fixed capture size for the session; resizing is not a control-coordinate contract.
* Lock, screen-off, the Android system stop action, app Stop, connection loss, and unpair must stop the session and remove the foreground indicator.
* Repeated starts need a fresh confirmation. Ensure no transfer begins if notifications are disabled.
* Control is not included. Before considering an accessibility backend, verify per-session local consent, active app/secure-surface boundaries, viewport mapping, lock/disconnect cleanup, and policy constraints, using real Android devices.

## Optional input and separate lock integration

The input adapter is deliberately scoped, not full device control. On Android,
the user must independently turn on the Nearline Accessibility service in
system Settings. Do not open Settings unless locally requested. Explain why
the system lists gesture and window capabilities, the exact locally approved
app surface limitation, and the five-minute lifetime. Remote permission dialog
automation, password typing, global keyboard input, and system app control
are not implemented and must not be added as fallback.

If integrating, add only this service registration inside the application:

    <service android:name="com.saeed.nearlinechat.NearlineApprovedInput"
             android:label="Nearline approved input"
             android:permission="android.permission.BIND_ACCESSIBILITY_SERVICE"
             android:exported="true">
        <intent-filter>
            <action android:name="android.accessibilityservice.AccessibilityService" />
        </intent-filter>
        <meta-data android:name="android.accessibilityservice"
                   android:resource="@xml/nearline_approved_input" />
    </service>

The binding permission is required and restricts system service binding. No
client can directly bind to this accessibility implementation. Verify all app
store policy requirements before distributing with the Accessibility service.

- `NearlineProjection.request(Activity,long,true)` asks Android for full-display
  sharing. Android still requires the separate capture consent. The
  controllable session must have `fullDisplayActive(long)` true.
- `NearlineApprovedInput.enabled()` reports Android's service binding.
  `grant(Activity,long,String,int)` is local UI only. Its exact allowed app
  package must be the one selected on the Android device, not from any peer
  request. It rejects the Nearline app and system/updated-system apps. Rotation
  is the device rotation value observed at the initial frame.
- `command(long,int,int,int,int,int,int)` queues one validated action: TAP=1,
  SWIPE=2, BACK=3, HOME=4. Coordinates are physical screen pixels after mapping
  the approved full projection; no forwarding when scale/rotation is uncertain.
  Input accepts only the chosen active application window and rejects known
  password fields, other packages, system windows, lock, and rotation changes.
  True means queued, not performed. A route must not claim text/keyboard or
  arbitrary device control from this method.
- `revoke(long)` on disconnect, stop, unlink, remote revocation, or local state
  change. Do not renew automatically. Some hardware may continue the already
  dispatched bounded short gesture while Android finishes it.
- `lockStatus(Context)`: -1 unknown, 0 unlocked, 1 locked. Android lock requests
  can use a separate `grantRemoteLock(Activity,long)` called only from the local
  confirmation UI followed by one `requestRemoteLock(long)` on the same
  authenticated session within 30 seconds. Verify lock status independently;
  request true indicates queued, not locked. This is not a permanent permission
  setting or remote unlock.
