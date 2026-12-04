# -*- coding: utf-8 -*-
"""Kiểm tra nội dung tệp do tools/smoketest/excel_tests.cpp ghi ra.
Dùng: python3 -I verify_excel.py <excel-ket-qua.xlsx> [<stress-goc.xlsx> <stress-ket-qua.xlsx>]
Mọi thay đổi phải KHÔNG làm mất công thức / ghi chú / liên kết / kiểu dữ liệu."""
import datetime as dt
import sys
from pathlib import Path

import openpyxl

fails = 0


def check(ok, what):
    global fails
    print(("[ĐẠT]  " if ok else "[LỖI]  ") + what)
    if not ok:
        fails += 1


def basic(path):
    wb = openpyxl.load_workbook(path)
    check(wb.sheetnames[:2] == ["Dữ liệu", "Phụ"] and len(wb.sheetnames) == 3 and "Đổi tên" not in wb.sheetnames,
          f"Danh sách sheet sau thêm/đổi tên/nhân đôi/xoá: {wb.sheetnames}")
    ws = wb["Dữ liệu"]
    rows = [r for r in range(2, ws.max_row + 1) if isinstance(ws.cell(r, 2).value, (int, float))]
    check(len(rows) == 5, f"Còn đủ 5 dòng số liệu: {rows}")
    check({ws.cell(r, 2).value for r in rows} == {1500.5, 300, 45, 20, 7}, "Giá trị số giữ nguyên, không bị ép kiểu")
    check({ws.cell(r, 1).value for r in rows} == {"Zút", "Thước", "Mực", "Vở", "Kẹp"},
          "Thay thế chỉ đổi văn bản (Bút→Zút), tên khác giữ nguyên")
    expected = {"Zút": (1500.5, dt.datetime(2026,3,1)), "Vở": (20, dt.datetime(2026,1,15)),
                "Thước": (300, dt.datetime(2026,2,10)), "Kẹp": (7, dt.datetime(2026,5,5)), "Mực": (45, dt.datetime(2026,4,4))}
    check({ws.cell(r,1).value: (ws.cell(r,2).value, ws.cell(r,3).value) for r in rows} == expected,
          "Sắp xếp giữ đúng liên kết tên, số tiền và ngày của mỗi dòng")
    vals = [ws.cell(r, 2).value for r in rows]
    check(vals == sorted(vals, reverse=True), f"Sắp xếp giảm dần: {vals}")
    check(all(ws.cell(r, 4).value == f"=B{r}*2" for r in rows),
          "Công thức theo dòng khi sắp xếp/chèn hàng, và KHÔNG bị thay 'B'→'Z': "
          + str([ws.cell(r, 4).value for r in rows]))
    check(all(isinstance(ws.cell(r, 3).value, dt.datetime) for r in rows), "Cột ngày vẫn là kiểu ngày")
    ro = next(r for r in rows if ws.cell(r, 1).value == "Vở")
    check(ws.cell(ro, 1).comment is not None and "ghi chú của Vở" in ws.cell(ro, 1).comment.text,
          "Ghi chú đi theo dòng 'Vở' sau sắp xếp")
    rk = next(r for r in rows if ws.cell(r, 1).value == "Kẹp")
    check(ws.cell(rk, 1).hyperlink is not None, "Liên kết đi theo dòng 'Kẹp' sau sắp xếp")
    a1 = ws["A1"]
    check(bool(a1.font.b) and bool(a1.font.i), "A1 đậm + nghiêng")
    check(a1.font.sz == 16 and a1.font.name == "Arial", f"A1 cỡ 16, phông Arial (thực tế {a1.font.sz}, {a1.font.name})")
    check(str(a1.font.color.rgb).endswith("FF0000") if a1.font.color else False, "A1 màu chữ đỏ")
    check(str(a1.fill.fgColor.rgb).endswith("FFFF00"), "A1 màu nền vàng")
    check(a1.alignment.horizontal == "center" and bool(a1.alignment.wrap_text), "A1 căn giữa + xuống dòng")
    check(any("%" in ws.cell(r, 2).number_format for r in rows), "Có ô số ở định dạng phần trăm (giá trị vẫn là số)")
    check(any(ws.cell(r, 2).number_format.startswith("#,##0") for r in rows), "Có ô số ở định dạng #,##0")
    w = ws.column_dimensions["C"].width
    check(w is not None and w >= 15, f"Cột C đã đặt rộng ~4 cm (width={w}; đơn vị ký tự Excel phụ thuộc phông mặc định, Linux ra 18)")
    check(any(ws.row_dimensions[r].height and 38 < ws.row_dimensions[r].height < 47 for r in range(1, 12)),
          "Có hàng cao ~1,5 cm")
    check(ws.freeze_panes == "A2", f"Cố định hàng đầu: {ws.freeze_panes}")
    check(bool(ws.auto_filter.ref), f"Bộ lọc tự động: {ws.auto_filter.ref}")
    fill = wb["Phụ"]
    cross = fill["Z100"].value
    check(isinstance(cross,str) and cross.replace("$","").replace("'","")=="=Dữ liệu!B2",
          f"Cross-sheet formula saved in Excel syntax: {cross!r}")
    cross_value = openpyxl.load_workbook(path,data_only=True)["Phụ"]["Z100"].value
    check(cross_value == ws["B2"].value, f"Cross-sheet cached value {cross_value!r} equals source {ws['B2'].value!r}")
    check([fill[f"E{r}"].value for r in (2,3,4)] == ["=A2+$B$2","=A3+$B$2","=A4+$B$2"],
          "FillDown dịch tham chiếu tương đối, giữ tuyệt đối và kiểu công thức")
    check([fill[f"{col}2"].value for col in ("G","H","I")] == ["=A2+$B$2","=B2+$B$2","=C2+$B$2"],
          "FillRight dịch tham chiếu tương đối, giữ tuyệt đối và kiểu công thức")
    check([fill[c].value for c in ("A2","A3","A4","B2","C2")] == [10,20,30,5,7],
          "Fill không sửa các ô nguồn tham chiếu")
    cached = openpyxl.load_workbook(path, data_only=True)["Phụ"]
    check([cached[f"E{r}"].value for r in (2,3,4)] == [15,25,35],
          "Kết quả FillDown được tính đúng sau lưu XLSX")
    check([cached[f"{col}2"].value for col in ("G","H","I")] == [15,10,12],
          "Kết quả FillRight được tính đúng sau lưu XLSX")
    check([fill[f"D{r}"].value for r in (2,3,4)] == ["=A2+$B$2","=A3+$B$2","=A4+$B$2"],
          "FillUp giữ nguồn cuối và dịch đúng công thức")
    check([fill[f"{col}3"].value for col in ("G","H","I")] == ["=A2+$B$2","=B2+$B$2","=C2+$B$2"],
          "FillLeft giữ nguồn cuối và dịch đúng công thức")
    check([cached[f"D{r}"].value for r in (2,3,4)] == [15,25,35],
          "FillUp giữ giá trị tính đúng sau lưu")
    check([cached[f"{col}3"].value for col in ("G","H","I")] == [15,10,12],
          "FillLeft giữ giá trị tính đúng sau lưu")
    check([fill[f"E{r}"].value for r in range(6,10)] == [10,13,16,19],
          "FillSeries vertical increasing native numbers")
    check([fill[f"{col}6"].value for col in "GHIJ"] == [7,4,1,-2],
          "FillSeries horizontal decreasing across zero")
    check(all(fill[f"E{r}"].data_type=="n" for r in range(6,10)) and
          all(fill[f"{col}6"].data_type=="n" for col in "GHIJ"),
          "FillSeries exports numeric cells, not text")
    check([tuple(fill.cell(r,c).value for c in (11,12,13)) for r in range(10,14)] ==
          [("Khóa","Mã","Giá trị"), (1,"001",10), (2,"002",20), (3,"003",30)],
          "SortAscending giữ tiêu đề và liên kết toàn dòng, mã 0 đầu không đổi")
    # AutoSum chỉ để thông tin
    for r in range(ws.max_row - 3, ws.max_row + 1):
        v = ws.cell(r, 2).value
        if isinstance(v, str) and v.upper().startswith("=SUM"):
            print(f"[TIN]  AutoSum chèn {v} ở B{r}")


