#!/usr/bin/env python3
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest
from zipfile import ZipFile
from openpyxl import Workbook, load_workbook
from openpyxl.styles import Font
from openpyxl.worksheet.datavalidation import DataValidation

spec = importlib.util.spec_from_file_location("builder", Path(__file__).with_name("build-vendor-pack.py"))
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)

class Tests(unittest.TestCase):
    def test_byte_preservation_and_rejections(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            fixture=io.BytesIO()
            wb=Workbook()
            sheet=wb.active
            sheet.title="DU_LIEU_IMPORT"
            sheet.append(["Mã hàng","Số lượng","Đơn giá","Thành tiền"])
            sheet["D2"]="=B2*C2"
            sheet["A1"].font=Font(bold=True)
            sheet["A2"].number_format="@"
            validation=DataValidation(type="whole",operator="greaterThanOrEqual",formula1=0)
            sheet.add_data_validation(validation)
            validation.add("B2:B100")
            wb.create_sheet("HUONG_DAN")["A1"]="Dữ liệu thử nghiệm; không phải mẫu nhà cung cấp."
            wb.save(fixture)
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
                loaded=load_workbook(io.BytesIO(z.read("XLSX/Nhập hàng.xlsx")))
                self.assertEqual(loaded.sheetnames,["DU_LIEU_IMPORT","HUONG_DAN"])
                ws=loaded["DU_LIEU_IMPORT"]
                self.assertEqual(ws["D2"].value,"=B2*C2")
                self.assertTrue(ws["A1"].font.bold)
                self.assertEqual(ws["A2"].number_format,"@")
                self.assertEqual(len(ws.data_validations.dataValidation),1)
                loaded.close()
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
            entry["source_url"]="https://www.kiotviet.vn/"
            save()
            with ZipFile(root/"fixture.xlsx","w") as z:
                z.writestr("[Content_Types].xml","<Types/>")
                z.writestr("xl/workbook.xml","<workbook/>")
            with self.assertRaises(ValueError):
                builder.pack(inv,denied)
            self.assertFalse(denied.exists())

if __name__=="__main__":
    unittest.main()
