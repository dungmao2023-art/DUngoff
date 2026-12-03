// SPDX-License-Identifier: MPL-2.0
#define LOK_USE_UNSTABLE_API
#include "TileView.h"
#include "tools/dataassist/ExcelBridge.h"
#include <QGuiApplication>
#include <QInputMethod>
#include <QScopedValueRollback>
#include <QToolTip>
#include <QLineEdit>
#include <QMessageBox>
#include <QSignalBlocker>

#include "CaretGeom.h"
#include "CaretTrace.h"
#include "KeyMap.h"
#include "Theme.h"

#include <LibreOfficeKit/LibreOfficeKitEnums.h>

#include <QJsonArray>
#include <QElapsedTimer>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QTransform>
#include <QRegion>
#include <QScrollBar>
#include <QWheelEvent>
#include <QRegularExpression>
#include <cmath>

namespace {
// Opt-in measurement only: never log keystrokes, cell addresses or text.
class UiTiming {
public:
    explicit UiTiming(const char* name):name_(name) {
        static const bool enabled=qEnvironmentVariableIntValue("DUNG_TRACE_INPUT_PERF")!=0;
        if(enabled) timer_.start();
    }
    ~UiTiming() {
        if(timer_.isValid()) {
            const auto ns=timer_.nsecsElapsed();
            if(ns>=16000000) qInfo("DUNG_INPUT_PERF %s %.2f ms",name_,double(ns)/1000000.0);
        }
    }
private:
    const char* name_;
    QElapsedTimer timer_;
};
}

TileView::TileView(dung::Document* doc, QWidget* parent)
    : QAbstractScrollArea(parent), m_doc(doc), m_isCalc(doc->kind() == dung::DocKind::Spreadsheet) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled, !m_doc->readOnly());
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent, true);
    viewport()->setMouseTracking(doc->kind()==dung::DocKind::Presentation);
    setFrameShape(QFrame::NoFrame);
    horizontalScrollBar()->setSingleStep(40);
    verticalScrollBar()->setSingleStep(40);

    m_dragTimer.setSingleShot(true);
    m_dragTimer.setInterval(8);
    m_dragTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_dragTimer,&QTimer::timeout,this,&TileView::flushDragMove);
    m_tilePaintTimer.setSingleShot(true);
    m_tilePaintTimer.setInterval(12);
    connect(&m_tilePaintTimer,&QTimer::timeout,this,[this] {
        const auto region=m_deferredPaint;
        m_deferredPaint=QRegion();
        if(isVisible()&&!region.isEmpty())viewport()->update(region);
    });
    m_headerTimer.setSingleShot(true);
    m_headerTimer.setInterval(40);
    connect(&m_headerTimer, &QTimer::timeout, this, [this] {
        // Header queries run synchronously on the engine queue. Defer automatic
        // refresh while typing or dragging; explicit target verification still
        // calls requestHeaders() immediately.
        if(!isVisible())return;
        if(interactionActive()||!m_doc->inputIdleFor(120)){m_headerTimer.start();return;}
        requestHeaders();
    });
    m_synthTimer.setSingleShot(true);
    m_synthTimer.setInterval(60);
    connect(&m_synthTimer, &QTimer::timeout, this, &TileView::refreshAllTiles);
    m_blink.setInterval(530);
    connect(&m_blink, &QTimer::timeout, this, [this] {
        // An inactive or invisible caret cannot change any rendered pixel.
        // Avoid waking the document tile renderer while using a sidebar.
        if (m_blinkFrozen || !isVisible() || !hasFocus() || !m_hasCaret || !m_caretVisible) return;
        m_blinkOn = !m_blinkOn;
        updateCaretRegion();
    });
    m_blink.start();
    m_synthLate.setSingleShot(true);
    m_synthLate.setInterval(250);
    connect(&m_synthLate, &QTimer::timeout, this, &TileView::refreshAllTiles);
    m_areaTimer.setSingleShot(true);
    m_areaTimer.setInterval(60);
    connect(&m_areaTimer, &QTimer::timeout, this, &TileView::sendVisibleArea);
    // Vừa khung chạy sau khi bố cục đã ổn định (tránh tính theo kích thước tạm lúc khởi tạo)
    m_fitTimer.setSingleShot(true);
    m_fitTimer.setInterval(200);
    connect(&m_fitTimer, &QTimer::timeout, this, &TileView::fitWidthOnce);

    m_doc->documentSize(m_docW, m_docH);
    updateScrollBars();
    sendVisibleArea();
}

QPoint TileView::headerSize() const { return m_isCalc ? QPoint(46, 22) : QPoint(0, 0); }

QPoint TileView::origin() const {
    if (m_isCalc) return headerSize();
    // Word/PowerPoint/PDF: căn giữa theo chiều ngang khi trang hẹp hơn khung nhìn, chừa lề 12px.
    const int docPx = (int)(m_docW / twipsPerPx());
    const int x = std::max(12, (viewport()->width() - docPx) / 2);
    return QPoint(x, 12);
}

void TileView::fitWidthOnce() {
    if (m_fitted || m_isCalc || m_docW <= 0 || m_docH <= 0 || !isVisible() || viewport()->width() < 400) return;
    m_fitted = true;
    if(m_doc->kind()==dung::DocKind::Presentation||m_doc->kind()==dung::DocKind::Drawing)fitToViewport();
}

void TileView::fitToViewport(){
    if(m_isCalc||m_docW<=0||m_docH<=0||viewport()->width()<80||viewport()->height()<80||interactionActive())return;
    const double fitW = (viewport()->width() - 48) * 15.0 * 100.0 / m_docW;
    const double fitH = (viewport()->height() - 36) * 15.0 * 100.0 / m_docH;
    if (m_doc->kind() == dung::DocKind::Presentation) setZoom(std::clamp((int)std::min(fitW, fitH), 25, 400)); // cả slide
    else if (m_doc->kind() == dung::DocKind::Drawing) setZoom(std::clamp((int)fitW, 25, 400));
    horizontalScrollBar()->setValue(0);verticalScrollBar()->setValue(0);
}

QPoint TileView::toTwips(const QPoint& p) const {
    const QPoint h = origin();
    const double tpp = twipsPerPx();
    return QPoint((int)std::lround((p.x() - h.x() + horizontalScrollBar()->value()) * tpp),
                  (int)std::lround((p.y() - h.y() + verticalScrollBar()->value()) * tpp));
}

QRect TileView::toView(const QRect& t) const {
    const QPoint h = origin();
    const double tpp = twipsPerPx();
    const int x = (int)std::floor(t.x() / tpp) - horizontalScrollBar()->value() + h.x();
    const int y = (int)std::floor(t.y() / tpp) - verticalScrollBar()->value() + h.y();
    return QRect(x, y, std::max(1, (int)std::ceil(t.width() / tpp)), std::max(1, (int)std::ceil(t.height() / tpp)));
}

void TileView::setZoom(int percent) {
    flushDragMove();
    percent = std::clamp(percent, 25, 400);
    if (percent == m_zoom) return;
    cancelGraphicDrag(); // do not transform using coordinates from two zoom levels
    // Giữ điểm giữa màn hình khi đổi zoom
    const QPoint center = toTwips(viewport()->rect().center());
    m_zoom = percent;
    m_tiles.clear(); m_dirtyTiles.clear(); m_deferredPaint=QRegion(); m_tilePaintTimer.stop();
    updateScrollBars();
    const QPoint h = headerSize();
    horizontalScrollBar()->setValue((int)(center.x() / twipsPerPx()) - (viewport()->width() - h.x()) / 2);
    verticalScrollBar()->setValue((int)(center.y() / twipsPerPx()) - (viewport()->height() - h.y()) / 2);
    sendVisibleArea();
    viewport()->update();
    emit zoomChanged(m_zoom);
}

void TileView::resetForPartChange() {
    finishCalcInlineEdit(false);
    m_calcInlineRelease=false;
    cancelGraphicDrag();
    m_visibleAreaSent=false;
    clearDragMove();m_dragStarted=false;m_lastDragValid=false;m_pressButtons=0;
    m_hasCell = false; m_cellCursor = QRect(); m_rows.clear(); m_cols.clear(); m_pickValid = false; m_pickComplete = false;
    m_tiles.clear(); m_dirtyTiles.clear(); m_deferredPaint=QRegion(); m_tilePaintTimer.stop();
    m_selection.clear();
    m_graphicBounds=QRect();m_graphicPayload.clear();m_graphicDrag=0;
    viewport()->unsetCursor();
    m_cellArea = QRect();
    m_autoFillArea = QRect(); m_nativeFillDrag = false;
    m_hasCaret = false;
    m_caret = QRect();
    m_caretVisible = false;
    m_caretVisSeen = false;
    m_doc->documentSize(m_docW, m_docH);
    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);
    updateScrollBars();
    sendVisibleArea();
    viewport()->update();
}

