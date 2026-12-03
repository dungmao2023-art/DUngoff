# Kho dữ liệu offline – phạm vi và nguồn

Bộ cài giữ engine, chức năng và mẫu bố cục Word thiết yếu. Kho mẫu phổ thông và mẫu thiết kế PPT được xuất thành ZIP riêng, không tự tải khi mở app. Kho luật PDF là gói riêng, bắt đầu bằng 9 văn bản gốc (10 tệp, chờ kiểm thử crawler mở rộng). Không tuyên bố đây là văn bản hợp nhất hoặc đang có hiệu lực; kiểm tra https://vbpl.vn trước khi áp dụng. Nguồn Cổng TTĐT Chính phủ được lưu trong danh mục và provenance.json, SHA-256 từng PDF. Workflow tải từ các trang chính thức đã kiểm tra, không đoán đường dẫn, không phát hành ZIP thiếu tài liệu.

## MISA / KiotViet: file gốc, không mô phỏng

- SME2026: https://helpsme.misa.vn/2026/kb/lam-the-nao-de-nhap-khau-cac-danh-muc-so-du-chung-tu-tu-file-excel-vao-phan-mem/ — Tệp → Nhập khẩu từ Excel → chọn Danh mục/Số dư/Chứng từ → Tải tệp dữ liệu mẫu. Ưu tiên hàng hóa, KH, NCC, nhập/xuất kho, phiếu thu/chi, mua/bán.
- KiotViet: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/huong-dan-nhap-hang/tao-phieu-nhap-hang/ — Giao dịch → Nhập hàng → Tải file Excel mẫu.
- KiotViet danh mục: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/fnb-hang-hoa/danh-sach-hang-hoa/ — Danh mục → Import → Excel file. Phân biệt ngành hàng và giao diện 2026.

Các trang hướng dẫn xác nhận cách lấy tệp bên trong ứng dụng, chưa cung cấp URL XLSX gốc công khai đã xác minh cho các nghiệp vụ trên. Chưa có file gốc, quyền tái phân phối hoặc kết quả import thật: **BLOCKED**, không tự dựng file giả. Khi có file gốc được phép phân phối, giữ nguyên byte, đặt vào templates/misa-kiotviet với manifest id misa-kiotviet và catalog đúng đường dẫn; ghi nguồn, phiên bản, SHA-256, xác minh workbook và thử nhập vào đúng phần mềm. Bộ cài sẽ seed gói này như các gói có manifest khác. Người dùng mở bản sao, điền, lưu XLSX rồi nhập ở phần mềm đích; không cần API.

## Nhập gói

Kho mẫu và luật → chọn nhóm → Nhập mẫu ZIP hoặc Nhập luật ZIP. Không giải nén thủ công. Gói được kiểm tra id, CRC, đường dẫn, giới hạn kích thước, loại tài liệu, cài vào thư mục dữ liệu người dùng theo id, thay nguyên tử cùng id; không xóa tài liệu làm việc. Kho luật chỉ nhận PDF đã liệt kê, không nhận file thực thi. Gói cũ hơn hỏi trước. Bản cài chưa có gói hiển thị trạng thái rõ ràng.

Nghiệm thu cần chạy CI Windows/Linux, kiểm thử nhập đúng/sai gói và kiểm tra dung lượng file cài. Kho luật workflow riêng; không hứa tải thành công trước khi artifact xuất hiện.

## Nguồn bổ sung tháng 12/2026

Bốn trang chính thức đã đối chiếu tên tệp đính kèm: Luật 108/2025/QH15 (quản lý thuế), Luật 109/2025/QH15 (thuế TNCN), Nghị định 254/2026/NĐ-CP và Thông tư 91/2026/TT-BTC (hóa đơn, chứng từ điện tử). Trang công bố ghi ngày hiệu lực 01/07/2026; không kết luận về sửa đổi sau đó. Crawler phải lấy đủ file và kiểm tra PDF/CRC trước khi xuất ZIP phiên bản 2026.12.4.1.

MISA SME2026 còn có ZIP mẫu khai báo ban đầu trong Tiện ích → Bắt đầu làm việc với MISA SME: https://helpsme.misa.vn/2026/kb/html_29010000/ . Tài liệu yêu cầu giữ tên tệp, sheet, cột và cột bắt buộc. Đây là đường thu thập nhiều mẫu gốc cùng lúc, không phải URL tải công khai. KiotViet có các mẫu riêng nhập hàng, đặt hàng nhập, chuyển hàng, trả hàng nhập; hướng dẫn chính thức xác nhận lấy trong giao diện, không đưa file giả.