def verify_delete_undo(path):
    root = Path(path).parent
    original = openpyxl.load_workbook(root / "excel-delete-baseline.xlsx")
    def values(ws):
        return {(c.row, c.column): (c.value, c.data_type)
                for row in ws.iter_rows() for c in row if c.value is not None}
    def compare_sheet(actual, expected, label):
        a, b = values(actual), values(expected)
        diffs = sorted(k for k in a.keys() | b.keys() if a.get(k) != b.get(k))
        for k in diffs[:20]:
            print(f"[DIFF] {label} {actual.cell(*k).coordinate}: {b.get(k)!r} -> {a.get(k)!r}")
        check(not diffs, label + f": {len(diffs)} changed cells")
    check(original.sheetnames == ["Dữ liệu", "Phụ"], "isolated deletion fixture sheet names")
    check([tuple(original["Phụ"].cell(r,c).value for c in (11,12,13)) for r in (10,11,12,13)] ==
          [("Khóa","Mã","Giá trị"),(1,"001",10),(2,"002",20),(3,"003",30)],
          "isolated deletion fixture expected sorted table")
    for filename, mode in (("excel-delete-control.xlsx", "undo"),
                           ("excel-row-deleted.xlsx", "row"),
                           ("excel-column-deleted.xlsx", "column"),
                           ("excel-row-restored.xlsx", "undo"),
                           ("excel-column-restored.xlsx", "undo")):
        candidate = openpyxl.load_workbook(root / filename)
        check(candidate.sheetnames == original.sheetnames, filename + ": sheet identity preserved")
        compare_sheet(candidate["Dữ liệu"], original["Dữ liệu"],
                      filename + ": other sheet values and formulas preserved")
        aux = candidate["Phụ"]
        if mode == "row":
            check([tuple(aux.cell(r,c).value for c in (11,12,13)) for r in (10,11,12)] ==
                  [("Khóa","Mã","Giá trị"),(2,"002",20),(3,"003",30)],
                  filename + ": deletes selected whole row and shifts intact records")
        elif mode == "column":
            check([tuple(aux.cell(r,c).value for c in (11,12)) for r in (10,11,12,13)] ==
                  [("Khóa","Giá trị"),(1,10),(2,20),(3,30)],
                  filename + ": deletes selected whole column only")
        else:
            compare_sheet(aux, original["Phụ"],
                          filename + ": all auxiliary values, formula strings and cell types preserved")
        check(aux["A2"].value == 10 and aux["B2"].value == 5,
              filename + ": unrelated cells preserved")


