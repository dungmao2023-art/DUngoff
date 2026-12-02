// dung-repaintprobe: kiểm tra engine có VẼ LẠI tile sau khi gõ chữ hay không.
// Cách dùng: dung-repaintprobe <thư mục program> <thư mục làm việc> <tệp> <writer|calc|impress>
// In dòng "REPAINT <chế độ>: ..." và thoát mã 1 nếu gõ xong mà không có điểm ảnh nào đổi.
#define LOK_USE_UNSTABLE_API
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <future>
#ifdef _WIN32
#include <windows.h>
#endif
#include "dung/Engine.h"
#include <LibreOfficeKit/LibreOfficeKitEnums.h>
namespace fs = std::filesystem;
using namespace dung;

struct Box { int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1; long n = 0; };
static Box diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int w) {
    Box r;
    for (size_t i = 0; i + 3 < a.size(); i += 4) {
        if (memcmp(&a[i], &b[i], 4) == 0) continue;
        int p = int(i / 4), x = p % w, y = p / w;
        r.x0 = std::min(r.x0, x); r.y0 = std::min(r.y0, y); r.x1 = std::max(r.x1, x); r.y1 = std::max(r.y1, y); ++r.n;
    }
    return r;
}
static std::vector<uint8_t> tile(Document& d, int tw, int th) {
    std::vector<uint8_t> buf(512 * 512 * 4, 255);
    d.paintTile(buf.data(), 512, 512, 0, 0, tw, th);
    return buf;
}
static void report(const char* label, const Box& b) {
    printf("REPAINT %s: điểm ảnh đổi=%ld vùng=[%d,%d]-[%d,%d]\n", label, b.n, b.x0, b.y0, b.x1, b.y1);
}

