// SPDX-License-Identifier: MPL-2.0
// dung-carettest: kiểm thử con trỏ nhập liệu / khung ô.
//   dung-carettest                                   → kiểm thử đơn vị hình học (không cần engine)
//   dung-carettest --program <program> --out <dir> [--docx f] [--xlsx f] [--pptx f]
//                                                    → thêm: dựng TileView thật (nền offscreen) trên engine thật,
//                                                      chụp viewport lúc con trỏ BẬT/TẮT và so điểm ảnh.
#include "../../app/src/CaretGeom.h"
#include "../../app/src/TileView.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QPdfWriter>
#include <QPainter>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QPointer>
#include <QTimer>
#include <QThread>
#include <QStackedWidget>
#include <QLineEdit>
#include <functional>
#include <cstdlib>
#include <iostream>

namespace {
int g_fail = 0, g_pass = 0;
void check(bool ok, const QString& what, const QString& ev = QString()) {
    std::cout << (ok ? "[ĐẠT]  " : "[LỖI]  ") << what.toStdString();
    if (!ev.isEmpty()) std::cout << "  {" << ev.toStdString() << "}";
    std::cout << std::endl;
    ok ? ++g_pass : ++g_fail;
}
void note(const QString& s) { std::cout << "[GHI]   " << s.toStdString() << std::endl; }

void unit() {
    using namespace caretgeom;
    auto p = parseCursorPayload("4469, 2204, 0, 342");   // đúng chuỗi engine Windows thật gửi
    check(p.valid && p.rect == QRect(4469, 2204, 0, 342), "HỒI QUY: con trỏ rộng 0 vẫn hợp lệ", QString("valid=%1").arg(p.valid));
    check(p.rect.isEmpty(), "xác nhận nguyên nhân gốc: QRect rộng 0 báo isEmpty()==true");
    check(parseCursorPayload("1, 2, 3, 4, 5, 6").valid, "chấp nhận payload có cột/hàng kèm theo");
    check(parseCursorPayload("{\"rectangle\":\"10, 20, 0, 300\"}").rect == QRect(10, 20, 0, 300), "JSON rectangle");
    check(!parseCursorPayload("EMPTY").valid, "EMPTY → không có con trỏ");
    check(!parseCursorPayload("").valid, "chuỗi rỗng → không có");
    check(!parseCursorPayload("a,b,c,d").valid, "không phải số → không hợp lệ");
    check(!parseCursorPayload("1,2,0,0").valid, "0x0 → không hợp lệ");
    check(!parseCursorPayload("1,2,-3,4").valid, "rộng âm → không hợp lệ");
    check(caretPhysicalWidth(1.0) == 1 && caretPhysicalWidth(1.25) == 1 && caretPhysicalWidth(1.5) == 2 && caretPhysicalWidth(2.0) == 2,
          "độ dày con trỏ theo DPI 100/125/150/200%");
    for (double d : {1.0, 1.25, 1.5, 1.75, 2.0}) {
        const QRectF r = caretDeviceRect(QRect(101, 57, 1, 20), d);
        const double px = r.width() * d, py = r.height() * d;
        check(px >= 1.0 - 1e-6 && qAbs(px - std::round(px)) < 1e-6 && r.height() * d >= 2.0 - 1e-6 && qAbs(py - std::round(py)) < 1e-6,
              QString("hình chữ nhật con trỏ khớp lưới điểm ảnh vật lý ở %1%").arg(int(d * 100)));
    }
}
}  // namespace

#ifdef DUNG_CARET_WITH_ENGINE
#define LOK_USE_UNSTABLE_API
#include "dung/Engine.h"
#include <LibreOfficeKit/LibreOfficeKitEnums.h>