def stress(orig, res):
    a = openpyxl.load_workbook(orig)["DonHang"]
    wb = openpyxl.load_workbook(res)
    b = wb["DonHang"]
    check(b.max_row == a.max_row, f"Đủ {a.max_row - 1} dòng sau sắp xếp ({b.max_row - 1})")
    key = lambda w: sorted((w.cell(r, 1).value, w.cell(r, 4).value) for r in range(2, w.max_row + 1))
    check(key(a) == key(b), "Không mất/trùng dòng nào (Mã + Số lượng)")
    check(all(str(b.cell(r, 6).value).startswith("=D") for r in range(2, b.max_row + 1)),
          "Công thức Thành tiền còn nguyên ở mọi dòng")
    wv = openpyxl.load_workbook(res, data_only=True)["DonHang"]
    f = [wv.cell(r, 6).value for r in range(2, wv.max_row + 1) if wv.cell(r, 6).value is not None]
    check(len(f) > 4000 and f == sorted(f, reverse=True), "Cột F đã sắp giảm dần")
    tbl = {k: (v if isinstance(v, str) else v.ref) for k, v in b.tables.items()}
    check(tbl.get("BangDonHang") == "A1:H5001", f"Bảng (Table) BangDonHang còn nguyên vùng A1:H5001: {tbl}")
    # Bộ lọc: tệp gốc đã có sẵn bộ lọc của Table; lệnh bật/tắt là ĐẢO TRẠNG THÁI nên chỉ ghi nhận.
    print(f"[TIN]  Sau khi bấm Bộ lọc trên vùng đã có sẵn bộ lọc: auto_filter={b.auto_filter.ref!r} (bật/tắt đảo trạng thái)")


