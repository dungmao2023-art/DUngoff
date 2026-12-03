#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Build verified independent content ZIPs, never copy unlisted binaries."""
import argparse, csv, json, re
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

CAT = "00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv"
SRC = "00_HUONG_DAN_VA_DANH_MUC/NGUON_THAM_KHAO_CHINH_THUC.csv"
META = {"manifest.json", CAT, SRC, "provenance.json"}
def safe(name):
    return len(name)<=1024 and all(p and p not in (".","..") and not p.endswith((".", " ")) and not re.search(r'[<>:"\\|?*\x00-\x1f\x7f]',p) and not re.match(r'^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)',p,re.I) for p in name.split("/"))

def package(root, output, identity):
    root = root.resolve(strict=True)
    if json.loads((root/"manifest.json").read_text(encoding="utf-8-sig"))["id"] != identity:
        raise ValueError("wrong library identity")
    with (root/CAT).open(encoding="utf-8-sig",newline="") as f:
        rows=list(csv.reader(f))[1:]
    allowed={"kho-luat":{".pdf"},"misa-kiotviet":{".xlsx"}}.get(identity,{".docx",".xlsx",".pptx"})
    if not rows: raise ValueError("empty catalogue")
    names=set()
    for row in rows:
        if len(row)<5 or not safe(row[0]) or Path(row[0]).suffix.lower() not in allowed or Path(row[0]).suffix[1:].upper()!=row[4].strip().upper():
            raise ValueError("invalid catalogue entry")
        if row[0].casefold() in {n.casefold() for n in names}: raise ValueError("duplicate entry")
        names.add(row[0])
    names.update(n for n in META if (root/n).is_file())
    files=[]
    for name in sorted(names):
        p=root/name
        if not p.is_file() or p.is_symlink() or not p.resolve().is_relative_to(root) or any(q.is_symlink() for q in p.parents if q!=root and root in q.parents):
            raise ValueError("missing/unsafe entry "+name)
        if p.stat().st_size>32*1024*1024: raise ValueError("entry too large")
        files.append((name,p))
    if len(files)>3000 or sum(p.stat().st_size for _,p in files)>100*1024*1024: raise ValueError("pack too large")
    output.parent.mkdir(parents=True,exist_ok=True)
    temp=output.with_suffix(".tmp")
    try:
        with ZipFile(temp,"w",ZIP_DEFLATED,compresslevel=6) as z:
            for name,p in files: z.write(p,name)
        with ZipFile(temp) as z:
            if z.testzip() or set(z.namelist())!=names: raise ValueError("ZIP validation failed")
        temp.replace(output)
    finally: temp.unlink(missing_ok=True)
    print("PASS",identity,len(rows),"documents",output,output.stat().st_size)
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("root",type=Path);p.add_argument("output",type=Path)
    p.add_argument("--id",required=True)
    a=p.parse_args();package(a.root,a.output,a.id)
