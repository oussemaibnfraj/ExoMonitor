"""Create and verify the dashboard password independently of the API token."""

from getpass import getpass
import hashlib
import os
from pathlib import Path
import secrets
import sys
from tempfile import NamedTemporaryFile


def derive(password, salt):
    return hashlib.scrypt(password, salt=salt, n=2**15, r=8, p=3,
                          maxmem=64 * 1024**2, dklen=32)


def encode(password):
    salt = secrets.token_bytes(16)
    return (salt + derive(password.encode(), salt)).hex()


def verify(password, record):
    raw = bytes.fromhex(record)
    return len(raw) == 48 and secrets.compare_digest(derive(password, raw[:16]), raw[16:])


def prompt_password():
    while True:
        password = getpass("New dashboard password (7–128 characters): ")
        if not 7 <= len(password) <= 128 or not password.strip():
            print("Use 7–128 characters, including at least one non-space character.")
        elif password != getpass("Confirm dashboard password: "):
            print("Passwords did not match. Try again.")
        else:
            return password


if __name__ == "__main__":
    path = Path("/etc/exomonitor/password")
    if sys.argv[1:] == ["--init"] and path.exists():
        sys.exit(0)
    if os.geteuid() != 0 or not sys.stdin.isatty():
        sys.exit("Run with sudo in an interactive Pi terminal.")
    record = encode(prompt_password())
    with NamedTemporaryFile(mode="w", dir=path.parent, delete=False) as temp:
        temp.write(record)
    os.replace(temp.name, path)
    print("Password saved. It takes effect when exomonitor-api starts.")
