"""Fetch reproducible public reader inputs, never console data."""
import hashlib
import json
from pathlib import Path
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
lock = json.loads((ROOT / "scripts/reader-dependencies.json").read_text())
target = ROOT / "vendor/trofy-reader"
target.mkdir(parents=True, exist_ok=True)
urls = {
    "stb_image_write.h": lock["stbImage"]["url"].replace("stb_image.h","stb_image_write.h"),
    "stb_image.h": lock["stbImage"]["url"],
    "json.hpp": lock["json"]["url"],
    "JSON-LICENSE": "https://raw.githubusercontent.com/nlohmann/json/v3.12.0/LICENSE.MIT",
    "sqlite.zip": lock["sqlite"]["url"],
    **{name: f'https://raw.githubusercontent.com/B-Con/crypto-algorithms/{lock["sha256"]["commit"]}/{name}'
       for name in ("sha256.c", "sha256.h", "README.md")},
}
# Offline builds may already contain the exact, separately pinned amalgamation.
# Verify both files below even when the distribution zip is absent.
have_sqlite = all((target / name).is_file() for name in ("sqlite3.c", "sqlite3.h"))
for name, url in urls.items():
    if name == "sqlite.zip" and have_sqlite and not (target / name).exists():
        continue
    path = target / name
    if not path.exists():
        raw = urllib.request.urlopen(url, timeout=30).read()
        if hashlib.sha256(raw).hexdigest() != lock["files_sha256"][name]:
            raise RuntimeError("Dependency hash mismatch: " + name)
        path.write_bytes(raw)
    if hashlib.sha256(path.read_bytes()).hexdigest() != lock["files_sha256"][name]:
        raise RuntimeError("Dependency changed: " + name)
for name in ("sqlite3.c", "sqlite3.h"):
    path = target / name
    if not path.exists():
        with zipfile.ZipFile(target / "sqlite.zip") as archive:
            entry = next(n for n in archive.namelist() if n.endswith("/" + name))
            raw = archive.read(entry)
            if hashlib.sha256(raw).hexdigest() != lock["files_sha256"][name]:
                raise RuntimeError("Extracted dependency hash mismatch")
            path.write_bytes(raw)
    if hashlib.sha256(path.read_bytes()).hexdigest() != lock["files_sha256"][name]:
        raise RuntimeError("Dependency changed: " + name)
print("Reader dependencies verified")