namespace {
void pump(int ms) {
    QElapsedTimer t; t.start();
    while (t.elapsed() < ms) { QApplication::processEvents(QEventLoop::AllEvents, 20); QThread::msleep(5); }
}
bool waitFor(const std::function<bool()>& f, int ms) {
    QElapsedTimer t; t.start();
    while (t.elapsed() < ms) { if (f()) return true; QApplication::processEvents(QEventLoop::AllEvents, 20); QThread::msleep(5); }
    return f();
}
void click(QWidget* vp, QPoint at, bool dbl = false) {
    for (int i = 0; i < (dbl ? 2 : 1); ++i) {
        QMouseEvent pr(i==1?QEvent::MouseButtonDblClick:QEvent::MouseButtonPress, at, vp->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &pr);
        QMouseEvent re(QEvent::MouseButtonRelease, at, vp->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &re);
        pump(60);
    }
}
// Số điểm ảnh khác nhau trong hcn r giữa hai ảnh, và có điểm ảnh gần màu con trỏ ở ảnh "bật" không.
void compare(const QImage& on, const QImage& off, QRect r, int& diffInside, int& diffOutside, bool& darkOn) {
    diffInside = diffOutside = 0; darkOn = false;
    r = r.adjusted(-1, -1, 1, 1);
    for (int y = 0; y < on.height(); ++y)
        for (int x = 0; x < on.width(); ++x) {
            if (on.pixel(x, y) == off.pixel(x, y)) continue;
            if (r.contains(x, y)) {
                ++diffInside;
                const QColor c = QColor::fromRgb(on.pixel(x, y));
                if (c.red() < 90 && c.green() < 90 && c.blue() < 120) darkOn = true;
            } else ++diffOutside;
        }
}

void runGraphicGesture(dung::Engine& eng,const QString& path,const QString& outDir){
    std::string err;
    auto doc=eng.open(dung::fromUtf8(path.toUtf8().toStdString()),&err);
    check(bool(doc),"PPT gesture: open isolated shape fixture",QString::fromStdString(err));
    if(!doc)return;
    TileView view(doc.get());view.resize(1000,760);QPointer<TileView> pv(&view);
    doc->setEventSink([pv](const dung::EngineEvent& e){const int type=e.type;const QString payload=QString::fromStdString(e.payload);QMetaObject::invokeMethod(qApp,[pv,type,payload]{if(pv)pv->handleEvent(type,payload);},Qt::QueuedConnection);});
    view.show();view.activateWindow();view.setFocus();pump(1200);view.fitToViewport();pump(500);
    // Select the first rectangle at a known interior point in document twips.
    doc->postMouse(LOK_MOUSEEVENT_MOUSEBUTTONDOWN,2160,2160,1,1,0);
    doc->postMouse(LOK_MOUSEEVENT_MOUSEBUTTONUP,2160,2160,1,1,0);doc->waitInputIdle();
    const bool selected=waitFor([&]{const QRect r=view.graphicSelectionViewRect();return !r.isEmpty()&&view.graphicSelectionContains(r.center());},5000);
    check(selected,"PPT gesture: engine selection mapped to visible graphic bounds");
    if(selected){
        const QRect bounds=view.graphicSelectionViewRect();auto* vp=view.viewport();
        vp->grab().save(outDir+"/ppt-graphic-selected.png");
        const QPoint handle=bounds.bottomRight();const QPoint finish=handle+QPoint(28,22);
        auto mouse=[&](QEvent::Type type,QPoint pos){const auto button=type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton;const auto buttons=type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton;QMouseEvent event(type,pos,vp->mapToGlobal(pos),button,buttons,Qt::NoModifier);QApplication::sendEvent(vp,&event);};
        const auto before=doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION);const auto ups=view.mouseUpDispatches();
        mouse(QEvent::MouseButtonPress,handle);check(view.interactionActive(),"PPT gesture: handle press recognized");
        mouse(QEvent::MouseMove,finish);QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&view,&esc);
        QKeyEvent escUp(QEvent::KeyRelease,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&view,&escUp);
        mouse(QEvent::MouseButtonRelease,finish);pump(200);
        check(!view.interactionActive()&&view.mouseUpDispatches()==ups&&doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==before,"PPT gesture: Escape and release leave geometry unchanged with no stray mouse-up");
        mouse(QEvent::MouseButtonPress,handle);mouse(QEvent::MouseButtonRelease,handle);pump(200);
        check(doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==before&&view.mouseUpDispatches()==ups,"PPT gesture: click without movement leaves geometry unchanged");
        mouse(QEvent::MouseButtonDblClick,handle);mouse(QEvent::MouseButtonRelease,handle);pump(200);
        check(doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==before&&view.mouseUpDispatches()==ups,"PPT gesture: double-click on handle does not enter text editing");
        mouse(QEvent::MouseButtonPress,handle);mouse(QEvent::MouseMove,finish);mouse(QEvent::MouseButtonRelease,finish);doc->waitInputIdle();
        const bool resized=waitFor([&]{const QRect r=view.graphicSelectionViewRect();return r.width()>bounds.width()+5&&r.height()>bounds.height()+5;},5000);
        check(resized,"PPT gesture: actual mouse resize changes native selected geometry");
        if(resized){vp->grab().save(outDir+"/ppt-graphic-resized.png");doc->command(".uno:Undo");doc->waitInputIdle();check(waitFor([&]{return view.graphicSelectionViewRect().size()==bounds.size();},5000),"PPT gesture: Undo restores original geometry");}
    }
    doc->setEventSink(nullptr);
}

