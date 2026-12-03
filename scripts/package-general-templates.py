#!/usr/bin/env python3
"""Package the existing general library without bundling app binaries."""
import argparse, csv, hashlib, json, os, tempfile
from pathlib import Path, PurePosixPath
from zipfile import ZipFile, ZIP_DEFLATED

CAT = "00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv"
SRC = "00_HUONG_DAN_VA_DANH_MUC/NGUON_THAM_KHAO_CHINH_THUC.csv"
def pack(root, out):
    root = root.resolve(strict=True)
    if out.exists() or out.suffix.lower() != ".zip":
        raise ValueError("Choose a new ZIP file")
    manifest = json.loads((root/"manifest.json").read_text(encoding="utf-8-sig"))
    if manifest["id"] != "thu-vien-bieu-mau":
        raise ValueError("Wrong library identity")
    with (root/CAT).open(encoding="utf-8-sig", newline="") as f:
        rows = list(csv.reader(f))[1:]
    if not 150 <= len(rows) <= 2990:
        raise ValueError("Incomplete library")
    names = ["manifest.json", CAT, SRC]
    for row in rows:
        if len(row)<5 or row[4].strip().upper() not in {"DOCX","XLSX","PPTX"}:
            raise ValueError("Unexpected catalog entry")
        rel = row[0]
        p=PurePosixPath(rel)
        if p.is_absolute() or any(part in ("", ".", "..") for part in rel.split("/")) or any(c in rel for c in '\\:*?"<>|') or p.suffix.upper() != "."+row[4].strip().upper():
            raise ValueError("Unsafe path "+rel)
        names.append(rel)
    if len(set(n.casefold() for n in names)) != len(names):
        raise ValueError("Duplicate library entries")
    out.parent.mkdir(parents=True, exist_ok=True)
    digests={}
    total=0
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        staged=Path(tmp)/"pack.zip"
        with ZipFile(staged,"w",ZIP_DEFLATED) as z:
            for name in names:
                p=root/name
                if not p.is_file() or p.is_symlink() or not p.resolve().is_relative_to(root):
                    raise ValueError("Missing or unsafe file "+name)
                with p.open("rb") as f:
                    data=f.read(32*1024*1024+1)
                total+=len(data)
                if len(data)>32*1024*1024 or total>99*1024*1024:
                    raise ValueError("Application pack limit exceeded")
                z.writestr(name,data)
                digests[name]=hashlib.sha256(data).hexdigest()
        with ZipFile(staged) as z:
            if z.testzip() or any(hashlib.sha256(z.read(n)).hexdigest()!=h for n,h in digests.items()):
                raise ValueError("Pack integrity check failed")
        if staged.stat().st_size>100*1024*1024:
            raise ValueError("ZIP too large")
        os.link(staged,out)
    print(f"PASS: {len(rows)} templates, version {manifest['version']}, {out.stat().st_size} bytes")

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("root",type=Path)
    p.add_argument("output",type=Path)
    a=p.parse_args()
    pack(a.root,a.output)
