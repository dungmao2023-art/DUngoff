#!/usr/bin/env python3
"""Generate blank XLSX from header-only schemas inspected in user-provided KiotViet exports.
No source transaction rows, account metadata, or private original files are in this repository.
These are derived export-layout worksheets, not verified vendor import templates.
"""
import csv, hashlib, json, sys
from pathlib import Path
from openpyxl import Workbook, load_workbook
from openpyxl.styles import Font, PatternFill, Alignment
from openpyxl.utils import get_column_letter

SCHEMAS = json.loads("[[\"Nhân viên\",[\"STT\",\"Mã nhân viên\",\"Tên nhân viên\",\"Số điện thoại\",\"Số CMND/CCCD\",\"Ngày sinh\",\"Giới tính\",\"Chi nhánh trả lương\",\"Chi nhánh làm việc\",\"Ngày bắt đầu làm việc\",\"Phòng ban\",\"Chức danh\",\"Tài khoản đăng nhập\",\"Địa chỉ\",\"Email\",\"Facebook\"],2],[\"Sổ quỹ\",[\"Mã phiếu\",\"Thời gian\",\"Loại thu chi\",\"Người nộp/nhận\",\"Giá trị\"],1],[\"Trả hàng\",[\"Mã trả hàng\",\"Người bán\",\"Thời gian\",\"Mã KH\",\"Khách hàng\",\"Tổng tiền hàng\",\"Cần trả khách\",\"Đã trả khách\",\"Trạng thái\",\"Trạng thái giao hàng\"],1],[\"Sản phẩm\",[\"Loại hàng\",\"Nhóm hàng(3 Cấp)\",\"Mã hàng\",\"Mã vạch\",\"Tên hàng\",\"Tên hàng trên hóa đơn điện tử\",\"Thương hiệu\",\"Giá bán\",\"Giá vốn\",\"Tồn kho\",\"KH đặt\",\"Dự kiến hết hàng\",\"Tồn nhỏ nhất\",\"Tồn lớn nhất\",\"ĐVT\",\"Mã ĐVT Cơ bản\",\"Quy đổi\",\"Thuộc tính\",\"Mã HH Liên quan\",\"Hình ảnh (url1,url2...)\",\"Trọng lượng\",\"Đang kinh doanh\",\"Được bán trực tiếp\",\"Mô tả\",\"Mẫu ghi chú\",\"Vị trí\",\"Hàng thành phần\",\"Thời gian tạo\"],1],[\"Nhà cung cấp\",[\"Mã nhà cung cấp\",\"Tên nhà cung cấp\",\"Email\",\"Điện thoại\",\"Địa chỉ\",\"Khu vực\",\"Phường/Xã\",\"Tổng mua\",\"Nợ cần trả hiện tại\",\"Mã số thuế\",\"Số CMND/CCCD\",\"Ghi chú\",\"Nhóm nhà cung cấp\",\"Trạng thái\",\"Tổng mua trừ trả hàng\",\"Công ty\",\"Người tạo\",\"Ngày tạo\"],1],[\"Nhập hàng\",[\"Mã nhập hàng\",\"Thời gian\",\"Mã NCC\",\"Nhà cung cấp\",\"Cần trả NCC\",\"Trạng thái\"],1],[\"Kiểm kho\",[\"Mã kiểm kho\",\"Thời gian\",\"Tổng thực tế\",\"Tổng chênh lệch\",\"SL lệch tăng\",\"SL lệch giảm\",\"Ngày cân bằng\",\"SL thực tế\",\"Ghi chú\",\"Trạng thái\"],1],[\"Chi tiết nhập hàng\",[\"Chi nhánh\",\"Mã nhập hàng\",\"Thời gian\",\"Thời gian tạo\",\"Ngày cập nhật\",\"Mã nhà cung cấp\",\"Tên nhà cung cấp\",\"Điện thoại\",\"Địa chỉ\",\"Người nhập\",\"Người tạo\",\"Tổng tiền hàng\",\"Giảm giá phiếu nhập\",\"Cần trả NCC\",\"Tiền đã trả NCC\",\"Ghi chú\",\"Số hóa đơn đầu vào\",\"Tổng số lượng\",\"Tổng số mặt hàng\",\"Trạng thái\",\"Mã hàng\",\"Mã vạch\",\"Tên hàng\",\"Thương hiệu\",\"ĐVT\",\"Ghi chú hàng hóa\",\"Đơn giá\",\"Giảm giá %\",\"Giảm giá\",\"Giá nhập\",\"Thành tiền\",\"Số lượng\"],1],[\"Chi tiết trả hàng\",[\"Chi nhánh\",\"Mã trả hàng\",\"Thời gian\",\"Thời gian tạo\",\"Mã hóa đơn\",\"Mã vận đơn bán\",\"Mã vận đơn trả\",\"Người bán\",\"Mã khách hàng\",\"Tên khách hàng\",\"Người nhận trả\",\"Kênh bán\",\"Người tạo\",\"Ghi chú\",\"Tổng tiền hàng trả\",\"Giảm giá phiếu trả\",\"Tổng sau giảm giá\",\"Thu khác hoàn lại\",\"Phí trả hàng\",\"Cần trả khách\",\"Đã trả khách\",\"Tiền mặt\",\"Thẻ\",\"Chuyển khoản\",\"Ví\",\"Điểm\",\"Trạng thái\",\"Mã hàng\",\"Mã vạch\",\"Tên hàng\",\"Thương hiệu\",\"ĐVT\",\"Ghi chú hàng hóa\",\"Số lượng\",\"Giá bán\",\"Giảm giá\",\"Giảm giá %\",\"Giá nhập lại\",\"Trạng thái HĐDC\",\"Mã số HĐDC\"],1],[\"Chi tiết đặt hàng\",[\"Mã đặt hàng\",\"Mã hóa đơn\",\"Mã vận đơn\",\"Địa chỉ lấy hàng\",\"Thời gian\",\"Thời gian tạo\",\"Mã khách hàng\",\"Tên khách hàng\",\"Điện thoại\",\"Địa chỉ (Khách hàng)\",\"Khu vực (Khách hàng)\",\"Phường/Xã (Khách hàng)\",\"Người nhận đặt\",\"Kênh bán\",\"Người tạo\",\"Đối tác giao hàng\",\"Người nhận\",\"Điện thoại (Người nhận)\",\"Địa chỉ (Người nhận)\",\"Khu vực (Người nhận)\",\"Phường/Xã (Người nhận)\",\"Dịch vụ\",\"Trọng lượng (gram)\",\"Dài\",\"Rộng\",\"Cao\",\"Phí trả ĐTGH (trả ĐT)\",\"Ghi chú\",\"Tổng tiền hàng\",\"Giảm giá phiếu đặt\",\"Khách cần trả\",\"Khách đã trả\",\"Tiền mặt\",\"Thẻ\",\"Chuyển khoản\",\"Ví\",\"ĐVT\",\"Điểm\",\"Thời gian giao hàng\",\"Trạng thái\",\"Mã hàng\",\"Mã vạch\",\"Tên hàng\",\"Thương hiệu\",\"Ghi chú hàng hóa\",\"Số lượng\",\"Đơn giá\",\"Giảm giá %\",\"Giảm giá\",\"Giá bán\",\"Thành tiền\"],1]]")
SOURCE = "https://www.kiotviet.vn/"
STATUS = "Mẫu trống theo danh sách xuất KiotViet; chưa kiểm chứng nhập ngược"
def build(root):
    root = Path(root) / "mau-nhap-kiotviet"
    if root.exists():
        raise RuntimeError("Choose a clean destination")
    folder = root / "XLSX"
    folder.mkdir(parents=True)
    cat = root / "00_HUONG_DAN_VA_DANH_MUC"
    cat.mkdir()
    assert len(SCHEMAS) == 10
    assert {label: len(columns) for label, columns, _ in SCHEMAS if label.startswith("Chi tiết")} == {"Chi tiết nhập hàng":32,"Chi tiết trả hàng":40,"Chi tiết đặt hàng":51}
    records = []
    with (cat / "DANH_MUC_TAP_TIN.csv").open("w", encoding="utf-8-sig", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["Duong_dan", "Tinh_trang", "Nguon_goc", "URL", "Dinh_dang"])
        for label, columns, row in SCHEMAS:
            wb = Workbook()
            ws = wb.active
            ws.title = label
            wb.properties.creator = "Dung Office"
            if row == 2:
                ws.merge_cells(start_row=1, start_column=1, end_row=1, end_column=len(columns))
                ws.cell(1, 1, "DANH SÁCH NHÂN VIÊN").font = Font(bold=True, size=16)
                ws.cell(1, 1).alignment = Alignment(horizontal="center")
            for col, name in enumerate(columns, 1):
                cell = ws.cell(row, col, name)
                cell.font = Font(bold=True, color="FFFFFF")
                cell.fill = PatternFill("solid", fgColor="1675B9")
                cell.alignment = Alignment(vertical="center", wrap_text=True)
                ws.column_dimensions[get_column_letter(col)].width = max(15, min(40, len(name)+5))
                # Preserve identifiers entered with leading zero.
                if name.startswith(("Mã ", "Điện thoại", "Số điện thoại")) or name in ("Số CMND/CCCD", "Số hóa đơn đầu vào"):
                    ws.column_dimensions[get_column_letter(col)].number_format = "@"
            ws.row_dimensions[row].height = 32
            ws.freeze_panes = "A" + str(row+1)
            ws.auto_filter.ref = f"A{row}:{get_column_letter(len(columns))}{row}"
            path = folder / (label + ".xlsx")
            wb.save(path)
            check = load_workbook(path, read_only=True)
            assert [c.value for c in check.active[row]] == columns
            assert all(c.value is None for cells in check.active.iter_rows(min_row=row+1) for c in cells)
            check.close()
            rel = path.relative_to(root).as_posix()
            writer.writerow([rel, STATUS, "Cấu trúc bản xuất do người dùng cung cấp 04/12/2026", SOURCE, "XLSX"])
            records.append({"path":rel,"source_url":SOURCE,"sha256":hashlib.sha256(path.read_bytes()).hexdigest(),"product_version":"Bản xuất 04/12/2026; phiên bản phần mềm chưa xác định","source_kind":"user_provided_export_schema"})
    (root/"manifest.json").write_text(json.dumps({"id":"mau-nhap-kiotviet","name":"KiotViet - mẫu tổng hợp và chi tiết","version":"2026.12.4.2"},ensure_ascii=False),encoding="utf-8")
    (root/"sources.json").write_text(json.dumps(records,ensure_ascii=False,indent=2),encoding="utf-8")
    print("PASS: 10 blank KiotViet-derived XLSX, headers verified; no business records")
if __name__ == "__main__":
    build(sys.argv[1])
