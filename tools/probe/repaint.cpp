// dung-repaintprobe: kiểm tra engine có VẼ LẠI tile sau khi gõ chữ hay không.
// Cách dùng: dung-repaintprobe <thư mục program> <thư mục làm việc> <tệp> <writer|calc|impress>
// In dòng "REPAINT <chế độ>: ..." và thoát mã 1 nếu gõ xong mà không có điểm ảnh nào đổi.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <cstdlib>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#endif
#include "dung/Engine.h"
#include <LibreOfficeKit/LibreOfficeKitEnums.h>
namespace fs = std::filesystem;
using namespace dung;
using Clock = std::chrono::steady_clock;
static double ms(Clock::duration d) { return std::chrono::duration<double,std::milli>(d).count(); }
struct ProbeObservation {
    std::mutex mutex;
    std::condition_variable cv;
    Clock::time_point start;
    enum Phase { Disarmed, Key, Command } phase=Disarmed;
    int native=0, synth=0, rectangular=0, results=0;
    double firstNative=-1, firstRect=-1, firstResult=-1;
    std::string result;
    void receive(const dung::EngineEvent& e) {
        std::lock_guard<std::mutex> guard(mutex);
        if(phase==Key && e.type==LOK_CALLBACK_INVALIDATE_TILES) {
            if(e.payload=="SYNTH") ++synth;
            else {
                ++native;
                if(firstNative<0)firstNative=ms(Clock::now()-start);
                int x=0,y=0,w=0,h=0;
                if(std::sscanf(e.payload.c_str(),"%d , %d , %d , %d",&x,&y,&w,&h)==4 && w>0 && h>0) {
                    ++rectangular;
                    if(firstRect<0)firstRect=ms(Clock::now()-start);
                }
            }
        } else if(phase==Command && e.type==LOK_CALLBACK_UNO_COMMAND_RESULT &&
                  e.payload.find(".uno:Bold")!=std::string::npos) {
            ++results;
            if(firstResult<0){firstResult=ms(Clock::now()-start);result=e.payload;}
        }
        cv.notify_all();
    }
};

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

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 5) { printf("thiếu tham số\n"); return 2; }
    fs::path prog = fs::u8path(argv[1]), out = fs::u8path(argv[2]), file = fs::u8path(argv[3]);
    const std::string mode = argv[4];
    fs::create_directories(out);
    std::string err;
    auto eng = Engine::create(prog, out / "profile", out / "work", &err);
    if (!eng) { printf("REPAINT %s: LỖI khởi động engine: %s\n", mode.c_str(), err.c_str()); return 2; }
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
    doc->waitInputIdle(200,3000);
    doc->clearEvents();
    // Shared ownership keeps the observer alive if a callback was already
    // copied by the engine while setEventSink removes it.
    auto observation=std::make_shared<ProbeObservation>();
    doc->setEventSink([observation](const EngineEvent& e){observation->receive(e);});
    {
        std::lock_guard<std::mutex> lock(observation->mutex);
        observation->phase=ProbeObservation::Key;
        observation->start=Clock::now();
    }
    const auto keyStart=Clock::now();
    doc->postKey(LOK_KEYEVENT_KEYINPUT, 'D',0);
    doc->postKey(LOK_KEYEVENT_KEYUP, 'D',0);
    const double keyDispatch=ms(Clock::now()-keyStart);
    bool nativeInval=false,synthInval=false;
    {
        std::unique_lock<std::mutex> lock(observation->mutex);
        observation->cv.wait_until(lock,observation->start+std::chrono::seconds(3),[&]{return observation->rectangular>0;});
        nativeInval=observation->native>0;
        synthInval=observation->synth>0;
        printf("REPAINT_METRIC %s key_dispatch_ms=%.3f native=%d synth=%d rect=%d first_native_ms=%.3f first_rect_ms=%.3f\n",
            mode.c_str(),keyDispatch,observation->native,observation->synth,observation->rectangular,observation->firstNative,observation->firstRect);
        observation->phase=ProbeObservation::Disarmed;
    }
    doc->typeText(u"ung Office xin chao");
    doc->waitInputIdle(200,3000);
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
    // Measure synchronous API cost separately from repaint callback latency.
    std::vector<uint8_t> pixels(256*256*4);
    std::vector<double> timings;
    for(int i=0;i<40;++i) {
        const auto started=Clock::now();
        doc->paintTile(pixels.data(),256,256,0,0,tw/2,th/2);
        timings.push_back(ms(Clock::now()-started));
    }
    std::sort(timings.begin(),timings.end());
    printf("REPAINT_METRIC %s paint256_median_ms=%.3f paint256_p95_ms=%.3f samples=%zu\n",
        mode.c_str(),(timings[19]+timings[20])/2,timings[37],timings.size());
    doc->waitInputIdle(200,3000);
    {
        std::lock_guard<std::mutex> lock(observation->mutex);
        observation->phase=ProbeObservation::Command;
        observation->start=Clock::now();
    }
    const auto commandStart=Clock::now();
    doc->command(".uno:Bold","",true);
    const auto commandDispatch=ms(Clock::now()-commandStart);
    {
        std::unique_lock<std::mutex> lock(observation->mutex);
        observation->cv.wait_until(lock,observation->start+std::chrono::seconds(3),[&]{return observation->results>0;});
        printf("REPAINT_METRIC %s uno_dispatch_ms=%.3f uno_result_count=%d uno_result_ms=%.3f payload=%s\n",
            mode.c_str(),commandDispatch,observation->results,observation->firstResult,observation->result.c_str());
        observation->phase=ProbeObservation::Disarmed;
    }
    doc->setEventSink({});
    // The legacy synthetic event is not a requirement for a healthy engine.
    const bool ok = total > 0 && (nativeInval || synthInval);
    printf("REPAINT %s: %s\n", mode.c_str(), ok ? "ĐẠT (giao diện thay đổi sau khi gõ)" : "LỖI (gõ xong mà hình không đổi)");
    fflush(stdout);
    std::_Exit(ok ? 0 : 1);
}
