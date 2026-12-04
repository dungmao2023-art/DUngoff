# Dũng Office — checklist nghiệm thu duy nhất

Cập nhật 03/12/2026 (đối chiếu main 97d6610 và CI 47061632741 PASS). Phân biệt mã đã tích hợp/CI PASS với nghiệm thu máy thật; các ô [ ] bên dưới là tiêu chí nghiệm thu, không phải tính năng chưa viết. Đây là nguồn yêu cầu chính, cùng [RELEASE_PROGRESS.csv](RELEASE_PROGRESS.csv) là bảng trạng thái 48 nhóm. Không dùng ghi chú cũ làm backlog mới. [Lịch sử đầy đủ trước khi tinh gọn](https://github.com/dungmao2023-art/DUngoff/blob/6432704bbf7371df34a10adb6d99b30633c8c2fc/docs/RELEASE_ACCEPTANCE_CHECKLIST.md) vẫn nằm trong Git. Các ca chưa có bằng chứng nghiệm thu giữ nguyên [ ].

## Trạng thái và ưu tiên hiện hành

| Việc | Đã có trong mã nguồn | Phần còn cần xử lý / xác minh |
|---|---|---|
| P03–P06: PowerPoint | Bộ phát OOXML Windows, animation/timing, transition, Morph, timeline; bản vá chuyển PPTX gốc sang player: 6c961474, ab7c9ee9 | Regression file Trần Quốc Tuấn: mở trong app, sửa, lưu bản sao giữ timing, F5, ESC, màu nền, Morph và hiệu ứng khác Fade. Kiểm bộ cài đúng SHA. Chưa có kết quả máy thật mới. |
| D04: PDF | PDFium native text/image, chỉnh màu/cỡ, RAM history, inline editor; sidebar native theo đối tượng (973e164f, f1afdf16); CI 47037477323 PASS kiểm thử realtime RAM và kéo ảnh | Đo độ trễ click/gõ/Enter, chữ Việt, font/layout/link/form và file scan/ký số trên tài liệu thực; không viết lại native editor. |
| X01–X05: Excel | Đã có chức năng nền, trợ lý Tôi muốn theo selection (0b968837, 7f269bef, f1afdf16), chuyển thao tác drag thường sang engine owner thread với hàng đợi giới hạn (611463d9, 46fef86d) | Đo lag thực tế, callback invalidate và dữ liệu/Undo; chỉ sửa lỗi tái hiện, không triển khai lại drag hoặc sidebar. |
| W02: Word | Native wrap/anchor/resize đã có bằng chứng CI lịch sử | Kiểm kéo ảnh và wrap trong bộ cài Windows mới; chỉ sửa lỗi tái hiện được. |
| A08: Bộ cài/update | Main 97d6610: CI 47061632741 Windows/Linux PASS; full setup 0.1.0 x64, SHA256, Defender, repair và rollback tự động khôi phục đúng executable, giữ nguyên tài liệu | Nghiệm thu Windows người dùng và các biến thể lỗi mất mạng/kill ngoài CI; ứng viên gộp #259 chưa PASS toàn bộ. |

## Cổng Stable tích hợp — 03/12/2026

Phần này là thứ tự nghiệm thu của các ID hiện có, không tạo backlog/điểm thứ hai. Baseline mới nhất: [CI #47027050313](https://github.com/dungmao2023-art/DUngoff/actions/runs/47027050313) main f1afdf16 PASS; [CI #47037477323](https://github.com/dungmao2023-art/DUngoff/actions/runs/47037477323) ứng viên 18239a88 Windows/Linux PASS, full installer, rollback và warmup PASS. PR #254 đã merge thành 97d6610; [CI main #47061632741](https://github.com/dungmao2023-art/DUngoff/actions/runs/47061632741) PASS Windows/Linux. Không chuyển PASS baseline sang SHA mới hoặc coi fixture là nghiệm thu máy thật.

| Thứ tự / ID | Cổng bắt buộc và ca kiểm thử cụ thể | Bằng chứng còn thiếu |
|---|---|---|
| 0 / A08 | Một full installer Windows x64 từ main, version app/registry/installer khớp, SHA256, Defender, cài sạch và mở 4 công cụ, nâng cấp giữ dữ liệu, gỡ an toàn | Main 97d6610 CI 47061632741 PASS, artifact 15699258110; bộ cài 0.1.0 x64 249 MiB, SHA256 ba1a66cbee6720d17dbb9f5d9055408c8621fd3456fd031f37f66738d164e2ca. Ứng viên #259 SHA 262557d1 đang CI 47064808406; chưa áp dụng PASS main cho SHA này. |
| 1 / A10, A02, W01, X01 | Đo Word gõ tiếng Việt và chọn đoạn, Excel kéo vùng trên 5.000 dòng, cuộn/zoom, đổi tab khi engine bận; đo callback thật INVALIDATE_TILES/UNO_COMMAND_RESULT, input-to-paint p50/p95/p99 và RAM, không mất sự kiện cuối | Drag bất đồng bộ giới hạn đã tích hợp 611463d9/46fef86d; CI 47037477323 engine/render/IME PASS; chưa có benchmark đầy đủ hoặc xác minh toàn bộ đường gọi engine bất đồng bộ. |
| 2 / D04, D06 | Nghiệm thu native PDF text/image editor đã có: Unicode, Undo/Redo, kéo ảnh, lưu/mở lại, giữ font/vector/link/form; OCR scan, cảnh báo chữ ký | CI 47037477323 Windows/Linux native PDF và OCR vi/en PASS fixture; cần fidelity/latency và GUI trên tài liệu thực, không làm lại editor/OCR. |
| 3 / P01–P06 | Nghiệm thu bộ phát OOXML, timeline, Morph, handoff và editor hiện có bằng PPTX Trần Quốc Tuấn gốc: sửa, lưu, F5/ESC, so timing/relationships/nền/master/font, xác minh mức chia sẻ model editor/player | CI 47037477323 Windows packaged native 11-slide Morph/entrance, handoff và timeline PASS; có ppt-local-acceptance-runner. Deck gốc và kiến trúc model thống nhất chưa xác minh. |
| 4 / A08, A04 | Nghiệm thu updater đã tích hợp: bản phục hồi đúng version/hash, journal, khóa, lỗi mất mạng/hash/kill/health; giữ tài liệu/cấu hình, không lặp rollback | Main 97d6610 CI 47061632741 Windows PASS real repair adapter, giữ binary sửa đổi/ngoài inventory, từ chối xóa khi inventory hỏng, failed target health → khôi phục full installer trước, executable và tài liệu nguyên vẹn. Các biến thể gián đoạn ngoài CI/máy thật chưa xác minh. |
| 5 / A06, A03, A07, X02 | Nghiệm thu top/left/right theo ngữ cảnh đã có, panel đảo chiều nhanh, DPI 100/125/150/200%, 800×600 tới 1920×1080; không giữ trạng thái tab cũ | 5ac38f58/0a2891de animation/reversal; f1afdf16 sidebar bốn công cụ. CI main 47027050313 PASS; còn GUI/DPI thực tế và lỗi cụ thể. |
| 6 / A10 | Nghiệm thu preload idle cả 4 công cụ đã có, cold/warm, RAM và hủy khi nhập liệu | Main 97d6610 CI 47061632741 PASS installed executable, Word/Excel/PPT/PDF đo 2 lần mỗi loại, không sót hidden documents. Còn so sánh p95/RAM máy thật; không triển khai lại preload. |
| 7 / toàn bộ B0/B1 và P0 | Chạy regression các ca còn mở ở dưới; lưu/mở lại, dữ liệu không mất, kiểm license/notice; chặn phát hành nếu có lỗi P0, không đánh dấu accepted khi chỉ CI PASS | Chỉ phát hành sau bằng chứng đúng SHA và chủ dự án đồng ý |

### Bằng chứng nghiệm thu bắt buộc cho mỗi ca
- Ghi ID/ca, SHA ứng viên, run URL, OS/cấu hình/RAM/DPI, tệp fixture hoặc hash (không upload tài liệu riêng tư), thao tác, kết quả mong đợi/thực tế, log/ảnh hoặc số đo.
- Trạng thái: TODO → code → CI PASS → runtime PASS → accepted. FAIL/BLOCKED phải ghi nguyên nhân và ca tái hiện; không tăng stage CSV chỉ vì thêm checklist.
- Khởi động: hiển thị tiến độ thực 5 bước (engine + 4 Office); Basic chỉ tạo khi mở, thông báo nạp riêng, tên bước, bỏ qua nạp trước; ứng viên không nạp khi có thao tác/tài liệu, chưa kiểm p95 Windows. Lệnh native đồng bộ vẫn có thể chặn trong một bước; không tuyên bố async hoàn toàn.
- Mốc hiệu năng đề xuất để đo và xác nhận với chủ dự án: input-to-paint p95 ≤ 100 ms khi gõ/chọn, không treo UI ≥ 500 ms trong chuỗi thao tác thường, preload không làm xấu p95; ghi cả cold/warm và peak RAM, không loại mẫu chậm. Đây là mục tiêu mới, chưa phải kết quả đo.
- Không mua thêm SDK/API/VPS chỉ để nghiệm thu. File PPTX gốc và test tương tác Windows thực hiện cục bộ; dùng runner hiện có. Không tự phát hành tag, không bỏ qua kiểm thử hay dùng patch thay full installer.

### Quy tắc bắt buộc mỗi lượt
1. Đọc main mới nhất, bảng trạng thái, mã nguồn liên quan và PR đang mở trước khi sửa. Yêu cầu "đẩy nhanh" nghĩa là xử lý blocker thực tế, không làm lại chức năng cũ hay tạo báo cáo thay cho sửa lỗi.
2. Ưu tiên an toàn dữ liệu, lỗi hồi quy OOXML/PDF, sau đó xử lý song song các lỗi độc lập Word/Excel và bộ cài. Không tách bản phát hành theo công cụ.
3. Phân biệt chưa triển khai / đã có mã / đã tích hợp / CI đạt / Windows thật đạt. Chỉ ghi PASS kèm SHA, ca kiểm thử, kết quả thật. Test fixture tổng hợp không thay thế file Trần Quốc Tuấn.
4. Nếu đã có tính năng, tái sử dụng, kiểm đường gọi từ UI, packaging, runtime và dữ liệu trước khi thêm thuật toán. Không xóa player, asset, tính năng hay test đang hoạt động khi dọn mã.
5. Ghi một dòng bằng chứng hoặc blocker mới nhất ở đúng ID trong CSV, không nối thêm nhật ký theo ngày vào checklist. Giữ tiêu chí nghiệm thu, 48 ID và lịch sử Git; không tự tăng điểm.
6. Không force push, không ghi đè thay đổi người khác, không phát hành công khai khi chưa được chủ dự án đồng ý. Chỉ build engine khi có blocker thực. Test lại tích hợp Windows và bộ cài.

## Cổng nghiệm thu công sở — ưu tiên cơ bản (27/11/2026, chủ dự án xác nhận)
Phần này là các ca nghiệm thu con của 48 ID hiện có, KHÔNG phải bảng điểm thứ hai. Không đổi trọng số hoặc stage chỉ vì tạo checklist. Cổng B0/B1 là yêu cầu sử dụng hằng ngày; B2 làm sau hoặc khi có blocker độc lập. Không bỏ P0 cũ khỏi phạm vi dự án; chức năng nâng cao chưa đạt phải ghi rõ giới hạn, không quảng cáo. Mốc 50% chỉ là checkpoint, không phải đủ phát hành hoặc lý do dừng nếu cổng cơ bản chưa đạt.

### B0 — an toàn dữ liệu, thao tác và bộ cài (ưu tiên tuyệt đối)
- [ ] A01.1 Tạo DOCX/XLSX/PPTX từ trống; nhập nội dung Unicode, lưu, đóng, mở lại; đối chiếu nội dung/định dạng trên MS Office.
- [ ] A01.2 Mở file có sẵn, sửa một phần, Save As sang tên mới; hash nguồn không đổi; Cancel không tạo file.
- [ ] A04.1 Undo/Redo liên tiếp sau gõ, dán, xóa, định dạng; không thay đổi dữ liệu ngoài vùng.
- [ ] A04.2 Tắt bất thường khi đang chỉnh; khôi phục bản tự lưu; chọn giữ/bỏ; không ghi đè nguồn.
- [ ] A04.3 File khóa/read-only/đầy đĩa/đích đã tồn tại: báo lỗi rõ, giữ bản gốc và nội dung chưa lưu; không báo thành công giả.
- [ ] A02.1 Windows thật: Telex/VNI/IME, dấu tiếng Việt, caret nhấp nháy, click đúng vị trí, kéo chọn, Backspace/Delete, Ctrl+A/C/X/V/Z/Y, Enter, Tab.
- [ ] A02.2 DPI 100/125/150/200%; zoom, cuộn, chuột và bàn phím không lệch vị trí.
- [ ] A03.1 Mở đồng thời 2 file mỗi loại; tab phân loại; đổi tab/sheet; lưu/đóng đúng file, hủy đóng khi chưa lưu.
- [ ] A05.1 In/xem trước từ Word/Excel/PPT/PDF; chọn phạm vi, A4, hướng giấy, lề, chữ Việt; kiểm PDF xuất và máy in thật.
- [ ] A06.1 Ribbon/panel vừa 800×600, 1366×768, 1920×1080; không che thao tác bắt buộc; DPI kiểm thật.
- [ ] A07.1 Thu nhỏ/restore FloatMenu, mở đúng công cụ/tab, không mất file chưa lưu.
- [ ] A08.1 Bộ cài đúng SHA main, SHA256; Windows sạch cài/mở đủ bốn công cụ, nâng cấp/gỡ không mất dữ liệu.
- [ ] A09.1 Inventory dependency/license/notice, font và từ điển; kiểm offline, không tự tải binary hoặc thực thi macro không được phép.
- [ ] A10.1 Đo thời gian mở/lưu, RAM và độ phản hồi trên máy thật với 5.000 dòng, 30 slide, 100 trang PDF; ghi cấu hình và kết quả.

### B1 — Word: ca làm việc hành chính
- [ ] W01.1 Soạn văn bản 3 trang tiếng Việt: chọn đoạn, font/cỡ/màu, đậm/nghiêng/gạch chân, căn trái/phải/giữa/đều, spacing, indent; Undo/Redo và roundtrip.
- [ ] W01.2 Bullet/numbering nhiều cấp, tiếp tục và khởi động lại danh sách.
- [ ] W02.1 Tạo bảng 4×5; chèn/xóa hàng cột, gộp/tách, chỉnh rộng/cao; giữ nội dung khi lưu.
- [ ] W02.2 Chèn ảnh, resize giữ tỷ lệ, wrap, kéo vị trí; link, ký hiệu, ngắt trang.
- [ ] W03.1 A4, lề tùy chỉnh theo nhu cầu hành chính, portrait/landscape, header/footer, số trang; kiểm preview/in.
- [ ] W03.2 Heading 1–3, tạo TOC thật, sửa heading và cập nhật mục lục; mở lại DOCX.
- [ ] W03.3 Footnote/endnote, số trang và section; không mất nội dung.
- [ ] W04.1 Tìm/thay một và tất cả, phân biệt hoa thường, đếm từ; test dấu Việt, hủy thao tác.
- [ ] W04.2 Kiểm chính tả tiếng Việt bằng từ điển có license xác minh; phân biệt kiểm âm tiết.
- [ ] W05.1 Mẫu công văn, đơn, hợp đồng; số tiền thành chữ, ngày, chuyển mã; mail merge từ Excel/CSV có Unicode.
- [ ] W06.1 Comment thêm/sửa/xóa; Track Changes bật/tắt, chấp nhận/từ chối; giữ review cũ và mở lại MS Word.

### B1 — Excel: ca làm việc bảng tính
- [ ] X01.1 Nhập số/chữ/công thức, F2/double click, thanh công thức, chọn ô/vùng và chuyển sheet; IME và Undo.
- [ ] X01.2 Copy/cut/paste vùng có công thức, số, ngày, mã 001; giữ dữ liệu ngoài vùng; paste values không đổi style; Undo khôi phục chính xác. #110 là probe, chưa bật GUI.
- [ ] X02.1 Thêm/xóa/đổi tên/nhân đôi/di chuyển sheet; hàng/cột; merge/wrap/resize; định dạng số, ngày, tiền, %, custom; lưu XLSX.
- [ ] X03.1 SUM/AVERAGE/COUNT/IF/SUMIF(S)/COUNTIF(S), VLOOKUP/XLOOKUP/INDEX/MATCH, tham chiếu tương đối/tuyệt đối/liên sheet; lỗi công thức đúng.
- [ ] X03.2 Tôi muốn tự nhận ô/vùng đang chọn, đủ đối số từng hàm, chọn ô kết quả, đổi sheet không ghi nhầm.
- [ ] X04.1 FillDown/Right, chuỗi ngày/số, kéo fill handle; công thức và tham chiếu cập nhật đúng.
- [ ] X05.1 Filter, sort một/nhiều khóa, freeze; dữ liệu nguyên hàng, header và công thức không lệch.
- [ ] X05.2 Conditional formatting, data validation/dropdown, bảo vệ sheet; kiểm XLSX thật.
- [ ] X06.1 Tạo biểu đồ cột/đường/tròn từ vùng; sửa tiêu đề, nguồn, loại; thay dữ liệu cập nhật chart; lưu và mở lại Excel.
- [ ] X07.1 Tạo PivotTable thật từ vùng có tiêu đề, chọn row/column/value, SUM/COUNT; sửa cấu hình, refresh sau đổi số và nhóm; kiểm cache và output XLSX.
- [ ] X08.1 CSV nhập/xuất Unicode, dấu phân cách/quote/newline, mã dài/0 đầu; dedup/đối soát; số thành chữ không phá định dạng.
- [ ] X09.1 Import/export mẫu MISA/KiotViet chính thức; nếu thiếu fixture thì ghi blocker, không bịa tương thích.
- [ ] X10.1 Power Query cơ bản: chọn nguồn CSV/XLSX/sheet, lọc/sort, kiểu dữ liệu, join/group, lưu recipe, chạy lại; preview, xuất bản sao; không gọi là M đầy đủ.

### B1 — PowerPoint: ca làm bài thuyết trình
- [ ] P01.1 Chèn/sửa textbox, ảnh/hình, kéo/resize/rotate; căn chỉnh, thứ tự lớp, nhóm/bỏ nhóm; nhiều đối tượng, Undo/Redo.
- [ ] P02.1 Tạo/xóa/nhân đôi/sắp xếp slide, layout, thumbnail, notes; mở lại PPTX.
- [ ] P03.1 F5/Shift+F5, chuyển slide/phím ESC, quay đúng slide; toàn màn hình/cửa sổ, màn hình ngoài.
- [ ] P04.1 Transition cơ bản, thời gian và advance; áp dụng cho một/nhiều slide; theme/master/layout cơ bản.
- [ ] P05.1 Appear/Fade, nhiều đối tượng, click, duration/delay/order; phát thật PowerPoint/Impress, không ghi đè timing cũ.

### B1 — PDF: ca xử lý tài liệu
- [ ] D01.1 Đọc PDF văn bản/scan/mật khẩu, trang/zoom, tìm tiếng Việt, chọn/copy chữ, hiển thị kết quả; lỗi mật khẩu rõ.
- [ ] D02.1 Gộp/tách/xoay/xóa/sắp xếp/nén; preview, page count, hash nguồn, đích không ghi đè; xác nhận trước khi bỏ mã hóa.
- [ ] D03.1 Chỉnh bản sao ODG chữ/ảnh/hình, Undo, xuất PDF, đối chiếu layout; thông báo giới hạn, không gọi là sửa stream gốc.
- [ ] D05.1 Watermark, số trang, chữ Unicode và ảnh; xem trước, font nhúng, đúng vị trí/trang.
- [ ] D06.1 OCR vie/eng trên Windows thật: đa trang, hủy, TXT/searchable PDF; kiểm chất lượng chữ và lớp text; cảnh báo raster, không trộn nguồn đổi.
- [ ] D07.1 Chú thích/điền form cơ bản nếu khả thi; lưu bản sao và xác minh, không coi overlay là redaction.

### B1 — Tiện ích cần cho công sở
- [ ] E01.1 Mẫu Word/Excel/PPT thường dùng mở/lưu thật, phân loại, nguồn và giấy phép rõ; không đếm mẫu trùng.
- [ ] E03.1 Notes/Calendar/tác vụ lưu local, nhắc lịch, backup/restore.
- [ ] E06.1 Hướng dẫn tiếng Việt: cài đặt, tạo/lưu/in, giới hạn tính năng, lỗi thường gặp và cập nhật.
- [ ] E02.1 Kho luật có link chính thức, ngày kiểm tra, hiệu lực; không tự tạo nội dung luật.
- [ ] E04.1 Góp ý, email đích do chủ xác nhận; E05.1 kiểm tool thực tế, license/checksum và báo thiếu dependency.

### B2 — mở rộng sau khi chức năng cơ bản ổn định
X11/X12/X13 (M, VBA, macro), P06 (chỉ phần hiệu ứng nâng cao chưa hỗ trợ), D07 (redaction thật/chữ ký nâng cao), E02/E05 nâng cao. D04 sửa PDF native là ưu tiên hiện hành. Không xóa các ID hoặc giảm tiêu chí cũ; chỉ đổi thứ tự thực hiện.


## P0 — dùng chung cả bốn công cụ
- [ ] A01 Mở, tạo, sửa, lưu, Save As, mở lại DOCX/XLSX/PPTX/PDF; kiểm nội dung, ảnh, công thức và định dạng, không ghi đè nguồn ngoài ý muốn. CI #27 là cơ sở, cần test bản tổng hợp.
- [ ] A02 Nhập tiếng Việt (Telex/VNI/IME), caret nhấp nháy, click, kéo chọn, Ctrl+A/C/X/V/Z/Y, double click, phím tắt, cuộn/zoom trên từng loại. Test Windows thật, kể cả DPI 125/150/200%.
- [ ] A03 Đa tab theo loại, đổi tab, đóng/đóng tất cả, cảnh báo chưa lưu, không nhầm tài liệu/sheet; thử với nhiều file cùng lúc.
- [ ] A04 Tự lưu, khôi phục crash, không mất dữ liệu; test tắt bất thường, dung lượng đĩa thấp, file khóa, nguồn read-only; kiểm lưu bản sao và không mất bản gốc.
- [ ] A05 In/xem trước/PDF export: trang đúng, lề đúng, chọn trang, PDF chữ Việt, máy in thật; test từ từng công cụ.
- [ ] A06 UI desktop: 800x600, 1100x700, 1366x768, 1920x1080, DPI; panel trái/phải, menu ribbon, tương phản, không tràn chữ, bàn phím. Ảnh CI không thay test tay.
- [ ] A07 FloatMenu 4 công cụ holo xếp dọc, thu nhỏ/ẩn/restore, mở đúng tab, nhiều màn hình, taskbar native. #25 merged; #37 merged, CI Windows/Linux PASS, chưa test native.
- [ ] A08 Cài/gỡ/nâng cấp OneClick trên Windows sạch, mở cả 4 công cụ, không cần admin nếu có thể, không ghi đè dữ liệu cá nhân; xác minh artifact đúng SHA main tích hợp, hash SHA256. Chưa public.
- [ ] A09 Audit giấy phép LibreOffice/Qt/qpdf/Tesseract/font/từ điển/template/công cụ ngoài; ghi nguồn, notice, không bắt trả phí, không tự tải code không xác minh. Kiểm quyền, offline, privacy và update an toàn.
- [ ] A10 Độ mượt và RAM: file lớn, 5000+ hàng, nhiều slide/trang, không treo, kiểm log và timeout; đo trên máy thật.

## P0 — Word
- [ ] W01 Gõ/sửa/chọn đoạn, font, size, màu, đậm/nghiêng/gạch/chỉ số, căn lề đoạn, bullets/numbering, thụt lề, giãn dòng; kiểm DOCX roundtrip.
- [ ] W02 Bảng (chèn/xóa hàng/cột, gộp, chỉnh kích thước), ảnh (chèn/resize/wrap), liên kết, ký hiệu, ngắt trang; test GUI.
- [ ] W03 Khổ A4, ngang/dọc, lề Việt tùy chỉnh, header/footer, số trang, footnote/endnote, dàn ý, TOC tự cập nhật. #16 có test header/footer/chú thích; TOC chưa xác minh.
- [ ] W04 Tìm/thay, đếm chữ, chọn/đổi hoa thường, kiểm chính tả Việt thực tế; phân biệt bộ kiểm âm tiết với từ điển.
- [ ] W05 Trợ lý Tôi muốn, số tiền thành chữ, mẫu hành chính, ngày tháng, TCVN3, mail merge. #30 merged; cần test thực tế và kiểm mẫu chuẩn.
- [ ] W06 Track Changes, comment, lưu lại không mất review hiện có; kiểm roundtrip, chưa xác nhận đầy đủ.

## P0 — Excel
- [ ] X01 Nhập ô, F2, double click, IME, chọn ô/vùng, nhiều sheet, con trỏ, thanh công thức; test Windows.
- [ ] X02 Thêm/xóa/đổi tên/nhân đôi/di chuyển sheet, hàng/cột; merge, wrap, width/height, định dạng số/ngày/tiền/%/custom; lưu XLSX.
- [ ] X03 Hàm cơ bản + tra cứu/điều kiện/mảng, lỗi công thức, trợ lý Tôi muốn tự điền tham chiếu và ô kết quả, đổi sheet an toàn. #35 merged; GUI chưa xác minh. XLOOKUP/FILTER/SORT/UNIQUE đã test engine Windows, Linux cũ có giới hạn.
- [ ] X04 FillDown/Right/Series và tay nắm kéo điền thật; nút có, kéo handle chưa xác minh.
- [ ] X05 Lọc/sort/freeze, định dạng điều kiện, validation, bảo vệ sheet; kiểm XLSX thật.
- [ ] X06 Biểu đồ thật lưu XLSX, chỉnh nguồn/loại/tiêu đề; chưa xác minh XML và GUI. Không coi tổng hợp bảng là chart. #44 xuất chart OOXML trong báo cáo mới, Linux PASS, chờ Windows và merge.
- [ ] X07 PivotTable thật tạo/sửa/refresh, lưu và mở lại XLSX; #36 merged, chỉ tổng hợp đọc dữ liệu, không phải PivotTable.
- [ ] X08 CSV, làm sạch/trùng/đối soát, mã dài/0 đầu, chuyển số thành chữ, xuất theo mẫu. #23/#32/#34 merged, cần test dữ liệu thật.
- [ ] X09 MISA/KiotViet (ưu tiên), FAST/Sapo sau: import file xuất, chọn mẫu chính thức đúng phiên bản, mapping tái sử dụng, cảnh báo thiếu/thừa, xuất mới và nhập thử vào phần mềm đích; không tuyên bố tương thích nếu chưa thử.

## P1 — Excel nâng cao (không quên)
- [ ] X10 Power Query cơ bản: nguồn CSV/XLSX, chọn sheet, tiêu đề, đổi tên/chọn cột, lọc/sort, làm sạch, kiểu dữ liệu, join/group, xem trước, lưu quy tắc và chạy lại. Không gọi là Power Query M đầy đủ.
- [ ] X11 Power Query M/connection/query OOXML: bảo toàn phần chưa hỗ trợ; kiểm refresh và tương thích MS Excel, không xóa query. #41 merged (CI Windows/Linux PASS), chỉ cảnh báo nguy cơ mất connections/queryTable, chưa bảo toàn query.
- [ ] X12 VBA: kiểm mở/lưu XLSM giữ vbaProject.bin, chạy macro fixture vô hại khi có sự đồng ý, không bật macro tự động; VBA object model tương thích từng phần, không hứa 100%. Chưa có bằng chứng đầy đủ.
- [ ] X13 Macro ghi thao tác, quản lý macro, cảnh báo bảo mật và test tương thích; triển khai sau X12.

## P0 — PowerPoint
- [ ] P01 Chữ, ảnh, hình khối, kéo thả/resize/rotate, căn chỉnh, thứ tự lớp, chọn nhiều đối tượng, nhóm; kiểm PPTX roundtrip.
- [ ] P02 Thêm/xóa/nhân đôi/đổi thứ tự slide, layout, thumbnail, notes; test lưu.
- [ ] P03 Trình chiếu toàn màn hình/cửa sổ, phím tới/lui, thoát và về đúng slide, màn hình ngoài; kiểm ứng dụng Windows tích hợp.
- [ ] P04 Transition + Slide Master; kiểm timing và Morph khi chiếu, nhiều master/layout, theme, font và đối tượng master.
- [ ] P05 Animation: Kiểm bộ phát OOXML hiện có: Appear/Fade và các hiệu ứng khác, nhiều đối tượng, duration/delay/order. Nghiệm thu PPTX trong PowerPoint, kéo thả thật; không sửa timing có sẵn.
- [ ] P06 Animation nâng cao: With Previous/After Previous, exit/emphasis/motion path, timeline, chỉnh hiệu ứng cũ, preview thực sự. Tái sử dụng bộ phát OOXML và timeline hiện có; chỉ bổ sung hiệu ứng còn thiếu sau khi tái hiện lỗi. Phải có test XML + trình chiếu.

## P0 — PDF
- [ ] D01 Mở/đọc, zoom, trang, chọn chữ, tìm chữ, copy, preview, file có mật khẩu; cần kiểm chữ Việt, file scan. #39 merged (CI Windows/Linux PASS) tìm lớp chữ, phạm vi trang, đoạn trích, đọc/copy; chưa highlight canvas.
- [ ] D02 Gộp/tách/xoay/nén/sắp xếp/xóa trang/ảnh PDF, số trang, watermark, xem trước; qpdf kiểm output và giữ nguồn.
- [ ] D03 Chỉnh realtime qua bản sao ODG, chữ/ảnh/hình, undo/redo, lưu ODG, xuất PDF, đối chiếu bản gốc. #15/#26/#27 merged, cần GUI, fidelity; không phải sửa stream PDF gốc.
- [ ] D04 Chỉnh sửa PDF gốc có cấu trúc: chọn đoạn/chữ, sửa trực tiếp, giữ font/layout và vector, không mất chữ ký/biểu mẫu/link ngoài ý muốn. Native PDFium text/image và inline editor đã tích hợp; fixture realtime CI PASS, còn fidelity/GUI tài liệu thực; không giả lập bằng lớp phủ rồi gọi là sửa gốc. Tách khỏi redaction bảo mật.
- [ ] D05 Lớp phủ chữ Việt Unicode và ảnh theo vị trí, preview thật; kiểm font nhúng/không mất nét. ASCII/ảnh đã có; #42 Unicode vector đã vá lỗi font Windows, chờ CI mới.
- [ ] D06 OCR tiếng Việt/Anh đa trang, dừng, TXT, searchable PDF (#22/#31 merged), kiểm layer chữ, chất lượng OCR, cài Tesseract/gói ngôn ngữ hợp pháp; bản raster không giữ vector/link, cảnh báo. #40 merged (CI Windows/Linux PASS, runtime discovery), CI 47037477323 Windows offline OCR vi/en PASS; còn GUI/máy thật và chất lượng tài liệu thực.
- [ ] D07 Form/annotation/highlight, chữ ký tài liệu, redaction đúng nghĩa; đánh giá khả thi, không quảng cáo đã có nếu chưa test.

## P0/P1 — hệ sinh thái miễn phí
- [ ] E01 Kho mẫu Word/Excel/PPT: kiểm từng mẫu thực mở/lưu, lọc đúng loại, nguồn/giấy phép, số lượng thực tế; phân nhóm doanh nghiệp/kế toán/nhân sự/cá nhân/học sinh/sinh viên. Không giả định đủ 100/170 mẫu.
- [ ] E02 Kho luật: nguồn chính thức, hiệu lực và văn bản thay thế, thời điểm cập nhật; không tự đưa nội dung pháp lý chưa xác minh.
- [ ] E03 Notes/Calendar/việc/liên hệ: lưu cục bộ, nhắc lịch, lọc, backup/restore, không mất JSON; panel phải #19 merged, chưa nghiệm thu.
- [ ] E04 Góp ý: form lớn, cam kết miễn phí/cập nhật trọn đời, email do chủ xác nhận, gửi qua mail client hoặc backend được phép. #29 merged; chủ dự án xác nhận suvietdc@gmail.com ngày 05/12/2026, cấu hình mặc định trong ứng viên; chưa CI và chưa kiểm gửi thật.
- [ ] E05 Hộp công cụ ngoài: kiểm từng tính năng, dependency, checksum, giấy phép, khi thiếu báo rõ, không chạy lệnh ngoài trái phép.
- [ ] E06 Hướng dẫn tiếng Việt, onboarding, lỗi rõ, hỗ trợ update, bộ cài ổn định; macOS sau Windows.


## Cổng nghiệm thu công cụ phụ (E01–E06, X08–X10, A05/A09)

Yêu cầu chủ dự án: rà tất cả công cụ phụ từ giao diện đến đầu ra, không chỉ kiểm thử lõi. Các dòng dưới là ca con của các ID hiện có, không tạo bảng tiến độ thứ hai. Baseline PR #270 CI 47335097317 Windows/Linux PASS; các ca chưa kiểm đầu-cuối giữ nguyên [ ]. Không dùng tệp riêng tư trong fixture công khai.

| Ca | Nhóm | Tiêu chí nghiệm thu | Trạng thái / blocker |
|---|---|---|---|
| E05.1 | Hộp công cụ | Mở tất cả 16 tool tích hợp bằng thẻ thật, quay lại, tìm không dấu, ghim, resize/DPI; mọi nút có đường xử lý | CI 47422627561 Windows: cả 16 thẻ mở/đóng PASS; test đầy đủ từng nút và DPI còn mở |
| E05.2 | Chụp màn hình | Chụp vùng/cửa sổ/full, nhiều màn hình/DPI, hotkey, crop/blur/mosaic, Undo, PNG/JPG/PDF, clipboard và chèn Word/Excel/PPT | CI 47422627561: cả 16 thẻ mở/đóng PASS nhưng DOCX pixel FAIL trên Windows (PNG paste báo nhận); thay bằng InsertGraphic từ PNG tạm và giữ nguồn, kiểm đầu ra DOCX/XLSX/PPTX; chưa CI, DPI/hotkey thật còn mở |
| E05.3 | Tệp và thư mục | Đổi tên, trùng lặp, so sánh, dung lượng, sắp xếp, đường dẫn, dọn/quét link; kiểm preview, hủy, Undo và lỗi quyền | Core PASS trước thay đổi; ứng viên chặn phát lại nhật ký hoàn tác, xác minh SHA-256 cả bản giữ và bản chuyển, hủy preview khi đổi cấu hình; regression chưa CI; GUI từng nút, đường dẫn dấu và .lnk thật còn mở |
| E05.4 | Tìm tệp | Tên/nội dung, PDF/OOXML, không dấu, lọc, hủy, chỉ mục, không khóa UI; đo RAM | Core PASS; GUI/Windows Search thực tế còn mở |
| E05.5 | Mail merge | Tạo trường, ghép dữ liệu, DOCX/PPTX/XLSX, xuất từng người/gộp Word, mở lại, không ghi đè; xuất PDF nếu hỗ trợ | Core và output PASS; ứng viên kế tiếp nối xuất PDF từng người bằng engine sẵn có, kiểm GUI tạo 2 PDF và hash mẫu gốc, chưa CI; fidelity và máy thật còn mở |
| E05.6 | Đồng hồ | Bắt đầu/dừng/reset, countdown hết giờ, đóng/mở lại, báo đúng | Format/core PASS; đã sửa đồng hồ monotonic, giữ thời gian khi chuyển trang, reset/thông báo; test thao tác countdown, pause/resume và chuyển trang chưa CI |
| E05.7 | Tool ngoài | Thiếu runtime báo rõ, xác nhận lần đầu/thay script, timeout/dừng; audit license/dependency | Core PASS; kiểm UI và runtime ngoài trên Windows |
| E05.8 | Design/Diagram | Tạo từ mẫu, chỉnh chữ/hình/kết nối, kéo/resize, Undo, lưu .dungdesign, mở lại, xuất ảnh/PDF/chèn Office | Có creative QA riêng; ứng viên làm mới shell, nhóm thao tác, panel cuộn, giữ nguyên hành vi và cổng CI; cần kiểm ảnh UI Windows và thao tác |
| E05.9 | Image | Mở ảnh, crop/rotate/resize/filter/Undo, export PNG/JPG, giữ nguồn, chèn Office | Có test ảnh thật, crop/rotate/Undo và xuất PNG/JPEG giữ nguồn; đã đưa vào cổng full CI, chưa có kết quả |
| X08.2/X10.2 | Basic Data / tiện ích bảng | CSV/XLSX, ID số 0 đầu, lọc, tổng hợp, biểu đồ, xuất CSV/XLSX, gửi bảng/ảnh sang Office, đối chiếu số | Core PASS; đã đưa test Basic Data CSV/XLSX, lọc, tổng hợp, biểu đồ, PDF và bảng HTML vào full CI, còn chèn sang Excel thật và nghiệm thu máy người dùng |
| E03.1 | Ghi chú | Tạo/tìm/sửa/xóa, tự lưu, khởi động lại, không mất ghi chú khi lọc | Workspace PASS; restart/GUI đầy đủ còn mở |
| E03.2 | Công việc | Dự án, thành viên, giao việc, kéo Kanban, lọc hạn, lưu/mở lại, backup/restore | Có mã; nghiệm thu kéo thả và dữ liệu thật còn mở |
| E03.3 | Lịch/danh bạ | CRUD, nhắc lịch khi app chạy, tìm, backup/restore, restart | Persistence PASS; sửa cập nhật danh bạ theo trạng thái và thêm ca GUI CRUD/lọc/mở lại lịch/danh bạ trên nhánh kế tiếp, chưa CI; đã thêm nhắc giờ cá nhân khi app chạy, bỏ qua việc hoàn thành và lưu cờ đã nhắc; test giờ đến hạn/không lặp sau mở lại chưa CI; thông báo Windows thực tế còn mở |
| E03.4 | Google Drive | Chọn thư mục đồng bộ, upload/download file và Kanban, mất mạng/hết quota, lỗi quyền, không ghi đè | Local sync adapter; không có API xác nhận cloud, cần Drive Desktop/account test |
| E04.1 | Góp ý | Email nhận công khai do chủ dự án xác nhận, tạo mailto/copy, tự gửi qua mail client, không thu log/file | Đã cấu hình suvietdc@gmail.com theo xác nhận của chủ dự án; test nút và nội dung copy không gửi mail thật; chưa CI, cần mail client thật |
| E01.1/X09.2 | Kho mẫu/KiotViet | 173 mẫu tùy chọn, 10 XLSX KiotViet bundled, chọn/mở/edit/Save As, giữ hash gốc, thử import thật | PR #270 CI PASS catalog/installer; mẫu KiotViet từ export, chưa nghiệm thu import; MISA ẩn |
| E02.1 | Kho luật | Import ZIP riêng, tìm/mở PDF, link chính thức, hash, hiệu lực/thay thế | Gói 8 PDF đã test; hiệu lực/GUI mở thật còn thiếu |
| A05.2/E06.1 | Convert và xuất | Word/Excel/PPT → PDF, PDF → format editable theo khả năng, ảnh/PDF tools, mở lại kết quả và cảnh báo mất fidelity | Core/fixture PASS từng phần; không coi mọi chuyển đổi đã đạt |
| A09.2 | Phụ thuộc | Tất cả công cụ tích hợp chạy offline từ full setup, không đòi Python/AutoHotkey ngoài trường hợp tool.json tự cài; license/notice/checksum | Audit runtime và máy Windows sạch còn mở |

Chỉ đánh dấu hoàn thành khi có log đúng SHA, dữ liệu kiểm tra đầu ra và thử nghiệm GUI phù hợp. Lỗi mất dữ liệu hoặc chặn thao tác ưu tiên trước; không tự phát hành. 

## Chiến lược tận dụng mã nguồn mở (chủ dự án đồng ý 26/11/2026)
Ưu tiên thư viện miễn phí, giấy phép phù hợp, hoạt động offline, thay vì viết lại engine. Không có nghĩa được phép bỏ qua LICENSE, NOTICE, quyền phân phối font/dữ liệu hay dependency bắc cầu. Chỉ tích hợp bản release/commit ghim phiên bản và checksum; có inventory/SBOM, kiểm thử bảo toàn file, đo RAM/kích thước, phương án bỏ module nếu không đạt. Không tự tải/chạy binary khi người dùng mở tài liệu. Không dùng SDK trial, license thương mại bắt buộc hay API tính phí. Dùng engine LibreOffice hiện tại trước khi thêm engine khác.

| Mục | Ứng viên / nguồn chính thức | Hướng kỹ thuật và giới hạn |
|---|---|---|
| D04/D05 | [PoDoFo](https://github.com/podofo/podofo) (library LGPL-2.0-or-later hoặc MPL-2.0), [PDFium](https://pdfium.googlesource.com/pdfium/) (BSD-style, kiểm third-party notices) | Prototype thao tác PDF page objects trên bản sao, text Unicode/font nhúng, giữ vector và kiểm qpdf; không cam kết sửa tùy ý mọi PDF. PoDoFo tools có thể khác license library. PDFium đã tích hợp đường sửa native; PoDoFo chỉ là ứng viên, không tích hợp lại nếu không có lý do. |
| D06 | [Tesseract](https://github.com/tesseract-ocr/tesseract) (Apache-2.0), [tessdata](https://github.com/tesseract-ocr/tessdata) | Engine OCR đã dùng; kiểm license/nguồn cụ thể runtime Windows và vie/eng, đóng gói offline hoặc gói tùy chọn, kiểm PDF searchable. |
| X10/X11 | [DuckDB](https://duckdb.org/) (MIT), [C API](https://duckdb.org/docs/current/clients/c/overview.html) | Ưu tiên thử xử lý dữ liệu lớn và join/group; giữ reader XLSX hiện tại để không tự ép kiểu ID, không tải extension tự động, không thực thi SQL tùy ý; chưa hỗ trợ M. Đo kích thước/tốc độ trước quyết định. |
| X12/X13 | [LibreOffice VBA support](https://help.libreoffice.org/latest/en-US/text/sbasic/shared/vbasupport.html) | Tận dụng hỗ trợ VBA giới hạn, test giữ vbaProject.bin và macro vô hại; mặc định không thực thi macro. Không rebuild engine nếu không cần. |
| W04 | [Hunspell](https://github.com/hunspell/hunspell) (LGPL/GPL/MPL) | Dùng tích hợp engine hiện có nếu khả thi; kiểm riêng license từ điển tiếng Việt và hiệu quả gợi ý. |
| P04/P06 | LibreOffice Impress + OOXML hiện có | Windows sử dụng bộ phát OOXML hiện có; LOK phục vụ chỉnh sửa khi phù hợp. Không dựng thêm player hay thay thế đường chạy đang hoạt động. |

Các ứng viên chưa tích hợp phải ghi rõ là nghiên cứu/đánh giá, không đánh dấu hoàn thành. Khi chọn module mới, lập PR độc lập kèm license, nguồn, version, phạm vi và test.
 
## Đo tiến độ
Dùng [RELEASE_PROGRESS.csv](RELEASE_PROGRESS.csv) và `python tools/release_progress.py --priority all`. Giữ nguyên 48 ID, trọng số và phạm vi P0/P1. Stage scoped=0, partial=25%, integrated=60%, verified=85%, accepted=100%; đây là chỉ số triển khai, không phải tỷ lệ nghiệm thu. Accepted chỉ khi đủ tiêu chí nhóm và bằng chứng. Giờ công là ước lượng lịch sử, không phải cam kết. Không tăng stage hoặc giảm giờ khi chưa có bằng chứng. Các blocker GUI, fixture, CI và runtime phải được ghi rõ.