void TileView::updateScrollBars() {
    const QPoint h = headerSize();
    double w = m_docW / twipsPerPx(), hh = m_docH / twipsPerPx();
    if (m_isCalc) { w += viewport()->width(); hh += viewport()->height(); } // bảng tính: cho cuộn thêm để mở rộng
    else { w += 24; hh += 24; }
    horizontalScrollBar()->setRange(0, std::max(0, (int)w - viewport()->width() + h.x()));
    verticalScrollBar()->setRange(0, std::max(0, (int)hh - viewport()->height() + h.y()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    verticalScrollBar()->setPageStep(viewport()->height());
}

void TileView::sendVisibleArea() {
    if(!isVisible())return;
    if(interactionActive()){m_areaTimer.start();return;}
    const QPoint h = headerSize();
    const double tpp = twipsPerPx();
    const int x = (int)(horizontalScrollBar()->value() * tpp), y = (int)(verticalScrollBar()->value() * tpp);
    const int w = (int)((viewport()->width() - h.x()) * tpp), hh = (int)((viewport()->height() - h.y()) * tpp);
    const QRect area(x,y,std::max(w,1),std::max(hh,1));
    const int tileSize=tileTwips();
    // Resize/scroll timers can repeat a geometry already sent by setZoom.
    // Only skip the redundant synchronous engine call, not header refresh.
    if(!m_visibleAreaSent||m_sentVisibleArea!=area||m_sentTileTwips!=tileSize) {
        m_doc->setClientView(kTilePx,kTilePx,tileSize,tileSize,area.x(),area.y(),area.width(),area.height());
        ++m_visibleAreaDispatches;
        m_visibleAreaSent=true;
        m_sentVisibleArea=area;
        m_sentTileTwips=tileSize;
    }
    if (m_isCalc) m_headerTimer.start();
}

void TileView::requestHeaders() {
    const UiTiming timing("headers");
    if (!m_isCalc) return;
    const QPoint h = headerSize();
    const double tpp = twipsPerPx();
    const int x = (int)(horizontalScrollBar()->value() * tpp), y = (int)(verticalScrollBar()->value() * tpp);
    const int w = (int)((viewport()->width() - h.x()) * tpp) + 1, hh = (int)((viewport()->height() - h.y()) * tpp) + 1;
    const std::string q = ".uno:ViewRowColumnHeaders?x=" + std::to_string(x) + "&y=" + std::to_string(y) +
                          "&width=" + std::to_string(w) + "&height=" + std::to_string(hh);
    ++m_headerQueries;
    const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(m_doc->commandValues(q))).object();
    auto parse = [](const QJsonArray& a, QVector<Header>& out, int& startPx) {
        out.clear();
        startPx = 0;
        for (int i = 0; i < a.size(); ++i) {
            const QJsonObject e = a.at(i).toObject();
            const QJsonValue sz = e.value(QStringLiteral("size"));
            const int px = sz.isString() ? sz.toString().toInt() : sz.toInt();
            const QJsonValue tx = e.value(QStringLiteral("text"));
            if (i == 0) { startPx = px; continue; }   // phần tử đầu: vị trí bắt đầu
            out.push_back({tx.isString() ? tx.toString() : QString::number(tx.toInt()), px});
        }
    };
    QVector<Header> rows,cols;int rowStart=0,colStart=0;
    parse(o.value(QStringLiteral("rows")).toArray(),rows,rowStart);
    parse(o.value(QStringLiteral("columns")).toArray(),cols,colStart);
    auto same=[](const QVector<Header>& a,const QVector<Header>& b){
        if(a.size()!=b.size())return false;
        for(qsizetype i=0;i<a.size();++i)
            if(a[i].text!=b[i].text||a[i].endPx!=b[i].endPx)return false;
        return true;
    };
    const bool rowsChanged=rowStart!=m_rowStartPx||!same(rows,m_rows);
    const bool colsChanged=colStart!=m_colStartPx||!same(cols,m_cols);
    if(!rowsChanged&&!colsChanged)return;
    m_rows=std::move(rows);m_cols=std::move(cols);
    m_rowStartPx=rowStart;m_colStartPx=colStart;
    // Header labels do not change the document tiles. Never schedule a
    // full viewport repaint from a synchronous range verification query.
    QRegion damage;
    if(rowsChanged)damage|=QRect(0,0,h.x(),viewport()->height());
    if(colsChanged)damage|=QRect(0,0,viewport()->width(),h.y());
    ++m_headerRepaints;
    viewport()->update(damage);
}

int TileView::tileCacheLimit() const {
    // Allow a complete visible viewport plus a small scroll margin, including 4K.
    const qint64 cols=(qint64(viewport()->width())+kTilePx-1)/kTilePx+2;
    const qint64 rows=(qint64(viewport()->height())+kTilePx-1)/kTilePx+2;
    return int(qBound(qint64(64),cols*rows+qint64(24),qint64(600)));
}

void TileView::trimTileCache(int limit) {
    const qint64 cx=(qint64(horizontalScrollBar()->value())+viewport()->width()/2)/kTilePx;
    const qint64 cy=(qint64(verticalScrollBar()->value())+viewport()->height()/2)/kTilePx;
    while(m_tiles.size()>limit) {
        auto victim=m_tiles.begin();
        qint64 farthest=-1;
        for(auto it=m_tiles.begin();it!=m_tiles.end();++it) {
            const qint64 dx=qint64(it.key()>>32)-cx;
            const qint64 dy=qint64(it.key()&0xffffffff)-cy;
            const qint64 distance=qAbs(dx)+qAbs(dy);
            if(distance>farthest){farthest=distance;victim=it;}
        }
        m_dirtyTiles.remove(victim.key());
        m_tiles.erase(victim);
    }
}

void TileView::hideEvent(QHideEvent* event) {
    finishCalcInlineEdit(false);
    m_calcInlineRelease=false;
    cancelGraphicDrag();
    m_tilePaintTimer.stop();
    m_deferredPaint=QRegion();
    m_headerTimer.stop();
    m_areaTimer.stop();
    if(m_synthTimer.isActive()||m_synthLate.isActive()) {
        // A pending synthetic refresh must not be lost while hidden.
        for(auto it=m_tiles.cbegin();it!=m_tiles.cend();++it)m_dirtyTiles.insert(it.key());
    }
    m_synthTimer.stop();
    m_synthLate.stop();
    m_blink.stop();
    // Retain nearby tiles for quick tab switching, not an entire scroll history.
    trimTileCache(16);
    QAbstractScrollArea::hideEvent(event);
}

void TileView::showEvent(QShowEvent* event) {
    m_visibleAreaSent=false;
    QAbstractScrollArea::showEvent(event);
    // Set engine zoom/visible area before the first paint of a reopened tab.
    m_areaTimer.stop();
    sendVisibleArea();
    restartBlink();
    viewport()->update();
}

void TileView::paintEvent(QPaintEvent* ev) {
    const UiTiming timing("paint");
    QPainter p(viewport());
    const QPoint h = origin();
    const QRect content = viewport()->rect().adjusted(headerSize().x(), headerSize().y(), 0, 0);
    p.fillRect(viewport()->rect(), m_isCalc ? Qt::white : QColor(0xE9, 0xEE, 0xF5));
    if (!m_isCalc) {
        // Bóng đổ nhẹ quanh trang
        const QRect page(h.x() - horizontalScrollBar()->value(), h.y() - verticalScrollBar()->value(),
                         (int)(m_docW / twipsPerPx()), (int)(m_docH / twipsPerPx()));
        p.fillRect(page.translated(2, 2), QColor(0, 0, 0, 28));
    }

    // Render a small batch per paint event. A single engine tile may still
    // exceed the budget, but never synchronously render a whole cold viewport.
    QElapsedTimer frameBudget;
    frameBudget.start();
    int rendered=0;
    const bool interactive=interactionActive()||!m_doc->inputIdleFor(32);
    // A local graphic outline gesture does not edit the engine until release.
    // Reuse existing pixels during that gesture; release/cancel repaints the
    // viewport, including every dirty tile, using the normal budget.
    const bool holdLocalPreview=m_graphicDrag!=0;
    const int tileBudget=interactive?1:4;
    const int timeBudget=interactive?5:12;
    QRegion deferred;
    // ---- Tile ----
    p.save();
    p.setClipRect(content);
    const int sx = horizontalScrollBar()->value(), sy = verticalScrollBar()->value();
    const int tx0 = sx / kTilePx, ty0 = sy / kTilePx;
    const int tx1 = (sx + viewport()->width()) / kTilePx, ty1 = (sy + viewport()->height()) / kTilePx;
    const int maxTx = (int)(m_docW / twipsPerPx()) / kTilePx, maxTy = (int)(m_docH / twipsPerPx()) / kTilePx;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const QRect target(tx * kTilePx - sx + h.x(), ty * kTilePx - sy + h.y(), kTilePx, kTilePx);
            if (!ev->region().intersects(target.intersected(content))) continue;
            if (!m_isCalc && (tx > maxTx || ty > maxTy)) continue; // ngoài trang
            const quint64 key = (quint64(tx) << 32) | quint64(ty);
            auto it = m_tiles.find(key);
            if(it==m_tiles.end() || m_dirtyTiles.contains(key)) {
                if(holdLocalPreview&&it!=m_tiles.end()){
                    // Leave the dirty flag intact. Do not schedule a timer
                    // that would continuously retry these tiles during drag.
                } else if(rendered>0&&(rendered>=tileBudget||frameBudget.elapsed()>=timeBudget)) {
                    deferred |= QRegion(target.intersected(content));
                } else {
                    QImage img(kTilePx,kTilePx,QImage::Format_ARGB32_Premultiplied);
                    img.fill(Qt::white);
                    m_doc->paintTile(img.bits(),kTilePx,kTilePx,tx*tileTwips(),ty*tileTwips(),tileTwips(),tileTwips());
                    ++rendered;
                    if(it==m_tiles.end())trimTileCache(tileCacheLimit()-1);
                    it=m_tiles.insert(key,img);
                    m_dirtyTiles.remove(key);
                }
            }
            if(it!=m_tiles.end())p.drawImage(target.topLeft(),it.value());
            else p.fillRect(target,Qt::white);
        }
    }
    m_peakTilesPerPaint=qMax(m_peakTilesPerPaint,rendered);
    if(!deferred.isEmpty()) {
        m_deferredPaint |= deferred;
        if(!m_tilePaintTimer.isActive())m_tilePaintTimer.start();
    }
    // ---- Lớp phủ: vùng chọn, con trỏ ô, con trỏ văn bản ----
    const QRect area = cellOutlineTwips();
    const QRect outline = area.isEmpty() ? QRect() : toView(area);
    const bool multiCell = m_isCalc && !outline.isEmpty() && area != m_cellCursor;
    if (multiCell) {
        QColor tint = theme::kExcel; tint.setAlpha(32);
        QRegion shade(outline);
        if (m_hasCell) shade -= QRegion(toView(m_cellCursor));
        p.save(); p.setClipRegion(shade, Qt::IntersectClip);
        p.fillRect(outline, tint); p.restore();
    } else {
        // Text selections (including editing a Calc cell) retain the text-selection color.
        QColor sel = theme::kBlue; sel.setAlpha(50);
        for (const QRect& r : m_selection) p.fillRect(toView(r), sel);
    }
    if (!outline.isEmpty()) {
        p.setPen(QPen(theme::kExcel, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(outline.adjusted(0, 0, -1, -1));
        // Render only the native handle; a guessed square can send a click
        // to the adjacent cell rather than trigger Calc's fill gesture.
        if (!m_doc->readOnly() && !m_autoFillArea.isEmpty() && !(m_hasCaret && m_caretVisible))
            p.fillRect(toView(m_autoFillArea), theme::kExcel);
    }
    drawCaret(p);
    drawGraphicSelection(p);
    p.restore();

    // ---- Tiêu đề hàng/cột (Excel) ----
    if (m_isCalc) {
        const QColor bg(0xF3, 0xF6, 0xFA), line(0xD9, 0xE1, 0xEC);
        p.fillRect(QRect(0, 0, viewport()->width(), h.y()), bg);
        p.fillRect(QRect(0, 0, h.x(), viewport()->height()), bg);
        p.setPen(line);
        p.drawLine(0, h.y() - 1, viewport()->width(), h.y() - 1);
        p.drawLine(h.x() - 1, 0, h.x() - 1, viewport()->height());
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        p.setFont(f);
        int prev = m_colStartPx;
        for (const Header& c : m_cols) {
            const QRect r(prev - sx + h.x(), 0, c.endPx - prev, h.y());
            p.setPen(line);
            p.drawLine(r.right(), 0, r.right(), h.y());
            p.setPen(theme::kMuted);
            if (r.right() > h.x()) p.drawText(r, Qt::AlignCenter, c.text);
            prev = c.endPx;
        }
        prev = m_rowStartPx;
        for (const Header& rw : m_rows) {
            const QRect r(0, prev - sy + h.y(), h.x(), rw.endPx - prev);
            p.setPen(line);
            p.drawLine(0, r.bottom(), h.x(), r.bottom());
            p.setPen(theme::kMuted);
            if (r.bottom() > h.y()) p.drawText(r, Qt::AlignCenter, rw.text);
            prev = rw.endPx;
        }
        p.fillRect(QRect(0, 0, h.x() - 1, h.y() - 1), bg);
    }
}


bool TileView::caretShownNow() const {
    return m_hasCaret && m_caretVisible && m_blinkOn && hasFocus();
}

QRect TileView::caretViewRect() const { return m_hasCaret ? toView(m_caret) : QRect(); }
QRect TileView::cellCursorViewRect() const { return m_hasCell ? toView(m_cellCursor) : QRect(); }

QRect TileView::cellOutlineTwips() const {
    if (!m_isCalc) return {};
    if (!m_cellArea.isEmpty()) return m_cellArea;
    if (!m_hasCell) return {};
    // Some engine versions report a selected rectangle through TEXT_SELECTION.
    // Use only a contiguous rectangle containing the active cell, and only for
    // painting. Do NOT promote this fallback to selectedCellRange()/write targets.
    if (!(m_hasCaret && m_caretVisible) && !m_selection.isEmpty()) {
        QRegion cells;
        for (const auto& r : m_selection) if (!r.isEmpty()) cells |= QRegion(r);
        const QRect bounds = cells.boundingRect();
        if (!bounds.isEmpty() && bounds.contains(m_cellCursor) && cells == QRegion(bounds))
            return bounds;
    }
    return m_cellCursor;
}

QRect TileView::cellSelectionViewRect() const {
    const QRect r=cellOutlineTwips();
    return r.isEmpty() ? QRect() : toView(r);
}

void TileView::drawCaret(QPainter& p) {
    if (carettrace::enabled()) {
        static bool last = false;
        const bool now = caretShownNow();
        if (now != last) {
            last = now;
            carettrace::log("vẽ: con trỏ %s (có=%d hiện=%d pha=%d focus=%d) viewRect=%d,%d,%d,%d", now ? "BẬT" : "tắt", int(m_hasCaret),
                            int(m_caretVisible), int(m_blinkOn), int(hasFocus()), caretViewRect().x(), caretViewRect().y(),
                            caretViewRect().width(), caretViewRect().height());
        }
    }
    if (!caretShownNow()) return;
    const QRectF c = caretgeom::caretDeviceRect(toView(m_caret), devicePixelRatioF());
    p.fillRect(c, QColor(0x1B, 0x2A, 0x41));
}

QRegion TileView::selectionPaintRegion() const {
    QRegion region;
    const QRect clip=viewport()->rect();
    const QRect outline=cellSelectionViewRect();
    if(!outline.isEmpty())region|=outline.adjusted(-5,-5,5,5).intersected(clip);
    if(m_isCalc&&!m_autoFillArea.isEmpty())region|=toView(m_autoFillArea).adjusted(-2,-2,2,2).intersected(clip);
    for(const auto& rect:m_selection)
        region|=toView(rect).adjusted(-2,-2,2,2).intersected(clip);
    if(!m_graphicBounds.isEmpty())region|=toView(m_graphicBounds).adjusted(-10,-38,10,10).intersected(clip);
    return region;
}

void TileView::updateCaretRegion() {
    if (!m_hasCaret || !isVisible()) return;
    const QRect damage=toView(m_caret).adjusted(-3,-3,3,3).intersected(viewport()->rect());
    if(damage.isEmpty())return;
    viewport()->update(damage);
}

void TileView::restartBlink() {
    m_blinkOn = true;
    if(isVisible()&&hasFocus()&&m_hasCaret&&m_caretVisible)m_blink.start();
    else m_blink.stop();
    updateCaretRegion();
}

void TileView::focusInEvent(QFocusEvent* e) {
    QAbstractScrollArea::focusInEvent(e);
    carettrace::log("focus: VÀO");
    restartBlink();
    viewport()->update();
}

void TileView::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    updateScrollBars();
    if (!m_fitted) m_fitTimer.start();
    m_areaTimer.start();
}

