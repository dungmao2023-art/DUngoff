// SPDX-License-Identifier: MPL-2.0
// Kiểm thử các lệnh Excel (UNO) trên engine thật: dung-smoketest --excel 1 --xlsx <excel-co-ban.xlsx>
// [--stress <stress-5000-dong.xlsx>] --program <dir> --out <dir>. Ghi tệp kết quả để
// tests/excel/verify_excel.py kiểm tra nội dung (công thức, ghi chú, liên kết, định dạng không mất).
#define LOK_USE_UNSTABLE_API
#include "dung/Engine.h"
#include "ExcelCommands.h"

#include <LibreOfficeKit/LibreOfficeKitEnums.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <vector>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

using namespace dung;
namespace ex = dung::excel;

namespace {
int g_fail = 0;
std::atomic<long long> g_t0{0};
std::mutex g_m;
std::string g_step = "khởi động";
long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void step(const std::string& s) {
    { std::lock_guard<std::mutex> g(g_m); g_step = s; }
    g_t0 = nowMs();
    std::cout << "  -> " << s << std::endl;
}
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "[ĐẠT]  " : "[LỖI]  ") << what << std::endl;
    if (!ok) ++g_fail;
}
void info(const std::string& what) { std::cout << "[TIN]  " << what << std::endl; }
void watchdog(int seconds) {
    g_t0 = nowMs();
    std::thread([seconds] {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            if (nowMs() - g_t0 > seconds * 1000LL) {
                std::lock_guard<std::mutex> g(g_m);
                std::cout << "[LỖI]  TREO quá " << seconds << " giây ở bước: " << g_step << "\nKẾT QUẢ EXCEL: CÓ LỖI (treo)\n";
                std::cout.flush();
                std::_Exit(3);
            }
        }
    }).detach();
}
void gotoCell(Document& d, const std::string& ref) {
    d.command(".uno:GoToCell", "{\"ToPoint\":{\"type\":\"string\",\"value\":\"" + ref + "\"}}");
    d.waitFor(LOK_CALLBACK_CELL_ADDRESS, [&](const std::string& p) { return p == ref; }, 15000);
}
void settle(int ms = 400) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
std::string names(Document& d) {
    std::string s;
    for (int i = 0; i < d.partCount(); ++i) s += (i ? "|" : "") + d.partName(i);
    return s;
}
} // namespace

