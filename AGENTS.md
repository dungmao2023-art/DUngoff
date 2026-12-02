# Quy tắc làm việc với Dũng Office

## Giai đoạn hiện tại: 0 — khôi phục build và nghiệm thu đúng sản phẩm
- Dừng vá nhỏ Word/Excel/PDF/PPT ngoài giai đoạn này, trừ lỗi mất dữ liệu hoặc chặn build.
- Thứ tự: CI Windows và full installer xanh đúng SHA; cổng PPT native chạy executable đóng gói với fixture đặc trưng; sau đó đo callback engine Windows V2/CODA trước khi sửa luồng UI.
- Dùng một nhánh tích hợp/main và một installer đầy đủ. Ưu tiên PR theo mục tiêu, squash sau CI xanh. Không push liên tục khi CI của ứng viên đang chạy. Không dùng [skip ci] cho bất kỳ thay đổi mã, build, test, installer hay workflow.
- Kiểm cú pháp PowerShell bằng Parser.ParseFile, workflow bằng actionlint khi công cụ có sẵn; nếu không có, ghi rõ chưa kiểm, không đánh dấu PASS. Dùng patch hoặc thay thế chuỗi literal (không nội suy chuỗi thay thế chứa ký hiệu đô-la); đọc lại diff và file cuối trước khi kết thúc.
- Đọc checklist và RELEASE_PROGRESS.csv, đối chiếu main và CI đúng SHA. CSV chỉ đánh dấu integrated/accepted khi có Windows CI xanh cùng log GUI hoặc số đo phù hợp. Không ghi thêm bằng chứng bằng số commit đơn thuần.

## Kiến trúc đích sau khi qua giai đoạn 0
- Word/Excel: LOK một luồng sở hữu engine, API bất đồng bộ, đo callback INVALIDATE_TILES/UNO_COMMAND_RESULT trước khi bỏ SYNTH; không thêm waitInputIdle/sleep/processEvents trên đường UI.
- PowerPoint: DOM OOXML là nguồn dữ liệu duy nhất cho chỉnh sửa, lưu và trình chiếu. Tận dụng native player/model hiện có, không thêm đặc ca pptx-morph hay đường sửa PPTX qua LOK. Bảo toàn part không sửa; LOK chỉ dùng cho chuyển đổi hoặc render phụ. Kiểm file Trần Quốc Tuấn thật cục bộ trước phát hành; không upload tài liệu riêng tư lên repo công khai.
- PDF: một PDFium cho render và chỉnh sửa; giữ journal, thao tác ảnh, kiểm xuất. Phát triển chỉnh khối chữ, font fallback hợp pháp và phản hồi theo từng phím. Bỏ đường nạp PDF qua LOK khi có reader độc lập đã nghiệm thu.
- Cập nhật: phân biệt release app/engine, phiên bản nhất quán, xác thực gói và rollback an toàn.
- Được phép hợp nhất, thay thế, xóa mã, dependency và test cũ sau khi chứng minh phần thay thế đạt chức năng tương ứng; không giữ các đường xử lý song song vô hạn. Không xóa asset người dùng hay dữ liệu cần thiết.
- Giữ giấy phép, lưu nguyên tử, không ghi đè bản gốc ngoài lựa chọn rõ ràng của người dùng. Không công bố release nếu chưa được đồng ý; không báo đã build/test nếu chưa có kết quả.