void TileView::scrollContentsBy(int, int) {
    if(m_calcInlineActive)finishCalcInlineEdit(true);
    viewport()->update();
    m_areaTimer.start();
    if (m_isCalc) m_headerTimer.start();
}

QRect TileView::parseRect(const QString& s, bool* ok) {
    const QStringList parts = s.split(QLatin1Char(','));
    if (parts.size() < 4) { if (ok) *ok = false; return {}; }
    if (ok) *ok = true;
    return QRect(parts[0].trimmed().toInt(), parts[1].trimmed().toInt(), parts[2].trimmed().toInt(),
                 parts[3].trimmed().toInt());
}

QVector<QRect> TileView::parseRects(const QString& s) {
    QVector<QRect> out;
    if (s.isEmpty() || s.startsWith(QLatin1String("EMPTY"))) return out;
    for (const QString& part : s.split(QLatin1Char(';'))) {
        bool ok = false;
        const QRect r = parseRect(part, &ok);
        if (ok && !r.isEmpty()) out.push_back(r);
    }
    return out;
}

void TileView::refreshAllTiles() {
    for(auto it=m_tiles.cbegin();it!=m_tiles.cend();++it)m_dirtyTiles.insert(it.key());
    if(isVisible()) {
        viewport()->update();
        if(m_isCalc)m_headerTimer.start();
    }
}