int runExcelTests(const fs::path& program, const fs::path& xlsx, const fs::path& stress, const fs::path& out) {
    std::error_code ec;
    fs::create_directories(out, ec);
    watchdog(150);
    std::string err;
    step("kiểm tra giới hạn điền dãy");
    long long end=0;
    check(ex::linearSeriesEnd(10,3,4,end)&&end==19,"dãy tăng 10,13,16,19");
    check(ex::linearSeriesEnd(7,-3,4,end)&&end==-2,"dãy giảm qua số 0");
    check(ex::linearSeriesEnd(999999999,1,2,end)&&end==1000000000LL,"chấp nhận biên trên");
    check(ex::linearSeriesEnd(-999999999,-1,2,end)&&end==-1000000000LL,"chấp nhận biên dưới");
    check(!ex::linearSeriesEnd(1,0,4,end),"từ chối bước 0");
    check(!ex::linearSeriesEnd(1,1,1,end)&&!ex::linearSeriesEnd(1,1,10001,end),"từ chối số ô ngoài giới hạn");
    check(!ex::linearSeriesEnd(1000000000,1,2,end)&&!ex::linearSeriesEnd(-1000000000,-1,2,end),"từ chối vượt ±1 tỷ");
    check(!ex::linearSeriesEnd(1,9223372036854775807LL,10000,end),"từ chối đầu vào cực lớn trước phép nhân");
    step("khởi động engine");
    auto engine = Engine::create(program, out / "profile", out / "work", &err);
    check((bool)engine, "Khởi động engine " + err);
    if (!engine) return 1;

    // ======================= Tệp cơ bản =======================
    fs::path src = out / "excel-co-ban-goc.xlsx";
    fs::copy_file(xlsx, src, fs::copy_options::overwrite_existing, ec);
    step("mở tệp Excel cơ bản");
    auto doc = engine->open(src, &err);
    check((bool)doc, "Mở tệp " + err);
    if (!doc) return 1;
    doc->setClientView(512, 512, 7680, 7680, 0, 0, 7680, 7680);
    check(doc->partCount() == 2, "Ban đầu có 2 sheet: " + names(*doc));

    // Move within the same workbook using the native command, not a
    // reconstructed sheet. Check identity/order and return to original order.
    step("di chuyển sheet lên đầu và khôi phục thứ tự");
    doc->setPart(1);
    doc->command(".uno:Move",ex::sheetMove(toUtf8(doc->workingCopy().stem()),1,false));
    settle();
    check(doc->partCount()==2&&doc->partName(0)=="Phụ"&&doc->partName(1)=="Dữ liệu",
          "Di chuyển Phụ lên đầu, không tạo/xóa sheet: "+names(*doc));
    doc->setPart(1);
    doc->command(".uno:Move",ex::sheetMove(toUtf8(doc->workingCopy().stem()),1,false));
    settle();
    check(doc->partCount()==2&&doc->partName(0)=="Dữ liệu"&&doc->partName(1)=="Phụ",
          "Khôi phục đúng thứ tự sheet: "+names(*doc));
    doc->setPart(0);

    // --- Sheet ---
    step("thêm / đổi tên / nhân đôi / xoá sheet");
    doc->command(".uno:Insert", ex::sheetInsert("Mới", 3));
    settle();
    check(doc->partCount() == 3 && doc->partName(2) == "Mới", "Thêm sheet 'Mới' vào cuối: " + names(*doc));
    // Rightward swap is implemented by moving the next sheet backward.
    // The forward insertion index differs across Windows/Linux engines.
    doc->setPart(1);
    doc->command(".uno:Move",ex::sheetMove(toUtf8(doc->workingCopy().stem()),1,false));
    settle();
    check(doc->partCount()==3&&doc->partName(0)=="Phụ"&&doc->partName(1)=="Dữ liệu"&&doc->partName(2)=="Mới",
          "Dời sheet sang phải một vị trí: "+names(*doc));
    doc->setPart(2);
    doc->command(".uno:Move",ex::sheetMove(toUtf8(doc->workingCopy().stem()),2,false));
    settle();
    check(doc->partCount()==3&&doc->partName(0)=="Phụ"&&doc->partName(1)=="Mới"&&doc->partName(2)=="Dữ liệu",
          "Dời sheet cuối về bên phải: "+names(*doc));
    doc->setPart(2);
    doc->command(".uno:Move",ex::sheetMove(toUtf8(doc->workingCopy().stem()),2,false));
    settle();
    check(doc->partCount()==3&&doc->partName(1)=="Dữ liệu","Dời sheet cuối sang trái: "+names(*doc));
    doc->setPart(1);
    doc->command(".uno:Move",ex::sheetMove(toUtf8(doc->workingCopy().stem()),1,false));
    settle();
    check(doc->partCount()==3&&doc->partName(0)=="Dữ liệu"&&doc->partName(1)=="Phụ"&&doc->partName(2)=="Mới",
          "Khôi phục thứ tự ba sheet: "+names(*doc));
    doc->setPart(2);
    doc->command(".uno:RenameTable", ex::sheetRename("Đổi tên"));
    settle();
    check(doc->partName(2) == "Đổi tên", "Đổi tên sheet: " + names(*doc));
    doc->setPart(1); // 'Phụ'
    doc->command(".uno:Move", ex::sheetMove(toUtf8(doc->workingCopy().stem()), 3, true));
    settle();
    check(doc->partCount() == 4, "Nhân đôi sheet 'Phụ' (số sheet = 4): " + names(*doc));
    info("Thứ tự sheet sau khi nhân đôi: " + names(*doc));
    // xoá sheet 'Đổi tên'
    int idx = -1;
    for (int i = 0; i < doc->partCount(); ++i) if (doc->partName(i) == "Đổi tên") idx = i;
    check(idx >= 0, "Tìm thấy sheet 'Đổi tên'");
    if (idx >= 0) {
        doc->setPart(idx);
        doc->command(".uno:Remove", ex::sheetRemove(idx + 1));
        settle();
        bool gone = true;
        for (int i = 0; i < doc->partCount(); ++i) if (doc->partName(i) == "Đổi tên") gone = false;
        check(doc->partCount() == 3 && gone, "Xoá sheet 'Đổi tên': " + names(*doc));
    }
    doc->setPart(0);
    check(doc->partName(0) == "Dữ liệu", "Sheet đầu vẫn là 'Dữ liệu'");

    // --- Định dạng ô (A1 là tiêu đề) ---
    step("định dạng ô A1");
    gotoCell(*doc, "A1");
    doc->command(".uno:Bold");
    doc->command(".uno:Italic");
    doc->command(".uno:FontHeight", ex::fontHeight(16));
    doc->command(".uno:CharFontName", ex::fontName("Arial"));
    doc->command(".uno:Color", ex::textColor(0xFF0000));
    doc->command(".uno:BackgroundColor", ex::fillColor(0xFFFF00));
    doc->command(".uno:AlignHorizontalCenter");
    doc->command(".uno:WrapText");
    settle();

    step("định dạng số B2 (%), B4 (#,##0) — không đổi kiểu/giá trị");
    gotoCell(*doc, "B2");
    doc->command(".uno:NumberFormatPercent");
    gotoCell(*doc, "B4");
    doc->command(".uno:NumberFormatThousands");
    settle();

    step("độ rộng cột C, chiều cao hàng 4");
    gotoCell(*doc, "C1");
    doc->command(".uno:ColumnWidth", ex::columnWidth(ex::cmToHundredthMm(4.0)));
    gotoCell(*doc, "A4");
    doc->command(".uno:RowHeight", ex::rowHeight(ex::cmToHundredthMm(1.5)));
    settle();

    step("tìm & thay thế chỉ trong giá trị (B -> Z), công thức giữ nguyên");
    doc->command(".uno:ExecuteSearch", ex::replaceAll("B", "Z"));
    settle();

    step("sắp xếp giảm dần theo cột Số");
    gotoCell(*doc, "B2");
    doc->command(".uno:SortDescending");
    settle(800);

    step("cố định hàng đầu + bộ lọc tự động");
    gotoCell(*doc, "A1");
    doc->command(".uno:FreezePanesRow");
    settle();
    doc->command(".uno:DataFilterAutoFilter");
    settle();

    step("chèn hàng 4 (công thức dịch theo)");
    gotoCell(*doc, "A4");
    doc->command(".uno:InsertRowsBefore");
    settle();

    step("AutoSum (thông tin, không chặn)");
    gotoCell(*doc, "B8");
    doc->command(".uno:AutoSum");
    settle();
    doc->postKey(LOK_KEYEVENT_KEYINPUT, 13, 1280); // Enter (KEY_RETURN)
    doc->postKey(LOK_KEYEVENT_KEYUP, 13, 1280);
    settle(600);

    // ---- Thăm dò hàm (thông tin, KHÔNG chặn): danh mục "Tôi muốn" chỉ khẳng định điều engine thật trả ra ----
    {
        step("thăm dò hàm trên engine (dấu ngăn ',' và ';')");
        struct P { const char16_t* f; const char* expect; };
        static const P probes[] = {
            {u"=SUM(1,2,3)", "6"}, {u"=SUM(1;2;3)", "6"}, {u"=IF(2>1,\"a\",\"b\")", "a"}, {u"=IF(2>1;\"a\";\"b\")", "a"},
            {u"=ROUNDUP(1.21,1)", "1.3"}, {u"=ROUNDDOWN(1.29,1)", "1.2"}, {u"=TEXT(1234.5,\"0.00\")", "1234.50"},
            {u"=DATE(2026,1,15)", ""}, {u"=NETWORKDAYS(DATE(2026,1,5),DATE(2026,1,9))", "5"},
            {u"=PMT(0.01,12,-1000000)", ""}, {u"=NPV(0.1,100,200)", ""}, {u"=IRR({-100,60,60})", ""},
            {u"=COUNTIF({1,2,3,2},2)", "2"}, {u"=SUMPRODUCT({1,2},{3,4})", "11"}, {u"=VLOOKUP(2,{1,\"x\";2,\"y\"},2,0)", "y"},
            {u"=XLOOKUP(2,{1,2,3},{10,20,30})", "20"}, {u"=UNIQUE({1;1;2})", ""}, {u"=SORT({3;1;2})", ""}, {u"=FILTER({1;2;3},{1;0;1})", ""},
            {u"=DATEDIF(DATE(2026,1,1),DATE(2026,1,31),\"D\")", "30"}, {u"=1/0", ""},
        };
        int row = 20;
        for (const auto& p : probes) {
            std::string ref = "K" + std::to_string(row++);
            gotoCell(*doc, ref);
            doc->typeText(p.f);
            doc->postKey(LOK_KEYEVENT_KEYINPUT, 13, 1280);
            doc->postKey(LOK_KEYEVENT_KEYUP, 13, 1280);
            settle(250);
            gotoCell(*doc, ref);
            std::string got = doc->selectionAs("text/plain;charset=utf-8");
            while (!got.empty() && (got.back() == '\n' || got.back() == '\r')) got.pop_back();
            std::string f8;
            for (char16_t c : std::u16string(p.f)) f8 += c < 128 ? char(c) : '?';
            bool known = std::string(p.expect).size() > 0;
            if (known) info(std::string(got == p.expect ? "Thăm dò ĐÚNG " : "Thăm dò KHÁC ") + f8 + " => '" + got + "' (mong '" + p.expect + "')");
            else info("Thăm dò " + f8 + " => '" + got + "'");
        }
    }

    // Native fill commands: test formula references and replacement in a separate sheet.
    step("điền công thức xuống và sang phải trên sheet Phụ");
    int fillPart=-1;
    for(int i=0;i<doc->partCount();++i)if(doc->partName(i)=="Phụ")fillPart=i;
    check(fillPart>=0,"Có sheet Phụ để kiểm tra điền công thức");
    if(fillPart>=0){
        doc->setPart(fillPart);doc->waitInputIdle();
        auto selectRange=[&](const std::string& range){
            doc->command(".uno:GoToCell",Document::stringArg("ToPoint",range));
            doc->waitInputIdle();settle(400);
        };
        selectRange("E2:E4");
        doc->command(".uno:FillDown");doc->waitInputIdle();settle();
        selectRange("G2:I2");
        doc->command(".uno:FillRight");doc->waitInputIdle();settle();
        step("điền công thức lên và sang trái từ hàng/cột cuối");
        selectRange("D2:D4");
        doc->command(".uno:FillUp");doc->waitInputIdle();settle();
        selectRange("G3:I3");
        doc->command(".uno:FillLeft");doc->waitInputIdle();settle();
        step("điền dãy số nguyên tăng và giảm qua lệnh UNO");
        selectRange("E6:E9");
        doc->command(".uno:FillSeries",dung::excel::fillLinear(true,10,3,19));doc->waitInputIdle();settle();
        selectRange("G6:J6");
        doc->command(".uno:FillSeries",dung::excel::fillLinear(false,7,-3,-2));doc->waitInputIdle();settle();
        step("sắp xếp tăng dần bảng độc lập trên sheet Phụ");
        gotoCell(*doc,"K11");
        doc->command(".uno:SortAscending");doc->waitInputIdle();settle(800);
        step("tham chiếu liên sheet trong Excel");
        gotoCell(*doc,"Z100");
        doc->typeText(u"='Dữ liệu'.B2");
        doc->postKey(LOK_KEYEVENT_KEYINPUT,13,1280);
        doc->postKey(LOK_KEYEVENT_KEYUP,13,1280);
        doc->waitInputIdle();settle();
        doc->setPart(0);doc->waitInputIdle();
    }

    step("lưu kết quả");
    auto r = doc->saveAs(out / "excel-ket-qua.xlsx");
    check(r.ok, "Lưu thành excel-ket-qua.xlsx: " + r.message);
    doc.reset();

    // Separate roundtrip fixture: hide and restore a sheet without touching source.
    step("ẩn/hiện sheet và lưu XLSX");
    auto visibility=engine->open(src,&err);
    check(bool(visibility),"Mở fixture ẩn hiện: "+err);
    if(visibility){
        visibility->setClientView(512,512,7680,7680,0,0,7680,7680);
        visibility->setPart(1);visibility->waitInputIdle();
        visibility->command(".uno:Hide");visibility->waitInputIdle();settle();
        check(visibility->partCount()==2&&visibility->currentPart()==0,"Ẩn sheet không xóa dữ liệu và chuyển sang sheet còn lại");
        auto hidden=visibility->saveAs(out/"excel-sheet-hidden.xlsx");
        check(hidden.ok,"Lưu sheet ẩn: "+hidden.message);
        visibility.reset();
        visibility=engine->open(out/"excel-sheet-hidden.xlsx",&err);
        check(bool(visibility),"Mở lại workbook có sheet ẩn");
        if(visibility){
            info("Hidden part metadata: "+visibility->partInfo(1));
            visibility->command(".uno:Show",ex::sheetShow("Phụ"));visibility->waitInputIdle();settle();
            auto shown=visibility->saveAs(out/"excel-sheet-shown.xlsx");
            check(shown.ok,"Lưu sheet hiện lại: "+shown.message);
        }
    }
    visibility.reset();

    // Measure the real callback contract before replacing synchronous UI
    // waits. Use a throwaway workbook, not the roundtrip result above.
    step("đo callback native khi nhập công thức Excel");
    auto latency=engine->open(src,&err);
    check(bool(latency),"Mở fixture đo callback: "+err);
    if(latency){
        latency->setClientView(512,512,7680,7680,0,0,7680,7680);
        latency->setPart(0);
        gotoCell(*latency,"Z100");
        latency->waitInputIdle();
        struct CallbackMetrics {
            std::atomic<long long> start{0},invalidate{-1},result{-1},formula{-1};
            std::atomic<int> synthetic{0};
        };
        auto metrics=std::make_shared<CallbackMetrics>();
        latency->setEventSink([metrics](const EngineEvent& event){
            const auto start=metrics->start.load();
            if(!start)return;
            const auto elapsed=nowMs()-start;
            auto first=[&](std::atomic<long long>& target){long long unset=-1;target.compare_exchange_strong(unset,elapsed);};
            if(event.type==LOK_CALLBACK_INVALIDATE_TILES){
                if(event.payload=="SYNTH")++metrics->synthetic;
                else first(metrics->invalidate);
            }
            if(event.type==LOK_CALLBACK_UNO_COMMAND_RESULT&&event.payload.find(".uno:EnterString")!=std::string::npos)
                first(metrics->result);
            if(event.type==LOK_CALLBACK_CELL_FORMULA&&event.payload.find("1234567")!=std::string::npos)
                first(metrics->formula);
        });
        latency->clearEvents();
        metrics->start=nowMs();
        latency->command(".uno:EnterString",Document::stringArg("StringName","=1234567+1"),true);
        const auto dispatchMs=nowMs()-metrics->start.load();
        // Bounded observation; missing events are reported, never treated as
        // an acknowledgement. This is a test, not an additional UI wait.
        for(int i=0;i<100&&(metrics->invalidate<0||metrics->result<0||metrics->formula<0);++i)
            settle(20);
        latency->setEventSink({});
        info("EXCEL_CALLBACK_MS dispatch="+std::to_string(dispatchMs)+
             " invalidate="+std::to_string(metrics->invalidate.load())+
             " uno_result="+std::to_string(metrics->result.load())+
             " formula="+std::to_string(metrics->formula.load())+
             " synth_count="+std::to_string(metrics->synthetic.load())+" (-1=not observed)");
        latency.reset();
    }

    // Separate deterministic fixture: the broad Excel suite contains dynamic
    // array probes that may serialize differently on a second Save As.
    // Retain whole-sheet comparison and add an unedited repeated-save control.
    step("mở fixture riêng cho xóa hàng/cột và Undo");
    auto deletion=engine->open(src,&err);
    check(bool(deletion),"Mở fixture xóa/Undo: "+err);
    if(deletion){
        deletion->setClientView(512,512,7680,7680,0,0,7680,7680);
        check(deletion->partCount()==2&&deletion->partName(1)=="Phụ","Fixture có sheet Phụ");
        deletion->setPart(1);deletion->waitInputIdle();
        gotoCell(*deletion,"K11");
        deletion->command(".uno:SortAscending");deletion->waitInputIdle();settle(800);
        auto snapshot=[&](const char* file){
            const auto dest=out/file;
            fs::remove(dest,ec);
            const auto saved=deletion->saveAs(dest);
            check(saved.ok,std::string("Lưu kiểm thử ")+file+": "+saved.message);
        };
        snapshot("excel-delete-baseline.xlsx");
        snapshot("excel-delete-control.xlsx");
        gotoCell(*deletion,"K11");
        deletion->command(".uno:DeleteRows");deletion->waitInputIdle();settle();
        snapshot("excel-row-deleted.xlsx");
        deletion->command(".uno:Undo");deletion->waitInputIdle();settle();
        snapshot("excel-row-restored.xlsx");
        gotoCell(*deletion,"L11");
        deletion->command(".uno:DeleteColumns");deletion->waitInputIdle();settle();
        snapshot("excel-column-deleted.xlsx");
        deletion->command(".uno:Undo");deletion->waitInputIdle();settle();
        snapshot("excel-column-restored.xlsx");
    }
    deletion.reset();

    step("kéo tay nắm điền công thức native Calc");
    const auto fillInput=out/"excel-native-fill-input.xlsx";
    ec.clear();
    fs::copy_file(xlsx.parent_path()/"excel-native-fill-input.xlsx",fillInput,fs::copy_options::overwrite_existing,ec);
    check(!ec,"Sao chép fixture kéo fill handle");
    auto fill=engine->open(fillInput,&err);
    check(bool(fill),"Mở fixture XLSX kéo fill handle: "+err);
    if(fill){
        fill->setClientView(512,512,7680,7680,0,0,7680,7680);
        std::vector<unsigned char> tile(512*512*4);
        fill->paintTile(tile.data(),512,512,0,0,7680,7680);
        fill->waitInputIdle();
        auto rect=[](const std::string& s,int& x,int& y,int& w,int& h){
            return std::sscanf(s.c_str(),"%d , %d , %d , %d",&x,&y,&w,&h)==4&&w>0&&h>0;
        };
        gotoCell(*fill,"B4");fill->waitInputIdle();settle();
        int tx=0,ty=0,tw=0,th=0;
        const bool target=rect(fill->lastPayload(LOK_CALLBACK_CELL_CURSOR),tx,ty,tw,th);
        gotoCell(*fill,"B1");fill->waitInputIdle();settle();
        int x=0,y=0,w=0,h=0,cx=0,cy=0,cw=0,ch=0;
        const auto payload=fill->lastPayload(LOK_CALLBACK_CELL_AUTO_FILL_AREA);
        const bool source=rect(fill->lastPayload(LOK_CALLBACK_CELL_CURSOR),cx,cy,cw,ch);
        const bool handle=rect(payload,x,y,w,h)&&source&&
            x<=cx+cw+w&&x+w>=cx+cw-w&&y<=cy+ch+h&&y+h>=cy+ch-h;
        check(target&&handle,"LOK native fill rectangle and destination: "+payload);
        if(target&&handle){
            info("Fill source cursor: "+std::to_string(cx)+","+std::to_string(cy)+","+std::to_string(cw)+","+std::to_string(ch)+
                " destination: "+std::to_string(tx)+","+std::to_string(ty)+","+std::to_string(tw)+","+std::to_string(th));
            const auto baseline=fill->saveAs(out/"excel-native-fill-baseline.xlsx");
            check(baseline.ok,"Lưu nguồn fill chưa chỉnh: "+baseline.message);
            // Calc autofill uses a nearest-edge threshold, so a cell center
            // can round back to the preceding row. End inside B4, near its bottom.
            const int endX=tx+tw/2, endY=ty+th*4/5;
            fill->postMouse(LOK_MOUSEEVENT_MOUSEBUTTONDOWN,x+w/2,y+h/2,1,1,0);
            fill->waitInputIdle();settle(150);
            for(int i=1;i<=4;++i){
                fill->postMouse(LOK_MOUSEEVENT_MOUSEMOVE,
                    x+w/2+(endX-x-w/2)*i/4,y+h/2+(endY-y-h/2)*i/4,1,1,0);
                settle(100);
            }
            fill->waitInputIdle();settle(200);
            fill->postMouse(LOK_MOUSEEVENT_MOUSEBUTTONUP,endX,endY,1,1,0);
            fill->waitInputIdle();settle();
            const auto saved=fill->saveAs(out/"excel-native-fill-drag.xlsx");
            check(saved.ok,"Lưu kết quả kéo công thức: "+saved.message);
            fill->command(".uno:Undo");fill->waitInputIdle();settle();
            const auto undone=fill->saveAs(out/"excel-native-fill-drag-undone.xlsx");
            check(undone.ok,"Lưu Undo kéo công thức: "+undone.message);
        }
    }
    fill.reset();

    // Ordinary range selection must preserve the same endpoint and contents
    // as the synchronous path, even when queued moves exceed the backlog cap.
    step("Excel — so sánh kéo chọn vùng đồng bộ và bất đồng bộ");
    auto drag=engine->open(fillInput,&err);
    check(bool(drag),"Mở fixture kéo chọn vùng: "+err);
    if(drag){
        drag->setClientView(512,512,7680,7680,0,0,7680,7680);
        std::vector<unsigned char> tile(512*512*4);
        drag->paintTile(tile.data(),512,512,0,0,7680,7680);
        auto cursor=[&](const char* cell,int& x,int& y){
            gotoCell(*drag,cell);drag->waitInputIdle();settle();
            int w=0,h=0;
            const auto payload=drag->lastPayload(LOK_CALLBACK_CELL_CURSOR);
            if(std::sscanf(payload.c_str(),"%d , %d , %d , %d",&x,&y,&w,&h)!=4||w<=0||h<=0)return false;
            x+=w/2;y+=h/2;return true;
        };
        int ax=0,ay=0,bx=0,by=0;
        const bool bounds=cursor("A4",bx,by)&&cursor("A1",ax,ay)&&by>ay;
        check(bounds,"Native cursor rectangles for A1:A4");
        if(bounds){
            auto select=[&](bool async){
                gotoCell(*drag,"A1");drag->waitInputIdle();
                drag->postMouse(LOK_MOUSEEVENT_MOUSEBUTTONDOWN,ax,ay,1,1,0);
                drag->postMouse(LOK_MOUSEEVENT_MOUSEMOVE,ax,ay+(by-ay)/8,1,1,0);
                for(int i=2;i<=16;++i){
                    const int y=ay+(by-ay)*i/16;
                    if(async)drag->postCoalescedDragMove(bx,y,1,0);
                    else drag->postMouse(LOK_MOUSEEVENT_MOUSEMOVE,bx,y,1,1,0);
                }
                // Mouse release must follow all accepted moves on the owner thread.
                drag->postMouse(LOK_MOUSEEVENT_MOUSEBUTTONUP,bx,by,1,1,0);
                drag->waitInputIdle();settle();
                return drag->selectionAs("text/plain;charset=utf-8");
            };
            const auto sync=select(false),async=select(true);
            check(sync.find("10")!=std::string::npos&&sync.find("40")!=std::string::npos,
                  "Synchronous drag selects first and final cell");
            check(!sync.empty()&&async==sync,"Queued drag preserves exact selected cell contents");
            check(drag->inputIdleFor(),"Queued drag reaches idle after mouse release");
        }
    }
    drag.reset();

    step("Excel — tìm/thay chữ thuần, phân biệt hoa thường và sheet");
    auto search=engine->open(xlsx.parent_path()/"excel-search-input.xlsx",&err);
    check(bool(search),"Mở fixture tìm/thay: "+err);
    if(search){
        search->setClientView(512,512,7680,7680,0,0,7680,7680);
        search->setPart(0);gotoCell(*search,"A1");
        auto snap=[&](const char* filename){
            const auto dest=out/filename;
            fs::remove(dest,ec);
            const auto saved=search->saveAs(dest);
            check(saved.ok,std::string("Lưu tìm/thay ")+filename+": "+saved.message);
        };
        snap("excel-search-baseline.xlsx");
        search->command(".uno:ExecuteSearch",ex::replaceAll("MẪU_CASE","ĐÃ_CASE",true));
        search->waitInputIdle();settle();snap("excel-search-exact.xlsx");
        search->command(".uno:Undo");search->waitInputIdle();settle();snap("excel-search-exact-undone.xlsx");
        search->command(".uno:ExecuteSearch",ex::replaceAll("mẫu_case","ĐÃ_CASE",false));
        search->waitInputIdle();settle();snap("excel-search-insensitive.xlsx");
        search->command(".uno:Undo");search->waitInputIdle();settle();snap("excel-search-insensitive-undone.xlsx");
        search->command(".uno:ExecuteSearch",ex::replaceAll("[literal.+]","LITERAL",true));
        search->waitInputIdle();settle();snap("excel-search-literal.xlsx");
        search->command(".uno:Undo");search->waitInputIdle();settle();snap("excel-search-literal-undone.xlsx");
    }
    search.reset();

    step("Excel — chèn ảnh native, lưu và Undo");
    auto imageDoc=engine->open(xlsx.parent_path()/"excel-search-input.xlsx",&err);
    check(bool(imageDoc),"Mở workbook kiểm chèn ảnh: "+err);
    if(imageDoc){
        imageDoc->setClientView(512,512,7680,7680,0,0,7680,7680);
        imageDoc->setPart(0);gotoCell(*imageDoc,"D4");
        const auto png=fs::absolute(xlsx).parent_path().parent_path()/"app"/"resources"/"dungoffice.png";
        check(fs::is_regular_file(png),"PNG fixture exists");
        if(fs::is_regular_file(png)){
            imageDoc->command(".uno:InsertGraphic",Document::stringArg("FileName",toFileUrl(png)));
            imageDoc->waitInputIdle();settle();
            auto save=imageDoc->saveAs(out/"excel-image-inserted.xlsx");
            check(save.ok,"Lưu XLSX có ảnh: "+save.message);
            imageDoc->command(".uno:Undo");imageDoc->waitInputIdle();settle();
            save=imageDoc->saveAs(out/"excel-image-undone.xlsx");
            check(save.ok,"Lưu XLSX Undo ảnh: "+save.message);
        }
    }
    imageDoc.reset();

    // ======================= Tệp stress 5000 dòng =======================
    if (!stress.empty() && fs::exists(stress)) {
        fs::path s2 = out / "stress-goc.xlsx";
        fs::copy_file(stress, s2, fs::copy_options::overwrite_existing, ec);
        step("mở tệp stress 5000 dòng");
        auto sd = engine->open(s2, &err);
        check((bool)sd, "Mở tệp stress " + err);
        if (sd) {
            sd->setClientView(512, 512, 7680, 7680, 0, 0, 7680, 7680);
            int dh = -1;
            for (int i = 0; i < sd->partCount(); ++i) if (sd->partName(i) == "DonHang") dh = i;
            check(dh >= 0, "Có sheet DonHang");
            if (dh >= 0) {
                sd->setPart(dh);
                step("stress: sắp xếp giảm dần theo cột F (5000 dòng, công thức)");
                gotoCell(*sd, "F2");
                auto t0 = nowMs();
                sd->clearEvents();
                sd->command(".uno:SortDescending", "", true);
                sd->waitFor(LOK_CALLBACK_UNO_COMMAND_RESULT, [](const std::string&) { return true; }, 120000);
                auto dt1 = nowMs() - t0;
                check(dt1 < 100000, "Sắp xếp 5000 dòng không treo (" + std::to_string(dt1) + " ms)");
                step("stress: bộ lọc tự động");
                gotoCell(*sd, "A1");
                t0 = nowMs();
                sd->clearEvents();
                sd->command(".uno:DataFilterAutoFilter", "", true);
                sd->waitFor(LOK_CALLBACK_UNO_COMMAND_RESULT, [](const std::string&) { return true; }, 120000);
                auto dt2 = nowMs() - t0;
                check(dt2 < 100000, "Bật bộ lọc 5000 dòng không treo (" + std::to_string(dt2) + " ms)");
                settle();
                step("stress: lưu");
                auto rs = sd->saveAs(out / "stress-ket-qua.xlsx");
                check(rs.ok, "Lưu kết quả stress: " + rs.message);
            }
        }
    } else {
        info("Không có tệp stress — bỏ qua phần 5000 dòng");
    }

    std::cout << (g_fail ? "\nKẾT QUẢ EXCEL: CÓ LỖI\n" : "\nKẾT QUẢ EXCEL: ĐẠT\n");
    std::cout.flush();
    std::_Exit(g_fail ? 1 : 0);
}
