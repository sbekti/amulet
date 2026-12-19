"""Create a device credential and a dedicated TLS certificate for a private LAN."""
import argparse
import ipaddress
import json
import os
from pathlib import Path
import secrets
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("address", type=ipaddress.IPv4Address)
parser.add_argument("--config", type=Path, default=Path.home() / ".config/muse-gadgets/usage")
args = parser.parse_args()
if not args.address.is_private or args.address.is_unspecified:
    parser.error("use a private LAN address")
os.umask(0o077)
path = args.config
path.mkdir(parents=True, exist_ok=False)
host = str(args.address)
subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                "-nodes", "-days", "365", "-subj", f"/CN={host}", "-addext", f"subjectAltName=IP:{host}",
                "-keyout", "key.pem", "-out", "cert.pem"], cwd=path, check=True)
token = secrets.token_hex(32)
(path / "token").write_text(token)
(path / "usage_config.h").write_text(
    f'#define USAGE_URL "https://{host}:8443/v1/usage"\n'
    f'#define USAGE_AUTH "Bearer {token}"\n'
    f'#define USAGE_CERT {json.dumps((path / "cert.pem").read_text())}\n')
