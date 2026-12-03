# Gói mẫu nhập liệu theo phần mềm đích (X09)

Dũng Office đọc XLSX thật, không kết nối API MISA/KiotViet. Ba gói ZIP độc lập: `mau-nhap-misa-amis`, `mau-nhap-misa-sme`, `mau-nhap-kiotviet`. Mỗi gói dùng manifest.json (id/name/version), danh mục UTF-8 `00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv` (Duong_dan,Tinh_trang,Nguon_goc,URL,Dinh_dang) và tệp XLSX gốc. Không đặt mẫu in chứng từ vào gói nhập khẩu. Từng mẫu phải có nguồn, phiên bản/phân hệ, quyền phân phối và ca import thật trước khi gọi là tương thích.

Giao diện Xuất theo mẫu cho phép nhập gói ZIP đúng mã, chọn mẫu đã cài theo phần mềm, rồi ghép cột và xuất bản mới. Gói chung và tài liệu làm việc không bị thay. Không ghi bản xuất mặc định vào thư mục gói. Tệp mẫu gốc không đổi.

Nguồn hướng dẫn đã tra cứu 04/12/2026:
- KiotViet bán lẻ, nhập hàng: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/retail-giao-dich/nhap-hang/
- KiotViet danh sách hàng hóa: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/retail-hang-hoa/danh-sach-hang-hoa/
- AMIS Kho hàng: https://helpamis.misa.vn/amis-kho-hang/kb/nhap-khau-du-lieu-tu-excel/

Blocker: các hướng dẫn trên chỉ cách tải mẫu trong ứng dụng, chưa thu được workbook gốc và chưa xác minh quyền phân phối/nhập thật. Không có mẫu giả mang nhãn chính thức trong bộ cài. Test gói tổng hợp chỉ xác minh cài đặt/cách ly, không chứng minh tương thích với nhà cung cấp.
