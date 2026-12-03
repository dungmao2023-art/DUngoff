#!/usr/bin/env python3
"""Build a separate offline law pack from original government PDFs.
No assertion of current legal validity. Requires network access; no dependencies."""
import argparse
import csv
import hashlib
import io
import json
from pathlib import Path
from urllib.parse import urlsplit
from urllib.request import Request, urlopen
from zipfile import ZipFile, ZIP_DEFLATED
import tempfile
import os
import re

SOURCES = [
    ("Van-thu/30-2020-ND-CP - Cong tac van thu.pdf", "Văn thư", "https://vanban.chinhphu.vn/?docid=199378&pageid=27160", "https://datafiles.chinhphu.vn/cpp/files/vbpq/2020/03/30.signed.pdf"),
    ("Lao-dong/45-2019-QH14 - Bo luat Lao dong.pdf", "Lao động", "https://vanban.chinhphu.vn/?classid=1&docid=198540&pageid=27160", "https://datafiles.chinhphu.vn/cpp/files/vbpq/2019/12/45.signed.pdf"),
    ("Lao-dong/145-2020-ND-CP - Dieu kien lao dong.pdf", "Lao động", "https://vanban.chinhphu.vn/default.aspx?docid=201967&pageid=27160", "https://datafiles.chinhphu.vn/cpp/files/vbpq/2020/12/145.signed.pdf"),
]
LIMIT = 32 * 1024 * 1024
PACK_LIMIT = 100 * 1024 * 1024

def fetch(url):
    with urlopen(Request(url, headers={"User-Agent": "DungOffice-law-pack/1.0"}), timeout=45) as response:
        final = urlsplit(response.geturl())
        if final.scheme != "https" or final.hostname != "datafiles.chinhphu.vn":
            raise ValueError("Unexpected download source: " + response.geturl())
        data = response.read(LIMIT + 1)
    if len(data) > LIMIT or not data.startswith(b"%PDF-") or b"%%EOF" not in data[-4096:]:
        raise ValueError("Invalid or oversized PDF: " + url)
    return data

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    parser.add_argument("--version", default="2026.12.4")
    args = parser.parse_args()
    if not re.fullmatch(r'[0-9]+(?:\.[0-9]+){1,3}', args.version):
        parser.error('Use a numeric pack version, e.g. 2026.12.4.')
    if args.output.suffix.lower() != ".zip" or args.output.exists():
        parser.error("Choose a new .zip output.")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    catalogue = io.StringIO(newline="")
    writer = csv.writer(catalogue)
    writer.writerow(["Duong_dan", "Tinh_trang", "Nguon_goc", "URL", "Dinh_dang"])
    checksums = []
    total = 0
    with tempfile.TemporaryDirectory(dir=args.output.parent) as temp:
        staged = Path(temp) / "pack.zip"
        with ZipFile(staged, "w", ZIP_DEFLATED) as z:
            for name, group, page, pdf in SOURCES:
                data = fetch(pdf)
                total += len(data)
                if total > PACK_LIMIT - 1024 * 1024:
                    raise ValueError('PDF payload exceeds the application pack limit.')
                z.writestr(name, data)
                writer.writerow([name, "Bản công bố gốc; chưa xác minh hiệu lực hiện hành", group, page, "PDF"])
                checksums.append({"path": name, "source_page": page, "download_url": pdf, "sha256": hashlib.sha256(data).hexdigest()})
                print(name, len(data), flush=True)
            z.writestr("manifest.json", json.dumps({"id": "kho-luat-offline", "name": "Kho luật offline", "version": args.version}, ensure_ascii=False))
            z.writestr("00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv", catalogue.getvalue().encode("utf-8-sig"))
            z.writestr("sources.json", json.dumps(checksums, ensure_ascii=False, indent=2))
            z.writestr("README.txt", "Nguồn: Cục Thông tin và Truyền thông Chính phủ / www.chinhphu.vn. Bản gốc, chưa xác minh hiệu lực hiện hành. Đối chiếu văn bản sửa đổi tại nguồn.")
        with ZipFile(staged) as z:
            if z.testzip() is not None or any(hashlib.sha256(z.read(item['path'])).hexdigest() != item['sha256'] for item in checksums):
                raise ValueError('Staged pack failed integrity verification.')
        # Atomic no-overwrite publication in the same filesystem.
        os.link(staged, args.output)
    print(args.output)

if __name__ == "__main__":
    main()
