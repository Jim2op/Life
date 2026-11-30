"""Fetches the CC0 fabric textures used by the procedural garments (sub-plan 01 M11).

Source: ambientCG (https://ambientcg.com), every asset CC0 1.0 Universal
(https://docs.ambientcg.com/license/, checked 2026-11-29). Downloads the 1K JPG zip of each material
listed below and keeps only the colour, normal (OpenGL convention) and roughness maps, in
data/source/fabrics/<AssetId>/ (git-ignored). Writes data/source/fabrics/MANIFEST.sha256 (one line
per file) so a re-fetch can be verified. Record of origin: data/source/LICENSES.md.

Usage: python -I tools/scripts/fetch_fabrics.py
Needs: Python 3.9+ (standard library only). Works on Windows and Linux.
Download approved by the user on 2026-11-29 (about 47 MB) and 2026-11-30 (six more, about 48 MB).
Assets already on disk are skipped.
"""
import hashlib
import io
import json
import os
import sys
import urllib.request
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DEST = os.path.join(ROOT, "data", "source", "fabrics")
API = "https://ambientcg.com/api/v2/full_json?id={id}&include=downloadData"
ASSETS = ["Fabric069", "Fabric019", "Fabric032", "Fabric070", "Fabric048", "Fabric082A",
          # 2026-11-30 (approved by the user, about 48 MB): leather (belt; black for shoes/jackets later),
          # dark and light-wash denim, smooth woven cotton, soft microfiber (swimwear)
          "Leather037", "Leather026", "Fabric003", "Fabric077", "Fabric036", "Fabric084"]
KEEP = ("_Color.jpg", "_NormalGL.jpg", "_Roughness.jpg")
UA = {"User-Agent": "kiln-asset-fetch"}


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120) as r:
        return r.read()


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    os.makedirs(DEST, exist_ok=True)
    total = 0
    for asset in ASSETS:
        if os.path.isdir(os.path.join(DEST, asset)) and len(os.listdir(os.path.join(DEST, asset))) >= len(KEEP):
            print(f"have {asset}", flush=True)
            continue
        meta = json.loads(get(API.format(id=asset)))
        found = [a for a in meta.get("foundAssets", []) if a.get("assetId") == asset]
        if not found:
            sys.exit(f"{asset}: not found in the ambientCG API")
        downloads = found[0]["downloadFolders"]["default"]["downloadFiletypeCategories"]["zip"]["downloads"]
        link = next((d for d in downloads if d["attribute"] == "1K-JPG"), None)
        if link is None:
            sys.exit(f"{asset}: no 1K-JPG download")
        print(f"download {asset} 1K-JPG ({link.get('size', 0) / 1e6:.1f} MB)", flush=True)
        data = get(link["downloadLink"])
        total += len(data)
        out = os.path.join(DEST, asset)
        os.makedirs(out, exist_ok=True)
        with zipfile.ZipFile(io.BytesIO(data)) as zf:
            for name in zf.namelist():
                base = os.path.basename(name)
                if not base or not base.endswith(KEEP) or base != name:  # flat files only, nothing nested
                    continue
                with open(os.path.join(out, base), "wb") as f:
                    f.write(zf.read(name))
    lines = []
    for folder, _, files in os.walk(DEST):
        for name in files:
            p = os.path.join(folder, name)
            rel = os.path.relpath(p, DEST).replace(os.sep, "/")
            if rel != "MANIFEST.sha256":
                lines.append(f"{sha256(p)}  {rel}")
    lines.sort(key=lambda l: l.split("  ", 1)[1])
    with open(os.path.join(DEST, "MANIFEST.sha256"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"downloaded {total / 1e6:.1f} MB; kept {len(lines)} files", flush=True)


if __name__ == "__main__":
    main()