void TileView::invalidateTwips(const QRect& r) {
    const int tt = tileTwips();
    for (auto it = m_tiles.begin(); it != m_tiles.end();) {
        const int tx = int(it.key() >> 32), ty = int(it.key() & 0xffffffff);
        const QRect tr(tx * tt, ty * tt, tt, tt);
        if(tr.intersects(r))m_dirtyTiles.insert(it.key());
        ++it;
    }
    viewport()->update(toView(r).intersected(viewport()->rect()));
}

void TileView::handleEvent(int type, const QString& payload) {
    if (carettrace::enabled()) {
        switch (type) {
        case LOK_CALLBACK_INVALIDATE_VISIBLE_CURSOR: case LOK_CALLBACK_CURSOR_VISIBLE: case LOK_CALLBACK_CELL_CURSOR:
        case LOK_CALLBACK_TEXT_SELECTION: case LOK_CALLBACK_TEXT_SELECTION_START: case LOK_CALLBACK_TEXT_SELECTION_END:
        case LOK_CALLBACK_GRAPHIC_SELECTION: case LOK_CALLBACK_CELL_SELECTION_AREA: case LOK_CALLBACK_CELL_ADDRESS:
        case LOK_CALLBACK_INVALIDATE_VIEW_CURSOR: case LOK_CALLBACK_VIEW_CURSOR_VISIBLE:
            carettrace::log("sự kiện %d: %s", type, payload.left(120).toUtf8().constData());
            break;
        default: break;
        }
    }
    switch (type) {
    case LOK_CALLBACK_INVALIDATE_TILES: {
        // Engine Windows không tự báo làm mới sau khi gõ/ra lệnh: tầng engine phát "SYNTH".
        if (payload == QLatin1String("SYNTH")) {
            if(!isVisible()) {
                for(auto it=m_tiles.cbegin();it!=m_tiles.cend();++it)m_dirtyTiles.insert(it.key());
                break;
            }
            if (!m_synthTimer.isActive()) m_synthTimer.start();
            // Keep the leading refresh, but render the final fallback only after
            // the input burst ends, not every 250 ms while the user types.
            m_synthLate.start();
            break;
        }
        if (payload.startsWith(QLatin1String("EMPTY"))) { refreshAllTiles(); break; }
        bool ok = false;
        QRect r = parseRect(payload, &ok);
        if (ok) {
            // Calc có thể gửi chiều rộng/cao rất lớn (đến hết sheet) -> chặn tràn số.
            if (r.width() < 0 || r.width() > 100000000) r.setWidth(100000000);
            if (r.height() < 0 || r.height() > 100000000) r.setHeight(100000000);
            invalidateTwips(r);
        }
        if (m_isCalc&&isVisible()) m_headerTimer.start();
        break;
    }
    case LOK_CALLBACK_DOCUMENT_SIZE_CHANGED: {
        const auto oldW=m_docW,oldH=m_docH;
        m_doc->documentSize(m_docW,m_docH);
        if(oldW!=m_docW||oldH!=m_docH) {
            updateScrollBars();
            if(!m_isCalc)refreshAllTiles();
        }
        break;
    }
    case LOK_CALLBACK_GRAPHIC_SELECTION: {
        if(m_doc->kind()!=dung::DocKind::Presentation)break;
        const auto old=selectionPaintRegion();
        m_graphicBounds=QRect();m_graphicPayload.clear();m_graphicResizable=false;m_graphicRotatable=false;
        // The engine supplies document twips, angle and optional capability JSON.
        static const QRegularExpression re(QStringLiteral(R"(^\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(\d+)\s*,\s*(\d+)(?:\s*,|\s*$))"));
        const auto match=re.match(payload);
        if(match.hasMatch()){
            bool xOk=false,yOk=false,wOk=false,hOk=false;
            const int x=match.captured(1).toInt(&xOk),y=match.captured(2).toInt(&yOk),
                      w=match.captured(3).toInt(&wOk),h=match.captured(4).toInt(&hOk);
            if(xOk&&yOk&&wOk&&hOk&&qAbs(qint64(x))<=100000&&qAbs(qint64(y))<=100000&&w>0&&h>0&&w<=100000&&h<=100000){
                m_graphicBounds=QRect(x,y,w,h);m_graphicPayload=payload;
                const int jsonStart=payload.indexOf(QLatin1Char('{'));
                const auto props=jsonStart<0?QJsonObject():QJsonDocument::fromJson(payload.mid(jsonStart).toUtf8()).object();
                m_graphicResizable=props.value(QStringLiteral("isResizable")).toBool(true);
                m_graphicRotatable=props.value(QStringLiteral("isRotatable")).toBool(true);
            }
        }
        if(m_graphicBounds.isEmpty())viewport()->unsetCursor();
        viewport()->update(old|selectionPaintRegion());
        break;
    }
    case LOK_CALLBACK_CELL_CURSOR: {
        const auto parsed=caretgeom::parseCursorPayload(payload);
        const QRect next=parsed.valid?parsed.rect:QRect();
        if(next==m_cellCursor&&parsed.valid==m_hasCell)break;
        const auto old=selectionPaintRegion();
        m_hasCell=parsed.valid;
        m_cellCursor=next;
        if (m_hasCell) {
            // Tự cuộn để ô đang chọn luôn nhìn thấy
            const QRect v = toView(m_cellCursor);
            const QPoint h = headerSize();
            if (v.right() > viewport()->width()) horizontalScrollBar()->setValue(horizontalScrollBar()->value() + v.right() - viewport()->width() + 20);
            else if (v.left() < h.x()) horizontalScrollBar()->setValue(horizontalScrollBar()->value() - (h.x() - v.left()) - 20);
            if (v.bottom() > viewport()->height()) verticalScrollBar()->setValue(verticalScrollBar()->value() + v.bottom() - viewport()->height() + 20);
            else if (v.top() < h.y()) verticalScrollBar()->setValue(verticalScrollBar()->value() - (h.y() - v.top()) - 20);
        }
        viewport()->update(old|selectionPaintRegion());
        break;
    }
    case LOK_CALLBACK_TEXT_SELECTION: {
        const auto next=parseRects(payload);
        if(next==m_selection)break;
        const auto old=selectionPaintRegion();
        m_selection=next;
        viewport()->update(old|selectionPaintRegion());
        break;
    }
    case LOK_CALLBACK_INVALIDATE_VISIBLE_CURSOR: {
        const bool wasEditing=m_hasCaret&&m_caretVisible;
        updateCaretRegion(); // erase old caret even if the new one is elsewhere
        const caretgeom::Parsed pc = caretgeom::parseCursorPayload(payload);
        m_hasCaret = pc.valid;
        m_caret = pc.valid ? pc.rect : QRect();
        // Engine headless có thể không gửi CURSOR_VISIBLE: khi chưa từng thấy thì coi con trỏ là hiện.
        if (!m_caretVisSeen) m_caretVisible = m_hasCaret;
        restartBlink();   // đang gõ/di chuyển: hiện liên tục rồi nhấp nháy lại
        // Graphic handles are suppressed during text editing. The caret and
        // graphic callbacks may arrive in either order; invalidate both regions.
        if(wasEditing!=(m_hasCaret&&m_caretVisible)&&!m_graphicBounds.isEmpty())
            viewport()->update(toView(m_graphicBounds).adjusted(-10,-38,10,10));
        break;
    }
    case LOK_CALLBACK_CURSOR_VISIBLE: {
        const bool wasEditing=m_hasCaret&&m_caretVisible;
        m_caretVisSeen = true;
        m_caretVisible = payload.contains(QLatin1String("true"));
        restartBlink();
        if(wasEditing!=(m_hasCaret&&m_caretVisible)&&!m_graphicBounds.isEmpty())
            viewport()->update(toView(m_graphicBounds).adjusted(-10,-38,10,10));
        break;
    }
    case LOK_CALLBACK_CELL_AUTO_FILL_AREA: {
        if(!m_isCalc)break;
        const auto parsed=caretgeom::parseCursorPayload(payload);
        const QRect next=(parsed.valid&&parsed.rect.width()>0&&parsed.rect.height()>0)?parsed.rect:QRect();
        if(next==m_autoFillArea)break;
        const auto old=selectionPaintRegion();
        m_autoFillArea=next;
        viewport()->update(old|selectionPaintRegion());
        break;
    }
    case LOK_CALLBACK_CELL_SELECTION_AREA: {
        // Vùng nhiều ô của Calc (nếu engine không báo qua TEXT_SELECTION): tô mờ giống vùng chọn chữ.
        const caretgeom::Parsed pa = caretgeom::parseCursorPayload(payload);
        const QRect next=(pa.valid && pa.rect.width()>0 && pa.rect.height()>0)?pa.rect:QRect();
        if(next==m_cellArea)break;
        const auto old=selectionPaintRegion();
        m_cellArea=next;
        viewport()->update(old|selectionPaintRegion());
        break;
    }
    default:
        break;
    }
}

