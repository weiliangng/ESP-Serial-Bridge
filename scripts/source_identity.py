"""Canonical source identity shared by the build and candidate packager."""
import hashlib
from pathlib import Path

NAMES = ("ESP-Serial-Bridge.ino", "config.h", "platformio.ini", "scv2_wireless.h",
         "scv2_protocol.h", "src/main.cpp", "scripts/build_metadata.py", "scripts/source_identity.py")


def source_identity(root):
    root = Path(root)
    digest = hashlib.sha256()
    for name in sorted(NAMES):
        digest.update(name.encode('utf-8') + b'\0')
        digest.update((root/name).read_bytes().replace(b'\r\n', b'\n') + b'\0')
    return digest.hexdigest()


if __name__ == '__main__':
    print(source_identity(Path(__file__).resolve().parents[1]))
