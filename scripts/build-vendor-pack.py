#!/usr/bin/env python3
"""Package authorized, empty vendor XLSX import templates without modifying them.
Input: JSON inventory containing vendor, version, and entries (file, label, source_url).
Relative file paths are relative to the inventory. No claim of import compatibility.
"""
import argparse
import csv
import hashlib
import io
import json
import os
import re
import xml.etree.ElementTree as ET
import tempfile
from pathlib import Path
from urllib.parse import urlsplit
from zipfile import ZipFile, ZIP_DEFLATED

VENDORS = {"misa-amis": ("mau-nhap-misa-amis", "MISA AMIS", "misa.vn"),
           "misa-sme": ("mau-nhap-misa-sme", "MISA SME", "misa.vn"),
           "kiotviet": ("mau-nhap-kiotviet", "KiotViet", "kiotviet.vn")}
ENTRY_LIMIT = 32 * 1024 * 1024
PACK_LIMIT = 100 * 1024 * 1024
INVALID = re.compile(r'[<>:"/\\|?*\x00-\x1f\x7f]')
RESERVED = re.compile(r'^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)', re.I)

def pack(inventory, output):
    spec = json.loads(inventory.read_text(encoding="utf-8-sig"))
    vendor = spec["vendor"]
    pack_id, name, domain = VENDORS[vendor]
    version = spec["version"]
    if not re.fullmatch(r"[0-9]+(?:\.[0-9]+){1,3}", version):
        raise ValueError("Use numeric package version")
    if output.suffix.lower() != ".zip" or output.exists():
        raise ValueError("Choose a new ZIP")
    items = spec["entries"]
    if not isinstance(items, list) or not 1 <= len(items) <= 1000:
        raise ValueError("Inventory must contain 1 to 1000 templates")
    root = inventory.resolve().parent
    csv_buf = io.StringIO(newline="")
    writer = csv.writer(csv_buf)
    writer.writerow(["Duong_dan", "Tinh_trang", "Nguon_goc", "URL", "Dinh_dang"])
    seen, sources, total = set(), [], 0
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp) / "pack.zip"
        with ZipFile(stage, "w", ZIP_DEFLATED) as z:
            for item in items:
                if item.get("distribution_authorized") is not True or item.get("empty_template_confirmed") is not True:
                    raise ValueError("Explicit redistribution and empty-template confirmation required")
                file = root / item["file"]
                if not file.resolve().is_relative_to(root) or file.is_symlink() or not file.is_file() or file.suffix.lower() != ".xlsx":
                    raise ValueError("Only local XLSX files inside the inventory directory")
                if file.stat().st_size > ENTRY_LIMIT:
                    raise ValueError("Template exceeds entry limit")
                product_version = item["product_version"].strip()
                if not product_version or len(product_version) > 120:
                    raise ValueError("Missing or invalid product version")
                label = item["label"].strip()
                if not label or len(label) > 120 or INVALID.search(label) or RESERVED.match(label) or label.endswith((".", " ")):
                    raise ValueError("Invalid label")
                path = "XLSX/" + label + ".xlsx"
                if path.casefold() in seen:
                    raise ValueError("Duplicate label")
                seen.add(path.casefold())
                url = item["source_url"]
                u = urlsplit(url)
                if u.scheme != "https" or not u.hostname or u.username or u.password or not (u.hostname == domain or u.hostname.endswith("." + domain)):
                    raise ValueError("Source must be an official HTTPS vendor URL")
                with file.open("rb") as f:
                    data = f.read(ENTRY_LIMIT + 1)
                total += len(data)
                if len(data) > ENTRY_LIMIT or total > PACK_LIMIT - 1024 * 1024:
                    raise ValueError("Package exceeds size limit")
                with ZipFile(io.BytesIO(data)) as x:
                    names = x.namelist()
                    if not {"[Content_Types].xml", "_rels/.rels", "xl/workbook.xml", "xl/_rels/workbook.xml.rels"}.issubset(names) or len(names) != len({n.casefold() for n in names}):
                        raise ValueError("Invalid XLSX package")
                    if sum(i.file_size for i in x.infolist()) > PACK_LIMIT or len(names) > 10000:
                        raise ValueError("Expanded workbook too large")
                    if any(n.lower().endswith("vbaproject.bin") for n in names) or x.testzip() is not None:
                        raise ValueError("Macro-enabled or corrupt workbook")
                    # Check actual spreadsheet type, not just filenames or a renamed ZIP.
                    for metadata in ("[Content_Types].xml", "xl/workbook.xml"):
                        if x.getinfo(metadata).file_size > 4 * 1024 * 1024:
                            raise ValueError("Oversized workbook metadata")
                    types = ET.fromstring(x.read("[Content_Types].xml"))
                    ns = "{http://schemas.openxmlformats.org/package/2006/content-types}"
                    main = [e.get("ContentType") for e in types.findall(ns + "Override") if e.get("PartName") == "/xl/workbook.xml"]
                    if main != ["application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"]:
                        raise ValueError("Not an ordinary XLSX workbook")
                    wb = ET.fromstring(x.read("xl/workbook.xml"))
                    if wb.tag not in ("{http://schemas.openxmlformats.org/spreadsheetml/2006/main}workbook",
                                      "{http://purl.oclc.org/ooxml/spreadsheetml/main}workbook"):
                        raise ValueError("Invalid workbook XML")
                z.writestr(path, data)
                writer.writerow([path, "Mẫu gốc do người thu thập xác nhận; chưa nghiệm thu import", name, url, "XLSX"])
                sources.append({"path": path, "source_url": url, "sha256": hashlib.sha256(data).hexdigest(), "product_version": product_version})
            z.writestr("manifest.json", json.dumps({"id": pack_id, "name": name, "version": version}, ensure_ascii=False))
            z.writestr("00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv", csv_buf.getvalue().encode("utf-8-sig"))
            z.writestr("sources.json", json.dumps(sources, ensure_ascii=False, indent=2))
        with ZipFile(stage) as z:
            if z.testzip() or any(hashlib.sha256(z.read(s["path"])).hexdigest() != s["sha256"] for s in sources):
                raise ValueError("Package integrity check failed")
        os.link(stage, output)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inventory", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.inventory, args.output)