if __name__ == "__main__":
    basic(sys.argv[1])
    verify_delete_undo(sys.argv[1])
    visibility_dir=Path(sys.argv[1]).parent
    source=openpyxl.load_workbook(visibility_dir/"excel-co-ban-goc.xlsx")
    for name,state in (("excel-sheet-hidden.xlsx","hidden"),("excel-sheet-shown.xlsx","visible")):
        candidate=openpyxl.load_workbook(visibility_dir/name)
        check(candidate.sheetnames==source.sheetnames and candidate["Phụ"].sheet_state==state,name+": sheet visibility persisted")
        for sheet in source.sheetnames:
            original={(c.coordinate,c.value) for row in source[sheet] for c in row if c.value is not None}
            actual={(c.coordinate,c.value) for row in candidate[sheet] for c in row if c.value is not None}
            check(original==actual,name+": "+sheet+" data and formulas preserved")
    from pathlib import Path
    fill_dir=Path(sys.argv[1]).parent
    for name, expected in (("excel-native-fill-input.xlsx", ["=A1*2",None,None,None]),
                           ("excel-native-fill-baseline.xlsx", ["=A1*2",None,None,None]),
                           ("excel-native-fill-drag.xlsx", ["=A1*2","=A2*2","=A3*2","=A4*2"]),
                           ("excel-native-fill-drag-undone.xlsx", ["=A1*2",None,None,None])):
        candidate=openpyxl.load_workbook(fill_dir / name).active
        source=[candidate[f"A{i}"].value for i in range(1,5)]
        formulas=[candidate[f"B{i}"].value for i in range(1,5)]
        print(name, "source", repr(source), "formulas", repr(formulas), flush=True)
        check(source == [10,20,30,40], name+": source values preserved")
        check(formulas == expected, name+": relative formulas and Undo")
        check(candidate["D1"].value=="KEEP_FILL_NEIGHBOUR", name+": unrelated cell preserved")
    for name, expected in (
        ("excel-search-baseline.xlsx", ("MẪU_CASE", "mẫu_case", "[literal.+]")),
        ("excel-search-exact.xlsx", ("ĐÃ_CASE", "mẫu_case", "[literal.+]")),
        ("excel-search-exact-undone.xlsx", ("MẪU_CASE", "mẫu_case", "[literal.+]")),
        ("excel-search-insensitive.xlsx", ("ĐÃ_CASE", "ĐÃ_CASE", "[literal.+]")),
        ("excel-search-insensitive-undone.xlsx", ("MẪU_CASE", "mẫu_case", "[literal.+]")),
        ("excel-search-literal.xlsx", ("MẪU_CASE", "mẫu_case", "LITERAL")),
        ("excel-search-literal-undone.xlsx", ("MẪU_CASE", "mẫu_case", "[literal.+]")),
    ):
        wb = openpyxl.load_workbook(fill_dir / name)
        sheet = wb["Search"]
        check(tuple(sheet[f"A{i}"].value for i in (1,2,3)) == expected, name+": exact literal and case policy")
        check(sheet["A4"].value == "00123" and sheet["A4"].data_type == "s", name+": leading zero text preserved")
        check(sheet["B1"].value == '=LEN("MẪU_CASE")' and sheet["B1"].data_type == "f", name+": formula preserved")
        check(wb.sheetnames == ["Search", "Other"] and wb["Other"]["A1"].value == "MẪU_CASE", name+": other sheet unchanged")
    import zipfile
    for filename, has_image in (("excel-image-inserted.xlsx", True), ("excel-image-undone.xlsx", False)):
        path=fill_dir / filename
        wb=openpyxl.load_workbook(path)
        sheet=wb["Search"]
        check(sheet["A1"].value=="MẪU_CASE" and sheet["B1"].value=='=LEN("MẪU_CASE")', filename+": source text and formula preserved")
        check(wb["Other"]["A1"].value=="MẪU_CASE", filename+": other sheet preserved")
        with zipfile.ZipFile(path) as package:
            media=[n for n in package.namelist() if n.startswith("xl/media/") and not n.endswith("/")]
            drawings=[n for n in package.namelist() if n.startswith("xl/drawings/drawing") and n.endswith(".xml")]
            check(bool(media)==has_image and bool(drawings)==has_image, filename+": actual image/drawing package and Undo")
    if len(sys.argv) >= 4:
        stress(sys.argv[2], sys.argv[3])
    print("\nKẾT QUẢ XÁC MINH EXCEL: " + ("CÓ LỖI" if fails else "ĐẠT"))
    sys.exit(1 if fails else 0)
