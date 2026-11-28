"""Fetches the CC0 MakeHuman assets the character pipeline is built on (sub-plan 01, M3/M8).

Downloads DATA ONLY (no GPL code) into data/source/makehuman/ (git-ignored):
  mpfb2_data/      MPFB2 v2.0.18 `src/mpfb/data/` (base mesh, morph targets, rigs, poses,
                   expressions, textures, UV layers, mesh metadata). Licence: CC0, per section C
                   of https://github.com/makehumancommunity/mpfb2/blob/v2.0.18/LICENSE.md
  system_assets/   "MakeHuman system assets" pack (eyes, eyebrows, eyelashes, teeth, tongue,
                   skins, hair, proxies, basic clothes). Licence: CC0, per
                   https://static.makehumancommunity.org/assets/assetpacks/makehuman_system_assets.html
Writes data/source/makehuman/MANIFEST.sha256 (one line per file) so a re-fetch can be verified.
Record of origin: data/source/LICENSES.md.

Usage: python -I tools/scripts/fetch_makehuman.py [--skip-mpfb] [--skip-assets]
Needs: git, Python 3.9+ (standard library only). Works on Windows and Linux.
"""
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DEST = os.path.join(ROOT, "data", "source", "makehuman")
MPFB_REPO = "https://github.com/makehumancommunity/mpfb2.git"
MPFB_TAG = "v2.0.18"
ASSETS_URLS = [
    "https://files.makehumancommunity.org/asset_packs/makehuman_system_assets/makehuman_system_assets_cc0.zip",
    "https://files2.makehumancommunity.org/asset_packs/makehuman_system_assets/makehuman_system_assets_cc0.zip",
]


def run(args, cwd=None):
    print("+", " ".join(args), flush=True)
    subprocess.run(args, cwd=cwd, check=True)


def fetch_mpfb(tmp):
    repo = os.path.join(tmp, "mpfb2")
    run(["git", "clone", "--depth", "1", "--branch", MPFB_TAG, "--filter=blob:none", "--sparse", "--no-checkout", MPFB_REPO, repo])
    run(["git", "sparse-checkout", "set", "--no-cone", "/src/mpfb/data/", "/LICENSE.md", "/LICENSE.ASSETS.md"], cwd=repo)
    run(["git", "checkout", MPFB_TAG], cwd=repo)
    out = os.path.join(DEST, "mpfb2_data")
    if os.path.exists(out):
        shutil.rmtree(out)
    shutil.copytree(os.path.join(repo, "src", "mpfb", "data"), out)
    for name in ("LICENSE.md", "LICENSE.ASSETS.md"):
        shutil.copy2(os.path.join(repo, name), os.path.join(out, "MPFB_" + name))


def safe_extract(zf, out):
    base = os.path.realpath(out)
    for info in zf.infolist():
        target = os.path.realpath(os.path.join(out, info.filename))
        if not (target == base or target.startswith(base + os.sep)):
            raise RuntimeError(f"zip entry escapes the folder: {info.filename}")
    zf.extractall(out)


def fetch_assets(tmp):
    path = os.path.join(tmp, "makehuman_system_assets_cc0.zip")
    for url in ASSETS_URLS:
        try:
            print("download", url, flush=True)
            with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "kiln-asset-fetch"}), timeout=120) as r, open(path, "wb") as f:
                shutil.copyfileobj(r, f, 1 << 20)
            break
        except OSError as e:
            print("  failed:", e, flush=True)
    else:
        raise RuntimeError("all mirrors failed")
    print(f"  {os.path.getsize(path) / 1e6:.1f} MB, sha256 {sha256(path)}", flush=True)
    out = os.path.join(DEST, "system_assets")
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)
    with zipfile.ZipFile(path) as zf:
        safe_extract(zf, out)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def write_manifest():
    lines = []
    for folder, _, files in os.walk(DEST):
        for name in files:
            p = os.path.join(folder, name)
            rel = os.path.relpath(p, DEST).replace(os.sep, "/")
            if rel == "MANIFEST.sha256":
                continue
            lines.append(f"{sha256(p)}  {rel}")
    lines.sort(key=lambda l: l.split("  ", 1)[1])
    with open(os.path.join(DEST, "MANIFEST.sha256"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"manifest: {len(lines)} files", flush=True)


def main():
    os.makedirs(DEST, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="kiln_mh_") as tmp:
        if "--skip-mpfb" not in sys.argv:
            fetch_mpfb(tmp)
        if "--skip-assets" not in sys.argv:
            fetch_assets(tmp)
    write_manifest()


if __name__ == "__main__":
    main()
