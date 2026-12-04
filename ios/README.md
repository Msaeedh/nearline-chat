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

- A real-device build needs an iOS signing team and provisioning. TestFlight, App Store, and distribution to other devices are separate steps. No personal signing keys or team details are included.
- Allow **Local Network** to connect to private Wi-Fi addresses and use Nearby. The Nearby discovery transport sends UDP broadcast packets. For a real device, Apple requires approval of the [multicast networking entitlement](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.networking.multicast). Set `NEARLINE_IOS_MULTICAST=ON` only when the signing profile includes that capability. Internet rooms do not rely on broadcast discovery.
- Enable the microphone for voice notes and speaking in a room call, and enable the camera if using the live QR scanner. Denying microphone access permits listen-only calling; enable it in Settings before rejoining to speak.
- Device-hosted rooms and active calls are foreground-only on iOS; do not rely on background hosting. Internet rooms still use a reachable HTTPS relay.
- The simulator startup gate does not verify physical microphone routing, camera scanning, Nearby discovery, App Store distribution, or hosting in the background. Test those separately on a signed physical build.
