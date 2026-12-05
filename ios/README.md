# Nearline Chat for iOS

The same Nearline source builds as an iPhone/iPad app. The GitHub workflow **Nearline iOS Simulator Preview** creates an unsigned x86_64 simulator app, installs and launches it on an iPhone simulator, and uploads a screenshot and a simulator ZIP. The ZIP does **not** install on a real iPhone.

## Build a simulator copy

On an Intel Mac with Xcode and the Qt 6.8.3 iOS kit (including Qt Multimedia):

```sh
/path/to/Qt/6.8.3/ios/bin/qt-cmake -S . -B build-ios -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphonesimulator \
  -DCMAKE_OSX_ARCHITECTURES=x86_64 -DBUILD_TESTING=OFF \
  -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO
cmake --build build-ios --config Release --target NearlineChat -- -sdk iphonesimulator CODE_SIGNING_ALLOWED=NO
xcrun simctl install booted build-ios/Release-iphonesimulator/NearlineChat.app
xcrun simctl launch booted com.saeed.nearlinechat
```

Qt 6.8's simulator libraries are x86_64. Apple Silicon needs a compatible Rosetta simulator destination for this kit. See [Qt for iOS](https://doc.qt.io/qt-6.8/ios.html).

## Physical devices and platform differences

- A real-device build needs an Apple team, a matching bundle ID and a development provisioning profile. For your own iPhone, sign in to Xcode with your Apple Account, connect and trust the iPhone, enable Developer Mode if Xcode asks, and select your team under **Signing & Capabilities**. See [running on physical devices](https://developer.apple.com/documentation/xcode/running-your-app-on-simulated-or-physical-devices).
- Allow **Local Network** to connect to private Wi-Fi addresses and use Nearby. The Nearby discovery transport sends UDP broadcast packets. For a real device, Apple requires approval of the [multicast networking entitlement](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.networking.multicast). Set `NEARLINE_IOS_MULTICAST=ON` only when the signing profile includes that capability. Internet rooms do not rely on broadcast discovery.
- Enable the microphone for voice notes and speaking in a room call, and enable the camera if using the live QR scanner. Denying microphone access permits listen-only calling. Use **Open microphone settings** if prompted; after enabling access, retry the note or rejoin the call.
- Device-hosted rooms and active calls are foreground-only on iOS; do not rely on background hosting. Internet rooms still use a reachable HTTPS relay.
- The simulator startup gate does not verify physical microphone routing, camera scanning, Nearby discovery, App Store distribution, or hosting in the background. Test those separately on a signed physical build.

### Prepare a development build for an iPhone

On a Mac with Xcode and the Qt iOS kit, generate a device project, not the simulator project above. Use the existing bundle ID only if your team controls it; otherwise set an identifier your team can provision.

```sh
/path/to/Qt/6.8.3/ios/bin/qt-cmake -S . -B build-ios-device -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DBUILD_TESTING=OFF \
  -DNEARLINE_IOS_BUNDLE_ID=com.example.nearline
open build-ios-device/NearlineChat.xcodeproj
```

In Xcode choose your team and connected iPhone, then run the app. You can optionally supply your team ID at configuration time with `-DNEARLINE_IOS_TEAM=YOUR_TEAM_ID`. Leave `NEARLINE_IOS_MULTICAST` off until Apple has approved that entitlement for the team and the matching profile contains it. With Local Network permission, a numeric private-IP invitation uses unicast; without the multicast entitlement, do not claim that automatic Nearby discovery works on hardware. See [Apple's local network privacy notes](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy).

For distribution to testers, use an Apple Developer Program team and choose TestFlight or an appropriately provisioned [ad hoc build](https://developer.apple.com/help/account/provisioning-profiles/create-an-ad-hoc-provisioning-profile). TestFlight and App Store distribution require [App Store Connect setup](https://developer.apple.com/documentation/xcode/distributing-your-app-for-beta-testing-and-releases/); the simulator ZIP is not a substitute. Keep account credentials, certificates and private keys with the team.

### Device acceptance checklist

- On a fresh install, allow **Local Network** and verify a local invitation and both directions of file transfer on trusted Wi-Fi. Repeat with access denied, then enabled in system Settings. With an approved multicast entitlement, verify Nearby separately on at least two real devices.
- Exercise microphone grant, denial and recovery in system Settings for a direct voice note, a room voice note and speaking in direct and group calls. Verify denied callers can still listen. Try receiving audio with the phone's speaker and a headset.
- Open a QR invite using the camera and by importing an image, join the correct room, and copy/share a fixture invite without exposing a real room key.
- Verify that bringing the app to the background stops iOS-hosted rooms and active calls. Remind testers that hosting must be restarted when necessary.