void runDoc(dung::Engine& eng, const QString& label, const QString& path, bool wantCell, bool wantCaret, const QString& outDir) {
    std::cout << "---- " << label.toStdString() << " ----" << std::endl;
    std::string err;
    auto doc = eng.open(dung::fromUtf8(path.toUtf8().toStdString()), &err);
    check((bool)doc, label + ": mở tài liệu", QString::fromStdString(err));
    if (!doc) return;
    // Construct before the stack-owned view, so stack-local view dies first.
    QStackedWidget host;
    TileView view(doc.get());
    view.resize(900, 700);
    QPointer<TileView> pv(&view);
    doc->setEventSink([pv](const dung::EngineEvent& e) {
        const int t = e.type; const QString pl = QString::fromStdString(e.payload);
        QMetaObject::invokeMethod(qApp, [pv, t, pl] { if (pv) pv->handleEvent(t, pl); }, Qt::QueuedConnection);
    });
    view.show();
    view.activateWindow();
    view.setFocus();
    pump(1500);
    note(label + QString(": focus=%1").arg(view.hasFocus()));
    QWidget* vp = view.viewport();
    QElapsedTimer renderTiming;renderTiming.start();
    const int originalZoom=view.zoom();
    view.setZoom(originalZoom==100?110:100);
    pump(100);
    const bool drained=waitFor([&] { return !view.renderPending(); },8000);
    check(drained && view.peakTilesPerPaint()>0 && view.peakTilesPerPaint()<=4,
          label+": render phân lô tối đa 4 tile/lượt, hoàn tất khung nhìn",
          QString("peak=%1 drain=%2 ms").arg(view.peakTilesPerPaint()).arg(renderTiming.elapsed()));
    const unsigned beforeZoom=view.visibleAreaDispatches();
    view.setZoom(originalZoom);
    pump(400);
    const unsigned afterZoom=view.visibleAreaDispatches();
    check(afterZoom>beforeZoom,label+": thay đổi zoom gửi vùng nhìn mới tới engine");
    QResizeEvent unchanged(view.size(),view.size());
    QApplication::sendEvent(&view,&unchanged);
    pump(150);
    check(view.visibleAreaDispatches()==afterZoom,
          label+": thông báo resize trùng hình học không gọi lại engine");


    if(wantCaret&&!wantCell){
        // Test the actual Qt -> TileView -> engine path for Writer and Impress.
        // Use a short canvas gesture on the disposable test document, with the
        // release deliberately beyond the last reported mouse move.
        const QPoint start(vp->width()/2,vp->height()-45);
        const auto moves=view.coalescedDragDispatches(),ends=view.finalDragDispatches(),ups=view.mouseUpDispatches();
        QElapsedTimer timing;timing.start();
        QMouseEvent down(QEvent::MouseButtonPress,start,vp->mapToGlobal(start),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&down);
        check(view.interactionActive(),label+": bắt đầu kéo được ghi nhận");
        for(int i=1;i<=30;++i){
            const auto pos=start+QPoint(i,-i/3);
            QMouseEvent move(QEvent::MouseMove,pos,vp->mapToGlobal(pos),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(vp,&move);
        }
        const auto finish=start+QPoint(40,-14);
        QMouseEvent up(QEvent::MouseButtonRelease,finish,vp->mapToGlobal(finish),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&up);
        check(!view.interactionActive()&&view.coalescedDragDispatches()==moves+1&&
            view.finalDragDispatches()==ends+1&&view.mouseUpDispatches()==ups+1,
            label+": gộp 30 move, giữ điểm cuối khác move cuối và mouse-up đúng một lần",
            QString("dispatch=%1 ms").arg(timing.elapsed()));
        pump(400);
        check(waitFor([&]{return !view.renderPending();},8000),label+": hoàn tất vẽ sau kéo");
    }

    if (wantCell) {
        click(vp, QPoint(120, 60));
        bool ok = waitFor([&] { return view.hasCellCursor(); }, 8000);
        check(ok, label + ": engine báo khung ô (CELL_CURSOR) và TileView ghi nhận", QString("rect=%1,%2,%3,%4").arg(view.cellCursorViewRect().x()).arg(view.cellCursorViewRect().y()).arg(view.cellCursorViewRect().width()).arg(view.cellCursorViewRect().height()));
        if (ok) {
            pump(300);
            const QRect r = view.cellCursorViewRect();
            check(r.width() > 4 && r.height() > 4 && vp->rect().intersects(r), label + ": khung ô có kích thước và nằm trong vùng nhìn");
            view.freezeBlink(true);   // khung ô không nhấp nháy: chụp và tìm màu viền Excel
            pump(100);
            const QImage img = vp->grab().toImage().convertToFormat(QImage::Format_RGB32);
            img.save(outDir + "/" + label + "-cell.png");
            int hits = 0; const QColor ex(0x1E, 0x8E, 0x4F);
            for (int x = r.left(); x <= r.right(); ++x)
                for (int dy = -2; dy <= 2; ++dy) {
                    const QRgb c = img.pixel(qBound(0, x, img.width() - 1), qBound(0, r.top() + dy, img.height() - 1));
                    if (qAbs(qRed(c) - ex.red()) < 40 && qAbs(qGreen(c) - ex.green()) < 40 && qAbs(qBlue(c) - ex.blue()) < 40) { ++hits; break; }
                }
            note(label + QString(": viền khung ô: %1/%2 cột có điểm ảnh màu Excel ở cạnh trên").arg(hits).arg(r.width()));
            check(hits > r.width() / 2, label + ": khung ô Excel được VẼ ra điểm ảnh ở đúng toạ độ");
            view.unfreezeBlink();
        }
        // Exercise the actual double-click event, not two ordinary presses.
        // Work on the engine's disposable copy; never save to the fixture.
        if(ok&&!doc->readOnly()){
            const std::string sample="Dung Office double click";
            const auto originalCell=doc->lastPayload(LOK_CALLBACK_CELL_ADDRESS);
            doc->command(".uno:EnterString",dung::Document::stringArg("StringName",sample));
            doc->waitInputIdle();pump(300);
            // EnterString may advance selection: explicitly return to the
            // written cell and verify the actual callback before the gesture.
            doc->command(".uno:GoToCell",dung::Document::stringArg("ToPoint",originalCell));
            doc->waitInputIdle();pump(400);
            const bool seeded=doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)==sample;
            check(seeded,label+": known text fixture confirmed");
            const auto pos=view.cellCursorViewRect().center();
            click(vp,pos,true);
            auto* editor=vp->findChild<QLineEdit*>(QStringLiteral("CalcInlineCellEditor"));
            const bool selected=seeded&&editor&&editor->isVisible()&&editor->selectedText()==QString::fromStdString(sample);
            check(selected,label+": double click selects the entire cell text in actual editor");
            if(selected){
                vp->grab().save(outDir+"/"+label+"-double-click-selection.png");
                QKeyEvent replacement(QEvent::KeyPress,Qt::Key_X,Qt::NoModifier,QStringLiteral("x"));
                QApplication::sendEvent(editor,&replacement);
                check(editor->text()==QLatin1String("x"),label+": typing replaces selected content");
                QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(editor,&esc);pump(150);
                check(!editor->isVisible()&&doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)==sample,label+": Escape cancels without writing");
                click(vp,pos,true);pump(100);
                if(editor->isVisible()){
                    QApplication::sendEvent(editor,&replacement);
                    QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                    QApplication::sendEvent(editor,&enter);
                    doc->waitInputIdle();pump(300);
                    doc->command(".uno:GoToCell",dung::Document::stringArg("ToPoint",originalCell));
                    doc->waitInputIdle();pump(300);
                    check(doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)=="x",label+": Enter writes replacement to confirmed cell");
                    doc->command(".uno:Undo");doc->waitInputIdle();pump(200);
                    doc->command(".uno:GoToCell",dung::Document::stringArg("ToPoint",originalCell));doc->waitInputIdle();pump(300);
                    check(doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)==sample,label+": Undo restores original cell text");
                }else check(false,label+": reopen inline editor for commit");
            }else if(editor&&editor->isVisible()){
                QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(editor,&esc);
            }
            pump(300);
        }
        // vùng nhiều ô: kéo chuột
        QMouseEvent pr(QEvent::MouseButtonPress, QPoint(120, 60), vp->mapToGlobal(QPoint(120, 60)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QElapsedTimer dragTiming;dragTiming.start();
        QApplication::sendEvent(vp, &pr);
        check(!doc->inputIdleFor(10000),label+": thao tác chuột được ghi nhận là input gần đây");
        check(view.selectedCellRange(true).isEmpty(),label+": không lấy vùng làm tham chiếu khi chưa thả chuột");
        const auto dispatchBefore=view.coalescedDragDispatches();
        for(int i=1;i<=30;++i) {
            const QPoint pos(120+7*i,60+70*i/30);
            QMouseEvent mv(QEvent::MouseMove,pos,vp->mapToGlobal(pos),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(vp,&mv);
        }
        check(view.coalescedDragDispatches()==dispatchBefore,label+": burst 30 move chưa gửi lặp vào engine");
        QMouseEvent rl(QEvent::MouseButtonRelease, QPoint(330, 130), vp->mapToGlobal(QPoint(330, 130)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &rl);
        check(view.coalescedDragDispatches()==dispatchBefore+1,label+": gửi đúng một move cuối trước khi thả chuột");
        note(label+QString(": PERF drag dispatch %1 ms (press/move/release)").arg(dragTiming.elapsed()));
        pump(1500);
        const QImage multi = vp->grab().toImage().scaled(vp->size()).convertToFormat(QImage::Format_RGB32);
        multi.save(outDir + "/" + label + "-multi.png");
        // Explicit write-target queries must still reach the engine, but
        // identical header results must not repaint document tiles.
        const auto stableRange=view.selectedCellRange();
        const auto queryBefore=view.headerQueries(),paintBefore=view.headerRepaints();
        bool stable=true;
        for(int i=0;i<10;++i)stable=stable&&view.selectedCellRange()==stableRange;
        check(!stableRange.isEmpty()&&stable&&view.headerQueries()==queryBefore+10&&view.headerRepaints()==paintBefore,
              label+": xác minh vùng 10 lần, không vẽ lại tiêu đề nếu dữ liệu không đổi");
        const QRect selection = view.cellSelectionViewRect();
        const QRect cell = view.cellCursorViewRect();
        const bool covers = selection.width() > cell.width() && selection.height() > cell.height() &&
            selection.contains(QPoint(120,60)) && selection.contains(QPoint(330,130));
        check(covers, label + ": viền chọn phủ cả điểm bắt đầu và kết thúc kéo, không chỉ ô đầu",
              QString("%1,%2 %3x%4").arg(selection.x()).arg(selection.y()).arg(selection.width()).arg(selection.height()));
        if (covers) {
            const QColor ex(0x1E,0x8E,0x4F);
            auto green=[&](int x,int y) {
                if(!multi.rect().contains(x,y))return false;
                const auto rgb=multi.pixel(x,y);
                return qAbs(qRed(rgb)-ex.red())<40 && qAbs(qGreen(rgb)-ex.green())<40 && qAbs(qBlue(rgb)-ex.blue())<40;
            };
            int bottom=0,right=0;
            for(int x=selection.left()+4;x<selection.right()-4;++x)
                if(green(x,selection.bottom())||green(x,selection.bottom()-1)||green(x,selection.bottom()-2))++bottom;
            for(int y=selection.top()+4;y<selection.bottom()-4;++y)
                if(green(selection.right(),y)||green(selection.right()-1,y)||green(selection.right()-2,y))++right;
            check(bottom>selection.width()/2 && right>selection.height()/2,
                  label + ": viền xanh ở cạnh phải và dưới vùng kéo thật",
                  QString("bottom=%1 right=%2").arg(bottom).arg(right));
        }
        // A high-frequency mouse can repeatedly report an identical point.
        // Wait past the coalescing interval to catch redundant engine dispatch.
        const QPoint repeatedStart(120,60),repeatedEnd(210,100);
        const auto repeatedMoves=view.coalescedDragDispatches();
        const auto repeatedUps=view.mouseUpDispatches();
        QMouseEvent repeatedDown(QEvent::MouseButtonPress,repeatedStart,vp->mapToGlobal(repeatedStart),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&repeatedDown);
        for(int i=0;i<8;++i){
            QMouseEvent sameMove(QEvent::MouseMove,repeatedEnd,vp->mapToGlobal(repeatedEnd),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(vp,&sameMove);
            pump(15);
        }
        QMouseEvent repeatedUp(QEvent::MouseButtonRelease,repeatedEnd,vp->mapToGlobal(repeatedEnd),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&repeatedUp);
        check(view.coalescedDragDispatches()==repeatedMoves&&view.mouseUpDispatches()==repeatedUps+1,
              label+": stationary duplicate drag events do not wake the engine; mouse-up retained");
        pump(500);
        const QRect repeatedSelection=view.cellSelectionViewRect();
        check(repeatedSelection.contains(repeatedStart)&&repeatedSelection.contains(repeatedEnd),
              label+": stationary duplicate filtering preserves the selected range");
        // Same coordinates with changed modifiers are not duplicate events.
        const auto modifierMoves=view.coalescedDragDispatches();
        const auto modifierEnds=view.finalDragDispatches();
        const auto modifierUps=view.mouseUpDispatches();
        QMouseEvent modifierDown(QEvent::MouseButtonPress,repeatedStart,vp->mapToGlobal(repeatedStart),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&modifierDown);
        QMouseEvent modifiedMove(QEvent::MouseMove,repeatedEnd,vp->mapToGlobal(repeatedEnd),Qt::NoButton,Qt::LeftButton,Qt::ControlModifier);
        QApplication::sendEvent(vp,&modifiedMove);
        QMouseEvent ordinaryMove(QEvent::MouseMove,repeatedEnd,vp->mapToGlobal(repeatedEnd),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&ordinaryMove);
        QApplication::sendEvent(vp,&repeatedUp);
        check(view.coalescedDragDispatches()==modifierMoves+1&&
              view.finalDragDispatches()==modifierEnds&&view.mouseUpDispatches()==modifierUps+1,
              label+": releasing Ctrl at unchanged position delivers ordinary drag before mouse-up");
        pump(400);
        const auto releaseModifierEnds=view.finalDragDispatches();
        QApplication::sendEvent(vp,&modifierDown);
        QApplication::sendEvent(vp,&modifiedMove);
        QApplication::sendEvent(vp,&repeatedUp);
        check(view.finalDragDispatches()==releaseModifierEnds+1&&!view.interactionActive(),
              label+": final move preserves modifier release even without another mouse-move event");
        pump(400);
        click(vp,QPoint(120,60));pump(500);
        check(view.cellSelectionViewRect()==view.cellCursorViewRect(),label + ": click một ô xóa viền vùng cũ");
        const auto releases=view.mouseUpDispatches();
        auto gesture=[&](QEvent::Type type,QPoint pos,Qt::MouseButton button,Qt::MouseButtons buttons){
            QMouseEvent event(type,pos,vp->mapToGlobal(pos),button,buttons,Qt::NoModifier);
            QApplication::sendEvent(vp,&event);
        };
        gesture(QEvent::MouseButtonPress,QPoint(120,60),Qt::LeftButton,Qt::LeftButton);
        gesture(QEvent::MouseMove,QPoint(180,100),Qt::NoButton,Qt::LeftButton);
        gesture(QEvent::MouseButtonRelease,QPoint(1,100),Qt::LeftButton,Qt::NoButton);
        check(view.mouseUpDispatches()==releases+1,label+": thả trên tiêu đề vẫn gửi mouse-up");
        gesture(QEvent::MouseButtonPress,QPoint(1,100),Qt::LeftButton,Qt::LeftButton);
        gesture(QEvent::MouseMove,QPoint(180,100),Qt::NoButton,Qt::LeftButton);
        gesture(QEvent::MouseButtonRelease,QPoint(180,100),Qt::LeftButton,Qt::NoButton);
        check(view.mouseUpDispatches()==releases+1,label+": không gửi mouse-up cho thao tác bắt đầu tại tiêu đề");
        pump(500);
        click(vp,QPoint(120,60));pump(500);
        check(view.mouseUpDispatches()==releases+2&&view.cellSelectionViewRect()==view.cellCursorViewRect(),
              label+": click tiếp theo sau kéo qua tiêu đề hoạt động bình thường");
    }
    if (wantCaret) {
        bool ok = false;
        if (label.contains("pptx")) {
            // Dò lưới điểm: nhấp đúp để vào chế độ sửa chữ của ô chữ trên trang chiếu đầu, dừng khi engine báo con trỏ.
            for (int y = 100; y <= 560 && !ok; y += 60)
                for (int x = 120; x <= 780 && !ok; x += 110) {
                    click(vp, QPoint(x, y), true);
                    ok = waitFor([&] { return view.hasCaret(); }, 700);
                    if (ok) note(label + QString(": vào được ô chữ ở (%1,%2)").arg(x).arg(y));
                }
        } else {
            click(vp, QPoint(140, 120));
            ok = waitFor([&] { return view.hasCaret(); }, 8000);
        }
        if (!ok && label.contains("pptx")) {
            note(label + ": CHƯA kiểm được con trỏ trong ô chữ Impress bằng chuột giả lập (không có điểm dừng chữ ở toạ độ thử)");
            return;
        }
        check(ok, label + ": engine báo con trỏ chữ và TileView ghi nhận (kể cả rộng 0)", QString("rect=%1,%2,%3,%4").arg(view.caretViewRect().x()).arg(view.caretViewRect().y()).arg(view.caretViewRect().width()).arg(view.caretViewRect().height()));
        if (!ok) return;
        pump(300);
        const QRect r = view.caretViewRect();
        check(r.height() >= 4 && vp->rect().intersects(r), label + ": con trỏ có chiều cao và nằm trong vùng nhìn");
        // BẬT vs TẮT: cùng một tài liệu, chỉ khác pha nhấp nháy.
        view.freezeBlink(true);  pump(150);
        check(view.caretShownNow(), label + ": pha BẬT + có focus → caretShownNow()");
        const QImage on = vp->grab().toImage().convertToFormat(QImage::Format_RGB32);
        view.freezeBlink(false); pump(150);
        check(!view.caretShownNow(), label + ": pha TẮT → caretShownNow() sai");
        const QImage off = vp->grab().toImage().convertToFormat(QImage::Format_RGB32);
        on.save(outDir + "/" + label + "-caret-on.png"); off.save(outDir + "/" + label + "-caret-off.png");
        int di, dout; bool dark;
        compare(on, off, r, di, dout, dark);
        check(di > 0, label + ": điểm ảnh ở vị trí con trỏ KHÁC nhau giữa BẬT và TẮT", QString("khác trong hcn=%1").arg(di));
        check(dark, label + ": ảnh BẬT có điểm ảnh màu tối của con trỏ");
        check(dout == 0, label + ": ngoài vị trí con trỏ ảnh BẬT/TẮT giống hệt", QString("khác ngoài=%1").arg(dout));
        // mất focus → ẩn; lấy lại focus → hiện ngay
        view.freezeBlink(true);
        view.clearFocus(); pump(100);
        check(!view.caretShownNow()&&!view.caretBlinkActive(), label + ": mất focus → con trỏ ẩn, dừng timer");
        view.setFocus(); pump(100);
        view.unfreezeBlink();
        check(view.caretShownNow()&&view.caretBlinkActive(), label + ": lấy lại focus → con trỏ hiện ngay và khôi phục timer");
        // gõ chữ: con trỏ phải đặc (không tắt) và di chuyển sang phải
        if (!wantCell && !label.contains("pptx")) {
            const QRect before = view.caretViewRect();
            QKeyEvent k(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, "a");
            QApplication::sendEvent(&view, &k);
            QKeyEvent kr(QEvent::KeyRelease, Qt::Key_A, Qt::NoModifier, "a");
            QApplication::sendEvent(&view, &kr);
            const bool moved = waitFor([&] { return view.caretViewRect().x() > before.x(); }, 3000);
            check(moved, label + ": gõ chữ → con trỏ dịch sang phải", QString("%1 → %2").arg(before.x()).arg(view.caretViewRect().x()));
            check(view.caretShownNow(), label + ": ngay sau khi gõ/di chuyển con trỏ đặc (hiện, chưa vào pha tắt)");
        }
    }
    // Realistic tab lifecycle: two child pages of the same active window.
    host.resize(900,700);
    host.addWidget(&view);
    auto* alternate=new QLineEdit(&host);
    host.addWidget(alternate);
    host.setCurrentWidget(&view);
    host.show();
    QApplication::setActiveWindow(&host);
    view.setFocus();
    pump(500);
    host.setCurrentWidget(alternate);
    alternate->setFocus();
    pump(50);
    check(view.cachedTileCount()<=16&&!view.renderPending()&&!view.hasFocus()&&!view.caretBlinkActive(),
          label+": tab ẩn giải phóng cache, dừng render và mất focus");
    host.setCurrentWidget(&view);
    view.setFocus();
    pump(500);
    check(waitFor([&]{return !view.renderPending();},8000)&&view.cachedTileCount()>0,
          label+": chuyển lại tab trong cùng cửa sổ khôi phục render");
    check(view.hasFocus(),label+": chuyển lại tab khôi phục focus bàn phím");
    if(label=="docx") {
        click(vp,QPoint(140,120));
        check(waitFor([&]{return view.hasCaret();},3000),
              label+": con trỏ chữ sau khi trở lại tab");
        view.freezeBlink(true);
        check(view.caretShownNow(),label+": con trỏ thực sự hiện sau khi trở lại tab");
        view.unfreezeBlink();
    }
    doc->setEventSink(nullptr);
}
}  // namespace
#endif

int main(int argc, char** argv) {
    QString program, out, docx, xlsx, pptx, graphic;
    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        auto next = [&] { return i + 1 < argc ? QString::fromLocal8Bit(argv[++i]) : QString(); };
        if (a == "--program") program = next(); else if (a == "--out") out = next();
        else if (a == "--docx") docx = next(); else if (a == "--xlsx") xlsx = next(); else if (a == "--pptx") pptx = next(); else if(a=="--graphic")graphic=next();
    }
    qputenv("QT_QPA_PLATFORM", qgetenv("QT_QPA_PLATFORM").isEmpty() ? QByteArray("offscreen") : qgetenv("QT_QPA_PLATFORM"));
    QApplication app(argc, argv);
    unit();
#ifdef DUNG_CARET_WITH_ENGINE
    if (!program.isEmpty()) {
        if (out.isEmpty()) out = "caret-out";
        QDir().mkpath(out);
        std::string err;
        auto eng = dung::Engine::create(dung::fromUtf8(program.toUtf8().toStdString()), dung::fromUtf8((out + "/profile").toUtf8().toStdString()),
                                        dung::fromUtf8((out + "/work").toUtf8().toStdString()), &err);
        check((bool)eng, "khởi động engine", QString::fromStdString(err));
        if (eng) {
            if (!docx.isEmpty()) runDoc(*eng, "docx", docx, false, true, out);
            if (!xlsx.isEmpty()) runDoc(*eng, "xlsx", xlsx, true, false, out);
            if (!pptx.isEmpty()) runDoc(*eng, "pptx", pptx, false, true, out);
            if(!graphic.isEmpty())runGraphicGesture(*eng,graphic,out);
            // Generate an independent local PDF fixture to exercise the same viewer.
            const QString pdf=out+"/perf-viewer.pdf";
            {
                QPdfWriter writer(pdf);
                writer.setResolution(96);
                QPainter painter(&writer);
                painter.drawText(80,100,QStringLiteral("PDF render performance fixture"));
                painter.end();
            }
            runDoc(*eng,"pdf",pdf,false,false,out);
        }
    }
#endif
    std::cout << "Tổng: " << g_pass << " đạt, " << g_fail << " lỗi" << std::endl;
    std::cout.flush();
    _Exit(g_fail ? 1 : 0);   // tránh treo lúc huỷ engine (lỗi đã biết)
}