void TileView::sendMouse(int type, QMouseEvent* e, int count) {
    const UiTiming timing("mouse");
    const QPoint h = headerSize();
    QPoint pos = e->position().toPoint();
    if(m_isCalc) {
        const bool inHeader=pos.x()<h.x()||pos.y()<h.y();
        if(type==LOK_MOUSEEVENT_MOUSEBUTTONDOWN&&inHeader){m_pressButtons=0;return;}
        if(!m_pressButtons)return;
        // A drag started in the sheet must end even over a header.
        // Header selection itself is not supported; clamp the release
        // to the nearest content edge instead of losing mouse-up.
        if(inHeader){
            if(type!=LOK_MOUSEEVENT_MOUSEBUTTONUP)return;
            pos.setX(qMax(pos.x(),h.x()));
            pos.setY(qMax(pos.y(),h.y()));
        }
    }
    const QPoint t = toTwips(pos);
    if(m_nativeFillDrag && type==LOK_MOUSEEVENT_MOUSEBUTTONUP && t!=m_nativeFillLastTwips){
        // Calc commits the range from its last processed move, not the
        // mouse-up position. Preserve the final pointer location and button.
        m_doc->postMouse(LOK_MOUSEEVENT_MOUSEMOVE,t.x(),t.y(),1,m_pressButtons,toLokModifiers(e->modifiers()));
        m_doc->waitInputIdle(80,500);
    }
    if(m_nativeFillDrag)m_nativeFillLastTwips=t;
    int buttons = toLokButtons(e->buttons() | e->button());
    if (type == LOK_MOUSEEVENT_MOUSEBUTTONUP) buttons = m_pressButtons;
    const int modifiers=toLokModifiers(e->modifiers());
    m_doc->postMouse(type, t.x(), t.y(), count, buttons, modifiers);
    if(type==LOK_MOUSEEVENT_MOUSEMOVE)rememberDragMove(t,buttons,modifiers);
    if(type==LOK_MOUSEEVENT_MOUSEBUTTONUP)++m_mouseUpDispatches;
}

void TileView::mousePressEvent(QMouseEvent* e) {
    m_calcInlineRelease=false;
    if(m_calcInlineActive)finishCalcInlineEdit(true);
    if(e->button()==Qt::LeftButton)m_ignoreGraphicRelease=false;
    flushDragMove();
    if(e->button()==Qt::LeftButton&&!m_doc->readOnly()&&e->modifiers()==Qt::NoModifier){
        int handle=graphicHandleAt(e->position().toPoint());
        if(!handle&&nativeMorphCanvas()&&graphicSelectionContains(e->position().toPoint()))handle=10;
        if(handle&&m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==m_graphicPayload.toStdString()){
            cancelComposition();setFocus();
            m_graphicDrag=handle;m_graphicStart=toTwips(e->position().toPoint());m_graphicEnd=m_graphicStart;
            m_graphicDragBounds=m_graphicBounds;m_graphicDragPayload=m_graphicPayload;
            m_graphicPart=m_doc->currentPart();m_graphicDragMoved=false;
            if(handle<=8){
                // Use exact twip geometry rather than a round trip through
                // device pixels; delay native start until a committed gesture.
                const QRect r=m_graphicDragBounds;
                const int x=r.x(),y=r.y(),right=x+r.width(),bottom=y+r.height();
                const int cx=x+r.width()/2,cy=y+r.height()/2;
                const QPoint points[]={QPoint(x,y),QPoint(cx,y),QPoint(right,y),QPoint(x,cy),QPoint(right,cy),QPoint(x,bottom),QPoint(cx,bottom),QPoint(right,bottom)};
                m_graphicNativeStart=points[handle-1];
            }
            e->accept();return;
        }
    }
    m_dragStarted=false;
    m_lastDragValid=false;
    m_nativeFillDrag=false;
    if(m_isCalc&&e->button()==Qt::LeftButton&&!(m_hasCaret&&m_caretVisible)&&!m_autoFillArea.isEmpty()&&
       m_autoFillArea.contains(toTwips(e->position().toPoint()))&&
       e->position().x()>=headerSize().x()&&e->position().y()>=headerSize().y()){
        m_pickValid=false;m_pickComplete=false;
        if(m_doc->readOnly()){m_pressButtons=0;e->accept();return;}
        // Do not clear the source selection or coalesce a native fill gesture.
        m_nativeFillDrag=true;
        cancelComposition();setFocus();restartBlink();
        m_clickCount=1;m_pressButtons=toLokButtons(e->buttons());
        sendMouse(LOK_MOUSEEVENT_MOUSEBUTTONDOWN,e,1);
        return;
    }
    if (m_isCalc) {
        const auto old=selectionPaintRegion();
        m_cellArea = QRect();
        m_autoFillArea = QRect();
        m_selection.clear(); // do not paint the previous range while a new gesture starts
        viewport()->update(old|selectionPaintRegion());
        const QPoint pos = e->position().toPoint();
        const QPoint h = headerSize();
        m_pickComplete = false;
        m_pickValid = e->button() == Qt::LeftButton && pos.x() >= h.x() && pos.y() >= h.y();
        m_pickStart = toTwips(pos);
    }
    cancelComposition();
    setFocus();
    restartBlink();
    m_clickCount = 1;
    m_pressButtons = toLokButtons(e->buttons());
    sendMouse(LOK_MOUSEEVENT_MOUSEBUTTONDOWN, e, m_clickCount);
}
void TileView::mouseReleaseEvent(QMouseEvent* e) {
    if(m_calcInlineRelease&&e->button()==Qt::LeftButton){m_calcInlineRelease=false;e->accept();return;}
    if(m_ignoreGraphicRelease&&e->button()==Qt::LeftButton){m_ignoreGraphicRelease=false;e->accept();return;}
    if(m_graphicDrag&&e->button()==Qt::LeftButton){
        const int handle=m_graphicDrag;m_graphicDrag=0;
        const QPoint end=toTwips(e->position().toPoint());
        if(nativeMorphCanvas()){
            const QPoint delta=end-m_graphicStart;
            const bool valid=m_doc->currentPart()==m_graphicPart&&!m_doc->readOnly()&&
                m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==m_graphicDragPayload.toStdString()&&
                delta.manhattanLength()>twipsPerPx()*3;
            int angle=0;
            if(valid&&handle==9){
                const QPoint center=m_graphicDragBounds.center(),a=m_graphicStart-center,b=end-center;
                double degrees=(std::atan2(double(b.y()),double(b.x()))-std::atan2(double(a.y()),double(a.x())))*180.0/3.141592653589793;
                while(degrees>180)degrees-=360;while(degrees< -180)degrees+=360;
                angle=qRound(degrees*60000.0);
            }
            viewport()->unsetCursor();viewport()->update();e->accept();
            if(valid&&(handle!=9||qAbs(angle)>=3000))
                emit nativeGraphicTransformRequested(m_graphicPart,m_graphicDragPayload,handle,delta.x(),delta.y(),angle);
            else emit canvasSelectionFinished();
            return;
        }
        if(m_doc->currentPart()==m_graphicPart&&!m_doc->readOnly()){
            if(handle<=8){
                // Preserve the original handle offset: clicking a handle without
                // moving must never resize the object, including at high DPI.
                const QPoint delta=end-m_graphicStart;
                if(delta.manhattanLength()>twipsPerPx()*3&&m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==m_graphicDragPayload.toStdString()){
                    const QPoint target=m_graphicNativeStart+delta;
                    m_doc->setGraphicSelection(LOK_SETGRAPHICSELECTION_START,m_graphicNativeStart.x(),m_graphicNativeStart.y());
                    m_doc->setGraphicSelection(LOK_SETGRAPHICSELECTION_END,target.x(),target.y());
                }
            }else if((m_graphicDragMoved||(end-m_graphicStart).manhattanLength()>twipsPerPx()*3)&&m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==m_graphicDragPayload.toStdString()){
                const QPoint center=m_graphicDragBounds.center();
                const QPoint a=m_graphicStart-center,b=end-center;
                double delta=(std::atan2(double(a.y()),double(a.x()))-std::atan2(double(b.y()),double(b.x())))*18000.0/3.141592653589793;
                while(delta>18000)delta-=36000;while(delta< -18000)delta+=36000;
                if(qAbs(delta)>=5){
                    const auto args=QStringLiteral(R"({"TransformRotationDeltaAngle":{"type":"long","value":"%1"},"TransformRotationX":{"type":"long","value":"%2"},"TransformRotationY":{"type":"long","value":"%3"}})")
                        .arg(qRound(delta)).arg(center.x()).arg(center.y());
                    m_doc->command(".uno:TransformDialog",args.toStdString());
                }
            }
        }
        viewport()->unsetCursor();viewport()->update();emit canvasSelectionFinished();e->accept();return;
    }
    flushDragMove(); // final queued position must reach engine before release
    if(m_dragStarted&&!m_nativeFillDrag&&m_pressButtons){
        QPoint end=e->position().toPoint();
        if(m_isCalc){const auto header=headerSize();end.setX(qMax(end.x(),header.x()));end.setY(qMax(end.y(),header.y()));}
        const auto finalTwips=toTwips(end);
        const int modifiers=toLokModifiers(e->modifiers());
        if(!sameDragMove(finalTwips,m_pressButtons,modifiers)){
            m_doc->postMouse(LOK_MOUSEEVENT_MOUSEMOVE,finalTwips.x(),finalTwips.y(),1,m_pressButtons,modifiers);
            rememberDragMove(finalTwips,m_pressButtons,modifiers);
            ++m_finalDragDispatches;
        }
    }
    m_dragStarted=false;
    m_lastDragValid=false;
    sendMouse(LOK_MOUSEEVENT_MOUSEBUTTONUP, e, m_clickCount);
    m_pressButtons=0;
    m_clickCount = 1;
    if(m_nativeFillDrag){m_nativeFillDrag=false;m_pickValid=false;m_pickComplete=false;return;}
    if(!m_isCalc&&e->button()==Qt::LeftButton)emit canvasSelectionFinished();
    if (m_isCalc && e->button() == Qt::LeftButton && m_pickValid) {
        QPoint endpoint=e->position().toPoint();
        const QPoint h=headerSize();
        endpoint.setX(qMax(endpoint.x(),h.x()));
        endpoint.setY(qMax(endpoint.y(),h.y()));
        m_pickEnd = toTwips(endpoint);
        m_pickComplete = true;
        emit cellSelectionFinished();
    }
}
QString TileView::selectedCellRange(bool verifyGesture) {
    if (!m_isCalc || !m_hasCell) return {};
    const QRect area = !m_cellArea.isEmpty() ? m_cellArea : m_cellCursor;
    if (area.isEmpty()) return {};
    if (verifyGesture && (!m_pickComplete || !m_pickValid || !area.contains(m_pickStart) || !area.contains(m_pickEnd))) return {};
    requestHeaders(); // engine trả tên hàng/cột theo viewport hiện tại
    const double scale = twipsPerPx();
    auto edges = [](const QVector<Header>& headers, int start, double lo, double hi) -> QPair<QString, QString> {
        QString first, last;
        int prev = start;
        for (const auto& h : headers) {
            if (h.endPx > prev) {
                if (qAbs(double(prev) - lo) <= 2.0) first = h.text;
                if (qAbs(double(h.endPx) - hi) <= 2.0) last = h.text;
            }
            prev = h.endPx;
        }
        return {first, last};
    };
    const auto cols = edges(m_cols, m_colStartPx, area.x() / scale, (area.x() + area.width()) / scale);
    const auto rows = edges(m_rows, m_rowStartPx, area.y() / scale, (area.y() + area.height()) / scale);
    if (cols.first.isEmpty() || cols.second.isEmpty() || rows.first.isEmpty() || rows.second.isEmpty()) return {};
    const QString a = cols.first + rows.first, b = cols.second + rows.second;
    const auto range = dataassist::bridgeRangeAddress((a + QLatin1Char(':') + b).toStdString());
    return QString::fromStdString(range);
}
void TileView::clearDragMove() {
    m_dragTimer.stop();
    m_dragPending=false;
}

