#!/usr/bin/env python3
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest
from zipfile import ZipFile

spec = importlib.util.spec_from_file_location("builder", Path(__file__).with_name("build-vendor-pack.py"))
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)

class Tests(unittest.TestCase):
    def test_byte_preservation_and_rejections(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            fixture=io.BytesIO()
            with ZipFile(fixture,"w") as z:
                z.writestr("[Content_Types].xml","<Types/>")
                z.writestr("xl/workbook.xml","<workbook/>")
            original=fixture.getvalue()
            (root/"fixture.xlsx").write_bytes(original)
            entry={"file":"fixture.xlsx","label":"Nhập hàng","source_url":"https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/","product_version":"fixture-only","distribution_authorized":True,"empty_template_confirmed":True}
            data={"vendor":"kiotviet","version":"1.0","entries":[entry]}
            inv=root/"inventory.json"
            def save():
                inv.write_text(json.dumps(data),encoding="utf-8")
            save()
            output=root/"pack.zip"
            builder.pack(inv,output)
            with ZipFile(output) as z:
                self.assertEqual(z.read("XLSX/Nhập hàng.xlsx"),original)
                self.assertEqual(json.loads(z.read("manifest.json"))["id"],"mau-nhap-kiotviet")
            entry["distribution_authorized"]=False
            save()
            denied=root/"denied.zip"
            with self.assertRaises(ValueError):
                builder.pack(inv,denied)
            self.assertFalse(denied.exists())
            entry["distribution_authorized"]=True
            entry["source_url"]="https://kiotviet.vn.example.org/"
            save()
            with self.assertRaises(ValueError):
                builder.pack(inv,denied)
            self.assertFalse(denied.exists())

if __name__=="__main__":
    unittest.main()
