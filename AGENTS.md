# Hướng dẫn làm việc với Dũng Office

Áp dụng toàn repo. Trước khi sửa mã, đọc [checklist nghiệm thu](docs/RELEASE_ACCEPTANCE_CHECKLIST.md) và [bảng trạng thái](docs/RELEASE_PROGRESS.csv), đối chiếu main hiện tại, PR mở, mã và kết quả CI đúng SHA.

- Không viết lại chức năng đã có chỉ vì note cũ ghi chưa làm. Tái hiện lỗi, kiểm UI → engine/player → packaging → runtime trước khi sửa.
- Windows PowerPoint dùng bộ phát OOXML hiện có. Animation, Transition, Morph đã có mã; ưu tiên bảo toàn, hồi quy file Trần Quốc Tuấn, mở/sửa/lưu/phát từ app hoàn chỉnh. Không thay bằng Fade giả.
- PDFium native đã có; ưu tiên chỉnh chữ/ảnh trực tiếp, độ trễ, Undo, xuất bản sao và kiểm mở lại. Không gọi lớp phủ là sửa native.
- Word và Excel tiếp tục sửa blocker thực tế độc lập; giữ toàn bộ công cụ trong một installer, không phát hành riêng.
- Không xóa chức năng, asset, dependency hoặc test đang hoạt động vì mục tiêu dọn dẹp. Giữ an toàn dữ liệu và giấy phép.
- Cập nhật một dòng bằng chứng/blocker ở ID tương ứng trong CSV; không tạo backlog/note theo ngày mới. Không coi mã, commit hoặc test fixture tổng hợp là nghiệm thu Windows thật.
- Không công bố release nếu chủ dự án chưa đồng ý. Không báo đã build/test nếu chưa có kết quả.
