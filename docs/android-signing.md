# Set up permanent Android release signing

Android permits an in-place update when the new APK uses the same package ID and signing certificate, and a compatible version code. Nearline keeps package ID `com.saeed.nearlinechat` and increases the version code with each release. The 0.x preview APKs use CI debug signing, not the release certificate. If Android refuses an upgrade because the signatures differ, switching from a preview requires uninstalling it once; that removes the local profile, chats, and app-managed files. Save important files outside the app first. Later APKs signed with the same permanent key install over the existing app.

## One-time setup for the repository owner

On your own computer, install [GitHub CLI](https://cli.github.com/), Python 3.10+ and a JDK (Java 17 is supported). Open a terminal in a fresh checkout of [Msaeedh/nearline-chat](https://github.com/Msaeedh/nearline-chat) or unzip the current source, then run:

```sh
gh auth login --hostname github.com
python packaging/setup_android_signing.py
```

On Windows use `py -3 packaging/setup_android_signing.py` if `python` is not available. Choose **Login with a web browser** when GitHub CLI asks how to authenticate. The setup script verifies repository admin access, prompts for a strong keystore password without echoing it, and creates a PKCS#12 key at `~/.nearline-signing/nearline-release.p12`. It uploads the keystore and passphrase through GitHub CLI as encrypted repository secrets and registers only the public certificate fingerprint as a repository variable.

**Back up the keystore and password securely.** Do not paste either into chat, upload them as artifacts, or commit them. Never create a new key for routine updates. If you need to repeat setup, use the same local keystore; the script refuses to replace a pinned signing certificate.

The repository uses these [GitHub Actions settings](https://github.com/Msaeedh/nearline-chat/settings/secrets/actions):

- Secret `NEARLINE_ANDROID_KEYSTORE_B64`: base64 of the password-protected PKCS#12, alias `nearline-release`.
- Secret `NEARLINE_ANDROID_KEYSTORE_PASSWORD`: the same keystore and key password.
- Variable `NEARLINE_ANDROID_CERT_SHA256`: the SHA-256 fingerprint of the public certificate, 64 hex digits, without colons.

The workflow verifies the signed APK against that public fingerprint and won't publish a debug-signed fallback. Before trusting GitHub with a release key, keep write/workflow access limited to maintainers you trust.

## Publish the first signed release

After the secrets are set, open [Actions → Package Nearline Chat](https://github.com/Msaeedh/nearline-chat/actions/workflows/release.yml), choose **Run workflow** from `master`, and enable **Publish**. Releases use the version in `packaging/release-version.txt`. In the stable channel, a version bump on `master` starts a candidate build and does not publish or create a release tag. An explicit **Publish** run from `master`, or a matching release tag push, starts the stable release. A manual run without **Publish** also only produces test artifacts. The publication job requires Windows testing and startup, the pinned Android certificate, and a successful emulator launch of the exact signed APK.

Download the APK from [Releases](https://github.com/Msaeedh/nearline-chat/releases/latest), not from unsigned or debug workflow artifacts. If you already have the first permanently signed Nearline installed, open and install the new APK directly. Android may still ask you to confirm installation from outside the Play Store; it no longer needs the previous app removed for a routine upgrade.