void TileView::flushDragMove() {
    if(!m_dragPending)return;
    const QPoint pos=m_dragTwips;
    const int buttons=m_dragButtons,modifiers=m_dragModifiers;
    clearDragMove();
    // Only ordinary, unmodified canvas moves enter this queue. A repeated
    // document position cannot extend the selection; avoid waking the engine.
    if(sameDragMove(pos,buttons,modifiers))return;
    const UiTiming timing("drag");
    ++m_dragDispatches;
    m_doc->postCoalescedDragMove(pos.x(),pos.y(),buttons,modifiers);
    rememberDragMove(pos,buttons,modifiers);
}

void TileView::mouseMoveEvent(QMouseEvent* e) {
    if(m_graphicDrag){
        const QPoint end=toTwips(e->position().toPoint());
        if(end==m_graphicEnd){e->accept();return;}
        // This gesture is only a local outline until release. Invalidate the
        // old and new outline bounds, not every tile in the viewport.
        auto previewDamage=[this](const QPoint& position)->QRect{
            QRect rect=toView(m_graphicDragBounds);
            const QPoint delta=toView(QRect(position,QSize(1,1))).topLeft()-
                               toView(QRect(m_graphicStart,QSize(1,1))).topLeft();
            const int h=m_graphicDrag;
            if(h==9){
                const QPoint a=m_graphicStart-m_graphicDragBounds.center(),
                             b=position-m_graphicDragBounds.center();
                const double angle=(std::atan2(double(b.y()),double(b.x()))-
                                    std::atan2(double(a.y()),double(a.x())))*180.0/3.141592653589793;
                QTransform rotation;
                rotation.translate(rect.center().x(),rect.center().y());
                rotation.rotate(angle);
                rotation.translate(-rect.center().x(),-rect.center().y());
                rect=rotation.mapRect(QRectF(rect)).toAlignedRect();
            }else if(h==10)rect.translate(delta);
            else{
                if(h==1||h==4||h==6)rect.setLeft(rect.left()+delta.x());
                if(h==3||h==5||h==8)rect.setRight(rect.right()+delta.x());
                if(h==1||h==2||h==3)rect.setTop(rect.top()+delta.y());
                if(h==6||h==7||h==8)rect.setBottom(rect.bottom()+delta.y());
            }
            return rect.normalized().adjusted(-4,-4,4,4).intersected(viewport()->rect());
        };
        const QRect old=m_graphicDragMoved?previewDamage(m_graphicEnd):QRect();
        m_graphicEnd=end;
        m_graphicDragMoved=m_graphicDragMoved||(end-m_graphicStart).manhattanLength()>twipsPerPx()*3;
        if(m_graphicDragMoved)viewport()->update(QRegion(old)|QRegion(previewDamage(end)));
        e->accept();return;
    }
    if(e->buttons()==Qt::NoButton){
        flushDragMove();
        if(m_doc->kind()==dung::DocKind::Presentation){
            const int h=graphicHandleAt(e->position().toPoint());
            if(h==1||h==8)viewport()->setCursor(Qt::SizeFDiagCursor);
            else if(h==3||h==6)viewport()->setCursor(Qt::SizeBDiagCursor);
            else if(h==2||h==7)viewport()->setCursor(Qt::SizeVerCursor);
            else if(h==4||h==5)viewport()->setCursor(Qt::SizeHorCursor);
            else if(h==9||(nativeMorphCanvas()&&graphicSelectionContains(e->position().toPoint())))viewport()->setCursor(Qt::OpenHandCursor);
            else viewport()->unsetCursor();
        }
        return;
    }
    // Coalesce ordinary pointer moves across Writer/Calc/Impress to
    // a short frame interval. First movement and final endpoint are delivered.
    // Preserve every native fill or modifier-assisted movement.
    if(!m_pressButtons)return;
    const bool simple=!m_nativeFillDrag&&(!m_isCalc||m_pickValid)&&
        e->buttons()==Qt::LeftButton&&e->modifiers()==Qt::NoModifier;
    const QPoint pos=e->position().toPoint(),h=headerSize();
    if(!simple||(m_isCalc&&(pos.x()<h.x()||pos.y()<h.y()))) {
        flushDragMove();
        sendMouse(LOK_MOUSEEVENT_MOUSEMOVE,e,1);
        m_dragStarted=true;
        return;
    }
    if(!m_dragStarted){
        m_dragStarted=true;
        sendMouse(LOK_MOUSEEVENT_MOUSEMOVE,e,1);
        return;
    }
    const QPoint next=toTwips(pos);
    const int buttons=toLokButtons(e->buttons()),modifiers=toLokModifiers(e->modifiers());
    const bool sameLast=sameDragMove(next,buttons,modifiers);
    if((m_dragPending&&next==m_dragTwips&&buttons==m_dragButtons&&modifiers==m_dragModifiers)||(!m_dragPending&&sameLast))return;
    // Cancel an excursion only if both position and input state match.
    if(sameLast){clearDragMove();return;}
    m_dragTwips=next;
    m_dragButtons=buttons;
    m_dragModifiers=modifiers;
    m_dragPending=true;
    if(!m_dragTimer.isActive())m_dragTimer.start();
}
void TileView::mouseDoubleClickEvent(QMouseEvent* e) {
    // A double click on a resize/rotation handle is still a handle gesture,
    // not a request to enter text editing or deselect the shape.
    if(e->button()==Qt::LeftButton&&e->modifiers()==Qt::NoModifier&&graphicHandleAt(e->position().toPoint())){
        mousePressEvent(e);return;
    }
    if(e->button()==Qt::LeftButton&&e->modifiers()==Qt::NoModifier&&nativeMorphCanvas()&&graphicSelectionContains(e->position().toPoint())){
        // A selected native object must not enter the lossy engine text
        // editor on double-click. Keep its selection until the queued action.
        cancelGraphicDrag();clearDragMove();m_ignoreGraphicRelease=true;m_pressButtons=0;
        emit nativeTextEditRequested(m_doc->currentPart(),m_graphicPayload);
        e->accept();return;
    }
    flushDragMove();
    setFocus();
    restartBlink();
    const QPoint pos=e->position().toPoint();
    if(e->button()==Qt::LeftButton&&e->modifiers()==Qt::NoModifier&&beginCalcInlineEdit(pos)){
        m_calcInlineRelease=true;m_pressButtons=0;m_clickCount=1;m_dragStarted=false;
        m_pickValid=false;m_pickComplete=false;e->accept();return;
    }
    m_clickCount = 2;
    m_dragStarted=false;m_lastDragValid=false;
    m_pressButtons = toLokButtons(e->buttons());
    sendMouse(LOK_MOUSEEVENT_MOUSEBUTTONDOWN, e, m_clickCount);
}

