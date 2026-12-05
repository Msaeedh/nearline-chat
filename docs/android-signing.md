# Set up permanent Android release signing

> Permanent signing is not enabled for Nearline's current releases. The following steps are retained as a maintainer reference only; the active release workflow does not use these credentials.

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

## If permanent signing is enabled in the future

Reintroduce a separate signed-package gate deliberately. Verify the pinned certificate and install and launch the exact signed APK before distribution. Do not mix debug and permanent APKs under the same advertised upgrade path.
