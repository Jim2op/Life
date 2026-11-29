"""Fetches the CC0 HDRIs used for the M9 lighting presets (sub-plan 01 M9: studio, daylight, night street).

Source: Poly Haven (https://polyhaven.com), every asset CC0 (https://polyhaven.com/license, checked
2026-11-29). Downloads each HDRI at 2K as Radiance .hdr into data/source/hdri/ (git-ignored), checks
the MD5 Poly Haven publishes, and writes data/source/hdri/MANIFEST.sha256. Record of origin:
data/source/LICENSES.md. Download approved by the user (about 19 MB).

Usage: python -I tools/scripts/fetch_hdris.py
Needs: Python 3.9+ (standard library only). Works on Windows and Linux.
"""
import hashlib
import json
import os
import sys
import urllib.request

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DEST = os.path.join(ROOT, "data", "source", "hdri")
HDRIS = {"studio": "studio_small_09", "daylight": "wide_street_01", "night": "hansaplatz"}
UA = {"User-Agent": "kiln-asset-fetch"}


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120) as r:
        return r.read()


def main():
    os.makedirs(DEST, exist_ok=True)
    lines = []
    for preset, asset in HDRIS.items():
        info = json.loads(get(f"https://api.polyhaven.com/files/{asset}"))["hdri"]["2k"]["hdr"]
        print(f"download {asset} ({preset}) {info['size'] / 1e6:.1f} MB", flush=True)
        data = get(info["url"])
        if hashlib.md5(data).hexdigest() != info.get("md5", ""):
            sys.exit(f"{asset}: MD5 mismatch")
        name = f"{asset}_2k.hdr"
        with open(os.path.join(DEST, name), "wb") as f:
            f.write(data)
        lines.append(f"{hashlib.sha256(data).hexdigest()}  {name}")
    lines.sort(key=lambda l: l.split("  ", 1)[1])
    with open(os.path.join(DEST, "MANIFEST.sha256"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"{len(lines)} HDRIs", flush=True)


if __name__ == "__main__":
    main()
