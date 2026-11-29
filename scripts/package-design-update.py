#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Package only generated, editable offline PPT templates, never app binaries."""
import argparse
import csv
import json
import stat
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

def package(root, output):
    root = root.resolve(strict=True)
    if json.loads((root / "manifest.json").read_text(encoding="utf-8-sig"))["id"] != "ppt-offline-design":
        raise ValueError("unexpected library identity")
    catalog = root / "00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv"
    with catalog.open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.reader(stream))
    if len(rows) < 2:
        raise ValueError("empty template catalog")
    files = sorted(p for p in root.rglob("*") if p.is_file())
    total = 0
    names = set()
    for p in files:
        name = p.relative_to(root).as_posix()
        if p.is_symlink() or any(parent.is_symlink() for parent in p.parents if parent != root and root in parent.parents):
            raise ValueError("symlink in template pack")
        if p.suffix.lower() not in {".json", ".csv", ".pptx", ".png"} or name.casefold() in names:
            raise ValueError("unexpected template content: " + name)
        names.add(name.casefold())
        total += p.stat().st_size
    if total > 64 * 1024 * 1024 or len(files) > 256:
        raise ValueError("template pack too large")
    for row in rows[1:]:
        if len(row) < 5 or row[0].casefold() not in names or not row[0].lower().endswith(".pptx"):
            raise ValueError("missing PPTX in catalog")
    output.parent.mkdir(parents=True, exist_ok=True)
    temp = output.with_suffix(".tmp")
    try:
        with ZipFile(temp, "w", ZIP_DEFLATED, compresslevel=6) as z:
            for p in files:
                z.write(p, p.relative_to(root).as_posix())
        with ZipFile(temp) as z:
            if z.testzip() or {n.casefold() for n in z.namelist()} != names:
                raise ValueError("package verification failed")
        temp.replace(output)
    finally:
        temp.unlink(missing_ok=True)
    print("PASS independent PPT template pack:", output)

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root", type=Path)
    p.add_argument("output", type=Path)
    a = p.parse_args()
    package(a.root, a.output)