// Component QA: verify the actual saved package independently of callbacks.
static int ownerQa(Engine& eng,const fs::path& out,const std::string& mode) {
    if(mode!="writer"&&mode!="calc")return 2;
    std::string error;
    auto doc=eng.createNew(mode=="writer"?DocKind::Text:DocKind::Spreadsheet,&error);
    if(!doc){printf("OWNER_QA open failed: %s\n",error.c_str());return 1;}
    doc->setClientView(256,256,3840,3840,0,0,3840,3840);
    if(!doc->hasAsyncOwner()){printf("OWNER_QA missing dedicated owner\n");return 1;}
    if(mode=="calc")doc->command(".uno:GoToCell",Document::stringArg("ToPoint","F2"));
    doc->waitInputIdle();
    const std::u16string marker=u"Dung Office 0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    const auto start=std::chrono::steady_clock::now();
    for(char16_t ch:marker){
        doc->postKeyDeferred(LOK_KEYEVENT_KEYINPUT,int(ch),0);
        doc->postKeyDeferred(LOK_KEYEVENT_KEYUP,int(ch),0);
    }
    if(mode=="calc"){
        doc->postKeyDeferred(LOK_KEYEVENT_KEYINPUT,0,1280);
        doc->postKeyDeferred(LOK_KEYEVENT_KEYUP,0,1280);
    }
    const auto submitMs=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now()-start).count();
    auto rendered=doc->paintTileAsync(256,256,0,0,3840,3840);
    if(!rendered.valid()||rendered.wait_for(std::chrono::seconds(20))!=std::future_status::ready){
        printf("OWNER_QA tile timeout\n");return 1;
    }
    auto pixels=rendered.get();
    if(pixels.size()!=256u*256u*4u||doc->inputDispatchPending()||doc->inputDispatchFailed()){
        printf("OWNER_QA invalid tile or input state\n");return 1;
    }
    doc->waitInputIdle();
    const auto saved=doc->saveAs(out/(mode=="writer"?"ordered.docx":"ordered.xlsx"));
    printf("OWNER_QA %s submit_ms=%lld pixels=%zu saved=%d message=%s\n",
           mode.c_str(),static_cast<long long>(submitMs),pixels.size(),int(saved.ok),saved.message.c_str());
    return saved.ok?0:1;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 5) { printf("thiếu tham số\n"); return 2; }
    fs::path prog = fs::u8path(argv[1]), out = fs::u8path(argv[2]), file = fs::u8path(argv[3]);
    const std::string mode = argv[4];
    fs::create_directories(out);
    std::string err;
    auto eng = Engine::create(prog, out / "profile", out / "work", &err);
    if (!eng) { printf("REPAINT %s: LỖI khởi động engine: %s\n", mode.c_str(), err.c_str()); return 2; }
    if(argc>5&&std::string(argv[5])=="--owner-qa"){
        const int rc=ownerQa(*eng,out,mode);
        fflush(stdout);
        std::_Exit(rc);
    }
    auto doc = eng->open(file, &err);
    if (!doc) { printf("REPAINT %s: LỖI mở tệp: %s\n", mode.c_str(), err.c_str()); return 2; }

    const int tw = mode == "calc" ? 20000 : 12000, th = mode == "calc" ? 6000 : 12000;
    doc->setClientView(512, 512, tw, th, 0, 0, tw, th);
    auto before = tile(*doc, tw, th);
    doc->clearEvents();
    if (mode == "calc") {
        doc->command(".uno:GoToCell", "{\"ToPoint\":{\"type\":\"string\",\"value\":\"F2\"}}");
    } else if (mode == "impress") {
        // Tab chọn khung đầu tiên của trang chiếu, Enter vào chế độ soạn chữ (không phụ thuộc toạ độ).
        doc->postKey(0, 0, 1282); doc->postKey(1, 0, 1282);
        doc->postKey(0, 0, 1280); doc->postKey(1, 0, 1280);
    }
    const bool gotBefore = doc->waitFor(0, [](const std::string&) { return true; }, 500);
    (void)gotBefore;
    doc->clearEvents();
    doc->typeText(u"Dung Office xin chao");
    // Phân biệt: sự kiện làm mới do engine LibreOffice tự báo, và sự kiện "SYNTH" do tầng engine của Dũng Office bù thêm.
    const bool nativeInval = doc->waitFor(0, [](const std::string& pl) { return pl != "SYNTH"; }, 3000);
    const bool synthInval = doc->waitFor(0, [](const std::string& pl) { return pl == "SYNTH"; }, 100)
                         || doc->lastPayload(0) == "SYNTH";
    printf("REPAINT %s: engine tự báo làm mới tile sau khi gõ: %s\n", mode.c_str(), nativeInval ? "có" : "KHÔNG");
    printf("REPAINT %s: tầng engine bù sự kiện làm mới (SYNTH): %s\n", mode.c_str(), synthInval ? "có" : "KHÔNG");
    {   // Con trỏ nhập liệu: engine có gửi vị trí/hiện-ẩn con trỏ không? (1 = INVALIDATE_VISIBLE_CURSOR, 5 = CURSOR_VISIBLE)
        const std::string cr = doc->lastPayload(1), cv = doc->lastPayload(5);
        printf("REPAINT %s: sự kiện vị trí con trỏ: %s %s\n", mode.c_str(), cr.empty() ? "KHÔNG" : "có", cr.substr(0, 60).c_str());
        printf("REPAINT %s: sự kiện hiện/ẩn con trỏ: %s %s\n", mode.c_str(), cv.empty() ? "KHÔNG" : "có", cv.substr(0, 40).c_str());
        const std::string cc = doc->lastPayload(17), ca = doc->lastPayload(42);   // 17 = CELL_CURSOR, 42 = CELL_SELECTION_AREA
        printf("REPAINT %s: sự kiện khung ô (CELL_CURSOR): %s %s\n", mode.c_str(), cc.empty() ? "KHÔNG" : "có", cc.substr(0, 60).c_str());
        printf("REPAINT %s: sự kiện vùng chọn ô (CELL_SELECTION_AREA): %s %s\n", mode.c_str(), ca.empty() ? "KHÔNG" : "có", ca.substr(0, 60).c_str());
        printf("REPAINT %s: con trỏ rộng 0 (hợp lệ khi vẽ): %s\n", mode.c_str(), cr.find(", 0, ")!=std::string::npos ? "có — đây là nguyên nhân gốc lỗi cũ" : "không");
    }
    auto typed = tile(*doc, tw, th);
    Box b1 = diff(before, typed, 512);
    report((mode + " (đang gõ)").c_str(), b1);
    long total = b1.n;
    if (mode == "calc") {
        doc->postKey(0, 0, 1280); doc->postKey(1, 0, 1280); // Enter
        auto committed = tile(*doc, tw, th);
        Box b2 = diff(before, committed, 512);
        report("calc (sau Enter)", b2);
        total += b2.n;
    }
    const bool ok = total > 0 && synthInval;
    printf("REPAINT %s: %s\n", mode.c_str(), ok ? "ĐẠT (giao diện thay đổi sau khi gõ)" : "LỖI (gõ xong mà hình không đổi)");
    fflush(stdout);
    std::_Exit(ok ? 0 : 1);
}
