# SPDX-License-Identifier: MPL-2.0
"""Exercise the actual converter worker with real Office fixtures on both OSes."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def run(app, src, dest, allow="allow-loss"):
    env = os.environ.copy()
    for key in list(env):
        if key.startswith("DUNG_") and (key.endswith("_DIR") or key in ("DUNG_NO_ENGINE", "DUNG_PPT_PREVIEW")):
            env.pop(key)
    env["QT_QPA_PLATFORM"] = "offscreen"
    p = subprocess.run([str(app), "--convert-copy", str(src), str(dest), allow],
                       env=env, capture_output=True, timeout=60)
    report = dest.parent / "result.txt"
    detail = report.read_text(encoding="utf-8") if report.is_file() else ""
    print(f"{src.suffix} -> {dest.suffix}: exit={p.returncode} {detail}", flush=True)
    if p.returncode != 0:
        print(p.stderr.decode("utf-8", errors="replace")[-3000:], flush=True)
    return p.returncode

def verify_output(path):
    assert path.is_file() and path.stat().st_size > 0, path
    if path.suffix == ".pdf":
        data = path.read_bytes()
        assert data.startswith(b"%PDF-") and b"%%EOF" in data[-2048:], path
    else:
        with zipfile.ZipFile(path) as z:
            assert z.testzip() is None, path
            if path.suffix in (".odt", ".ods", ".odp"):
                assert "content.xml" in z.namelist()
                expected = {".odt": b"text", ".ods": b"spreadsheet", ".odp": b"presentation"}[path.suffix]
                assert z.read("mimetype") == b"application/vnd.oasis.opendocument." + expected
            else:
                assert "[Content_Types].xml" in z.namelist()
                expected = {".docx": "word/document.xml", ".xlsx": "xl/workbook.xml", ".pptx": "ppt/presentation.xml"}[path.suffix]
                assert expected in z.namelist()

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--fixtures", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    app, fixtures, out = (p.resolve() for p in (args.app, args.fixtures, args.out))
    out.mkdir(parents=True, exist_ok=True)
    assert app.is_file(), app
    for name, intermediate in (("mau-van-ban.docx", ".odt"),
                               ("mau-doanh-thu.xlsx", ".ods"),
                               ("mau-trinh-chieu.pptx", ".odp")):
        src = fixtures / name
        fingerprint = digest(src)
        with tempfile.TemporaryDirectory(prefix=".dung-convert-", dir=out) as work:
            dest = Path(work) / ("output" + intermediate)
            assert run(app, src, dest) == 0
            verify_output(dest)
            middle = digest(dest)
            with tempfile.TemporaryDirectory(prefix=".dung-convert-", dir=out) as reverse:
                back = Path(reverse) / ("output" + src.suffix)
                assert run(app, dest, back) == 0
                verify_output(back)
            assert digest(dest) == middle
        with tempfile.TemporaryDirectory(prefix=".dung-convert-", dir=out) as work:
            pdf = Path(work) / "output.pdf"
            assert run(app, src, pdf) == 0
            verify_output(pdf)
        assert digest(src) == fingerprint
        print(f"PASS {name}: bidirectional format pair, PDF, unchanged source", flush=True)
    src = fixtures / "mau-van-ban.docx"
    with tempfile.TemporaryDirectory(prefix=".dung-convert-", dir=out) as work:
        dest = Path(work) / "output.pdf"
        dest.write_bytes(b"do not overwrite")
        assert run(app, src, dest) != 0
        assert dest.read_bytes() == b"do not overwrite"
        print("PASS refuse existing output", flush=True)
    with tempfile.TemporaryDirectory(prefix=".dung-convert-", dir=out) as work:
        dest = Path(work) / "output.xlsx"
        assert run(app, src, dest) != 0 and not dest.exists()
        print("PASS reject unsupported cross-family conversion", flush=True)
    with tempfile.TemporaryDirectory(prefix=".dung-convert-", dir=out) as work:
        dest = Path(work) / "output.pdf"
        assert run(app, src, dest, "no-loss") != 0 and not dest.exists()
        print("PASS require explicit loss consent for PDF", flush=True)
    print("PASS office converter acceptance", flush=True)

if __name__ == "__main__":
    main()