bool TileView::beginCalcInlineEdit(const QPoint& pos){
    if(!m_isCalc||m_doc->readOnly()||m_nativeFillDrag||m_composing||
       (m_hasCaret&&m_caretVisible)||!m_hasCell||!m_graphicBounds.isEmpty()||
       pos.x()<headerSize().x()||pos.y()<headerSize().y()||
       !m_cellCursor.contains(toTwips(pos))||
       (!m_cellArea.isEmpty()&&m_cellArea!=m_cellCursor)||m_autoFillArea.contains(toTwips(pos)))return false;
    // Confirm the single cell via independent header geometry and the live
    // address/rectangle callbacks, just like the formula bar. No Ctrl+A
    // goes to the sheet. Unconfirmed gestures keep native behavior.
    const auto part=m_doc->currentPart();
    const auto cell=m_cellCursor;
    const auto addr=dataassist::bridgeConfirmedCell(selectedCellRange().toStdString(),
        m_doc->lastPayload(LOK_CALLBACK_CELL_ADDRESS));
    const auto live=caretgeom::parseCursorPayload(QString::fromStdString(m_doc->lastPayload(LOK_CALLBACK_CELL_CURSOR)));
    if(addr.empty()||!live.valid||live.rect!=cell||m_doc->currentPart()!=part)return false;
    const auto raw=m_doc->lastPayload(LOK_CALLBACK_CELL_FORMULA);
    const auto value=QString::fromStdString(raw);
    if(value.contains(QLatin1Char('\n'))||value.contains(QLatin1Char('\r')))return false;
    // An absent formula callback must not turn a nonempty cell into a
    // blank draft. Selection text is only a cross-check, never the formula.
    if(raw.empty()&&!dataassist::bridgeTrim(m_doc->selectionAs("text/plain;charset=utf-8")).empty())return false;
    const auto sheet=m_doc->partName(part);
    if(m_doc->currentPart()!=part||dataassist::bridgeCellAddress(m_doc->lastPayload(LOK_CALLBACK_CELL_ADDRESS))!=addr||
       m_doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)!=raw)return false;
    if(!m_calcInlineEditor){
        m_calcInlineEditor=new QLineEdit(viewport());
        m_calcInlineEditor->setObjectName(QStringLiteral("CalcInlineCellEditor"));
        m_calcInlineEditor->setAccessibleName(tr("Sửa nội dung ô Excel"));
        m_calcInlineEditor->setToolTip(tr("Enter xác nhận; Esc hủy. Chữ đã được chọn để gõ thay thế."));
        m_calcInlineEditor->setStyleSheet(QStringLiteral("QLineEdit#CalcInlineCellEditor{background:white;color:#172A3A;border:2px solid #1E8E4F;padding:1px 3px;selection-background-color:#2864BA;selection-color:white;}"));
        m_calcInlineEditor->installEventFilter(this);
        connect(m_calcInlineEditor,&QLineEdit::returnPressed,this,[this]{finishCalcInlineEdit(true);setFocus();});
        connect(m_calcInlineEditor,&QLineEdit::editingFinished,this,[this]{finishCalcInlineEdit(true);});
    }
    m_calcEditPart=part;m_calcEditSheet=sheet;m_calcEditAddress=addr;m_calcEditOriginal=raw;m_calcEditCell=cell;
    auto rect=toView(cell);
    rect.setWidth(qMax(rect.width(),m_calcInlineEditor->fontMetrics().horizontalAdvance(value)+24));
    rect.setHeight(qMax(rect.height(),m_calcInlineEditor->sizeHint().height()));
    rect=rect.intersected(viewport()->rect());
    if(rect.width()<12||rect.height()<12)return false;
    m_calcInlineActive=true;
    m_calcInlineEditor->setGeometry(rect);
    m_calcInlineEditor->setText(value);
    m_calcInlineEditor->show();m_calcInlineEditor->raise();m_calcInlineEditor->setFocus(Qt::MouseFocusReason);
    m_calcInlineEditor->selectAll();
    return true;
}

void TileView::finishCalcInlineEdit(bool commit){
    if(!m_calcInlineActive||!m_calcInlineEditor)return;
    // Clear active state before hiding: editingFinished can reenter.
    m_calcInlineActive=false;
    const auto draft=m_calcInlineEditor->text().toStdString();
    const bool changed=draft!=m_calcEditOriginal;
    m_calcInlineEditor->hide();
    if(!commit||!changed)return;
    const auto live=caretgeom::parseCursorPayload(QString::fromStdString(m_doc->lastPayload(LOK_CALLBACK_CELL_CURSOR)));
    const bool same=!m_doc->readOnly()&&m_doc->currentPart()==m_calcEditPart&&
        m_doc->partName(m_calcEditPart)==m_calcEditSheet&&live.valid&&live.rect==m_calcEditCell&&
        dataassist::bridgeCellAddress(m_doc->lastPayload(LOK_CALLBACK_CELL_ADDRESS))==m_calcEditAddress&&
        m_doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)==m_calcEditOriginal;
    if(!same){
        QMessageBox warning(QMessageBox::Warning,tr("Sửa ô Excel"),
            tr("Ô hoặc nội dung gốc đã thay đổi. Chưa ghi dữ liệu. Nội dung vừa nhập có trong Chi tiết."),QMessageBox::Ok,this);
        warning.setDetailedText(QString::fromStdString(draft));warning.exec();return;
    }
    // Same engine command as the existing formula bar: real workbook edit,
    // not an overlay-only change. The engine enforces sheet protection.
    m_doc->command(".uno:EnterString",dung::Document::stringArg("StringName",draft));
}

bool TileView::eventFilter(QObject* obj,QEvent* event){
    if(obj==m_calcInlineEditor&&event->type()==QEvent::KeyPress){
        auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()==Qt::Key_Escape){finishCalcInlineEdit(false);setFocus();return true;}
    }
    return QAbstractScrollArea::eventFilter(obj,event);
}

