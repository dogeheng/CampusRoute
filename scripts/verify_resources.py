#!/usr/bin/env python3
"""Verify locally restored reference files against the committed catalog."""

import hashlib
import json
from pathlib import Path
import sys


def main() -> int:
    root = Path(__file__).resolve().parents[1]
    manifest = json.loads((root / "data/sources/manifest.json").read_text())
    checked = missing = mismatched = 0
    for item in manifest["resources"]:
        relative = item.get("local_file")
        expected = item.get("sha256")
        if not relative or not expected:
            continue
        path = (root / relative).resolve()
        if not path.is_relative_to(root):
            print(f"Invalid resource path: {item['id']}", file=sys.stderr)
            return 2
        if not path.is_file():
            print(f"Missing: {relative}")
            missing += 1
            continue
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        if digest != expected:
            print(f"Checksum mismatch: {relative}")
            mismatched += 1
        else:
            checked += 1
    print(f"Verified: {checked}; missing: {missing}; mismatched: {mismatched}")
    return 1 if missing or mismatched else 0


if __name__ == "__main__":
    raise SystemExit(main())
