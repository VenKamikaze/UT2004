"""Writes files.json, the list of a folder of game content that a web page downloads (content in Emscripten/config.js)."""

import argparse
import hashlib
import json
from pathlib import Path

# The page and the engine look the folders up by these names. Emscripten/index.html has the same list.
FOLDERS = ["Animations", "Maps", "Music", "Sounds", "StaticMeshes", "Textures"]


def entry(root, path):
    with path.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    return {"path": path.relative_to(root).as_posix(), "size": path.stat().st_size, "hash": digest[:16]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help=f"holds {', '.join(FOLDERS)}")
    root = parser.parse_args().folder
    missing = [name for name in FOLDERS if not (root / name).is_dir()]
    if missing:
        parser.error(f"{root} has no {', '.join(missing)}")
    files = sorted(p for name in FOLDERS for p in (root / name).rglob("*") if p.is_file() and not p.name.startswith("."))
    entries = [entry(root, p) for p in files]
    # Replaced in one step, a page may be reading it
    part = root / "files.json.part"
    part.write_text(json.dumps(entries), encoding="utf-8")
    part.replace(root / "files.json")
    print(f"{root / 'files.json'}: {len(entries)} files, {sum(e['size'] for e in entries) / 2**30:.1f} GB")


if __name__ == "__main__":
    main()
