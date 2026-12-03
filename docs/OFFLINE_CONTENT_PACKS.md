# Kho dữ liệu offline – phạm vi và nguồn

Bộ cài giữ engine, chức năng và mẫu bố cục Word thiết yếu. Kho mẫu phổ thông và mẫu thiết kế PPT được xuất thành ZIP riêng, không tự tải khi mở app. Kho luật PDF là gói riêng, bắt đầu bằng 5 văn bản gốc (6 tệp). Không tuyên bố đây là văn bản hợp nhất hoặc đang có hiệu lực; kiểm tra https://vbpl.vn trước khi áp dụng. Nguồn Cổng TTĐT Chính phủ được lưu trong danh mục và provenance.json, SHA-256 từng PDF. Workflow tải từ các trang chính thức đã kiểm tra, không đoán đường dẫn, không phát hành ZIP thiếu tài liệu.

## MISA / KiotViet: file gốc, không mô phỏng

- SME2026: https://helpsme.misa.vn/2026/kb/lam-the-nao-de-nhap-khau-cac-danh-muc-so-du-chung-tu-tu-file-excel-vao-phan-mem/ — Tệp → Nhập khẩu từ Excel → chọn Danh mục/Số dư/Chứng từ → Tải tệp dữ liệu mẫu. Ưu tiên hàng hóa, KH, NCC, nhập/xuất kho, phiếu thu/chi, mua/bán.
- KiotViet: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/huong-dan-nhap-hang/tao-phieu-nhap-hang/ — Giao dịch → Nhập hàng → Tải file Excel mẫu.
- KiotViet danh mục: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/fnb-hang-hoa/danh-sach-hang-hoa/ — Danh mục → Import → Excel file. Phân biệt ngành hàng và giao diện 2026.

Các trang hướng dẫn xác nhận cách lấy tệp bên trong ứng dụng, chưa cung cấp URL XLSX gốc công khai đã xác minh cho các nghiệp vụ trên. Chưa có file gốc, quyền tái phân phối hoặc kết quả import thật: **BLOCKED**, không tự dựng file giả. Khi có file gốc được phép phân phối, giữ nguyên byte, đặt vào templates/misa-kiotviet với manifest id misa-kiotviet và catalog đúng đường dẫn; ghi nguồn, phiên bản, SHA-256, xác minh workbook và thử nhập vào đúng phần mềm. Bộ cài sẽ seed gói này như các gói có manifest khác. Người dùng mở bản sao, điền, lưu XLSX rồi nhập ở phần mềm đích; không cần API.

## Nhập gói

Kho mẫu và luật → chọn nhóm → Nhập mẫu ZIP hoặc Nhập luật ZIP. Không giải nén thủ công. Gói được kiểm tra id, CRC, đường dẫn, giới hạn kích thước, loại tài liệu, cài vào thư mục dữ liệu người dùng theo id, thay nguyên tử cùng id; không xóa tài liệu làm việc. Kho luật chỉ nhận PDF đã liệt kê, không nhận file thực thi. Gói cũ hơn hỏi trước. Bản cài chưa có gói hiển thị trạng thái rõ ràng.

Nghiệm thu cần chạy CI Windows/Linux, kiểm thử nhập đúng/sai gói và kiểm tra dung lượng file cài. Kho luật workflow riêng; không hứa tải thành công trước khi artifact xuất hiện.