void TileView::wheelEvent(QWheelEvent* e) {
    if(m_calcInlineActive)finishCalcInlineEdit(true);
    flushDragMove();
    if (e->modifiers() & Qt::ControlModifier) {
        setZoom(m_zoom + (e->angleDelta().y() > 0 ? 10 : -10));
        e->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(e);
}

void TileView::keyPressEvent(QKeyEvent* e) {
    if(e->key()==Qt::Key_Escape){
        if(m_graphicDrag){m_ignoreGraphicEscapeRelease=true;cancelGraphicDrag();e->accept();return;}
        if(m_ignoreGraphicEscapeRelease&&e->isAutoRepeat()){e->accept();return;}
        m_ignoreGraphicEscapeRelease=false;
    }
    flushDragMove();
    if(m_isCalc&&!m_autoFillArea.isEmpty()){
        const auto old=selectionPaintRegion();m_autoFillArea=QRect();viewport()->update(old);
    }
    const UiTiming timing("key");
    if (m_composing && e->key() == Qt::Key_Escape) { cancelComposition(); e->accept(); return; }
    const LokKey k = toLokKey(e);
    if (!k.valid) { QAbstractScrollArea::keyPressEvent(e); return; }
    restartBlink();   // đang gõ: con trỏ hiện liên tục
    m_doc->postKey(LOK_KEYEVENT_KEYINPUT, k.charCode, k.keyCode);
    e->accept();
}

void TileView::keyReleaseEvent(QKeyEvent* e) {
    if(e->key()==Qt::Key_Escape&&m_ignoreGraphicEscapeRelease){
        if(!e->isAutoRepeat())m_ignoreGraphicEscapeRelease=false;
        e->accept();return;
    }
    const LokKey k = toLokKey(e);
    if (!k.valid) return;
    m_doc->postKey(LOK_KEYEVENT_KEYUP, k.charCode, k.keyCode);
    e->accept();
}

void TileView::inputMethodEvent(QInputMethodEvent* e) {
    if (m_resettingIme) { e->accept(); return; }
    flushDragMove();
    const UiTiming timing("ime");
    if (m_doc->readOnly()) { e->ignore(); return; }
    restartBlink();
    // Chuẩn IME: preedit hiển thị ngay trong tài liệu (engine tự gạch chân), commit thay chữ đang soạn rồi chốt.
    // Logic quyết định nằm ở imePlan (hàm thuần, có test đơn vị).
    bool unsupported = false, after = false;
    const auto steps = imePlan(e->preeditString(), e->commitString(), e->replacementStart(), e->replacementLength(),
                               m_composing, &after, &unsupported);
    if (unsupported) {
        // Do not insert at the caret when the requested target is elsewhere.
        // Reset the transient preedit, never delete committed text as a fallback.
        QScopedValueRollback<bool> resetting(m_resettingIme, true);
        if (m_composing) cancelComposition();
        else if (QGuiApplication::inputMethod()) QGuiApplication::inputMethod()->reset();
        QToolTip::showText(viewport()->mapToGlobal(viewport()->rect().center()),
            tr("Bộ gõ yêu cầu thay chữ ở vị trí chưa hỗ trợ. Văn bản đã lưu giữ nguyên; hãy nhập lại đoạn này."), viewport());
        e->accept();
        return;
    }
    for (const ImeStep& st : steps) {
        switch (st.kind) {
        case ImeStep::Preedit:    m_doc->postExtTextInput(0, st.text.toUtf8().toStdString()); break;
        case ImeStep::EndPreedit: m_doc->postExtTextInput(2, std::string()); break;
        default: {
            const int keyCode = st.kind == ImeStep::Backspace ? 1283 : st.kind == ImeStep::Delete ? 1286 : 0;
            const int ch = st.kind == ImeStep::Char ? st.charCode : 0;
            m_doc->postKey(LOK_KEYEVENT_KEYINPUT, ch, keyCode);
            m_doc->postKey(LOK_KEYEVENT_KEYUP, ch, keyCode);
        }
        }
    }
    m_composing = after;
    e->accept();
}

void TileView::cancelComposition() {
    if (!m_composing) return;
    m_doc->postExtTextInput(0, std::string());   // xoá chữ đang soạn, trả về như trước khi soạn
    m_doc->postExtTextInput(2, std::string());
    m_composing = false;
    if (QGuiApplication::inputMethod()) QGuiApplication::inputMethod()->reset();
}

void TileView::focusOutEvent(QFocusEvent* e) {
    cancelGraphicDrag();
    flushDragMove();
    carettrace::log("focus: RA");
    cancelComposition();
    QAbstractScrollArea::focusOutEvent(e);
    m_blink.stop();
    viewport()->update();
}

QVariant TileView::inputMethodQuery(Qt::InputMethodQuery q) const {
    if (q == Qt::ImCursorRectangle) return m_hasCaret ? toView(m_caret) : (m_hasCell ? toView(m_cellCursor) : QRect());
    if (q == Qt::ImEnabled) return !m_doc->readOnly();
    if (q == Qt::ImHints) return int(Qt::ImhNone);
    return QAbstractScrollArea::inputMethodQuery(q);
}

QVector<QPoint> TileView::graphicHandles() const {
    if(m_graphicBounds.isEmpty())return {};
    const QRect r=toView(m_graphicBounds);
    const int x=r.center().x(),y=r.center().y();
    return {r.topLeft(),QPoint(x,r.top()),r.topRight(),QPoint(r.left(),y),
        QPoint(r.right(),y),r.bottomLeft(),QPoint(x,r.bottom()),r.bottomRight(),QPoint(x,r.top()-24)};
}

bool TileView::graphicSelectionContains(const QPoint& p) const {
    return !m_doc->readOnly()&&!m_graphicBounds.isEmpty()&&!(m_hasCaret&&m_caretVisible)&&
        toView(m_graphicBounds).contains(p)&&m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)==m_graphicPayload.toStdString();
}

bool TileView::nativeMorphCanvas() const {
    if(m_doc->kind()!=dung::DocKind::Presentation)return false;
    for(const auto& risk:m_doc->featureLoss())if(risk.id=="pptx-morph")return true;
    return false;
}
int TileView::graphicHandleAt(const QPoint& p) const {
    if(m_doc->readOnly()||m_graphicBounds.isEmpty()||(m_hasCaret&&m_caretVisible))return 0;
    const auto handles=graphicHandles();
    int nearest=0,best=100000;
    for(int i=0;i<handles.size();++i){
        if((i<8&&!m_graphicResizable)||(i==8&&!m_graphicRotatable))continue;
        const int dist=(handles[i]-p).manhattanLength();
        if(dist<=8&&dist<best){nearest=i+1;best=dist;}
    }
    return nearest;
}

void TileView::drawGraphicSelection(QPainter& p) {
    if(m_graphicBounds.isEmpty()||(m_hasCaret&&m_caretVisible))return;
    const QRect r=toView(m_graphicBounds);
    const auto handles=graphicHandles();
    p.save();
    p.setPen(QPen(theme::kBlue,1.5));p.setBrush(Qt::NoBrush);p.drawRect(r);
    if(!m_doc->readOnly()){
        p.setBrush(Qt::white);
        if(m_graphicResizable)for(int i=0;i<8;++i)p.drawRect(QRect(handles[i]-QPoint(4,4),QSize(8,8)));
        if(m_graphicRotatable){
            p.drawLine(handles[1],handles[8]);p.drawEllipse(handles[8],5,5);
        }
    }
    if(m_graphicDrag&&m_graphicDragMoved){
        p.setPen(QPen(theme::kBlue,1,Qt::DashLine));p.setBrush(Qt::NoBrush);
        QRect preview=toView(m_graphicDragBounds);
        const QPoint d=toView(QRect(m_graphicEnd, QSize(1,1))).topLeft()-toView(QRect(m_graphicStart,QSize(1,1))).topLeft();
        const int h=m_graphicDrag;
        if(h==9){
            const QPoint a=m_graphicStart-m_graphicDragBounds.center(),b=m_graphicEnd-m_graphicDragBounds.center();
            const double angle=(std::atan2(double(b.y()),double(b.x()))-std::atan2(double(a.y()),double(a.x())))*180.0/3.141592653589793;
            p.translate(preview.center());p.rotate(angle);p.translate(-preview.center());
        }else if(h==10){
            preview.translate(d);
        }else{
            if(h==1||h==4||h==6)preview.setLeft(preview.left()+d.x());
            if(h==3||h==5||h==8)preview.setRight(preview.right()+d.x());
            if(h==1||h==2||h==3)preview.setTop(preview.top()+d.y());
            if(h==6||h==7||h==8)preview.setBottom(preview.bottom()+d.y());
        }
        p.drawRect(preview.normalized());
    }
    p.restore();
}

void TileView::cancelGraphicDrag() {
    if(!m_graphicDrag)return;
    // Only the preview is active until release; cancellation never edits the document.
    // Consume the matching release rather than send an unmatched mouse-up to LOK.
    m_ignoreGraphicRelease=true;
    m_graphicDrag=0;
    viewport()->unsetCursor();viewport()->update();
}
