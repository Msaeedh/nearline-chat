#!/usr/bin/env python3
"""One-time owner setup for comparable, signed Nearline Android releases."""

from argparse import ArgumentParser
import base64
import getpass
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

REPO = "Msaeedh/nearline-chat"
ALIAS = "nearline-release"
PASSWORD_ENV = "NEARLINE_LOCAL_KEY_PASSWORD"
FINGERPRINT = "NEARLINE_ANDROID_CERT_SHA256"


class SetupError(Exception):
    pass


def call(args, *, label, data=None, env=None):
    try:
        # Never pass the password or base64 keystore as command arguments.
        return subprocess.run(
            args, input=data, capture_output=True, check=True, env=env, timeout=90
        ).stdout
    except (OSError, subprocess.SubprocessError) as error:
        raise SetupError(label) from error


def github(path):
    return json.loads(call(["gh", "api", path], label=f"Could not read GitHub settings ({path})."))


def keytool(path, args, pw):
    env = dict(os.environ, **{PASSWORD_ENV: pw})
    return call(
        ["keytool", *args, "-alias", ALIAS, "-keyStore", str(path),
         "-storetype", "PKCS12", "-storepass:env", PASSWORD_ENV],
        label="Java keytool failed. Check your Java installation and keystore password.",
        env=env,
    )


def certificate_digest(path, password):
    der = keytool(path, ["-exportcert"], password)
    if not der or der[0] != 0x30:
        raise SetupError("Could not read the public certificate from the keystore.")
    return hashlib.sha256(der).hexdigest()


def create_key(path, password):
    # Generate privately in the same directory, then claim the target without overwriting.
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="nearline-key-", dir=path.parent) as tmp:
        staged = Path(tmp, "signer.p12")
        keytool(staged, [
            "-genkeypair", "-noprompt", "-keyalg", "RSA", "-keysize", "3072",
            "-sigalg", "SHA256withRSA", "-validity", "10000", "-dname", "CN=Nearline Chat",
        ], password)
        try:
            target = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        except FileExistsError as error:
            raise SetupError("A keystore already exists. Nothing was overwritten.") from error
        try:
            with os.fdopen(target, "wb") as stream:
                stream.write(staged.read_bytes())
        except OSError:
            path.unlink(missing_ok=True)
            raise


def configure(path):
    for tool in ("gh", "keytool"):
        if not shutil.which(tool):
            raise SetupError(f"Install {tool} and make it available on PATH first.")
    call(["gh", "auth", "status", "--hostname", "github.com"],
         label="Sign in to GitHub first: gh auth login --hostname github.com")
    repo_meta = github(f"repos/{REPO}")
    if repo_meta.get("full_name", "").lower() != REPO.lower():
        raise SetupError(f"The GitHub repository was not verified as {REPO}.")
    if not repo_meta.get("permissions", {}).get("admin"):
        raise SetupError(f"Your GitHub account needs admin access on {REPO}.")
    target = f"repos/{REPO}/actions/variables?per_page=100"
    variables = github(target)
    if variables.get("total_count", 0) > 100:
        raise SetupError("Too many repository variables; check the current signing fingerprint manually.")
    pinned = next((v.get("value", "") for v in variables.get("variables", [])
                   if v.get("name") == FINGERPRINT), "")
    if pinned and not re.fullmatch(r"[a-fA-F0-9]{64}", pinned):
        raise SetupError("The existing signing fingerprint is malformed. It was not changed.")

    path = path.expanduser().absolute()
    if path.is_symlink() or (path.exists() and not path.is_file()):
        raise SetupError("The keystore path must be a regular file, not a symlink.")
    if pinned and not path.is_file():
        raise SetupError("A certificate is already pinned. Restore its original keystore; do not generate a replacement.")

    password = getpass.getpass("Nearline keystore password (input hidden): ")
    if len(password) < 12:
        raise SetupError("Use a strong keystore password of at least 12 characters.")
    if not path.exists():
        if password != getpass.getpass("Confirm the new keystore password: "):
            raise SetupError("Passwords did not match; no key was generated.")
        create_key(path, password)
    signer = certificate_digest(path, password)
    if pinned and pinned.lower() != signer:
        raise SetupError("This key does not match the pinned signing certificate; nothing was uploaded.")

    # Confirm the protected path is writable before changing repository configuration.
    keystore = path.read_bytes()
    if not keystore or len(keystore) > 32_000:
        raise SetupError("The PKCS#12 keystore is missing or unexpectedly large.")
    secrets = {
        "NEARLINE_ANDROID_KEYSTORE_B64": base64.b64encode(keystore),
        "NEARLINE_ANDROID_KEYSTORE_PASSWORD": password.encode("utf-8"),
    }
    for name, value in secrets.items():
        call(["gh", "secret", "set", name, "--repo", REPO],
             data=value, label=f"Could not store {name}. Safely retry with the same local keystore.")
    if not pinned:
        # POST creates, never replaces an existing variable (including a concurrent change).
        call(["gh", "api", "--method", "POST", f"repos/{REPO}/actions/variables",
              "-f", f"name={FINGERPRINT}", "-f", f"value={signer}"],
             label="Could not pin the certificate. Inspect the repo variable and retry with the same key.")
    print(f"Signing configured for {REPO}. Public certificate SHA-256: {signer}")
    print(f"Keep a secure backup of {path} and its password. Do not send or commit either.")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--keystore", type=Path,
                        default=Path.home() / ".nearline-signing" / "nearline-release.p12")
    args = parser.parse_args()
    try:
        configure(args.keystore)
    except (SetupError, OSError, ValueError) as error:
        print(f"Setup stopped: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
