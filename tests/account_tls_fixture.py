"""Ephemeral trusted-HTTPS fixture for the real AccountClient integration test."""
import importlib.util
import pathlib
import ssl
import subprocess
import sys
import tempfile
import time


def main():
    source, openssl, parent = sys.argv[1:]
    spec = importlib.util.spec_from_file_location("nearline_account_service", source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    with tempfile.TemporaryDirectory(prefix="nearline-account-tls-", dir=parent) as directory:
        root = pathlib.Path(directory)
        key = root / "certificate.key"
        cert = root / "certificate.pem"
        subprocess.run(
            [openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-sha256",
             "-days", "1", "-subj", "/CN=localhost", "-addext",
             "subjectAltName=DNS:localhost,IP:127.0.0.1",
             "-keyout", str(key), "-out", str(cert)],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=15,
        )
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.minimum_version = ssl.TLSVersion.TLSv1_2
        tls.load_cert_chain(cert, key)

        class TlsServer(module.AccountServer):
            def get_request(self):
                sock, address = super().get_request()
                try:
                    sock.settimeout(4)
                    return tls.wrap_socket(sock, server_side=True), address
                except OSError:
                    sock.close()
                    raise

        # Test-only virtual time. The fixture shares this local file with
        # its test process; the account API cannot modify the clock.
        clock_file = pathlib.Path(parent) / "account-test-clock"
        def clock():
            try:
                offset = int(clock_file.read_text(encoding="ascii"))
            except (OSError, ValueError):
                offset = 0
            return time.time() + offset

        with TlsServer(("127.0.0.1", 0), module.AccountService(root / "accounts.sqlite3", clock=clock)) as server:
            print(server.server_address[1], flush=True)
            print(cert, flush=True)
            server.serve_forever()


if __name__ == "__main__":
    main()
