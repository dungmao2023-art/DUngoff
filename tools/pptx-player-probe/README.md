# Thử nghiệm bộ phát PPTX Apache-2.0

Chưa phải bộ phát chính của Dũng Office. Không thay Engine V2, không kích hoạt CI Windows từ probe này.

Ứng viên: https://github.com/ChristopherVR/ooxml (viewers/pptx/packages/vanilla).
Manifest upstream ghi version 4.5.0, Apache-2.0. Chưa xác minh bản npm 4.5.0 đã phát hành; nếu npm không tìm thấy phiên bản thì dừng, kiểm tra release và ghim phiên bản thực tế. Không tự động lấy package khác tên.
Tài liệu: https://christophervr.github.io/ooxml/pptx/vanilla/getting-started
Morph: https://christophervr.github.io/ooxml/pptx/user/presenting

Node >=22.12:
```sh
npm install
npm run dev
```
Mở URL localhost do Vite in ra, chọn file PPTX trên máy, bấm Trình chiếu. Không đưa file riêng vào repo, không tải file lên dịch vụ ngoài. CSP chặn nguồn mạng ngoài local; nếu thư viện cần tải thêm font hoặc asset, ghi nhận lỗi và đóng gói cục bộ thay vì nới chính sách. Không bật cộng tác hoặc AI. Nghiệm thu offline bằng bản build với `npm run build` và `npm run preview` sau khi cài dependency. Ghim lockfile, kiểm tra license và dependency trước khi tích hợp production.

Tiêu chí:
- Đọc đủ 11 slide, đúng ảnh, font, bố cục. Không sửa nguồn.
- Phát 10 Morph (2 giây mỗi cảnh) và 18 Animation (Fade, Wipe, Turn and Grow), so từng cảnh với PowerPoint.
- Kiểm tra đối tượng thực sự di chuyển/xoay/đổi kích thước, không đếm crossfade là Morph.
- Kiểm thử điều khiển chuột: trước/sau, chọn slide, laser, bút, xóa, màn đen/trắng, thoát; đo độ trễ và khung hình trên file thật.
- Nếu đạt, tích hợp player cục bộ trong Dũng Office qua WebView2/Qt phù hợp, chỉ chuyển bản sao PPTX hiện hành, giữ trình soạn thảo Engine V2. Không đưa thư viện vào bộ cài trước khi nghiệm thu và rà soát license.
- Bản thử nghiệm hiện chưa chạy npm, chưa kiểm tra tương thích file thật; không xem là đã hoàn thành tích hợp.
