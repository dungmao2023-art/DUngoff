#define LOK_USE_UNSTABLE_API
#include "PptActions.h"
#include "PptIntentContext.h"
#include "../DocumentTab.h"
#include "../TileView.h"
#include "../EngineHost.h"
#ifndef Q_OS_WIN
#include "SlideShow.h"
#endif
#include "SlideTransitionPlayback.h"
#include "SimpleEntrance.h"
#include "MorphRenderer.h"
#include "MorphPackage.h"
#include "dung/Engine.h"
#include <QWidget>
#include <QTimer>
#include <QElapsedTimer>
#include <QCache>
#include <QJsonObject>
#include "PptTransition.h"
#include "model/AnimationSchedule.h"
#include "PptEffectVerification.h"
#include "SlideNavigation.h"
#include "PptxAutomaticPlayback.h"
#include "MorphSceneLoader.h"
#include "../tools/filetools/ZipLite.h"
#include <QFontDatabase>
#include <QClipboard>
#include <QTreeWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <QXmlStreamReader>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QComboBox>
#include <QSpinBox>
#include <QCheckBox>
#include <QLabel>
#include <QFileInfo>
#include <QFile>
#include <QImageReader>
#include <QBuffer>
#include <QDir>
#include <QVBoxLayout>
#include <LibreOfficeKit/LibreOfficeKitEnums.h>
#include <QFileDialog>
#include <QInputDialog>
#include <QColorDialog>
#include "../word/WordCommands.h"
#include <QMessageBox>
#include <QUrl>
#include <QMainWindow>
#include <QStatusBar>
#include <QToolTip>
#include <QCursor>
#include <QSignalBlocker>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QPushButton>
#include <QListWidget>
#include <QAbstractItemModel>
#include <QSet>
#include <QHash>
#include <QPointer>
#include <QRegularExpression>
#include <QGuiApplication>
#include <QApplication>
#include <QScreen>
#include <QGridLayout>
#include <QScrollArea>
#include <QSplitter>
#include <QToolButton>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QEvent>
#include <QPixmap>
#include <QIcon>
#include <functional>
#include <QElapsedTimer>
#include <QTimer>
#include <QListWidgetItem>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QProcess>
#include <QCoreApplication>
#include <QStandardPaths>
#include <memory>
#include <filesystem>
#include <cmath>
#include <limits>

// A positioning preview for the native package editor. The slide bitmap
// is the original, and the movable outline is a proposed OOXML transform.
// No input is forwarded to the engine and no source bytes change on drag.
class NativeGeometryPreview final : public QWidget {
public:
    explicit NativeGeometryPreview(QWidget* parent=nullptr):QWidget(parent){
        setMinimumHeight(240);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);
    }
    std::function<void(const QRectF&)> changed;
    bool lockRatio=true;
    void setSlide(QImage image,QSizeF emu){m_image=std::move(image);m_page=emu;update();}
    void setObject(const QRectF& rect,bool resetView){
        m_rect=rect;
        if(resetView){
            cancelDrag();
            const QRectF page(QPointF(),m_page);
            m_world=page.united(rect);
            if(m_world.isValid()){
                const double pad=qMax(m_world.width(),m_world.height())*.08;
                m_world.adjust(-pad,-pad,pad,pad);
            }
        }
        update();
    }
    void clearObject(){cancelDrag();m_rect={};m_world=QRectF(QPointF(),m_page);update();}
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.fillRect(rect(),QColor("#E9EEF4"));p.setRenderHint(QPainter::Antialiasing);
        const auto view=viewport();const double s=scale();if(!view.isValid()||s<=0)return;
        const QRectF page=mapRect(QRectF(QPointF(),m_page));
        p.fillRect(page,Qt::white);
        if(!m_image.isNull()){p.setRenderHint(QPainter::SmoothPixmapTransform);p.drawImage(page,m_image);}
        p.setPen(QPen(QColor("#64748B"),1));p.setBrush(Qt::NoBrush);p.drawRect(page);
        if(!m_rect.isValid())return;
        const QRectF bounds=mapRect(m_rect);
        p.setBrush(QColor(21,112,239,28));p.setPen(QPen(QColor("#1570EF"),2,Qt::DashLine));p.drawRect(bounds);
        p.setBrush(Qt::white);p.setPen(QPen(QColor("#1570EF"),2));p.drawRect(handle(bounds));
    }
    void mousePressEvent(QMouseEvent* event) override{
        if(event->button()!=Qt::LeftButton||!m_rect.isValid()||scale()<=0)return;
        const auto b=mapRect(m_rect);
        m_resize=handle(b).adjusted(-3,-3,3,3).contains(event->position());
        if(!m_resize&&!b.adjusted(-3,-3,3,3).contains(event->position()))return;
        m_start=event->position();m_initial=m_rect;m_dragging=true;
        setCursor(m_resize?Qt::SizeFDiagCursor:Qt::ClosedHandCursor);grabMouse();event->accept();
    }
    void mouseMoveEvent(QMouseEvent* event) override{
        if(!m_dragging){
            if(m_rect.isValid()&&handle(mapRect(m_rect)).adjusted(-3,-3,3,3).contains(event->position()))setCursor(Qt::SizeFDiagCursor);
            else if(m_rect.isValid()&&mapRect(m_rect).contains(event->position()))setCursor(Qt::OpenHandCursor);
            else unsetCursor();
            return;
        }
        const double s=scale();if(s<=0)return;
        const QPointF delta=(event->position()-m_start)/s;
        QRectF next=m_initial;
        if(m_resize){
            double w=qBound(1.0,m_initial.width()+delta.x(),1e9);
            double h=qBound(1.0,m_initial.height()+delta.y(),1e9);
            if(lockRatio&&m_initial.width()>0&&m_initial.height()>0){
                const double factor=qBound(qMax(1.0/m_initial.width(),1.0/m_initial.height()),
                    w/m_initial.width(),qMin(1e9/m_initial.width(),1e9/m_initial.height()));
                w=m_initial.width()*factor;h=m_initial.height()*factor;
            }
            next.setSize(QSizeF(w,h));
        }else next.moveTopLeft(QPointF(qBound(-1e9,m_initial.x()+delta.x(),1e9),qBound(-1e9,m_initial.y()+delta.y(),1e9)));
        if(changed)changed(next);
        event->accept();
    }
    void mouseReleaseEvent(QMouseEvent* event) override{
        if(event->button()==Qt::LeftButton&&m_dragging){cancelDrag();event->accept();}
    }
private:
    QImage m_image;QSizeF m_page;QRectF m_rect,m_world,m_initial;
    QPointF m_start;bool m_dragging=false,m_resize=false;
    void cancelDrag(){if(m_dragging&&QWidget::mouseGrabber()==this)releaseMouse();m_dragging=false;unsetCursor();}
    QRectF viewport()const{return QRectF(rect()).adjusted(14,14,-14,-14);}
    double scale()const{
        const auto v=viewport();if(!v.isValid()||!m_world.isValid())return 0;
        return qMin(v.width()/m_world.width(),v.height()/m_world.height());
    }
    QRectF mapRect(const QRectF& r)const{
        const auto v=viewport();const double s=scale();
        const QPointF origin=v.center()-QPointF(m_world.width()*s/2,m_world.height()*s/2);
        return QRectF(origin+(r.topLeft()-m_world.topLeft())*s,r.size()*s);
    }
    static QRectF handle(const QRectF& b){return QRectF(b.bottomRight()-QPointF(6,6),QSizeF(12,12));}
};

// QListWidget may implement InternalMove by moving rows or by insert/remove.
// Synchronize once after the complete drag operation, not from intermediate model signals.
class AnimationOrderList final : public QListWidget {
public:
    using QListWidget::QListWidget;
    std::function<void()> orderChanged;
    std::function<bool()> canReorder;
protected:
    void startDrag(Qt::DropActions actions) override {
        if(canReorder&&!canReorder())return;
        { QSignalBlocker block(this); QListWidget::startDrag(actions); }
        if(orderChanged)orderChanged();
    }
};

// The graphic represents only the rows actually drawn in the current click
// group. Selecting a bar must use those indices, never an inferred shape ID.
class MotionPathCanvas final : public QWidget {
public:
    explicit MotionPathCanvas(QWidget* parent=nullptr):QWidget(parent){
        setMinimumSize(320,220);setCursor(Qt::CrossCursor);
    }
    QImage image;QSizeF page;QPointF anchor;
    QString original;QList<QPointF> points;int mode=0;bool closed=false,editable=true;
    int dragged=-1;
    std::function<void()> changed;
    QRectF viewport()const{
        if(page.width()<=0||page.height()<=0)return {};
        const qreal scale=qMin(qMax(1.,width()-24.)/page.width(),qMax(1.,height()-24.)/page.height());
        const QSizeF size=page*scale;return QRectF(QPointF((width()-size.width())/2,(height()-size.height())/2),size);
    }
    QString pathText()const{
        if(!original.isEmpty())return original;
        if(points.isEmpty())return {};
        auto xy=[](QPointF p){return QString::number(p.x(),'f',6)+QStringLiteral(" ")+QString::number(p.y(),'f',6);};
        QString out=QStringLiteral("M 0 0");
        if(mode==2){
            if(points.size()!=3)return {};
            out+=QStringLiteral(" C ")+xy(points[0])+QStringLiteral(" ")+xy(points[1])+QStringLiteral(" ")+xy(points[2]);
        }else for(const auto& point:points)out+=QStringLiteral(" L ")+xy(point);
        if(closed)out+=QStringLiteral(" Z");
        return out+QStringLiteral(" E");
    }
    // Reopen exactly the forms produced by this editor. More complex
    // imported paths remain visible and unchanged until an explicit reset.
    void load(const QString& text){
        original=text;points.clear();dragged=-1;mode=0;closed=false;editable=false;
        QPainterPath parsed;
        if(!dung::pptmodel::parseMotionPath(text,&parsed)||parsed.pointAtPercent(0)!=QPointF())return;
        const auto tokens=text.split(QRegularExpression(QStringLiteral(R"([,\s]+)")),Qt::SkipEmptyParts);
        if(tokens.size()<7||tokens.first()!=QStringLiteral("M")||tokens.last()!=QStringLiteral("E"))return;
        int i=3;QList<QPointF> loaded;
        const int end=int(tokens.size())-1;
        const bool loop=end>3&&tokens[end-1]==QStringLiteral("Z");
        const int limit=end-(loop?1:0);
        auto readPoint=[&](QPointF* point){
            if(i+1>=limit)return false;
            bool xOk=false,yOk=false;const qreal x=tokens[i++].toDouble(&xOk),y=tokens[i++].toDouble(&yOk);
            if(!xOk||!yOk||!std::isfinite(x)||!std::isfinite(y))return false;
            *point=QPointF(x,y);return true;
        };
        int newMode=0;
        if(i<limit&&tokens[i]==QStringLiteral("C")){
            ++i;newMode=2;
            for(int k=0;k<3;++k){QPointF pt;if(!readPoint(&pt))return;loaded.append(pt);}
        }else{
            while(i<limit){
                if(tokens[i++]!=QStringLiteral("L")||loaded.size()>=100)return;
                QPointF pt;if(!readPoint(&pt))return;loaded.append(pt);
            }
            newMode=loaded.size()>1?1:0;
        }
        if(i!=limit||loaded.isEmpty())return;
        points=loaded;mode=newMode;closed=loop;editable=true;update();
    }
    void reset(int newMode){dragged=-1;mode=newMode;points.clear();original.clear();editable=true;notify();}
    void undo(){if(!editable)return;dragged=-1;original.clear();if(!points.isEmpty())points.removeLast();notify();}
    void setClosed(bool value){if(!editable||closed==value)return;closed=value;original.clear();notify();}
    void notify(){update();if(changed)changed();}
protected:
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),QColor("#E8EEF4"));p.setRenderHint(QPainter::Antialiasing);
        const auto v=viewport();if(v.isEmpty())return;
        p.fillRect(v,Qt::white);if(!image.isNull())p.drawImage(v,image);
        p.setPen(QColor("#94A3B8"));p.drawRect(v);
        const auto origin=v.topLeft()+QPointF(anchor.x()*v.width(),anchor.y()*v.height());
        QTransform transform;transform.translate(origin.x(),origin.y());transform.scale(v.width(),v.height());
        QPainterPath path;
        if(dung::pptmodel::parseMotionPath(pathText(),&path)){
            p.setPen(QPen(QColor("#FFFFFF"),5));p.drawPath(transform.map(path));
            p.setPen(QPen(QColor("#2563EB"),2.5));p.drawPath(transform.map(path));
        }
        if(mode==2&&!points.isEmpty()){
            p.setPen(QPen(QColor("#2563EB"),1,Qt::DashLine));
            QPointF last=origin;for(const auto& point:points){const auto next=transform.map(point);p.drawLine(last,next);last=next;}
        }
        p.setPen(QPen(Qt::white,2));p.setBrush(QColor("#16A34A"));p.drawEllipse(origin,6,6);
        for(int i=0;i<points.size();++i){
            const bool control=mode==2&&i<2;
            p.setBrush(control?QColor("#F59E0B"):QColor("#2563EB"));
            const auto at=transform.map(points[i]);
            p.drawEllipse(at,i==dragged?7:5,i==dragged?7:5);
        }
    }
    void mousePressEvent(QMouseEvent* event)override{
        if(event->button()!=Qt::LeftButton||!editable)return;
        const auto v=viewport();if(v.isEmpty())return;
        const auto origin=v.topLeft()+QPointF(anchor.x()*v.width(),anchor.y()*v.height());
        qreal nearest=10;
        for(int i=0;i<points.size();++i){
            const auto at=origin+QPointF(points[i].x()*v.width(),points[i].y()*v.height());
            const auto delta=event->position()-at;
            const qreal distance=std::hypot(delta.x(),delta.y());
            if(distance<nearest){nearest=distance;dragged=i;}
        }
        if(dragged>=0){setCursor(Qt::ClosedHandCursor);update();event->accept();return;}
        if(!v.contains(event->position()))return;
        const QPointF pt((event->position().x()-v.x())/v.width()-anchor.x(),
                         (event->position().y()-v.y())/v.height()-anchor.y());
        if(mode==0)points.clear();
        if(mode==2&&points.size()>=3)return;
        if(points.size()>=100)return;
        original.clear();points.append(pt);notify();event->accept();
    }
    void mouseMoveEvent(QMouseEvent* event)override{
        if(dragged<0||dragged>=points.size()||!(event->buttons()&Qt::LeftButton))return;
        const auto v=viewport();if(v.isEmpty())return;
        const QPointF pt(qBound(0.,(event->position().x()-v.x())/v.width(),1.)-anchor.x(),
                         qBound(0.,(event->position().y()-v.y())/v.height(),1.)-anchor.y());
        if(points[dragged]!=pt){original.clear();points[dragged]=pt;notify();}
        event->accept();
    }
    void mouseReleaseEvent(QMouseEvent* event)override{
        if(event->button()!=Qt::LeftButton||dragged<0)return;
        dragged=-1;setCursor(Qt::CrossCursor);update();event->accept();
    }
};
class AnimationTimelineGraphic final : public QLabel {
public:
    using QLabel::QLabel;
    QList<int> visibleRows;
    QHash<int,QRectF> visibleBars;
    QRectF selectedBar;
    int selectedRow=-1,spanMs=1,originMs=0;
    bool selectedTimed=false,selectedEndVisible=false;
    std::function<void(int)> rowSelected;
    std::function<void(int,int,bool)> timingDragged;
    std::function<bool(int,int,bool,QRectF&,QString&)> timingPreview;
protected:
    void paintEvent(QPaintEvent* event) override {
        QLabel::paintEvent(event);
        if(!previewActive)return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(width()/560.0,height()/104.0);
        painter.setClipRect(QRectF(76,18,468,86));
        if(previewValid){
            painter.setPen(QPen(QColor("#1D4ED8"),1.5,Qt::DashLine));
            painter.setBrush(QColor(37,99,235,100));
            painter.drawRoundedRect(previewBar,3,3);
        }
        painter.setClipping(false);
        painter.setPen(Qt::NoPen);
        painter.setBrush(previewValid?QColor("#1E40AF"):QColor("#9F1239"));
        painter.drawRoundedRect(QRectF(78,0,464,18),3,3);
        painter.setPen(Qt::white);
        painter.drawText(QRectF(84,0,452,18),Qt::AlignCenter,
            painter.fontMetrics().elidedText(previewText,Qt::ElideRight,452));
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if(dragRow>=0&&(event->buttons()&Qt::LeftButton)&&dragWidth==width()&&selectedRow==dragRow){
            const int dx=event->pos().x()-dragX;
            previewActive=qAbs(dx)>=4;
            if(previewActive&&timingPreview){
                previewValid=timingPreview(dragRow,deltaMs(dx,event->modifiers()),resizeEnd,previewBar,previewText);
            }
            update();event->accept();return;
        }
        QLabel::mouseMoveEvent(event);
    }
    bool event(QEvent* event) override {
        if(event->type()==QEvent::UngrabMouse||event->type()==QEvent::Hide){
            if(dragRow>=0){dragRow=-1;previewActive=false;setCursor(Qt::PointingHandCursor);update();}
        }
        return QLabel::event(event);
    }
    void mousePressEvent(QMouseEvent* event) override {
        dragRow=-1;previewActive=false;update();
        if(event->button()==Qt::LeftButton&&height()>0&&width()>0){
            const int y=event->pos().y()*104/height();
            const qreal x=event->pos().x()*560.0/width();
            if(y>=22){
                const int index=(y-22)/19;
                if(index>=0&&index<visibleRows.size()){
                    const int row=visibleRows.at(index);
                    // Select on the same press, then start dragging if the
                    // pointer is over that row's bar. A rejected selection
                    // (for example unsaved form edits) must not start a drag.
                    const bool hit=visibleBars.contains(row)&&visibleBars.value(row).adjusted(-4,-3,4,3).contains(QPointF(x,y));
                    const int beforeOrigin=originMs,beforeSpan=spanMs;
                    if(row!=selectedRow&&rowSelected)rowSelected(row);
                    // Selecting another row may recenter the zoom window.
                    // Do not begin an unintended drag on a shifted ruler.
                    if(hit&&row==selectedRow&&beforeOrigin==originMs&&beforeSpan==spanMs&&
                       selectedBar.adjusted(-4,-3,4,3).contains(QPointF(x,y))){
                        dragRow=row;dragX=event->pos().x();dragWidth=width();dragSpan=spanMs;
                        resizeEnd=selectedTimed&&selectedEndVisible&&qAbs(x-selectedBar.right())<=8;
                        setCursor(resizeEnd?Qt::SizeHorCursor:Qt::ClosedHandCursor);
                    }
                    event->accept();return;
                }
            }
        }
        QLabel::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if(dragRow>=0&&event->button()==Qt::LeftButton){
            const int row=dragRow;dragRow=-1;previewActive=false;update();
            setCursor(Qt::PointingHandCursor);
            const int dx=event->pos().x()-dragX;
            if(qAbs(dx)>=4&&dragWidth==width()&&selectedRow==row&&timingDragged){
                timingDragged(row,deltaMs(dx,event->modifiers()),resizeEnd);
            }
            event->accept();return;
        }
        QLabel::mouseReleaseEvent(event);
    }
private:
    int dragRow=-1,dragX=0,dragWidth=1,dragSpan=1;
    bool resizeEnd=false,previewActive=false,previewValid=false;
    QRectF previewBar;
    QString previewText;
    int deltaMs(int dx,Qt::KeyboardModifiers modifiers) const {
        const double delta=qBound(-600000.0,double(dx)*560.0/qMax(1,dragWidth)*dragSpan/468.0,600000.0);
        // Default to a stable 50 ms grid; Alt retains millisecond precision.
        const int step=modifiers.testFlag(Qt::AltModifier)?1:50;
        return qRound(delta/step)*step;
    }
};

// A modal dialog may process queued engine callbacks. Revalidate the original
// slide and selection before issuing a command that changes the document.
struct PptEditTarget {
    QPointer<DocumentTab> tab;
    dung::Document* doc;
    int part, count;
    bool notes;
    std::string name, graphic, text, cursor, selected;
    explicit PptEditTarget(DocumentTab* t) : tab(t), doc(t->document()) {
        doc->waitInputIdle();
        part = doc->currentPart();
        count = doc->partCount();
        notes = t->pptNotesMode();
        if (part >= 0 && part < count) name = doc->partName(part);
        graphic = doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION);
        text = doc->lastPayload(LOK_CALLBACK_TEXT_SELECTION);
        cursor = doc->lastPayload(LOK_CALLBACK_INVALIDATE_VISIBLE_CURSOR);
        selected = doc->selectionAs("text/plain;charset=utf-8");
    }
    bool verify(bool requireSelection) const {
        if (!tab || tab->document() != doc || tab->readOnly() || !tab->view()) return false;
        doc->waitInputIdle();
        if (tab->pptNotesMode() == notes && part >= 0 && part < count && doc->partCount() == count &&
            doc->currentPart() == part && doc->partName(part) == name &&
            (!requireSelection || ((!graphic.empty() || !text.empty() || !cursor.empty()) &&
                doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION) == graphic &&
                doc->lastPayload(LOK_CALLBACK_TEXT_SELECTION) == text &&
                doc->lastPayload(LOK_CALLBACK_INVALIDATE_VISIBLE_CURSOR) == cursor &&
                doc->selectionAs("text/plain;charset=utf-8") == selected))) return true;
        QMessageBox::warning(tab.data(), QObject::tr("Vị trí chỉnh sửa"),
            QObject::tr("Không xác minh được slide hoặc vùng chọn ban đầu. Chưa thay đổi tài liệu."));
        return false;
    }
};

static void armShape(DocumentTab* tab, const char* uno) {
    auto* d = tab->document();
    if (d->readOnly()) return;
    tab->setPptNotesMode(false);
    d->waitInputIdle();
    d->command(uno);
    tab->view()->setFocus();
    const QString hint = QObject::tr("Kéo chuột trên slide để đặt đối tượng đúng vị trí và kích thước; Esc để hủy.");
    if (auto* window = qobject_cast<QMainWindow*>(tab->window()))
        window->statusBar()->showMessage(hint, 7000);
    QToolTip::showText(QCursor::pos(), hint, tab->view());
}

// Start from the active deck, including unsaved edits, without mandatory Save As.
static QString choosePptxSource(DocumentTab* tab,std::unique_ptr<QTemporaryDir>& snapshot){
    if(!tab||tab->readOnly())return {};
    auto* doc=tab->document();doc->waitInputIdle();
    // The immutable imported package is the lossless source while the
    // live document still matches it. Avoid re-exporting native Morph
    // and other OOXML extensions through Impress in this case.
    if(doc->importSnapshotCurrent()&&!doc->isNew()){
        const auto imported=QString::fromStdString(dung::toUtf8(doc->workingCopy()));
        if(imported.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)){
            QString error;
            const auto slides=ppttransition::slideEntries(imported,&error);
            if(!slides.isEmpty()&&slides.size()==doc->partCount())return imported;
            QMessageBox::warning(tab,QObject::tr("Bảo toàn tài liệu"),
                QObject::tr("Không xác minh được bản PPTX gốc đang mở. Chưa thay đổi tài liệu."));
            return {};
        }
    }
    // For edited documents, do not export an extended source whose native
    // Morph metadata cannot be represented by PresentationInfo.
    const auto imported=QString::fromStdString(dung::toUtf8(doc->workingCopy()));
    if(imported.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)&&!doc->isNew()){
        QString error;ft::ZipReader zip;
        const auto entries=ppttransition::slideEntries(imported,&error);
        if(entries.isEmpty()||!zip.open(imported,&error)){
            QMessageBox::warning(tab,QObject::tr("Bảo toàn tài liệu"),QObject::tr("Không kiểm tra được hiệu ứng gốc. Chưa xuất bản chỉnh sửa."));
            return {};
        }
        for(const auto& entry:entries){
            const auto* item=zip.find(entry);QByteArray xml;
            if(!item||!zip.read(*item,&xml,&error,32LL*1024*1024)||
               slideshow::nativeSlideTiming(xml).morphMs>0){
                QMessageBox::warning(tab,QObject::tr("Bảo toàn Morph"),
                    QObject::tr("Tài liệu đã chỉnh sửa và có Morph gốc hoặc không đọc được dữ liệu gốc. Chưa thể bảo đảm xuất lại mà giữ Morph. Chưa thay đổi tài liệu."));
                return {};
            }
        }
    }
    // For other edited documents, verify the active in-memory snapshot.
    if(!doc->featureLoss().empty()){
        QMessageBox::warning(tab,QObject::tr("Bảo toàn tài liệu"),QObject::tr("Tài liệu có thành phần chưa bảo toàn khi xuất PPTX. Hãy lưu bản sao đã xác nhận trước khi thêm hiệu ứng."));return {};
    }
    snapshot=std::make_unique<QTemporaryDir>();
    if(!snapshot->isValid()){
        QMessageBox::warning(tab,QObject::tr("Chuẩn bị slide"),QObject::tr("Không tạo được thư mục tạm. Kiểm tra dung lượng và quyền ghi."));return {};
    }
    const auto path=snapshot->filePath(QStringLiteral("current.pptx"));
    std::string error;
    if(!doc->saveRecoveryCopy(std::filesystem::u8path(path.toUtf8().toStdString()),&error)){
        QMessageBox::warning(tab,QObject::tr("Chuẩn bị slide"),QObject::tr("Không đọc được nội dung đang soạn: %1").arg(QString::fromStdString(error)));return {};
    }
    const auto metadata=QByteArray::fromStdString(doc->presentationInfo());
    QString readError;
    auto check=EngineHost::instance().open(path,&readError);
    const bool preserved=check&&check->partCount()==doc->partCount()&&check->featureLoss().empty()&&
       ppteffect::equivalent(metadata,QByteArray::fromStdString(check->presentationInfo()),doc->partCount());
    check.reset();
    if(!doc->activateView()||!preserved){
        QMessageBox::warning(tab,QObject::tr("Bảo toàn hiệu ứng"),QObject::tr("Không xác minh được hiệu ứng khi tạo bản làm việc từ slide đang mở. Chưa thay đổi tài liệu."));
        return {};
    }
    return path;
}
static QString suggestedPptxOutput(DocumentTab* tab,const QString& suffix){
    const QFileInfo current(tab->activeFilePath());
    const auto directory=current.isFile()?current.absolutePath():QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const auto base=current.isFile()?current.completeBaseName():QObject::tr("Bản trình chiếu");
    return QDir(directory.isEmpty()?QDir::homePath():directory).filePath(base+suffix+QStringLiteral(".pptx"));
}
// A successful copy is a normal saved file. Reuse MainWindow::openPath
// (deduplication, recent files and error handling) and leave source untouched.
static void reportPptxCopy(DocumentTab* tab,const QString& dest,const QString& summary){
    QPointer<DocumentTab> safe(tab);
    QMessageBox box(QMessageBox::Information,QObject::tr("Đã tạo bản PPTX"),summary,QMessageBox::NoButton,tab);
    box.setInformativeText(QDir::toNativeSeparators(dest));
    auto* open=box.addButton(QObject::tr("Mở và chỉnh sửa"),QMessageBox::AcceptRole);
    auto* stay=box.addButton(QObject::tr("Ở lại bản hiện tại"),QMessageBox::RejectRole);
    box.setDefaultButton(open);box.setEscapeButton(stay);
    box.exec();
    if(safe&&box.clickedButton()==open)emit safe->openSavedPresentationRequested(dest);
}
bool resizePptSelection(DocumentTab* tab,int expectedPart,const QString& expectedGraphic,
                        double widthCm,double heightCm){
    if(!tab||!tab->document()||tab->kind()!=dung::DocKind::Presentation||
       tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode()||
       tab->property("pptActionBusy").toBool()||expectedGraphic.isEmpty()||
       !std::isfinite(widthCm)||!std::isfinite(heightCm)||
       widthCm<.1||widthCm>100||heightCm<.1||heightCm>100)return false;
    const PptEditTarget target(tab);
    const auto bounds=pptintent::graphicBounds(QString::fromStdString(target.graphic));
    if(target.part!=expectedPart||QString::fromStdString(target.graphic)!=expectedGraphic||
       !bounds.isValid()||!target.selected.empty()||!target.verify(true))return false;
    const int w=qRound(widthCm*1440.0/2.54),h=qRound(heightCm*1440.0/2.54);
    if(qAbs(w-bounds.width())<=3&&qAbs(h-bounds.height())<=3)return true;
    auto* d=tab->document();
    bool morph=false;
    for(const auto& risk:d->featureLoss())if(risk.id=="pptx-morph")morph=true;
    if(morph){
        // For imported Morph documents, never resize through the lossy
        // Impress export path. Use the same verified native patch as canvas.
        if(tab->hasPendingNativeTimingDrafts()){
            tab->showAnimationPane(true);
            QMessageBox::information(tab,QObject::tr("Animation chưa áp dụng"),
                QObject::tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi đổi kích thước."));return true;
        }
        if(!d->canSaveImportedPptx())return false;
        applyNativeCanvasTransform(tab,expectedPart,expectedGraphic,8,0,0,0,w,h);
        return true;
    }
    d->command(".uno:TransformDialog",dung::word::join({
        dung::word::argLong("TransformWidth",w),dung::word::argLong("TransformHeight",h)}));
    d->waitInputIdle();
    if(target.tab&&target.tab->document()==d&&target.tab->view())target.tab->view()->setFocus();
    return true; // command submitted, actual geometry is refreshed from callback
}
void applyNativeCanvasTransform(DocumentTab* tab,int part,const QString& payload,int handle,int dx,int dy,int angle,int absoluteWidth,int absoluteHeight){
    if(!tab||tab->kind()!=dung::DocKind::Presentation||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode()||
       tab->property("pptActionBusy").toBool()||!tab->document())return;
    if(tab->hasPendingNativeTimingDrafts()){
        tab->showAnimationPane(true);
        QMessageBox::information(tab,QObject::tr("Animation chưa áp dụng"),QObject::tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi di chuyển, xoay hoặc đổi kích thước."));return;
    }
    QPointer<DocumentTab> safe(tab);
    struct Busy {QPointer<DocumentTab> tab;~Busy(){if(tab)tab->setProperty("pptActionBusy",false);}} busy{safe};
    tab->setProperty("pptActionBusy",true);
    auto* d=tab->document();d->waitInputIdle();
    if(!safe||d->currentPart()!=part||QString::fromStdString(d->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION))!=payload)return;
    const auto warn=[&](const QString& why){
        QMessageBox::information(tab,QObject::tr("Chỉnh trực tiếp giữ Morph"),why+QObject::tr("\nChưa thay đổi tài liệu. Dùng Vị trí và kích thước giữ Morph để chọn chính xác đối tượng."));
    };
    if(!d->canSaveImportedPptx()){warn(QObject::tr("Bản đang sửa không còn đồng bộ với PPTX gốc."));return;}
    const auto bounds=pptintent::graphicBounds(payload);
    if(!bounds.isValid()){warn(QObject::tr("Không xác minh được vùng chọn."));return;}
    const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
    const auto fingerprint=ppttransition::sourceFingerprint(source);
    QString error;ft::ZipReader zip;
    const auto entries=ppttransition::slideEntries(source,&error);
    if(fingerprint.isEmpty()||part<0||part>=entries.size()||!zip.open(source,&error)){warn(QObject::tr("Không đọc được PPTX gốc."));return;}
    QByteArray xml;const auto* item=zip.find(entries[part]);
    QList<ppttransition::NativeGeometry> objects;
    if(!item||!zip.read(*item,&xml,&error,32LL*1024*1024)||!ppttransition::nativeGeometry(xml,&objects).ok){
        warn(QObject::tr("Không đọc được đối tượng."));return;
    }
    const int index=ppttransition::suggestNativeGeometry(objects,bounds.x(),bounds.y(),bounds.width(),bounds.height(),handle>=9);
    if(index<0){warn(QObject::tr("Vùng chọn không khớp duy nhất một đối tượng, hoặc đang resize hình đã xoay."));return;}
    auto changed=objects[index];
    const bool exact=absoluteWidth!=0||absoluteHeight!=0;
    const bool valid=exact?(handle==8&&ppttransition::nativeInspectorResize(objects[index],absoluteWidth,absoluteHeight,&changed)):
        ppttransition::nativeCanvasTransform(objects[index],handle,dx,dy,angle,&changed);
    if(!valid){
        warn(QObject::tr("Thao tác vượt giới hạn hình học hoặc làm lật đối tượng."));return;
    }
    QTemporaryDir output;if(!output.isValid()){warn(QObject::tr("Không tạo được thư mục tạm."));return;}
    const auto dest=output.filePath(QStringLiteral("native-canvas.pptx"));
    const auto result=ppttransition::createNativeGeometryCopy(source,dest,part+1,objects[index],changed,fingerprint);
    if(!result.ok){warn(result.error);return;}
    // MainWindow replaces the working tab synchronously only after validation.
    emit tab->applyPresentationRequested(dest,part,0);
}
// The native player owns its immutable input until the child exits.
// Return false only for documents outside the supported native path.
// Share the immutable handoff between normal playback and import recovery.
#ifdef Q_OS_WIN
static bool startNativePptxProcess(QWidget* parent,const QString& source,int start,bool fullscreen,
                                    QScreen* screen,int transitionTarget,bool skipHidden,int intervalMs,
                                    slideshow::SignatureStyle signature,const std::function<bool()>& stillCurrent={}){
    const QPointer<QWidget> owner(parent);
    const QFileInfo info(source);
    if(!info.isFile()||info.size()<=0||info.size()>128LL*1024*1024){
        QMessageBox::warning(parent,QObject::tr("Bộ phát OOXML"),
            QObject::tr("Gói PPTX không tồn tại, rỗng hoặc vượt giới hạn 128 MB."));
        return true;
    }
    const QString root=QCoreApplication::applicationDirPath()+"/ppt-native";
    const QString exe=root+"/dung-pptnativeprobe.exe";
    if(!QFileInfo(exe).isFile()){
        QMessageBox::warning(parent,QObject::tr("Bộ phát OOXML"),
            QObject::tr("Thiếu bộ phát OOXML trong thư mục ppt-native. Hãy Repair hoặc cài lại Dũng Office."));
        return true;
    }
    const auto bytes=info.size();
    const auto handoff=std::make_shared<QTemporaryDir>();
    const QString copy=handoff->filePath("presentation.pptx");
    const auto sourceHash=ppttransition::sourceFingerprint(source);
    if(!handoff->isValid()||sourceHash.size()!=32||!QFile::copy(source,copy)||
       QFileInfo(copy).size()!=bytes||ppttransition::sourceFingerprint(copy)!=sourceHash||
       (stillCurrent&&!stillCurrent())){
        QMessageBox::warning(parent,QObject::tr("Bộ phát OOXML"),
            QObject::tr("Không tạo được bản trình chiếu độc lập. Tệp gốc chưa bị thay đổi."));
        return true;
    }
    auto* process=new QProcess(qApp);
    process->setWorkingDirectory(root);
    process->setProgram(exe);
    QStringList args{copy,QString::number(start)};
    if(skipHidden)args<<QStringLiteral("--skip-hidden");
    if(intervalMs>0)args<<QStringLiteral("--interval-ms")<<QString::number(intervalMs);
    if(signature!=slideshow::SignatureStyle::Native)args<<QStringLiteral("--signature")<<QString::number(int(signature));
    if(transitionTarget>=0)args<<QStringLiteral("--preview-transition")<<QString::number(transitionTarget);
    if(fullscreen){
        args<<QStringLiteral("--fullscreen");
        const int screenIndex=int(QGuiApplication::screens().indexOf(screen));
        if(screenIndex>=0)args<<QStringLiteral("--screen")<<QString::number(screenIndex);
    }
    process->setArguments(args);
    const auto reportError=[owner](const QString& reason){
        if(owner)QMessageBox::warning(owner.data(),QObject::tr("Lỗi bộ phát OOXML"),reason);
    };
    QObject::connect(process,&QProcess::finished,process,[process,handoff,reportError](int code,QProcess::ExitStatus status){
        if(status==QProcess::CrashExit||code!=0)
            reportError(QObject::tr("Bộ phát OOXML kết thúc bất thường (mã %1).").arg(code));
        process->deleteLater();
    });
    QObject::connect(process,&QProcess::errorOccurred,process,[process,handoff,reportError](QProcess::ProcessError error){
        if(error!=QProcess::FailedToStart)return;
        reportError(QObject::tr("Không khởi động được bộ phát OOXML."));
        process->deleteLater();
    });
    process->start();
    return true;
}
#endif

bool canOpenNativePptxReadOnly(const QString& path){
#ifdef Q_OS_WIN
    const QFileInfo info(path);
    return path.endsWith(QStringLiteral(".pptx"),Qt::CaseInsensitive)&&
        info.isFile()&&info.isReadable()&&info.size()>0&&info.size()<=128LL*1024*1024;
#else
    Q_UNUSED(path);
    return false;
#endif
}

bool openNativePptxReadOnly(QWidget* parent,const QString& path){
#ifdef Q_OS_WIN
    if(!canOpenNativePptxReadOnly(path)){
        QMessageBox::warning(parent,QObject::tr("Bộ phát OOXML"),
            QObject::tr("Tệp PPTX không đọc được, rỗng hoặc vượt giới hạn 128 MB."));
        return true;
    }
    QString error;
    if(ppttransition::slideEntries(path,&error).isEmpty()){
        QMessageBox::warning(parent,QObject::tr("Bộ phát OOXML"),error);
        return true;
    }
    return startNativePptxProcess(parent,path,0,false,nullptr,-1,true,0,slideshow::SignatureStyle::Native);
#else
    Q_UNUSED(parent);Q_UNUSED(path);
    return false;
#endif
}

static bool launchNativePptx(DocumentTab* tab,dung::Document* d,int start,bool fullscreen,
                            QScreen* screen=nullptr,int transitionTarget=-1,bool skipHidden=true,int intervalMs=0,
                            slideshow::SignatureStyle signature=slideshow::SignatureStyle::Native){
#ifdef Q_OS_WIN
    if(!tab||!d||tab->pptMasterMode()||tab->pptNotesMode())return false;
    const QPointer<DocumentTab> owner(tab);
    d->waitInputIdle();
    const QString imported=QString::fromStdString(dung::toUtf8(d->workingCopy()));
    // Playback of an immutable OOXML package does not require the editor
    // to reproduce its contents or agree on the number of engine parts.
    const bool hasImported=!d->isNew()&&imported.endsWith(".pptx",Qt::CaseInsensitive)&&QFileInfo(imported).isFile();
    const bool verbatim=hasImported&&d->importSnapshotCurrent();
    bool originalOnly=false;
    std::unique_ptr<QTemporaryDir> snapshot;
    QString source;
    auto offerOriginal=[&]{
        if(!hasImported||!owner||owner->document()!=d)return false;
        return QMessageBox::question(owner.data(),QObject::tr("Phát bản OOXML đã mở"),
            QObject::tr("Không xác minh được bản đang chỉnh sửa giữ toàn bộ hiệu ứng. Phát bản PPTX đã mở, không gồm các thay đổi sau khi mở? Không lưu hoặc thay đổi tài liệu."),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::Yes)==QMessageBox::Yes;
    };
    if(verbatim)source=imported;
    else if(hasImported&&(tab->readOnly()||!d->featureLoss().empty())){
        if(!offerOriginal())return true;
        originalOnly=true;source=imported;
    }else{
        source=choosePptxSource(tab,snapshot);
        if(!owner||owner->document()!=d)return true;
        if(source.isEmpty()&&hasImported){
            if(!offerOriginal())return true;
            originalOnly=true;source=imported;
        }
    }
    if(!owner||owner->document()!=d)return true;
    if(source.isEmpty())return false;
    const QFileInfo info(source);
    QString packageError;
    if(!info.isFile()||info.size()<=0||info.size()>128LL*1024*1024){
        QMessageBox::warning(tab,QObject::tr("Bộ phát OOXML"),
            QObject::tr("Gói PPTX không tồn tại, rỗng hoặc vượt giới hạn 128 MB."));
        return true;
    }
    const auto slides=ppttransition::slideEntries(source,&packageError);
    if(slides.isEmpty()){
        QMessageBox::warning(tab,QObject::tr("Bộ phát OOXML"),packageError);
        return true;
    }
    const int count=int(slides.size());
    const int engineCount=d->partCount();
    const auto decision=ppttransition::playbackHandoff(count,engineCount,start,transitionTarget,verbatim,originalOnly);
    if(decision==ppttransition::PlaybackHandoff::Refuse)return false;
    if(decision==ppttransition::PlaybackHandoff::ConfirmFromStart){
        if(QMessageBox::question(tab,QObject::tr("Thứ tự slide OOXML"),
            QObject::tr("Vị trí slide trong trình chỉnh sửa chưa khớp bản OOXML. Phát từ slide đầu của bản PPTX?"),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::Yes)!=QMessageBox::Yes)return true;
        start=0;transitionTarget=-1;
    }
    if(!owner||owner->document()!=d)return true;
    return startNativePptxProcess(tab,source,start,fullscreen,screen,transitionTarget,skipHidden,intervalMs,signature,
        [owner,d,verbatim]{return owner&&owner->document()==d&&(!verbatim||d->importSnapshotCurrent());});
#else
    Q_UNUSED(tab);Q_UNUSED(d);Q_UNUSED(start);Q_UNUSED(fullscreen);Q_UNUSED(screen);Q_UNUSED(transitionTarget);Q_UNUSED(skipHidden);Q_UNUSED(intervalMs);Q_UNUSED(signature);
    return false;
#endif
}
// Windows ships only the OOXML player. Linux keeps the previous path until
// the native executable is integrated into its own distribution.
static void launchCompatiblePpt(DocumentTab* tab,dung::Document* d,int start,bool fullscreen,
                                QScreen* screen=nullptr,int intervalMs=0,
                                slideshow::SignatureStyle signature=slideshow::SignatureStyle::Native,
                                int transitionTarget=-1){
    const QPointer<DocumentTab> owner(tab);
    if(!owner||!d||owner->document()!=d)return;
#ifdef Q_OS_WIN
    Q_UNUSED(start);Q_UNUSED(fullscreen);Q_UNUSED(screen);Q_UNUSED(intervalMs);
    Q_UNUSED(signature);Q_UNUSED(transitionTarget);
    QMessageBox::warning(owner.data(),QObject::tr("Trình chiếu OOXML"),
        QObject::tr("Chưa tạo được bản PPTX an toàn để trình chiếu. Hãy lưu bản sao PPTX đã xác nhận bảo toàn nội dung rồi mở lại. Không thay đổi tệp gốc."));
#else
    auto* show=new SlideShow(d,start,owner.data(),fullscreen,screen,intervalMs,signature);
    if(transitionTarget>=0&&!show->previewIncomingTransition(transitionTarget)){
        show->close();
        QMessageBox::information(owner.data(),QObject::tr("Xem Transition"),
            QObject::tr("Không xác định được slide trước đang hiển thị hoặc slide đích đã ẩn."));
    }
#endif
}
bool handlePptAction(DocumentTab* tab, const QString& id) {
    if (!id.startsWith(QLatin1String("ppt."))) return false;
    if (!tab || tab->kind() != dung::DocKind::Presentation) return true;
    // Ribbon, context menu and intent cards all use this single edit path.
    // Block nested/repeated actions while a modal editor or snapshot apply is active.
    if(tab->property("pptActionBusy").toBool())return true;
    if(id==QLatin1String("ppt.nativeTextEdit")&&tab->showNativeTextSelection(true))return true;
    struct ActionGuard {
        QPointer<DocumentTab> tab;
        explicit ActionGuard(DocumentTab* t):tab(t){t->setProperty("pptActionBusy",true);}
        ~ActionGuard(){if(tab)tab->setProperty("pptActionBusy",false);}
    } guard(tab);
    dung::Document* d = tab->document();
    const bool previewAction=id==QLatin1String("ppt.show")||id==QLatin1String("ppt.showHere")||
        id==QLatin1String("ppt.preview")||id==QLatin1String("ppt.previewMorph")||
        id==QLatin1String("ppt.showTimed")||id==QLatin1String("ppt.showSignature")||id==QLatin1String("ppt.compatibility");
    if(previewAction&&tab->hasPendingNativeTextDrafts()){
        tab->showPptIntent(3);
        QMessageBox::information(tab,QObject::tr("Chữ chưa áp dụng"),QObject::tr("Áp dụng hoặc bỏ bản nháp chữ trước khi trình chiếu."));
        return true;
    }
    if(previewAction&&tab->hasPendingNativeTimingDrafts()){
        tab->showAnimationPane(true);
        QMessageBox::information(tab,QObject::tr("Animation chưa áp dụng"),
            QObject::tr("Áp dụng hoặc đặt lại bản nháp trong bảng Animation trước khi trình chiếu, để xem đúng thời gian hiệu ứng."));
        return true;
    }
    if(id==QLatin1String("ppt.previewMorph")){
        if(!d||tab->pptMasterMode()||tab->pptNotesMode()||!d->importSnapshotCurrent()){
            QMessageBox::information(tab,QObject::tr("Xem Morph"),QObject::tr("Chọn slide thường trong PPTX còn nguyên cấu trúc gốc."));return true;
        }
        const int part=d->currentPart();
        const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
        QString error;ft::ZipReader zip;QByteArray xml;
        const auto entries=ppttransition::slideEntries(source,&error);
        if(part<=0||part>=entries.size()||!zip.open(source,&error)){
            QMessageBox::information(tab,QObject::tr("Xem Morph"),QObject::tr("Slide này không có chuyển cảnh Morph từ slide trước."));return true;
        }
        const auto* entry=zip.find(entries[part]);
        if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)||slideshow::nativeSlideTiming(xml).morphMs<=0){
            QMessageBox::information(tab,QObject::tr("Xem Morph"),QObject::tr("Không tìm thấy Morph gốc trên slide này."));return true;
        }
        const QRegularExpression hidden(QStringLiteral("\\\"visible\\\"\\s*:\\s*\\\"?0"));
        int start=part-1;
        while(start>=0&&QString::fromStdString(d->partInfo(start)).contains(hidden))--start;
        if(start<0||QString::fromStdString(d->partInfo(part)).contains(hidden)){
            QMessageBox::information(tab,QObject::tr("Xem Morph"),QObject::tr("Không có slide trước đang hiển thị hoặc slide đích đã ẩn."));return true;
        }
        d->waitInputIdle();
        if(d->currentPart()!=part||!d->importSnapshotCurrent())return true;
        if(launchNativePptx(tab,d,start,false,nullptr,part))return true;
        launchCompatiblePpt(tab,d,start,false,nullptr,0,slideshow::SignatureStyle::Native,part);
        return true;
    }
    std::unique_ptr<QTemporaryDir> snapshot;
    if(id==QLatin1String("ppt.intent")){tab->showPptIntent();return true;}
    if(id==QLatin1String("ppt.nativeInsertPicture")){
        if(!d||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
            QMessageBox::information(tab,QObject::tr("Chèn ảnh giữ Morph"),QObject::tr("Áp dụng hoặc bỏ bản nháp trước khi chèn."));return true;
        }
        const auto source=choosePptxSource(tab,snapshot);if(source.isEmpty())return true;
        const int part=d->currentPart();const auto fingerprint=ppttransition::sourceFingerprint(source);
        if(fingerprint.isEmpty())return true;
        const auto path=QFileDialog::getOpenFileName(tab,QObject::tr("Chèn ảnh giữ Morph"),QString(),QObject::tr("Ảnh (*.png *.jpg *.jpeg)"));
        if(path.isEmpty())return true;
        QFile file(path);
        if(!file.open(QIODevice::ReadOnly)||file.size()>32LL*1024*1024){
            QMessageBox::warning(tab,QObject::tr("Chèn ảnh"),QObject::tr("Không đọc được ảnh hoặc ảnh vượt 32 MB."));return true;
        }
        const auto bytes=file.readAll();file.close();
        QBuffer buffer;buffer.setData(bytes);buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);reader.setDecideFormatFromContent(true);const auto imageSize=reader.size();
        long width=0,height=0;d->documentSize(width,height);
        if(imageSize.isEmpty()||width<=0||height<=0||width>1000000||height>1000000){
            QMessageBox::warning(tab,QObject::tr("Chèn ảnh"),QObject::tr("Không xác định được kích thước ảnh hoặc slide."));return true;
        }
        // Fit the new picture to the central 70% of the slide, preserving ratio.
        // The existing native geometry editor can adjust its size and position.
        const double scale=qMin(width*.7*635.0/imageSize.width(),height*.7*635.0/imageSize.height());
        ppttransition::NativeShapeOptions o;
        o.w=qMax<qint64>(1,qRound64(imageSize.width()*scale));o.h=qMax<qint64>(1,qRound64(imageSize.height()*scale));
        o.x=(qint64(width)*635-o.w)/2;o.y=(qint64(height)*635-o.h)/2;
        if(d->currentPart()!=part||(!snapshot&&!d->canSaveImportedPptx()))return true;
        QTemporaryDir output;if(!output.isValid())return true;
        const auto dest=output.filePath("insert-picture.pptx");
        const auto result=ppttransition::createNativeInsertPictureCopy(source,dest,part+1,o,bytes,fingerprint);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Chèn ảnh giữ Morph"),result.error);
        else emit tab->applyPresentationRequested(dest,part,3);
        return true;
    }
    if(id==QLatin1String("ppt.nativeInsertShape")){
        if(!d||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
            QMessageBox::information(tab,QObject::tr("Chèn hình giữ Morph"),QObject::tr("Áp dụng hoặc bỏ bản nháp trước khi chèn."));return true;
        }
        const auto source=choosePptxSource(tab,snapshot);if(source.isEmpty())return true;
        const int part=d->currentPart();const auto fingerprint=ppttransition::sourceFingerprint(source);
        if(fingerprint.isEmpty())return true;
        long width=0,height=0;d->documentSize(width,height);
        if(width<=0||height<=0||width>1000000||height>1000000)return true;
        QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Chèn chữ hoặc hình giữ Morph"));
        auto* form=new QFormLayout(&dialog);
        auto* kind=new QComboBox(&dialog);kind->addItems({QObject::tr("Hộp chữ"),QObject::tr("Chữ nhật"),QObject::tr("Bo góc"),QObject::tr("Elip"),QObject::tr("Tam giác"),QObject::tr("Hình thoi")});
        auto* content=new QPlainTextEdit(&dialog);content->setPlaceholderText(QObject::tr("Nhập nội dung (có thể nhiều dòng)"));content->setMaximumHeight(110);
        auto position=[&](double value,bool positive){auto* spin=new QDoubleSpinBox(&dialog);spin->setDecimals(2);spin->setRange(positive?.1:-100,100);spin->setSuffix(" cm");spin->setValue(value);return spin;};
        const double cm=635.0/360000.0;
        auto* x=position(width*cm*.1,false);auto* y=position(height*cm*.1,false);
        auto* w=position(width*cm*.45,true);auto* h=position(height*cm*.18,true);
        auto* size=new QSpinBox(&dialog);size->setRange(6,96);size->setValue(24);size->setSuffix(" pt");
        auto* fill=new QLineEdit("E8E0CD",&dialog);auto* ink=new QLineEdit("292524",&dialog);
        form->addRow(QObject::tr("Loại đối tượng"),kind);form->addRow(QObject::tr("Nội dung"),content);
        form->addRow(QObject::tr("X"),x);form->addRow(QObject::tr("Y"),y);form->addRow(QObject::tr("Rộng"),w);form->addRow(QObject::tr("Cao"),h);
        form->addRow(QObject::tr("Cỡ chữ"),size);form->addRow(QObject::tr("Màu nền (RGB hex)"),fill);form->addRow(QObject::tr("Màu chữ (RGB hex)"),ink);
        fill->setEnabled(false);QObject::connect(kind,&QComboBox::currentIndexChanged,&dialog,[=](int n){fill->setEnabled(n!=0);});
        auto* note=new QLabel(QObject::tr("Đối tượng mới chỉnh sửa được, nằm trên các hình hiện có. Không thay đổi Animation hoặc Transition cũ."),&dialog);note->setWordWrap(true);form->addRow(note);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);
        QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        dialog.resize(470,480);if(dialog.exec()!=QDialog::Accepted)return true;
        if(d->currentPart()!=part||(!snapshot&&!d->canSaveImportedPptx()))return true;
        const QStringList types{"text","rect","roundRect","ellipse","triangle","diamond"};
        ppttransition::NativeShapeOptions o;o.kind=types.value(kind->currentIndex());o.text=content->toPlainText();
        o.x=qRound64(x->value()*360000);o.y=qRound64(y->value()*360000);
        o.w=qRound64(w->value()*360000);o.h=qRound64(h->value()*360000);
        o.fontSize=size->value()*100;o.fill=fill->text().trimmed();o.ink=ink->text().trimmed();
        QTemporaryDir output;if(!output.isValid())return true;
        const auto dest=output.filePath("insert-shape.pptx");
        const auto result=ppttransition::createNativeShapeCopy(source,dest,part+1,o,fingerprint);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Chèn hình giữ Morph"),result.error);
        else emit tab->applyPresentationRequested(dest,part,3);
        return true;
    }
    if(id==QLatin1String("ppt.duplicateNative")){
        if(!d||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
            QMessageBox::information(tab,QObject::tr("Nhân bản slide giữ Morph"),QObject::tr("Áp dụng hoặc bỏ bản nháp trước khi nhân bản."));return true;
        }
        const auto source=choosePptxSource(tab,snapshot);
        if(source.isEmpty())return true;
        const int part=d->currentPart();
        if(QMessageBox::question(tab,QObject::tr("Nhân bản slide giữ Morph"),
            QObject::tr("Nhân bản slide ngay sau slide đang chọn, giữ nội dung và Animation. Ảnh có thể dùng chung; ghi chú diễn giả chỉ giữ ở slide gốc. Tiếp tục?"),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::Yes)!=QMessageBox::Yes)return true;
        if(d->currentPart()!=part||(!snapshot&&!d->canSaveImportedPptx()))return true;
        QTemporaryDir output;if(!output.isValid())return true;
        const auto dest=output.filePath("duplicate.pptx");
        const auto result=ppttransition::createDuplicateSlideCopy(source,dest,part+1);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Nhân bản slide giữ Morph"),result.error);
        else emit tab->applyPresentationRequested(dest,part+1,2);
        return true;
    }
    if(id==QLatin1String("ppt.morphPair")){
        if(!d||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
            QMessageBox::information(tab,QObject::tr("Ghép đối tượng Morph"),QObject::tr("Áp dụng hoặc bỏ bản nháp chữ và Animation trước khi ghép."));return true;
        }
        // Use the same verified snapshot path as Transition and Animation.
        // New unsaved decks can now author Morph without Save As/reopen.
        const auto source=choosePptxSource(tab,snapshot);
        if(source.isEmpty())return true;
        const int sourcePartCount=d->partCount();
        const auto fingerprint=ppttransition::sourceFingerprint(source);
        QString error;ft::ZipReader zip;
        const auto entries=ppttransition::slideEntries(source,&error);
        if(fingerprint.isEmpty()||entries.size()<2||!zip.open(source,&error)){
            QMessageBox::information(tab,QObject::tr("Ghép đối tượng Morph"),QObject::tr("Cần PPTX có ít nhất hai slide."));return true;
        }
        QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Ghép đối tượng giữa hai slide"));
        auto* root=new QVBoxLayout(&dialog);
        auto* hint=new QLabel(QObject::tr("Chọn hai đối tượng cùng loại. Dũng Office gán tên Morph chuẩn PowerPoint và tạo chuyển cảnh trên slide sau. Không đổi ID hoặc Animation; tên Morph đã được dùng ở các slide khác vẫn có thể ảnh hưởng cách ghép."),&dialog);
        hint->setWordWrap(true);root->addWidget(hint);
        auto* form=new QFormLayout;
        auto* page=new QSpinBox(&dialog);page->setRange(1,int(entries.size())-1);
        page->setValue(qBound(1,d->currentPart(),int(entries.size())-1));form->addRow(QObject::tr("Slide nguồn"),page);
        auto* targetPage=new QLabel(&dialog);form->addRow(QObject::tr("Slide đích"),targetPage);
        auto* from=new QComboBox(&dialog);auto* to=new QComboBox(&dialog);
        from->setPlaceholderText(QObject::tr("Chọn đối tượng nguồn"));to->setPlaceholderText(QObject::tr("Chọn đối tượng đích"));
        form->addRow(QObject::tr("Đối tượng nguồn"),from);form->addRow(QObject::tr("Đối tượng đích"),to);
        auto* duration=new QSpinBox(&dialog);duration->setRange(100,10000);duration->setValue(2000);duration->setSingleStep(100);duration->setSuffix(QStringLiteral(" ms"));
        form->addRow(QObject::tr("Thời lượng Morph"),duration);root->addLayout(form);
        auto* status=new QLabel(&dialog);status->setWordWrap(true);root->addWidget(status);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        QList<ppttransition::NativeGeometry> a,b;
        auto valid=[&]{
            const int x=from->currentIndex(),y=to->currentIndex();
            const bool ready=x>=0&&x<a.size()&&y>=0&&y<b.size()&&a[x].kind==b[y].kind;
            buttons->button(QDialogButtonBox::Ok)->setEnabled(ready);
            status->setText(ready?QObject::tr("Ghép đúng hai đối tượng đã chọn."):QObject::tr("Chọn hai ảnh, hai hình hoặc hai nhóm cùng loại."));
        };
        auto reload=[&]{
            const QSignalBlocker ba(from),bb(to);
            from->clear();to->clear();a.clear();b.clear();
            targetPage->setText(QString::number(page->value()+1));
            auto load=[&](int index,QList<ppttransition::NativeGeometry>* objects,QComboBox* combo){
                QByteArray xml;const auto* entry=zip.find(entries[index]);
                if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)||!ppttransition::nativeGeometry(xml,objects).ok)return;
                for(const auto& object:*objects)combo->addItem(QStringLiteral("%1 (#%2) · %3").arg(object.name).arg(object.shapeId).arg(object.kind));
                combo->setCurrentIndex(-1);
            };
            load(page->value()-1,&a,from);load(page->value(),&b,to);
            valid();
        };
        QObject::connect(page,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&](int){reload();});
        QObject::connect(from,&QComboBox::currentIndexChanged,&dialog,[&](int){valid();});
        QObject::connect(to,&QComboBox::currentIndexChanged,&dialog,[&](int){valid();});
        QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        reload();dialog.resize(580,300);
        if(dialog.exec()!=QDialog::Accepted)return true;
        const int x=from->currentIndex(),y=to->currentIndex();
        if(x<0||x>=a.size()||y<0||y>=b.size())return true;
        if(tab->document()!=d||d->partCount()!=sourcePartCount||(!snapshot&&!d->canSaveImportedPptx())){
            QMessageBox::warning(tab,QObject::tr("Ghép đối tượng Morph"),QObject::tr("Bản đang soạn đã thay đổi. Chưa áp dụng."));return true;
        }
        QTemporaryDir output;if(!output.isValid())return true;
        const auto dest=output.filePath(QStringLiteral("morph-pair.pptx"));
        ppttransition::Options options;options.effect=ppttransition::Effect::Morph;options.morphDurationMs=duration->value();
        const auto result=ppttransition::createMorphPairCopy(source,dest,page->value(),a[x],b[y],options,fingerprint);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Ghép đối tượng Morph"),result.error);
        else emit tab->applyPresentationRequested(dest,page->value(),0);
        return true;
    }
    if(id==QLatin1String("ppt.nativePictureReplace")){
        if(!d||tab->readOnly()||tab->pptMasterMode()||tab->pptNotesMode())return true;
        if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
            QMessageBox::information(tab,QObject::tr("Thay ảnh giữ Morph"),QObject::tr("Áp dụng hoặc bỏ bản nháp trước khi thay ảnh."));return true;
        }
        const auto source=choosePptxSource(tab,snapshot);
        if(source.isEmpty())return true;
        const int part=d->currentPart();
        const auto fingerprint=ppttransition::sourceFingerprint(source);
        QString error;ft::ZipReader zip;QByteArray xml;
        const auto entries=ppttransition::slideEntries(source,&error);
        if(fingerprint.isEmpty()||part<0||part>=entries.size()||!zip.open(source,&error))return true;
        const auto* entry=zip.find(entries[part]);
        QList<ppttransition::NativeGeometry> geometry;
        if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)||!ppttransition::nativeGeometry(xml,&geometry).ok)return true;
        QStringList names;QList<unsigned> ids;
        int selected=0;
        const auto bounds=pptintent::graphicBounds(QString::fromStdString(d->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)));
        const int match=bounds.isValid()?ppttransition::suggestNativeGeometry(geometry,bounds.x(),bounds.y(),bounds.width(),bounds.height(),true):-1;
        for(int i=0;i<geometry.size();++i){
            const auto& o=geometry[i];if(o.kind!=QLatin1String("pic"))continue;
            QString target;
            if(!ppttransition::nativePictureRelationship(xml,o.shapeId,&target).ok)continue;
            if(i==match)selected=names.size();
            names.append(QStringLiteral("%1 (#%2)").arg(o.name).arg(o.shapeId));ids.append(o.shapeId);
        }
        if(names.isEmpty()){
            QMessageBox::information(tab,QObject::tr("Thay ảnh giữ Morph"),QObject::tr("Slide không có ảnh PNG/JPEG nhúng được hỗ trợ."));return true;
        }
        bool ok=false;
        const auto name=QInputDialog::getItem(tab,QObject::tr("Thay ảnh giữ Morph"),QObject::tr("Chọn ảnh trên slide:"),names,selected,false,&ok);
        const int index=names.indexOf(name);if(!ok||index<0)return true;
        QString media;
        const auto resolved=ppttransition::nativePictureMedia(source,part+1,ids[index],&media);
        if(!resolved.ok){QMessageBox::warning(tab,QObject::tr("Thay ảnh giữ Morph"),resolved.error);return true;}
        const bool png=media.endsWith(QLatin1String(".png"),Qt::CaseInsensitive);
        const auto filename=QFileDialog::getOpenFileName(tab,QObject::tr("Chọn ảnh mới"),QString(),
            png?QObject::tr("PNG (*.png)"):QObject::tr("JPEG (*.jpg *.jpeg)"));
        if(filename.isEmpty())return true;
        QFile file(filename);
        if(!file.open(QIODevice::ReadOnly)||file.size()>32LL*1024*1024){
            QMessageBox::warning(tab,QObject::tr("Thay ảnh"),QObject::tr("Không đọc được ảnh hoặc ảnh vượt 32 MB."));return true;
        }
        const auto bytes=file.readAll();file.close();
        if(QMessageBox::question(tab,QObject::tr("Thay ảnh giữ Morph"),
            QObject::tr("Giữ kích thước, vị trí, crop, góc xoay, Morph và Animation. Mọi đối tượng dùng chung ảnh nhúng này (kể cả slide khác) sẽ cùng đổi ảnh. Tiếp tục?"),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return true;
        if(tab->document()!=d||d->currentPart()!=part||(!snapshot&&!d->canSaveImportedPptx()))return true;
        QTemporaryDir output;if(!output.isValid())return true;
        const auto dest=output.filePath(QStringLiteral("picture.pptx"));
        const auto changed=ppttransition::createNativePictureCopy(source,dest,part+1,ids[index],media,bytes,fingerprint);
        if(!changed.ok)QMessageBox::warning(tab,QObject::tr("Thay ảnh giữ Morph"),changed.error);
        else emit tab->applyPresentationRequested(dest,part,3);
        return true;
    }
    if(id==QLatin1String("ppt.nativeGeometryEdit")){
        if(!d||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        d->waitInputIdle();
        if(!d->canSaveImportedPptx()){
            QMessageBox::information(tab,QObject::tr("Vị trí và kích thước giữ Morph"),QObject::tr("Cần bản PPTX chưa chỉnh trực tiếp qua engine. Không xuất lại vì có thể mất Morph."));
            return true;
        }
        const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
        const auto fingerprint=ppttransition::sourceFingerprint(source);
        const int part=d->currentPart();
        QString error;ft::ZipReader zip;
        const auto entries=ppttransition::slideEntries(source,&error);
        QByteArray xml;
        if(fingerprint.isEmpty()||part<0||part>=entries.size()||!zip.open(source,&error)){
            QMessageBox::warning(tab,QObject::tr("Vị trí và kích thước giữ Morph"),QObject::tr("Không đọc được slide gốc."));return true;
        }
        const auto* entry=zip.find(entries[part]);
        if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)){
            QMessageBox::warning(tab,QObject::tr("Vị trí và kích thước giữ Morph"),error);return true;
        }
        QList<ppttransition::NativeGeometry> objects;
        const auto listed=ppttransition::nativeGeometry(xml,&objects);
        if(!listed.ok||objects.isEmpty()){
            QMessageBox::information(tab,QObject::tr("Vị trí và kích thước giữ Morph"),listed.ok?QObject::tr("Không có ảnh, hình hoặc nhóm có tọa độ trực tiếp."):listed.error);return true;
        }
        QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Vị trí và kích thước giữ Morph · Slide %1").arg(part+1));
        auto* root=new QVBoxLayout(&dialog);
        auto* note=new QLabel(QObject::tr("Sửa tọa độ gốc theo cm, kể cả ngoài slide. Giữ nguyên tên, ID và hiệu ứng. Có thể sửa góc xoay; khung xanh là hình học trước khi xoay. Nhóm được di chuyển hoặc đổi kích thước nguyên khối; chưa sửa tọa độ riêng từng hình con, đường nối hoặc bảng."),&dialog);
        note->setWordWrap(true);root->addWidget(note);
        auto* select=new QComboBox(&dialog);
        for(const auto& object:objects)select->addItem(QStringLiteral("%1 (#%2) · %3").arg(object.name).arg(object.shapeId).arg(object.kind==QLatin1String("pic")?QObject::tr("Ảnh"):object.kind==QLatin1String("grpSp")?QObject::tr("Nhóm"):QObject::tr("Hình")));
        select->setPlaceholderText(QObject::tr("Chọn chính xác ảnh hoặc hình cần sửa"));
        const auto selectedBounds=pptintent::graphicBounds(QString::fromStdString(d->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)));
        const int suggested=selectedBounds.isValid()?ppttransition::suggestNativeGeometry(objects,selectedBounds.x(),selectedBounds.y(),selectedBounds.width(),selectedBounds.height()):-1;
        select->setCurrentIndex(suggested);
        if(suggested>=0)note->setText(note->text()+QObject::tr("\nGợi ý từ vùng chọn: %1 (#%2). Kiểm tra lại tên trước khi áp dụng.").arg(objects[suggested].name).arg(objects[suggested].shapeId));
        root->addWidget(select);
        auto* preview=new NativeGeometryPreview(&dialog);
        QSizeF pageEmu;
        QByteArray presentationXml;
        const auto* presEntry=zip.find(QStringLiteral("ppt/presentation.xml"));
        if(presEntry&&zip.read(*presEntry,&presentationXml,&error,32LL*1024*1024))
            pageEmu=slideshow::nativePageEmu(presentationXml);
        long pageW=0,pageH=0;d->documentSize(pageW,pageH);
        QImage thumbnail;
        if(pageW>0&&pageH>0&&pageW<=std::numeric_limits<int>::max()&&pageH<=std::numeric_limits<int>::max()){
            if(!pageEmu.isValid())pageEmu=QSizeF(pageW*635.0,pageH*635.0);
            const auto size=QSize(int(pageW),int(pageH)).scaled(720,405,Qt::KeepAspectRatio);
            if(!size.isEmpty()){
                thumbnail=QImage(size,QImage::Format_ARGB32_Premultiplied);
                if(!thumbnail.isNull()){
                    thumbnail.fill(Qt::white);
                    if(!d->paintPartTile(thumbnail.bits(),part,size.width(),size.height(),0,0,int(pageW),int(pageH)))thumbnail={};
                }
            }
        }
        preview->setSlide(thumbnail,pageEmu);
        preview->setAccessibleName(QObject::tr("Kéo khung vị trí hoặc góc dưới phải để đổi kích thước"));
        auto* previewHint=new QLabel(thumbnail.isNull()?QObject::tr("Không render được ảnh slide; dùng khung tọa độ."):
            QObject::tr("Ảnh nền là slide gốc; kéo khung xanh hoặc góc dưới phải để đặt vị trí mới. Nội dung chỉ đổi khi áp dụng."),&dialog);
        previewHint->setWordWrap(true);root->addWidget(previewHint);root->addWidget(preview,1);
        auto* form=new QFormLayout;
        auto field=[&](const QString& title,bool size){
            auto* spin=new QDoubleSpinBox(&dialog);
            spin->setDecimals(7);spin->setRange(size?0.0000028:-2777.7777778,2777.7777778);
            spin->setKeyboardTracking(false);
            spin->setSingleStep(.1);spin->setSuffix(QStringLiteral(" cm"));form->addRow(title,spin);return spin;
        };
        auto* x=field(QObject::tr("X"),false);auto* y=field(QObject::tr("Y"),false);
        auto* w=field(QObject::tr("Rộng"),true);auto* h=field(QObject::tr("Cao"),true);
        auto* rotation=new QDoubleSpinBox(&dialog);
        rotation->setRange(-360,360);rotation->setDecimals(5);rotation->setSingleStep(5);
        rotation->setKeyboardTracking(false);rotation->setSuffix(QStringLiteral("°"));form->addRow(QObject::tr("Góc xoay"),rotation);
        auto* locked=new QCheckBox(QObject::tr("Khóa tỷ lệ"),&dialog);locked->setChecked(true);form->addRow(locked);
        root->addLayout(form);
        constexpr double emuPerCm=360000.0;
        auto syncPreview=[&](bool reset){
            if(select->currentIndex()<0){preview->clearObject();return;}
            preview->setObject(QRectF(x->value()*emuPerCm,y->value()*emuPerCm,w->value()*emuPerCm,h->value()*emuPerCm),reset);
        };
        auto load=[&](int index){
            if(index<0||index>=objects.size()){preview->clearObject();return;}
            const auto& g=objects[index];const QSignalBlocker bx(x),by(y),bw(w),bh(h),br(rotation);
            x->setValue(g.x/emuPerCm);y->setValue(g.y/emuPerCm);w->setValue(g.w/emuPerCm);h->setValue(g.h/emuPerCm);
            rotation->setValue(g.rotation/60000.0);
            syncPreview(true);
        };
        preview->changed=[&](const QRectF& r){
            const QSignalBlocker bx(x),by(y),bw(w),bh(h);
            x->setValue(r.x()/emuPerCm);y->setValue(r.y()/emuPerCm);w->setValue(r.width()/emuPerCm);h->setValue(r.height()/emuPerCm);
            syncPreview(false);
        };
        QObject::connect(locked,&QCheckBox::toggled,&dialog,[preview](bool on){preview->lockRatio=on;});
        QObject::connect(select,&QComboBox::currentIndexChanged,&dialog,load);
        QObject::connect(w,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&](double value){
            const int i=select->currentIndex();if(!locked->isChecked()||i<0)return;
            const QSignalBlocker b(h);h->setValue(value*double(objects[i].h)/objects[i].w);
        });
        QObject::connect(h,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&](double value){
            const int i=select->currentIndex();if(!locked->isChecked()||i<0)return;
            const QSignalBlocker b(w);w->setValue(value*double(objects[i].w)/objects[i].h);
        });
        for(auto* spin:{x,y,w,h})QObject::connect(spin,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&](double){syncPreview(false);});
        load(select->currentIndex());
        dialog.resize(720,680);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        auto enableFields=[&](int index){
            const bool enabled=index>=0&&index<objects.size();
            for(auto* spin:{x,y,w,h,rotation})spin->setEnabled(enabled);
            locked->setEnabled(enabled);buttons->button(QDialogButtonBox::Ok)->setEnabled(enabled);
        };
        QObject::connect(select,&QComboBox::currentIndexChanged,&dialog,enableFields);
        enableFields(select->currentIndex());
        QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()!=QDialog::Accepted)return true;
        const int i=select->currentIndex();if(i<0||i>=objects.size())return true;
        const auto old=objects[i];auto changed=old;
        auto emu=[&](QDoubleSpinBox* spin,qint64 original){
            // Seven decimals in cm are finer than one EMU; round once.
            return qRound64(spin->value()*emuPerCm);
        };
        changed.x=emu(x,old.x);changed.y=emu(y,old.y);changed.w=emu(w,old.w);changed.h=emu(h,old.h);
        changed.rotation=qRound64(rotation->value()*60000.0);
        if(changed.x==old.x&&changed.y==old.y&&changed.w==old.w&&changed.h==old.h&&changed.rotation==old.rotation)return true;
        if(!d->canSaveImportedPptx()||d->currentPart()!=part){
            QMessageBox::warning(tab,QObject::tr("Vị trí và kích thước giữ Morph"),QObject::tr("Slide đã thay đổi. Chưa áp dụng."));return true;
        }
        QTemporaryDir output;if(!output.isValid()){
            QMessageBox::warning(tab,QObject::tr("Vị trí và kích thước giữ Morph"),QObject::tr("Không tạo được thư mục tạm."));return true;
        }
        const auto dest=output.filePath(QStringLiteral("native-geometry.pptx"));
        const auto result=ppttransition::createNativeGeometryCopy(source,dest,part+1,old,changed,fingerprint);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Vị trí và kích thước giữ Morph"),result.error);
        else emit tab->applyPresentationRequested(dest,part,3);
        return true;
    }
    if(id==QLatin1String("ppt.nativeTextStyle")){
        if(!d||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
            QMessageBox::information(tab,QObject::tr("Định dạng chữ"),QObject::tr("Áp dụng hoặc bỏ bản nháp trước."));return true;
        }
        d->waitInputIdle();
        if(!d->canSaveImportedPptx()){
            QMessageBox::information(tab,QObject::tr("Định dạng chữ"),QObject::tr("Cần PPTX còn nguyên cấu trúc gốc."));return true;
        }
        const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
        const auto fingerprint=ppttransition::sourceFingerprint(source);
        const int part=d->currentPart();
        QString error;ft::ZipReader zip;QByteArray xml;
        QList<ppttransition::NativeTextRun> runs;QList<ppttransition::NativeTextStyle> styles;
        const auto entries=ppttransition::slideEntries(source,&error);
        if(fingerprint.size()!=32||part<0||part>=entries.size()||!zip.open(source,&error))return true;
        const auto* entry=zip.find(entries[part]);
        if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)||
           !ppttransition::nativeTextRuns(xml,&runs).ok||!ppttransition::nativeTextStyles(xml,&styles).ok||
           runs.isEmpty()||runs.size()!=styles.size()){
            QMessageBox::information(tab,QObject::tr("Định dạng chữ"),QObject::tr("Không đọc được đoạn chữ trên slide."));return true;
        }
        QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Định dạng chữ giữ Morph · Slide %1").arg(part+1));
        auto* root=new QVBoxLayout(&dialog);
        auto* note=new QLabel(QObject::tr("Đổi cỡ chữ, đậm và nghiêng của một đoạn chữ; các thuộc tính khác giữ nguyên. Chỉ hỗ trợ đoạn có định dạng trực tiếp."),&dialog);
        note->setWordWrap(true);root->addWidget(note);
        auto* select=new QComboBox(&dialog);
        for(int i=0;i<runs.size();++i)select->addItem(QStringLiteral("%1 (#%2) · %3").arg(runs[i].shapeName).arg(runs[i].shapeId).arg(runs[i].text.left(55)),i);
        root->addWidget(select);
        auto* form=new QFormLayout;
        auto* size=new QDoubleSpinBox(&dialog);size->setRange(0,4000);size->setDecimals(2);size->setSingleStep(1);
        size->setSpecialValueText(QObject::tr("Giữ nguyên"));size->setSuffix(QStringLiteral(" pt"));
        auto* bold=new QComboBox(&dialog);auto* italic=new QComboBox(&dialog);
        bold->addItems({QObject::tr("Giữ nguyên"),QObject::tr("Không đậm"),QObject::tr("Đậm")});
        italic->addItems({QObject::tr("Giữ nguyên"),QObject::tr("Không nghiêng"),QObject::tr("Nghiêng")});
        form->addRow(QObject::tr("Cỡ chữ mới"),size);form->addRow(QObject::tr("Đậm"),bold);form->addRow(QObject::tr("Nghiêng"),italic);
        root->addLayout(form);
        auto* existing=new QLabel(&dialog);existing->setWordWrap(true);root->addWidget(existing);
        auto refresh=[&]{
            const auto s=styles.value(select->currentIndex());
            auto flag=[](int v){return v<0?QObject::tr("kế thừa"):v?QObject::tr("có"):QObject::tr("không");};
            existing->setText(QObject::tr("Gốc: %1 · đậm: %2 · nghiêng: %3").arg(s.size<0?QObject::tr("cỡ kế thừa"):QString::number(s.size/100.0)+QStringLiteral(" pt")).arg(flag(s.bold),flag(s.italic)));
            size->setValue(0);bold->setCurrentIndex(0);italic->setCurrentIndex(0);
        };
        QObject::connect(select,&QComboBox::currentIndexChanged,&dialog,[&](int){refresh();});refresh();
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        dialog.resize(540,270);
        if(dialog.exec()!=QDialog::Accepted)return true;
        const int index=select->currentIndex();
        ppttransition::NativeTextStyle changes{size->value()>0?qRound(size->value()*100):-1,bold->currentIndex()-1,italic->currentIndex()-1};
        if(changes.size>=0&&changes.size<100){QMessageBox::information(tab,QObject::tr("Định dạng chữ"),QObject::tr("Cỡ chữ phải ít nhất 1 pt."));return true;}
        if(changes.size<0&&changes.bold<0&&changes.italic<0)return true;
        if(index<0||index>=runs.size()||d->currentPart()!=part||!d->canSaveImportedPptx())return true;
        QTemporaryDir output;if(!output.isValid())return true;
        const auto dest=output.filePath(QStringLiteral("native-text-style.pptx"));
        const auto result=ppttransition::createNativeTextStyleCopy(source,dest,part+1,index,runs[index],changes,fingerprint);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Định dạng chữ"),result.error);
        else emit tab->applyPresentationRequested(dest,part,0);
        return true;
    }
    if(id==QLatin1String("ppt.nativeTextEdit")||id==QLatin1String("ppt.nativeTextBatchEdit")){
        if(!d||tab->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
            QMessageBox::information(tab,QObject::tr("Bản nháp chưa áp dụng"),QObject::tr("Áp dụng hoặc bỏ bản nháp hiện tại trước khi mở công cụ tìm và thay thế."));return true;
        }
        d->waitInputIdle();
        if(!d->canSaveImportedPptx()){
            QMessageBox::information(tab,QObject::tr("Sửa chữ giữ hiệu ứng"),QObject::tr("Cần mở PPTX chưa thay đổi qua engine. Không xuất lại bản đã chỉnh vì có thể mất Morph."));
            return true;
        }
        const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
        const int part=d->currentPart();
        const auto fingerprint=ppttransition::sourceFingerprint(source);
        QString error;ft::ZipReader zip;
        const auto slides=ppttransition::slideEntries(source,&error);
        QByteArray xml;
        if(fingerprint.isEmpty()||part<0||part>=slides.size()||!zip.open(source,&error)){
            QMessageBox::warning(tab,QObject::tr("Sửa chữ giữ hiệu ứng"),QObject::tr("Không đọc được slide gốc."));return true;
        }
        const auto* entry=zip.find(slides[part]);
        if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)){
            QMessageBox::warning(tab,QObject::tr("Sửa chữ giữ hiệu ứng"),error);return true;
        }
        QList<ppttransition::NativeTextRun> runs;
        const auto listed=ppttransition::nativeTextRuns(xml,&runs);
        if(!listed.ok||runs.isEmpty()){
            QMessageBox::information(tab,QObject::tr("Sửa chữ giữ hiệu ứng"),listed.ok?QObject::tr("Không có đoạn chữ độc lập hỗ trợ trên slide này."):listed.error);return true;
        }
        QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Sửa chữ giữ Morph · Slide %1").arg(part+1));
        auto* root=new QVBoxLayout(&dialog);
        auto* tip=new QLabel(QObject::tr("Sửa chữ trên slide này, giữ định dạng từng đoạn và hiệu ứng Morph/Animation. Tìm nhanh theo nội dung hoặc tên đối tượng."),&dialog);
        tip->setWordWrap(true);root->addWidget(tip);
        auto* search=new QLineEdit(&dialog);
        search->setPlaceholderText(QObject::tr("Tìm nội dung hoặc tên đối tượng…"));
        search->setClearButtonEnabled(true);root->addWidget(search);
        auto* list=new QListWidget(&dialog);
        auto* edit=new QLineEdit(&dialog);edit->setMaxLength(65536);
        edit->setPlaceholderText(QObject::tr("Chọn một đoạn để sửa"));
        auto* filter=new QCheckBox(QObject::tr("Chỉ hiện chữ của đối tượng đang chọn"),&dialog);
        QList<ppttransition::NativeGeometry> objects;
        const auto bounds=pptintent::graphicBounds(QString::fromStdString(d->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)));
        int match=-1;
        if(bounds.isValid()&&ppttransition::nativeGeometry(xml,&objects).ok)
            match=ppttransition::suggestNativeGeometry(objects,bounds.x(),bounds.y(),bounds.width(),bounds.height(),true);
        const unsigned selected=match>=0?objects[match].shapeId:0;
        bool hasSelectedText=false;for(const auto& run:runs)if(selected&&run.shapeId==selected)hasSelectedText=true;
        filter->setEnabled(hasSelectedText);filter->setChecked(hasSelectedText);root->addWidget(filter);
        root->addWidget(list,1);root->addWidget(edit);
        auto* bulk=new QCheckBox(QObject::tr("Tìm và thay thế nhiều đoạn"),&dialog);
        root->addWidget(bulk);
        auto* bulkPanel=new QWidget(&dialog);
        auto* bulkLayout=new QVBoxLayout(bulkPanel);bulkLayout->setContentsMargins(0,0,0,0);
        auto* find=new QLineEdit(bulkPanel);find->setPlaceholderText(QObject::tr("Chữ cần tìm (phân biệt hoa thường)"));
        auto* replace=new QLineEdit(bulkPanel);replace->setPlaceholderText(QObject::tr("Thay bằng (để trống nếu muốn xóa)"));
        find->setMaxLength(65536);replace->setMaxLength(65536);
        auto* stage=new QPushButton(QObject::tr("Thay trong các đoạn đang hiện"),bulkPanel);
        stage->setAutoDefault(false);stage->setEnabled(false);
        auto* bulkHint=new QLabel(QObject::tr("Chỉ thay trong từng đoạn cùng định dạng, không ghép qua ranh giới định dạng. Chưa ghi vào file cho đến khi Áp dụng."),bulkPanel);
        bulkHint->setWordWrap(true);
        bulkLayout->addWidget(find);bulkLayout->addWidget(replace);bulkLayout->addWidget(stage);bulkLayout->addWidget(bulkHint);
        root->addWidget(bulkPanel);bulkPanel->hide();
        QObject::connect(bulk,&QCheckBox::toggled,bulkPanel,&QWidget::setVisible);
        if(id==QLatin1String("ppt.nativeTextBatchEdit"))bulk->setChecked(true);
        auto* count=new QLabel(&dialog);root->addWidget(count);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("Áp dụng"));
        QHash<int,QString> drafts;
        auto updateCount=[&]{
            count->setText(QObject::tr("%1 / %2 đoạn đang hiện · %3 đoạn đã sửa").arg(list->count()).arg(runs.size()).arg(drafts.size()));
            buttons->button(QDialogButtonBox::Ok)->setEnabled(!drafts.isEmpty()&&drafts.size()<=256);
            stage->setEnabled(!find->text().isEmpty()&&list->count()>0&&find->text()!=replace->text());
        };
        auto loadRow=[&](int row){
            const auto* item=row>=0?list->item(row):nullptr;
            const int index=item?item->data(Qt::UserRole).toInt():-1;
            edit->setEnabled(index>=0&&index<runs.size());
            edit->setText(index>=0&&index<runs.size()?drafts.value(index,runs[index].text):QString());
        };
        auto rebuild=[&]{
            const auto* current=list->currentItem();
            const int prior=current?current->data(Qt::UserRole).toInt():-1;
            const auto query=search->text().trimmed();
            const QSignalBlocker b(list);
            list->clear();int retained=-1;
            for(int i=0;i<runs.size();++i){
                const auto& run=runs[i];if(filter->isChecked()&&run.shapeId!=selected)continue;
                const auto value=drafts.value(i,run.text);
                if(!query.isEmpty()&&!value.contains(query,Qt::CaseInsensitive)&&
                   !run.shapeName.contains(query,Qt::CaseInsensitive)&&
                   !run.text.contains(query,Qt::CaseInsensitive))continue;
                auto* item=new QListWidgetItem(QStringLiteral("%1 (#%2) · %3%4").arg(run.shapeName).arg(run.shapeId).arg(value.left(100)).arg(drafts.contains(i)?QStringLiteral(" *"):QString()),list);
                item->setData(Qt::UserRole,i);item->setToolTip(value);
                if(i==prior)retained=list->count()-1;
            }
            list->setCurrentRow(retained>=0?retained:list->count()==1?0:-1);
            loadRow(list->currentRow());updateCount();
        };
        QObject::connect(filter,&QCheckBox::toggled,&dialog,[&](bool){rebuild();});
        QObject::connect(search,&QLineEdit::textChanged,&dialog,[&](const QString&){rebuild();});
        QObject::connect(list,&QListWidget::currentRowChanged,&dialog,loadRow);
        QObject::connect(list,&QListWidget::itemDoubleClicked,&dialog,[&](QListWidgetItem*){edit->setFocus();edit->selectAll();});
        QObject::connect(find,&QLineEdit::textChanged,&dialog,[&](const QString&){updateCount();});
        QObject::connect(replace,&QLineEdit::textChanged,&dialog,[&](const QString&){updateCount();});
        QObject::connect(stage,&QPushButton::clicked,&dialog,[&]{
            const auto needle=find->text(),value=replace->text();
            if(needle.isEmpty()||needle==value)return;
            auto next=drafts;int affected=0;
            for(int row=0;row<list->count();++row){
                const int i=list->item(row)->data(Qt::UserRole).toInt();
                if(i<0||i>=runs.size())return;
                auto text=next.value(i,runs[i].text);
                const auto hits=text.count(needle,Qt::CaseSensitive);
                if(!hits)continue;
                const qint64 length=qint64(text.size())+qint64(hits)*(qint64(value.size())-needle.size());
                if(length>65536){bulkHint->setText(QObject::tr("Đoạn chữ vượt giới hạn. Chưa thay đổi bản nháp."));return;}
                text.replace(needle,value,Qt::CaseSensitive);++affected;
                if(text==runs[i].text)next.remove(i);else next.insert(i,text);
            }
            if(next.size()>256){bulkHint->setText(QObject::tr("Tối đa 256 đoạn mỗi lần. Chưa thay đổi bản nháp."));return;}
            drafts=std::move(next);rebuild();
            bulkHint->setText(QObject::tr("%1 đoạn đã thay trong bản nháp. Kiểm tra trước khi Áp dụng.").arg(affected));
        });
        QObject::connect(edit,&QLineEdit::textEdited,&dialog,[&](const QString& value){
            auto* item=list->currentItem();if(!item)return;
            const int index=item->data(Qt::UserRole).toInt();if(index<0||index>=runs.size())return;
            if(value==runs[index].text)drafts.remove(index);else drafts.insert(index,value);
            item->setText(QStringLiteral("%1 (#%2) · %3%4").arg(runs[index].shapeName).arg(runs[index].shapeId).arg(value.left(100)).arg(drafts.contains(index)?QStringLiteral(" *"):QString()));
            item->setToolTip(value);updateCount();
        });
        rebuild();
        QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        dialog.resize(680,520);
        if(dialog.exec()!=QDialog::Accepted)return true;
        if(drafts.isEmpty()||drafts.size()>256)return true;
        QList<ppttransition::NativeTextEdit> edits;
        for(auto it=drafts.cbegin();it!=drafts.cend();++it)edits.append({it.key(),runs[it.key()],it.value()});
        if(!d->canSaveImportedPptx()||d->currentPart()!=part){
            QMessageBox::warning(tab,QObject::tr("Sửa chữ giữ hiệu ứng"),QObject::tr("Slide đã thay đổi. Chưa áp dụng."));return true;
        }
        QTemporaryDir output;
        if(!output.isValid()){QMessageBox::warning(tab,QObject::tr("Sửa chữ giữ hiệu ứng"),QObject::tr("Không tạo được thư mục tạm."));return true;}
        const auto dest=output.filePath(QStringLiteral("native-text.pptx"));
        const auto result=ppttransition::createNativeTextBatchCopy(source,dest,part+1,edits,fingerprint);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Sửa chữ giữ hiệu ứng"),result.error);
        else emit tab->applyPresentationRequested(dest,part,0);
        return true;
    }
    const bool nativeEditSelected=id.startsWith(QLatin1String("ppt.animationEdit.native."));
    const auto nativeEditParts=id.split(QLatin1Char('.'));
    bool partOk=false,shapeOk=false;
    const int requestedPart=nativeEditSelected&&nativeEditParts.size()==5?nativeEditParts[3].toInt(&partOk):-1;
    const unsigned requestedShape=nativeEditSelected&&nativeEditParts.size()==5?nativeEditParts[4].toUInt(&shapeOk):0;
    if(nativeEditSelected&&(!d||!partOk||!shapeOk||!requestedShape||requestedPart!=d->currentPart()))return true;
    if((nativeEditSelected||id==QLatin1String("ppt.animationEdit"))&&d&&d->canSaveImportedPptx()&&!tab->readOnly()&&!tab->pptMasterMode()&&!tab->pptNotesMode()){
        d->waitInputIdle();
        const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
        const int part=d->currentPart();
        QString error;ft::ZipReader zip;QByteArray xml;
        const auto entries=ppttransition::slideEntries(source,&error);
        QVector<slideshow::PptxEntrance> plans;
        if(part>=0&&part<entries.size()&&zip.open(source,&error)){
            const auto* entry=zip.find(entries[part]);
            QList<ppttransition::AnimationOptions> authorable;
            if(entry&&zip.read(*entry,&xml,&error,32LL*1024*1024)&&slideshow::pptxAutomaticEntrances(xml,&plans)&&
               (nativeEditSelected||!ppttransition::readAnimationSequenceXml(xml,&authorable).ok)){
                const auto fingerprint=ppttransition::sourceFingerprint(source);
                if(fingerprint.isEmpty())return true;
                QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Chỉnh Animation tự chạy · Slide %1").arg(part+1));
                auto* root=new QVBoxLayout(&dialog);
                auto* note=new QLabel(QObject::tr("Chỉnh nhiều hiệu ứng trong một lần. Giữ nguyên đối tượng, kiểu hiệu ứng và Morph. Thời gian tính từ lúc mở slide; độ trễ không thể nhỏ hơn độ trễ nhóm gốc."),&dialog);
                note->setWordWrap(true);root->addWidget(note);
                auto* table=new QTableWidget(int(plans.size()),3,&dialog);
                table->setHorizontalHeaderLabels({QObject::tr("Đối tượng / Animation"),QObject::tr("Bắt đầu (giây)"),QObject::tr("Thời lượng (giây)")});
                table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
                table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
                table->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
                table->verticalHeader()->hide();table->setAlternatingRowColors(true);
                table->setSelectionBehavior(QAbstractItemView::SelectRows);
                table->setSelectionMode(QAbstractItemView::SingleSelection);
                table->setEditTriggers(QAbstractItemView::NoEditTriggers);
                root->addWidget(table,1);
                QList<ppttransition::NativeGeometry> shapes;
                ppttransition::nativeGeometry(xml,&shapes);
                QVector<QDoubleSpinBox*> delays,durations;
                auto secondsField=[&](int minimum,int maximum,int value){
                    auto* spin=new QDoubleSpinBox(table);spin->setDecimals(3);
                    spin->setRange(minimum/1000.0,maximum/1000.0);spin->setSingleStep(.05);
                    spin->setValue(value/1000.0);spin->setKeyboardTracking(false);
                    return spin;
                };
                int initial=nativeEditSelected?-1:0;
                for(int i=0;i<plans.size();++i){
                    const auto& plan=plans[i];QString name;
                    for(const auto& shape:shapes)if(shape.shapeId==plan.shapeId){name=shape.name;break;}
                    if(name.isEmpty())name=QObject::tr("Đối tượng #%1").arg(plan.shapeId);
                    const auto effect=plan.turnAndGrow?QObject::tr("Xoay và phóng to"):plan.plan.kind==slideshow::TransitionKind::Wipe?QObject::tr("Quét"):QObject::tr("Mờ dần");
                    auto* item=new QTableWidgetItem(QStringLiteral("%1 · %2").arg(name,effect));
                    item->setToolTip(item->text());table->setItem(i,0,item);
                    auto* delay=secondsField(plan.baseDelayMs,30000,plan.delayMs);
                    auto* duration=secondsField(100,10000,plan.plan.durationMs);
                    delay->setAccessibleName(QObject::tr("Bắt đầu: %1").arg(name));duration->setAccessibleName(QObject::tr("Thời lượng: %1").arg(name));
                    table->setCellWidget(i,1,delay);table->setCellWidget(i,2,duration);delays.append(delay);durations.append(duration);
                    if(nativeEditSelected&&plan.shapeId==requestedShape)initial=i;
                }
                if(initial<0)return true;
                auto* count=new QLabel(&dialog);root->addWidget(count);
                auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
                auto* apply=buttons->button(QDialogButtonBox::Ok);apply->setText(QObject::tr("Áp dụng"));
                auto* reset=buttons->addButton(QObject::tr("Khôi phục thời gian gốc"),QDialogButtonBox::ResetRole);
                auto collect=[&]{
                    QList<ppttransition::NativeTimingEdit> edits;
                    for(int i=0;i<plans.size();++i){
                        const auto& plan=plans[i];const int delay=qRound(delays[i]->value()*1000.0),duration=qRound(durations[i]->value()*1000.0);
                        if(delay!=plan.delayMs||duration!=plan.plan.durationMs)
                            edits.append({plan.shapeId,plan.delayMs,plan.plan.durationMs,delay,duration});
                    }
                    return edits;
                };
                auto refresh=[&]{
                    const auto edits=collect();int span=0;
                    for(int i=0;i<plans.size();++i)span=qMax(span,qRound((delays[i]->value()+durations[i]->value())*1000.0));
                    count->setText(QObject::tr("%1 hiệu ứng đã sửa · Kết thúc sau %2 giây").arg(edits.size()).arg(span/1000.0,0,'f',2));
                    apply->setEnabled(!edits.isEmpty());reset->setEnabled(!edits.isEmpty());
                };
                for(auto* spin:delays)QObject::connect(spin,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&](double){refresh();});
                for(auto* spin:durations)QObject::connect(spin,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&](double){refresh();});
                QObject::connect(reset,&QPushButton::clicked,&dialog,[&]{
                    for(int i=0;i<plans.size();++i){delays[i]->setValue(plans[i].delayMs/1000.0);durations[i]->setValue(plans[i].plan.durationMs/1000.0);}
                    refresh();
                });
                QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
                QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
                table->selectRow(initial);table->scrollToItem(table->item(initial,0));refresh();dialog.resize(700,420);
                if(dialog.exec()!=QDialog::Accepted)return true;
                const auto edits=collect();if(edits.isEmpty())return true;
                if(!d->canSaveImportedPptx()||d->currentPart()!=part)return true;
                QTemporaryDir temp;if(!temp.isValid())return true;
                const auto dest=temp.filePath(QStringLiteral("native-retiming.pptx"));
                const auto result=ppttransition::createNativeAutomaticTimingBatchCopy(source,dest,part+1,edits,fingerprint);
                if(!result.ok)QMessageBox::warning(tab,QObject::tr("Chỉnh Animation"),result.error);
                else emit tab->applyPresentationRequested(dest,part,0);
                return true;
            }
        }
    }
    if(nativeEditSelected)return true; // Never fall through to an unrelated legacy editor.
    if(id==QLatin1String("ppt.compatibility")){
        // Inspect the exact imported package. Exporting an edited snapshot
        // through Impress can discard Morph and misreport the original file.
        if(!d||!d->importSnapshotCurrent()||d->isNew()){
            QMessageBox::information(tab,QObject::tr("Kiểm tra tương thích PPTX"),
                QObject::tr("Hãy mở lại tệp PPTX đã lưu để kiểm tra chính xác dữ liệu nguồn. Không xuất hoặc ghi đè tài liệu đang chỉnh."));
            return true;
        }
        const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
        if(!source.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)){
            QMessageBox::information(tab,QObject::tr("Kiểm tra tương thích"),QObject::tr("Công cụ này đọc cấu trúc tệp PPTX gốc."));return true;
        }
        QString error;ft::ZipReader zip;
        const auto entries=ppttransition::slideEntries(source,&error);
        if(entries.isEmpty()||entries.size()!=d->partCount()||!zip.open(source,&error)){
            QMessageBox::warning(tab,QObject::tr("Kiểm tra tương thích"),QObject::tr("Không đọc được thứ tự slide: %1").arg(error));return true;
        }
        QPointer<DocumentTab> safeTab(tab);
        QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Kiểm tra tương thích PPTX"));dialog.resize(920,560);
        auto* layout=new QVBoxLayout(&dialog);
        auto* summary=new QLabel(&dialog);summary->setWordWrap(true);layout->addWidget(summary);
        auto* tree=new QTreeWidget(&dialog);
        tree->setHeaderLabels({QObject::tr("Slide"),QObject::tr("Transition"),QObject::tr("Animation tự chạy"),QObject::tr("Ghi chú"),QObject::tr("Font cần kiểm tra")});
        tree->setRootIsDecorated(false);tree->setAlternatingRowColors(true);
        tree->setColumnWidth(0,55);tree->setColumnWidth(1,140);tree->setColumnWidth(2,145);layout->addWidget(tree,1);
        QSet<QString> fonts,embeddedFonts;
        QHash<int,QSet<QString>> fontsBySlide;
        const QString drawing=QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main");
        const QString presentation=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
        int morphCount=0,entranceCount=0,unknownCount=0,unreadable=0;
        auto inspectFonts=[&](const QByteArray& xml,int part){
            QXmlStreamReader r(xml);
            while(!r.atEnd()){
                r.readNext();if(r.isDTD())return false;
                if(!r.isStartElement()||r.namespaceUri()!=drawing)continue;
                const auto font=r.attributes().value(QLatin1String("typeface")).toString().trimmed();
                if(!font.isEmpty()&&!font.startsWith(QLatin1Char('+'))&&font.size()<256){fonts.insert(font);fontsBySlide[part].insert(font);}
            }
            return !r.hasError();
        };
        for(int i=0;i<entries.size();++i){
            const auto* entry=zip.find(entries[i]);QByteArray xml;
            auto* item=new QTreeWidgetItem(tree);item->setText(0,QString::number(i+1));
            item->setData(0,Qt::UserRole,i);
            item->setData(1,Qt::UserRole,false);
            if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)){
                item->setText(3,QObject::tr("Không đọc được XML"));item->setText(4,QObject::tr("Chưa xác minh"));++unreadable;continue;
            }
            const auto timing=slideshow::nativeSlideTiming(xml);
            if(timing.morphMs>0){
                item->setText(1,QObject::tr("Morph · %1 ms").arg(timing.morphMs));++morphCount;
                item->setData(1,Qt::UserRole,true);
            }else item->setText(1,QObject::tr("Không phải Morph"));
            QVector<slideshow::PptxEntrance> effects;
            if(slideshow::pptxAutomaticEntrances(xml,&effects)){
                item->setText(2,QString::number(effects.size()));entranceCount+=int(effects.size());
            }else{
                bool hasTiming=false;
                QXmlStreamReader r(xml);int depth=0;
                while(!r.atEnd()){
                    r.readNext();if(r.isDTD())break;
                    if(r.isStartElement()){
                        ++depth;if(depth==2&&r.namespaceUri()==presentation&&r.name()==QLatin1String("timing"))hasTiming=true;
                    }else if(r.isEndElement())--depth;
                }
                item->setText(2,hasTiming?QObject::tr("Cần kiểm tra"):QStringLiteral("0"));
                if(hasTiming)++unknownCount;
            }
            QStringList notes;
            if(timing.advanceMs>=0)notes<<QObject::tr("Tự chuyển: %1 ms").arg(timing.advanceMs);
            if(timing.morphMs>0)notes<<QObject::tr("Cần xem trước Morph thực tế");
            if(!inspectFonts(xml,i)){notes<<QObject::tr("Font: chưa đọc đủ");item->setText(4,QObject::tr("Chưa xác minh"));++unreadable;}
            item->setText(3,notes.join(QStringLiteral(" · ")));
        }
        // Detect declared embedded font families without exporting or installing them.
        if(const auto* entry=zip.find(QStringLiteral("ppt/presentation.xml"))){
            QByteArray xml;
            if(zip.read(*entry,&xml,&error,4LL*1024*1024)){
                QXmlStreamReader r(xml);int depth=0,embedded=0;
                while(!r.atEnd()){
                    r.readNext();if(r.isDTD())break;
                    if(r.isStartElement()){
                        ++depth;
                        if(r.namespaceUri()==presentation&&r.name()==QLatin1String("embeddedFontLst"))embedded=depth;
                        if(embedded&&r.namespaceUri()==presentation&&r.name()==QLatin1String("font"))
                            embeddedFonts.insert(r.attributes().value(QLatin1String("typeface")).toString().toCaseFolded());
                    }else if(r.isEndElement()){if(depth==embedded)embedded=0;--depth;}
                }
            }
        }
        QSet<QString> installed;
        for(const auto& family:QFontDatabase::families())installed.insert(family.toCaseFolded());
        QStringList missing,embeddedOnly;
        for(const auto& font:fonts){
            if(installed.contains(font.toCaseFolded()))continue;
            if(embeddedFonts.contains(font.toCaseFolded()))embeddedOnly<<font;else missing<<font;
        }
        missing.sort(Qt::CaseInsensitive);embeddedOnly.sort(Qt::CaseInsensitive);
        QStringList slideFontReport;int affectedSlides=0;
        for(int i=0;i<entries.size();++i){
            auto* item=tree->topLevelItem(i);if(!item)continue;
            QStringList absent,embedded;
            for(const auto& family:fontsBySlide.value(i)){
                const auto key=family.toCaseFolded();if(installed.contains(key))continue;
                if(embeddedFonts.contains(key))embedded<<family;else absent<<family;
            }
            absent.sort(Qt::CaseInsensitive);embedded.sort(Qt::CaseInsensitive);
            QStringList issues;
            if(!absent.isEmpty())issues<<QObject::tr("Thiếu: %1").arg(absent.join(QStringLiteral(", ")));
            if(!embedded.isEmpty())issues<<QObject::tr("Chỉ nhúng: %1").arg(embedded.join(QStringLiteral(", ")));
            if(!issues.isEmpty()){++affectedSlides;slideFontReport<<QObject::tr("Slide %1: %2").arg(i+1).arg(issues.join(QStringLiteral(" · ")));}
            if(!item->text(4).isEmpty())issues.prepend(item->text(4));
            const auto detail=issues.isEmpty()?QObject::tr("Không phát hiện thiếu"):issues.join(QStringLiteral(" · "));
            item->setText(4,detail);item->setToolTip(4,detail);
        }
        auto* fontReport=new QLabel(&dialog);fontReport->setWordWrap(true);fontReport->setTextInteractionFlags(Qt::TextSelectableByMouse);
        QString fontText=missing.isEmpty()?QObject::tr("Không phát hiện font trực tiếp còn thiếu."):
            QObject::tr("Font không có trên máy và không khai báo nhúng: %1").arg(missing.join(QStringLiteral(", ")));
        if(!embeddedOnly.isEmpty())fontText+=QObject::tr("\nFont chỉ có khai báo nhúng (cần kiểm tra render): %1").arg(embeddedOnly.join(QStringLiteral(", ")));
        fontText+=QObject::tr("\n%1/%2 slide có font trực tiếp cần kiểm tra. Không tự đổi font hoặc cài font. Chưa kiểm tra font kế thừa từ theme/master hay độ giống từng pixel.").arg(affectedSlides).arg(entries.size());
        fontReport->setTextFormat(Qt::PlainText);fontReport->setText(fontText);layout->addWidget(fontReport);
        summary->setText(QObject::tr("%1 slide · %2 Morph · %3 Animation tự chạy đọc được · %4 slide có timing cần kiểm tra · %5 lỗi đọc. Đây là kiểm tra cấu trúc, không phải kết quả nghiệm thu trình chiếu.")
                         .arg(entries.size()).arg(morphCount).arg(entranceCount).arg(unknownCount).arg(unreadable));
        auto* previewNote=new QLabel(QObject::tr("Chọn một slide để xem thử ngay. Với Morph, chọn Xem chuyển cảnh để bắt đầu từ slide trước."),&dialog);
        previewNote->setWordWrap(true);layout->addWidget(previewNote);
        auto* close=new QDialogButtonBox(QDialogButtonBox::Close,&dialog);
        auto* preview=close->addButton(QObject::tr("Xem slide"),QDialogButtonBox::ActionRole);
        auto* morphPreview=close->addButton(QObject::tr("Xem chuyển cảnh"),QDialogButtonBox::ActionRole);
        auto* copyFonts=close->addButton(QObject::tr("Sao chép báo cáo font"),QDialogButtonBox::ActionRole);
        QObject::connect(copyFonts,&QPushButton::clicked,&dialog,[&]{
            QApplication::clipboard()->setText(fontText+QStringLiteral("\n\n")+slideFontReport.join(QLatin1Char('\n')));
        });
        layout->addWidget(close);
        int previewPart=-1;bool beforeMorph=false;
        auto updatePreview=[&]{
            auto* item=tree->currentItem();
            preview->setEnabled(item!=nullptr);
            morphPreview->setEnabled(item&&item->data(1,Qt::UserRole).toBool()&&item->data(0,Qt::UserRole).toInt()>0);
        };
        auto selectPreview=[&](bool transition){
            auto* item=tree->currentItem();if(!item)return;
            previewPart=item->data(0,Qt::UserRole).toInt();
            beforeMorph=transition;dialog.accept();
        };
        QObject::connect(tree,&QTreeWidget::currentItemChanged,&dialog,[&](QTreeWidgetItem*,QTreeWidgetItem*){updatePreview();});
        QObject::connect(tree,&QTreeWidget::itemDoubleClicked,&dialog,[&](QTreeWidgetItem*,int){selectPreview(false);});
        QObject::connect(preview,&QPushButton::clicked,&dialog,[&]{selectPreview(false);});
        QObject::connect(morphPreview,&QPushButton::clicked,&dialog,[&]{selectPreview(true);});
        QObject::connect(close,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        tree->setCurrentItem(tree->topLevelItem(qBound(0,d->currentPart(),int(entries.size())-1)));
        updatePreview();
        if(dialog.exec()!=QDialog::Accepted||!safeTab||safeTab->document()!=d||!d->importSnapshotCurrent()||
           previewPart<0||previewPart>=d->partCount())return true;
        if(safeTab->pptMasterMode())safeTab->setPptMasterMode(false);
        safeTab->setPptNotesMode(false);d->waitInputIdle();
        int start=previewPart;
        if(beforeMorph){
            const QRegularExpression hidden(QStringLiteral("\\\"visible\\\"\\s*:\\s*\\\"?0"));
            do{--start;}while(start>=0&&QString::fromStdString(d->partInfo(start)).contains(hidden));
            if(start<0)return true;
        }
        if(launchNativePptx(safeTab.data(),d,start,false,nullptr,beforeMorph?previewPart:-1,beforeMorph))return true;
        launchCompatiblePpt(safeTab.data(),d,start,false,nullptr,0,slideshow::SignatureStyle::Native,beforeMorph?previewPart:-1);
        return true;
    }
    if(id==QLatin1String("ppt.transitionPane")){tab->showPptIntent(2);return true;}
    if(id==QLatin1String("ppt.animationPane")){tab->showAnimationPane(true);return true;}
    const bool animationQuick=id.startsWith(QLatin1String("ppt.animation"));
    const bool transitionQuick=id.startsWith(QLatin1String("ppt.transition"));
    if(id==QLatin1String("ppt.masterView")){
        tab->setPptMasterMode(true);return true;
    }
    if(id==QLatin1String("ppt.masterClose")||(id==QLatin1String("ppt.normal")&&tab->pptMasterMode())){
        tab->setPptMasterMode(false);return true;
    }
    if(tab->pptMasterMode()&&(id==QLatin1String("ppt.show")||id==QLatin1String("ppt.showHere")||
       id==QLatin1String("ppt.preview")||id==QLatin1String("ppt.showTimed")||id==QLatin1String("ppt.showSignature")||id==QLatin1String("ppt.deleteSlide")||
       id==QLatin1String("ppt.notes")||id==QLatin1String("ppt.goto")||animationQuick||transitionQuick||
       id==QLatin1String("ppt.clearAnimationCopy")||id==QLatin1String("ppt.transitionNote")||id==QLatin1String("ppt.masterBackground"))){
        QMessageBox::information(tab,QObject::tr("Slide Master"),QObject::tr("Chọn Trang chiếu để dùng thao tác này."));return true;
    }
    if (id == QLatin1String("ppt.show") || id == QLatin1String("ppt.showHere") || id == QLatin1String("ppt.preview") || id == QLatin1String("ppt.showTimed") || id == QLatin1String("ppt.showSignature")) {
        const bool fullscreen=id!=QLatin1String("ppt.preview");
        QPointer<DocumentTab> safeTab(tab);
        int intervalMs=0;
        auto signature=slideshow::SignatureStyle::Native;
        bool signatureFromStart=false;
        if(id==QLatin1String("ppt.showSignature")){
            // Choose and watch the same renderer used by the actual slideshow.
            // The small illustrative frames are independent of the document.
            QDialog gallery(tab);
            gallery.setWindowTitle(QObject::tr("Hiệu ứng độc quyền"));
            gallery.resize(700,390);
            auto* root=new QVBoxLayout(&gallery);
            auto* title=new QLabel(QObject::tr("Chọn phong cách trình chiếu"),&gallery);
            QFont heading=title->font();heading.setBold(true);heading.setPointSize(heading.pointSize()+3);title->setFont(heading);
            root->addWidget(title);
            auto* intro=new QLabel(QObject::tr("Xem thử trước khi chọn. Hiệu ứng áp dụng cho buổi trình chiếu này, không sửa tệp PPTX."),&gallery);
            intro->setWordWrap(true);root->addWidget(intro);
            struct Choice {slideshow::SignatureStyle style;QString name;QString description;};
            const Choice styles[]{
                {slideshow::SignatureStyle::SilkWave,QObject::tr("Silk · Sóng lụa"),QObject::tr("Dải lụa đan xen, nhẹ nhàng và thanh lịch.")},
                {slideshow::SignatureStyle::PrismTiles,QObject::tr("Prism · Ô lật ánh sáng"),QObject::tr("Các ô hình lật theo đường chéo, tạo chiều sâu.")},
                {slideshow::SignatureStyle::FocusLens,QObject::tr("Focus · Ống kính"),QObject::tr("Mở khẩu độ kết hợp zoom điện ảnh.")},
                {slideshow::SignatureStyle::InkBloom,QObject::tr("Ink · Mực loang"),QObject::tr("Mảng mực lan dần, phù hợp nghệ thuật và lịch sử.")},
                {slideshow::SignatureStyle::HologramScan,QObject::tr("Hologram · Ánh sáng ảo"),QObject::tr("Quét ánh sáng xanh mềm, phù hợp khoa học và công nghệ.")}
            };
            auto* row=new QHBoxLayout;
            auto* choices=new QListWidget(&gallery);
            choices->setAccessibleName(QObject::tr("Danh sách hiệu ứng độc quyền"));
            choices->setMinimumWidth(200);
            for(const auto& style:styles){
                auto* item=new QListWidgetItem(style.name,choices);
                item->setData(Qt::UserRole,int(style.style));item->setToolTip(style.description);
                item->setSizeHint(QSize(180,40));
            }
            row->addWidget(choices,2);
            auto* previewColumn=new QVBoxLayout;
            auto* preview=new QLabel(&gallery);preview->setAlignment(Qt::AlignCenter);
            preview->setAccessibleName(QObject::tr("Xem thử hiệu ứng trên slide minh họa"));
            preview->setMinimumSize(320,180);
            preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
            previewColumn->addWidget(preview,1);
            auto* description=new QLabel(&gallery);description->setWordWrap(true);
            previewColumn->addWidget(description);
            auto* replay=new QPushButton(QObject::tr("▶ Xem lại"),&gallery);
            auto* previewNote=new QLabel(QObject::tr("Slide minh họa · không phải tài liệu của bạn"),&gallery);
            previewColumn->addWidget(previewNote);previewColumn->addWidget(replay);
            row->addLayout(previewColumn,3);root->addLayout(row,1);
            auto* options=new QCheckBox(QObject::tr("Bắt đầu từ slide đầu tiên"),&gallery);
            root->addWidget(options);
            auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&gallery);
            buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("Trình chiếu"));
            buttons->button(QDialogButtonBox::Cancel)->setText(QObject::tr("Hủy"));
            root->addWidget(buttons);
            auto sample=[](bool second){
                QImage img(400,225,QImage::Format_ARGB32_Premultiplied);
                img.fill(second?QColor("#134E4A"):QColor("#172554"));
                QPainter painter(&img);painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(Qt::NoPen);painter.setBrush(second?QColor("#5EEAD4"):QColor("#A5B4FC"));
                painter.drawEllipse(QRectF(262,34,110,110));
                painter.setBrush(second?QColor("#0F766E"):QColor("#4338CA"));
                painter.drawRoundedRect(QRectF(238,112,144,86),12,12);
                painter.setPen(Qt::white);QFont font=painter.font();font.setPixelSize(27);font.setBold(true);painter.setFont(font);
                painter.drawText(QRectF(26,46,210,90),Qt::AlignLeft|Qt::AlignVCenter|Qt::TextWordWrap,
                    second?QObject::tr("Ý tưởng mới"):QObject::tr("Khám phá"));
                font.setPixelSize(13);font.setBold(false);painter.setFont(font);
                painter.drawText(QRectF(27,145,202,42),Qt::AlignLeft|Qt::TextWordWrap,QObject::tr("Một bài thuyết trình sáng tạo"));
                painter.end();return img;
            };
            const auto before=sample(false),after=sample(true);
            QElapsedTimer clock;QTimer timer;timer.setInterval(20);
            auto draw=[&](qreal progress){
                const auto chosen=static_cast<slideshow::SignatureStyle>(choices->currentItem()->data(Qt::UserRole).toInt());
                QImage frame(before.size(),QImage::Format_ARGB32_Premultiplied);frame.fill(Qt::black);
                QPainter painter(&frame);painter.setRenderHint(QPainter::SmoothPixmapTransform);
                slideshow::paintTransition(painter,QRectF(frame.rect()),before,after,slideshow::signaturePlan(chosen),progress);
                painter.end();preview->setPixmap(QPixmap::fromImage(frame).scaled(preview->size(),Qt::KeepAspectRatio,Qt::SmoothTransformation));
            };
            auto play=[&]{
                const int selected=choices->currentRow();if(selected<0||selected>=5)return;
                description->setText(styles[selected].description);
                clock.start();draw(0);timer.start();
            };
            QObject::connect(&timer,&QTimer::timeout,&gallery,[&]{
                if(!choices->currentItem()){timer.stop();return;}
                const auto plan=slideshow::signaturePlan(static_cast<slideshow::SignatureStyle>(choices->currentItem()->data(Qt::UserRole).toInt()));
                const qreal progress=qMin(qreal(1),qreal(clock.elapsed())/qMax(1,plan.durationMs));
                draw(progress);if(progress>=1)timer.stop();
            });
            QObject::connect(choices,&QListWidget::currentRowChanged,&gallery,[&](int){play();});
            QObject::connect(replay,&QPushButton::clicked,&gallery,play);
            QObject::connect(buttons,&QDialogButtonBox::accepted,&gallery,&QDialog::accept);
            QObject::connect(buttons,&QDialogButtonBox::rejected,&gallery,&QDialog::reject);
            choices->setCurrentRow(0);
            if(gallery.exec()!=QDialog::Accepted||!safeTab||safeTab->document()!=d||!choices->currentItem())return true;
            timer.stop();
            signature=static_cast<slideshow::SignatureStyle>(choices->currentItem()->data(Qt::UserRole).toInt());
            signatureFromStart=options->isChecked();
        }
        if(id==QLatin1String("ppt.showTimed")){
            bool ok=false;
            const int seconds=QInputDialog::getInt(tab,QObject::tr("Tự chuyển slide"),
                QObject::tr("Số giây mỗi slide (không đổi thời gian trong PPTX). T: tạm dừng/tiếp tục, B/W: màn trống, Esc: thoát. Dừng ở slide cuối."),
                5,1,600,1,&ok);
            if(!ok||!safeTab||safeTab->document()!=d)return true;
            intervalMs=seconds*1000;
        }
        QPointer<QScreen> screen=safeTab->screen();
        const auto screens=QGuiApplication::screens();
        if(fullscreen && screens.size()>1) {
            QStringList labels;
            QList<QPointer<QScreen>> candidates;
            int selected=0;
            for(auto* s:screens) {
                if(s==screen.data()) selected=int(labels.size());
                labels.append(QObject::tr("%1. %2 (%3 × %4)").arg(labels.size()+1).arg(s->name())
                    .arg(s->geometry().width()).arg(s->geometry().height()));
                candidates.append(QPointer<QScreen>(s));
            }
            bool ok=false;
            const QString picked=QInputDialog::getItem(tab,QObject::tr("Màn hình trình chiếu"),
                QObject::tr("Chọn màn hình hoặc máy chiếu:"),labels,selected,false,&ok);
            if(!ok || !safeTab || safeTab->document()!=d) return true;
            const int idx=labels.indexOf(picked);
            if(idx<0 || !candidates[idx]) {
                QMessageBox::warning(safeTab.data(),QObject::tr("Trình chiếu"),QObject::tr("Màn hình đã ngắt kết nối. Hãy chọn lại."));
                return true;
            }
            screen=candidates[idx];
        }
        if(!safeTab || safeTab->document()!=d) return true;
        safeTab->setPptNotesMode(false);
        d->waitInputIdle();
        const int start=(id==QLatin1String("ppt.show")||id==QLatin1String("ppt.showTimed")||signatureFromStart)?0:d->currentPart();
        if(launchNativePptx(safeTab.data(),d,start,fullscreen,screen.data(),-1,true,intervalMs,signature))return true;
        launchCompatiblePpt(safeTab.data(),d,start,fullscreen,screen.data(),intervalMs,signature);
    } else if (id == QLatin1String("ppt.notes") || id == QLatin1String("ppt.normal")) {
        tab->setPptNotesMode(id == QLatin1String("ppt.notes"));
    } else if (id == QLatin1String("ppt.deleteSlide")) {
        if (tab->readOnly()) return true;
        tab->setPptNotesMode(false);
        const PptEditTarget target(tab);
        if (target.count<=1) {
            QMessageBox::information(tab,QObject::tr("Xóa slide"),QObject::tr("Không thể xóa slide duy nhất."));
            return true;
        }
        if(target.part<0||target.part>=target.count)return true;
        const auto hash=d->partHash(target.part);
        const auto info=d->partInfo(target.part);
        if(hash.empty() || info.empty()){
            QMessageBox::warning(tab,QObject::tr("Xóa slide"),QObject::tr("Engine chưa cung cấp đủ thông tin nhận diện slide. Chưa xóa để tránh nhầm dữ liệu."));
            return true;
        }
        if(QMessageBox::question(tab,QObject::tr("Xóa slide"),
            QObject::tr("Xóa slide %1/%2 (%3), gồm toàn bộ đối tượng và ghi chú của slide này?").arg(target.part+1).arg(target.count).arg(qs(target.name)),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return true;
        if(!target.verify(false))return true;
        if(d->partHash(target.part)!=hash||d->partInfo(target.part)!=info){
            QMessageBox::warning(target.tab.data(),QObject::tr("Xóa slide"),QObject::tr("Slide đã thay đổi. Chưa xóa."));
            return true;
        }
        d->command(".uno:DeletePage");
        d->waitInputIdle();
        if(target.tab&&target.tab->document()==d&&target.tab->view())target.tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.fontName")) {
        if(d->readOnly())return true;
        const PptEditTarget target(tab);
        if(target.selected.empty()){
            QMessageBox::information(tab,QObject::tr("Text"),QObject::tr("Bôi đen chữ cần đổi phông trước."));
            return true;
        }
        const auto fonts=tab->documentFontFamilies();
        if(fonts.isEmpty()){
            QMessageBox::information(tab,QObject::tr("Phông chữ"),QObject::tr("Engine chưa cung cấp danh sách phông."));
            return true;
        }
        bool ok=false;
        const auto family=QInputDialog::getItem(tab,QObject::tr("Phông chữ"),QObject::tr("Phông có trong engine"),fonts,0,false,&ok);
        if(ok&&fonts.contains(family)&&target.verify(true)){
            const auto command=dung::word::fontName(ss(family));
            d->command(command.first,command.second);
        }
        if(target.tab&&target.tab->view())target.tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.fontSize")) {
        if (d->readOnly()) return true;
        const PptEditTarget target(tab);
        bool ok = false;
        const double size = QInputDialog::getDouble(tab, QObject::tr("Cỡ chữ"), QObject::tr("Điểm (pt):"), 24, 1, 400, 1, &ok);
        if (ok && target.verify(true)) { const auto cmd = dung::word::fontSize(size); d->command(cmd.first, cmd.second); }
        if (target.tab && target.tab->view()) target.tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.textColor")) {
        if (d->readOnly()) return true;
        const PptEditTarget target(tab);
        const auto color = QColorDialog::getColor(Qt::black, tab, QObject::tr("Màu chữ"));
        if (color.isValid() && target.verify(true)) {
            const auto cmd = dung::word::fontColor(color.rgb() & 0x00FFFFFFu);
            d->command(cmd.first, cmd.second);
        }
        if (target.tab && target.tab->view()) target.tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.goto")) {
        d->waitInputIdle();
        QPointer<DocumentTab> safeTab(tab);
        const int n = d->partCount();
        if (n < 1) return true;
        bool ok = false;
        const int page = QInputDialog::getInt(tab, QObject::tr("Đến trang chiếu"), QObject::tr("Trang:"), d->currentPart() + 1, 1, n, 1, &ok);
        if (!ok||!safeTab||safeTab->document()!=d)return true;
        d->waitInputIdle();
        if(d->partCount()!=n){
            QMessageBox::warning(safeTab.data(),QObject::tr("Đến trang chiếu"),QObject::tr("Số slide đã thay đổi. Hãy chọn lại."));
            return true;
        }
        safeTab->stepPart(page - 1 - d->currentPart());
    } else if (id == QLatin1String("ppt.rotateObject")) {
        if(d->readOnly()||tab->pptNotesMode())return true;
        const PptEditTarget target(tab);
        static const QRegularExpression rect(QStringLiteral("^\\s*(-?\\d+)\\s*,\\s*(-?\\d+)\\s*,\\s*([1-9]\\d*)\\s*,\\s*([1-9]\\d*)(?:\\s*,|\\s*$)"));
        const auto bounds=rect.match(QString::fromStdString(target.graphic));
        bool xok=false,yok=false,wok=false,hok=false;
        const int x=bounds.captured(1).toInt(&xok),y=bounds.captured(2).toInt(&yok),
                  w=bounds.captured(3).toInt(&wok),h=bounds.captured(4).toInt(&hok);
        if(!bounds.hasMatch()||!xok||!yok||!wok||!hok||qAbs(qint64(x))>100000||qAbs(qint64(y))>100000||w>100000||h>100000||!target.selected.empty()){
            QMessageBox::information(tab,QObject::tr("Xoay đối tượng"),QObject::tr("Chọn hình hoặc ảnh, không sửa chữ."));
            return true;
        }
        bool ok=false;
        const double degrees=QInputDialog::getDouble(tab,QObject::tr("Xoay đối tượng"),
            QObject::tr("Góc xoay tương đối quanh tâm vùng chọn (độ; dương = ngược chiều kim đồng hồ)"),90,-360,360,2,&ok);
        if(!ok||!target.verify(true)||qAbs(degrees)<0.005)return true;
        // LibreOffice SetGeoAttrToMarked reads BOTH pivot items whenever the angle changes.
        // LOK graphic bounds and transform arguments are in twips.
        d->command(".uno:TransformDialog",dung::word::join({
            dung::word::argLong("TransformRotationDeltaAngle",qRound(degrees*100)),
            dung::word::argLong("TransformRotationX",x+w/2),
            dung::word::argLong("TransformRotationY",y+h/2)}));
        d->waitInputIdle();
        if(target.tab&&target.tab->document()==d&&target.tab->view())target.tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.resizeObject")) {
        if(d->readOnly()||tab->pptNotesMode())return true;
        // Only the native graphic-selection bounds are used; never infer size
        // from the canvas zoom or from an unrelated text selection.
        const PptEditTarget target(tab);
        static const QRegularExpression rect(QStringLiteral("^\\s*-?\\d+\\s*,\\s*-?\\d+\\s*,\\s*([1-9]\\d*)\\s*,\\s*([1-9]\\d*)(?:\\s*,|\\s*$)"));
        const auto bounds=rect.match(QString::fromStdString(target.graphic));
        bool wOk=false,hOk=false;
        const int w=bounds.captured(1).toInt(&wOk),h=bounds.captured(2).toInt(&hOk);
        if(!bounds.hasMatch()||!wOk||!hOk||w>100000||h>100000||!target.selected.empty()){
            QMessageBox::information(tab,QObject::tr("Đổi kích thước"),QObject::tr("Chọn hình hoặc ảnh trên slide, không ở chế độ sửa chữ."));
            return true;
        }
        QDialog dlg(tab);
        dlg.setWindowTitle(QObject::tr("Đổi kích thước đối tượng"));
        auto* layout=new QVBoxLayout(&dlg);
        auto* form=new QFormLayout;
        auto* width=new QDoubleSpinBox(&dlg);
        auto* height=new QDoubleSpinBox(&dlg);
        for(auto* field:{width,height}){
            field->setRange(0.1,100.0);field->setDecimals(2);field->setSuffix(QObject::tr(" cm"));
        }
        width->setValue(w*2.54/1440.0);height->setValue(h*2.54/1440.0);
        auto* lock=new QCheckBox(QObject::tr("Giữ tỷ lệ vùng chọn"),&dlg);lock->setChecked(true);
        form->addRow(QObject::tr("Rộng:"),width);form->addRow(QObject::tr("Cao:"),height);
        layout->addLayout(form);layout->addWidget(lock);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);
        layout->addWidget(buttons);
        QObject::connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
        QObject::connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
        QObject::connect(width,&QDoubleSpinBox::valueChanged,&dlg,[&](double v){
            if(lock->isChecked()){QSignalBlocker b(height);height->setValue(v*double(h)/w);}
        });
        QObject::connect(height,&QDoubleSpinBox::valueChanged,&dlg,[&](double v){
            if(lock->isChecked()){QSignalBlocker b(width);width->setValue(v*double(w)/h);}
        });
        if(w*2.54/1440.0>100.0||h*2.54/1440.0>100.0)return true;
        if(dlg.exec()!=QDialog::Accepted||!target.verify(true)||tab->pptNotesMode())return true;
        const int newW=qRound(width->value()*1440.0/2.54),newH=qRound(height->value()*1440.0/2.54);
        if(lock->isChecked()&&qAbs(double(newW)/w-double(newH)/h)>0.01){
            QMessageBox::warning(tab,QObject::tr("Đổi kích thước"),QObject::tr("Kích thước vượt giới hạn giữ tỷ lệ. Chưa sửa tài liệu."));
            return true;
        }
        if(qAbs(newW-w)<=3&&qAbs(newH-h)<=3)return true;
        // LOK converts the transform dimensions from twips into engine units.
        d->command(".uno:TransformDialog",dung::word::join({
            dung::word::argLong("TransformWidth",newW),dung::word::argLong("TransformHeight",newH)}));
        d->waitInputIdle();tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.alignObjects")) {
        if(d->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        bool morph=false;
        for(const auto& risk:d->featureLoss())if(risk.id=="pptx-morph")morph=true;
        if(morph){
            if(tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts()){
                QMessageBox::information(tab,QObject::tr("Căn đối tượng"),QObject::tr("Áp dụng hoặc bỏ bản nháp đang chỉnh trước."));return true;
            }
            d->waitInputIdle();
            if(!d->canSaveImportedPptx()){
                QMessageBox::warning(tab,QObject::tr("Căn đối tượng"),QObject::tr("Không thể bảo toàn Morph khi bản nguồn đã thay đổi."));return true;
            }
            const int part=d->currentPart();
            const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
            const auto fingerprint=ppttransition::sourceFingerprint(source);
            QString error;ft::ZipReader zip;QByteArray xml;QList<ppttransition::NativeGeometry> objects;
            const auto slides=ppttransition::slideEntries(source,&error);
            if(fingerprint.size()!=32||part<0||part>=slides.size()||!zip.open(source,&error)){
                QMessageBox::warning(tab,QObject::tr("Căn đối tượng"),QObject::tr("Không đọc được PPTX gốc."));return true;
            }
            const auto* entry=zip.find(slides[part]);
            if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)||!ppttransition::nativeGeometry(xml,&objects).ok){
                QMessageBox::warning(tab,QObject::tr("Căn đối tượng"),QObject::tr("Không xác minh được đối tượng slide."));return true;
            }
            QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Căn chỉnh giữ Morph · Slide %1").arg(part+1));
            auto* layout=new QVBoxLayout(&dialog);
            auto* note=new QLabel(QObject::tr("Tích chọn ít nhất 2 đối tượng. Căn theo khung bao chung, không thay đổi kích thước, thứ tự lớp hoặc Animation. Đối tượng xoay chưa hỗ trợ."),&dialog);
            note->setWordWrap(true);layout->addWidget(note);
            auto* list=new QListWidget(&dialog);
            for(int i=0;i<objects.size();++i){
                const auto& g=objects[i];
                auto* row=new QListWidgetItem(QStringLiteral("%1 (#%2)").arg(g.name).arg(g.shapeId),list);
                row->setData(Qt::UserRole,i);
                row->setFlags(row->flags()|Qt::ItemIsUserCheckable);
                row->setCheckState(Qt::Unchecked);
                if(g.rotation%21600000!=0)row->setFlags(row->flags()&~Qt::ItemIsEnabled);
            }
            layout->addWidget(list,1);
            auto* mode=new QComboBox(&dialog);
            mode->addItems({QObject::tr("Trái"),QObject::tr("Giữa ngang"),QObject::tr("Phải"),
                QObject::tr("Trên"),QObject::tr("Giữa dọc"),QObject::tr("Dưới")});
            layout->addWidget(mode);
            auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);layout->addWidget(buttons);
            auto selected=[&]{
                QList<ppttransition::NativeGeometry> result;
                for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)
                    result.append(objects[list->item(i)->data(Qt::UserRole).toInt()]);
                return result;
            };
            buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
            QObject::connect(list,&QListWidget::itemChanged,&dialog,[&](QListWidgetItem*){
                const int n=selected().size();buttons->button(QDialogButtonBox::Ok)->setEnabled(n>=2&&n<=32);
            });
            QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
            QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            dialog.resize(460,500);
            if(dialog.exec()!=QDialog::Accepted)return true;
            if(d->currentPart()!=part||!d->canSaveImportedPptx())return true;
            QList<ppttransition::NativeGeometryEdit> edits;
            const auto plan=ppttransition::planNativeAlignment(selected(),static_cast<ppttransition::NativeAlignment>(mode->currentIndex()),&edits);
            if(!plan.ok){QMessageBox::warning(tab,QObject::tr("Căn đối tượng"),plan.error);return true;}
            if(edits.isEmpty())return true;
            QTemporaryDir output;
            if(!output.isValid())return true;
            const auto dest=output.filePath(QStringLiteral("native-alignment.pptx"));
            const auto result=ppttransition::createNativeGeometryBatchCopy(source,dest,part+1,edits,fingerprint);
            if(!result.ok)QMessageBox::warning(tab,QObject::tr("Căn đối tượng"),result.error);
            else emit tab->applyPresentationRequested(dest,part,0);
            return true;
        }
        const PptEditTarget target(tab);
        static const QRegularExpression rect(QStringLiteral("^\\s*-?\\d+\\s*,\\s*-?\\d+\\s*,\\s*[1-9]\\d*\\s*,\\s*[1-9]\\d*(?:\\s*,|\\s*$)"));
        if(!rect.match(QString::fromStdString(target.graphic)).hasMatch()||!target.selected.empty()){
            QMessageBox::information(tab,QObject::tr("Căn đối tượng"),QObject::tr("Chọn các đối tượng cần căn trên slide (Shift + click để chọn nhiều hình), không sửa chữ."));
            return true;
        }
        const QStringList labels{QObject::tr("Trái"),QObject::tr("Giữa ngang"),QObject::tr("Phải"),
            QObject::tr("Trên"),QObject::tr("Giữa dọc"),QObject::tr("Dưới")};
        const QStringList commands{QStringLiteral(".uno:ObjectAlignLeft"),QStringLiteral(".uno:AlignCenter"),
            QStringLiteral(".uno:ObjectAlignRight"),QStringLiteral(".uno:AlignUp"),
            QStringLiteral(".uno:AlignMiddle"),QStringLiteral(".uno:AlignDown")};
        bool ok=false;
        const auto label=QInputDialog::getItem(tab,QObject::tr("Căn đối tượng"),
            QObject::tr("Chọn kiểu căn theo vùng đối tượng đã chọn. Với một đối tượng, engine có thể căn theo slide."),
            labels,0,false,&ok);
        if(!ok||!target.verify(true))return true;
        const int index=labels.indexOf(label);
        if(index<0)return true;
        const QString command=commands.at(index);
        const auto state=tab->states().value(command);
        if(state!=QLatin1String("enabled")&&state!=QLatin1String("true")&&state!=QLatin1String("false")){
            QMessageBox::information(tab,QObject::tr("Căn đối tượng"),QObject::tr("Engine chưa xác nhận lệnh khả dụng cho vùng chọn này."));
            return true;
        }
        d->command(command.toStdString());d->waitInputIdle();tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.layerUp") || id == QLatin1String("ppt.layerDown") || id == QLatin1String("ppt.group") || id == QLatin1String("ppt.ungroup")) {
        if(d->readOnly()||tab->pptNotesMode()||tab->pptMasterMode())return true;
        bool morph=false;
        for(const auto& risk:d->featureLoss())if(risk.id=="pptx-morph")morph=true;
        if(morph){
            if(id==QLatin1String("ppt.group")||id==QLatin1String("ppt.ungroup")){
                QMessageBox::information(tab,QObject::tr("Nhóm đối tượng giữ Morph"),QObject::tr("Chưa hỗ trợ đổi cấu trúc nhóm trên PPTX có Morph. Có thể di chuyển nhóm hiện có, đổi lớp hoặc căn chỉnh mà giữ hiệu ứng."));return true;
            }
            if(tab->hasPendingNativeTimingDrafts()||tab->hasPendingNativeTextDrafts()){
                QMessageBox::information(tab,QObject::tr("Đổi lớp"),QObject::tr("Áp dụng hoặc bỏ bản nháp trước."));return true;
            }
            d->waitInputIdle();
            if(!d->canSaveImportedPptx()){
                QMessageBox::warning(tab,QObject::tr("Đổi lớp"),QObject::tr("Không còn bản PPTX nguyên cấu trúc để đổi lớp an toàn."));return true;
            }
            const auto source=QString::fromStdString(dung::toUtf8(d->workingCopy()));
            const int part=d->currentPart();const auto fingerprint=ppttransition::sourceFingerprint(source);
            QString error;ft::ZipReader zip;QByteArray xml;
            const auto entries=ppttransition::slideEntries(source,&error);
            QList<ppttransition::NativeLayer> layers;
            if(fingerprint.size()!=32||part<0||part>=entries.size()||!zip.open(source,&error)){
                QMessageBox::warning(tab,QObject::tr("Đổi lớp"),QObject::tr("Không đọc được slide gốc."));return true;
            }
            const auto* entry=zip.find(entries[part]);
            if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)||!ppttransition::nativeLayers(xml,&layers).ok||layers.size()<2){
                QMessageBox::information(tab,QObject::tr("Đổi lớp"),QObject::tr("Không có hai lớp liền kề được hỗ trợ."));return true;
            }
            const int direction=id==QLatin1String("ppt.layerUp")?1:-1;
            QStringList labels;QList<int> indices;
            for(int i=int(layers.size())-1;i>=0;--i){
                if(i+direction<0||i+direction>=layers.size())continue;
                labels.append(QObject::tr("%1 (#%2) · qua %3").arg(layers[i].name).arg(layers[i].shapeId).arg(layers[i+direction].name));
                indices.append(i);
            }
            int suggested=0;
            QList<ppttransition::NativeGeometry> geometry;
            const auto bounds=pptintent::graphicBounds(QString::fromStdString(d->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)));
            if(bounds.isValid()&&ppttransition::nativeGeometry(xml,&geometry).ok){
                const int match=ppttransition::suggestNativeGeometry(geometry,bounds.x(),bounds.y(),bounds.width(),bounds.height(),true);
                if(match>=0)for(int i=0;i<indices.size();++i)if(layers[indices[i]].shapeId==geometry[match].shapeId)suggested=i;
            }
            bool ok=false;
            const auto chosen=QInputDialog::getItem(tab,QObject::tr("Đổi lớp giữ Morph"),direction>0?
                QObject::tr("Đưa đối tượng lên một lớp:"):QObject::tr("Đưa đối tượng xuống một lớp:"),labels,suggested,false,&ok);
            const int row=labels.indexOf(chosen);
            if(!ok||row<0||d->currentPart()!=part||!d->canSaveImportedPptx())return true;
            const int index=indices[row];
            QTemporaryDir output;if(!output.isValid())return true;
            const auto dest=output.filePath(QStringLiteral("native-layer-order.pptx"));
            const auto result=ppttransition::createNativeLayerOrderCopy(source,dest,part+1,layers[index].shapeId,layers[index+direction].shapeId,direction,fingerprint);
            if(!result.ok)QMessageBox::warning(tab,QObject::tr("Đổi lớp"),result.error);
            else emit tab->applyPresentationRequested(dest,part,0);
            return true;
        }
        const PptEditTarget target(tab);
        const QString command=id==QLatin1String("ppt.group")?QStringLiteral(".uno:FormatGroup"):
            id==QLatin1String("ppt.ungroup")?QStringLiteral(".uno:FormatUngroup"):
            id==QLatin1String("ppt.layerUp")?QStringLiteral(".uno:Forward"):QStringLiteral(".uno:Backward");
        static const QRegularExpression rect(QStringLiteral("^\\s*-?\\d+\\s*,\\s*-?\\d+\\s*,\\s*[1-9]\\d*\\s*,\\s*[1-9]\\d*(?:\\s*,|\\s*$)"));
        const auto state=tab->states().value(command);
        if(!rect.match(QString::fromStdString(target.graphic)).hasMatch()||
           (state!=QLatin1String("enabled")&&state!=QLatin1String("true")&&state!=QLatin1String("false"))||
           !target.selected.empty()){
            QMessageBox::information(tab,QObject::tr("Sắp xếp đối tượng"),QObject::tr("Chọn đối tượng trên slide (không ở chế độ sửa chữ). Để nhóm, chọn nhiều hình bằng Shift; để bỏ nhóm, chọn nhóm hiện có. Lệnh phải khả dụng."));
            return true;
        }
        if(!target.verify(true))return true;
        d->command(command.toStdString());
        d->waitInputIdle();
        tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.textbox")) {
        armShape(tab, ".uno:Text");
    } else if (id.startsWith(QLatin1String("ppt.diagramCopy"))) {
        if(tab->pptMasterMode()||tab->pptNotesMode())return true;
        QPointer<DocumentTab> safe(tab);
        const auto source=choosePptxSource(tab,snapshot);
        if(source.isEmpty()||!safe||safe->document()!=d)return true;
        const auto fingerprint=ppttransition::sourceFingerprint(source);
        QString error;const auto slides=ppttransition::slideEntries(source,&error);
        if(fingerprint.isEmpty()||slides.isEmpty()){QMessageBox::warning(tab,QObject::tr("Sơ đồ"),error);return true;}
        QDialog dialog(tab);dialog.setWindowTitle(QObject::tr("Tạo sơ đồ nhanh"));dialog.resize(670,470);
        auto* root=new QVBoxLayout(&dialog);
        auto* hint=new QLabel(QObject::tr("Nhập nội dung, chọn bố cục và màu. Xuất vào slide trống của bản PPTX mới; chữ và hình đều chỉnh sửa được."),&dialog);
        hint->setWordWrap(true);root->addWidget(hint);
        auto* row=new QHBoxLayout;auto* form=new QFormLayout;
        auto* page=new QSpinBox(&dialog);page->setRange(1,int(slides.size()));page->setValue(qBound(1,d->currentPart()+1,int(slides.size())));
        auto* title=new QLineEdit(QObject::tr("Kế hoạch dự án"),&dialog);title->setMaxLength(80);
        auto* items=new QPlainTextEdit(&dialog);items->setPlainText(QObject::tr("Ý tưởng\nChuẩn bị\nThực hiện\nKết quả"));items->setMaximumHeight(140);
        auto* layout=new QComboBox(&dialog);layout->addItems({QObject::tr("Quy trình"),QObject::tr("Timeline"),QObject::tr("Sơ đồ tư duy"),QObject::tr("Thẻ nội dung"),QObject::tr("Phân cấp"),QObject::tr("Vòng tuần hoàn")});
        const QStringList diagramIds{"ppt.diagramCopy","ppt.diagramCopy.timeline","ppt.diagramCopy.mindmap","ppt.diagramCopy.cards","ppt.diagramCopy.hierarchy","ppt.diagramCopy.cycle"};
        layout->setCurrentIndex(qMax(0,int(diagramIds.indexOf(id))));
        auto* palette=new QComboBox(&dialog);palette->addItems({QObject::tr("Hiện đại"),QObject::tr("Học thuật"),QObject::tr("Ấm áp")});
        form->addRow(QObject::tr("Slide trống"),page);form->addRow(QObject::tr("Tiêu đề"),title);
        form->addRow(QObject::tr("2–6 ý, mỗi dòng một ý"),items);form->addRow(QObject::tr("Bố cục"),layout);form->addRow(QObject::tr("Màu sắc"),palette);
        row->addLayout(form,2);
        auto* preview=new QLabel(&dialog);preview->setMinimumSize(280,180);preview->setAlignment(Qt::AlignCenter);row->addWidget(preview,2);root->addLayout(row,1);
        auto* status=new QLabel(&dialog);status->setWordWrap(true);root->addWidget(status);
        auto* bb=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
        bb->button(QDialogButtonBox::Ok)->setText(QObject::tr("Tạo PPTX mới…"));root->addWidget(bb);
        auto options=[&]{pptdiagram::Options o;o.title=title->text();o.items=items->toPlainText().split(QLatin1Char('\n'),Qt::SkipEmptyParts);
            o.layout=static_cast<pptdiagram::Layout>(layout->currentIndex());o.palette=palette->currentIndex();return o;};
        auto refresh=[&]{
            QList<pptdiagram::Node> nodes;const bool valid=pptdiagram::plan(options(),&nodes);
            bb->button(QDialogButtonBox::Ok)->setEnabled(valid);
            status->setText(valid?QObject::tr("Xem trước minh họa 16:9. Chọn slide trống để xuất."):QObject::tr("Nhập tiêu đề và 2–6 ý, mỗi ý tối đa 64 ký tự."));
            QPixmap pix(320,180);pix.fill(QColor("#F8FAFC"));QPainter p(&pix);p.setRenderHint(QPainter::Antialiasing);
            for(const auto& edge:pptdiagram::edges(options(),nodes)){
                const QPointF start(edge.start.x()*320,edge.start.y()*180),end(edge.end.x()*320,edge.end.y()*180);
                p.setPen(QPen(QColor("#64748B"),1.4));p.drawLine(start,end);
                if(edge.arrow){
                    const auto d=end-start;const qreal len=std::hypot(d.x(),d.y());
                    if(len>1){const auto u=d/len;const QPointF side(-u.y(),u.x());
                        p.setPen(Qt::NoPen);p.setBrush(QColor("#64748B"));
                        QPolygonF arrow;arrow<<end<<end-u*5+side*2.5<<end-u*5-side*2.5;p.drawPolygon(arrow);}
                }
            }
            for(const auto& node:nodes){
                const QRectF rect(node.rect.x()*320,node.rect.y()*180,node.rect.width()*320,node.rect.height()*180);
                p.setPen(Qt::NoPen);p.setBrush(QColor("#"+node.fill));p.drawRoundedRect(rect,5,5);
                p.setPen(QColor("#"+node.ink));auto font=p.font();font.setPixelSize(node.title?12:10);font.setBold(node.title);p.setFont(font);
                p.drawText(rect.adjusted(3,2,-3,-2),Qt::AlignCenter|Qt::TextWordWrap,node.text);
            }
            p.end();preview->setPixmap(pix);
        };
        QObject::connect(title,&QLineEdit::textChanged,&dialog,[&]{refresh();});
        QObject::connect(items,&QPlainTextEdit::textChanged,&dialog,refresh);
        QObject::connect(layout,&QComboBox::currentIndexChanged,&dialog,[&](int){refresh();});
        QObject::connect(palette,&QComboBox::currentIndexChanged,&dialog,[&](int){refresh();});
        QObject::connect(bb,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        QObject::connect(bb,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        refresh();
        if(dialog.exec()!=QDialog::Accepted||!safe||safe->document()!=d)return true;
        const QFileInfo f(source);
        const auto dest=QFileDialog::getSaveFileName(tab,QObject::tr("Lưu sơ đồ"),suggestedPptxOutput(tab,QStringLiteral(" - so do")),QObject::tr("PowerPoint (*.pptx)"));
        if(dest.isEmpty())return true;
        const auto result=ppttransition::createDiagramCopy(source,dest,page->value(),options(),fingerprint);
        if(result.ok)reportPptxCopy(tab,dest,QObject::tr("Mở bản mới để chỉnh sửa từng hình. Tệp nguồn giữ nguyên."));
        else QMessageBox::warning(tab,QObject::tr("Sơ đồ"),result.error);
    } else if(id.startsWith(QLatin1String("ppt.shape."))){
        const char* shapes[]{".uno:BasicShapes.rectangle",".uno:BasicShapes.round-rectangle",
            ".uno:BasicShapes.ellipse",".uno:BasicShapes.isosceles-triangle",".uno:BasicShapes.diamond",
            ".uno:ArrowShapes.right-arrow",".uno:StarShapes.star5"};
        bool ok=false;const int index=id.section(QLatin1Char('.'),-1).toInt(&ok);
        if(ok&&index>=0&&index<7&&!tab->pptNotesMode())armShape(tab,shapes[index]);
    } else if (id == QLatin1String("ppt.shapes")) {
        if(d->readOnly()||tab->pptNotesMode())return true;
        const PptEditTarget target(tab);
        const bool master=tab->pptMasterMode();
        QDialog gallery(tab);
        gallery.setWindowTitle(QObject::tr("Chèn hình khối"));
        auto* root=new QVBoxLayout(&gallery);
        auto* hint=new QLabel(QObject::tr("Chọn hình, sau đó kéo chuột trên slide để đặt kích thước."),&gallery);
        hint->setWordWrap(true);root->addWidget(hint);
        auto* grid=new QGridLayout;root->addLayout(grid);
        struct ShapeChoice {const char* command;QString label;};
        const ShapeChoice choices[]{
            {".uno:BasicShapes.rectangle",QObject::tr("Chữ nhật")},
            {".uno:BasicShapes.round-rectangle",QObject::tr("Bo góc")},
            {".uno:BasicShapes.ellipse",QObject::tr("Elip")},
            {".uno:BasicShapes.isosceles-triangle",QObject::tr("Tam giác")},
            {".uno:BasicShapes.diamond",QObject::tr("Hình thoi")},
            {".uno:ArrowShapes.right-arrow",QObject::tr("Mũi tên")},
            {".uno:StarShapes.star5",QObject::tr("Ngôi sao")}
        };
        const char* chosen=nullptr;
        for(int k=0;k<7;++k){
            QPixmap preview(64,44);preview.fill(Qt::transparent);
            QPainter painter(&preview);painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(QColor("#A94728"),1.5));painter.setBrush(QColor("#F3C5B3"));
            const QRectF bounds(9,7,46,30);
            if(k==0)painter.drawRect(bounds);
            else if(k==1)painter.drawRoundedRect(bounds,7,7);
            else if(k==2)painter.drawEllipse(bounds);
            else {
                QPolygonF poly;
                if(k==3)poly<<QPointF(32,5)<<QPointF(55,37)<<QPointF(9,37);
                else if(k==4)poly<<QPointF(32,4)<<QPointF(58,22)<<QPointF(32,40)<<QPointF(6,22);
                else if(k==5)poly<<QPointF(7,14)<<QPointF(36,14)<<QPointF(36,5)<<QPointF(59,22)<<QPointF(36,39)<<QPointF(36,30)<<QPointF(7,30);
                else poly<<QPointF(32,3)<<QPointF(39,15)<<QPointF(54,16)<<QPointF(43,26)<<QPointF(46,40)<<QPointF(32,33)<<QPointF(18,40)<<QPointF(21,26)<<QPointF(10,16)<<QPointF(25,15);
                painter.drawPolygon(poly);
            }
            painter.end();
            auto* button=new QToolButton(&gallery);button->setText(choices[k].label);
            button->setIcon(QIcon(preview));button->setIconSize(QSize(64,44));
            button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            button->setMinimumSize(94,78);button->setAccessibleName(choices[k].label);
            button->setStyleSheet(QStringLiteral("QToolButton{background:white;border:1px solid #E3D9D4;border-radius:8px;padding:6px;} QToolButton:hover,QToolButton:focus{background:#FCEDE6;border-color:#C45530;}"));
            grid->addWidget(button,k/4,k%4);
            const char* command=choices[k].command;
            QObject::connect(button,&QToolButton::clicked,&gallery,[&gallery,&chosen,command]{chosen=command;gallery.accept();});
        }
        auto* cancel=new QDialogButtonBox(QDialogButtonBox::Cancel,&gallery);root->addWidget(cancel);
        QObject::connect(cancel,&QDialogButtonBox::rejected,&gallery,&QDialog::reject);
        if(gallery.exec()==QDialog::Accepted&&chosen&&target.verify(false)&&target.tab->pptMasterMode()==master)
            armShape(target.tab.data(),chosen);
    } else if (id == QLatin1String("ppt.rect")) {
        armShape(tab, ".uno:BasicShapes.rectangle");
    } else if (id == QLatin1String("ppt.image")) {
        if (d->readOnly()) return true;
        tab->setPptNotesMode(false);
        const PptEditTarget target(tab);
        const QString f = QFileDialog::getOpenFileName(tab, QObject::tr("Chèn ảnh"), QString(),
                                                       QObject::tr("Ảnh (*.png *.jpg *.jpeg *.bmp *.gif)"));
        if (f.isEmpty() || !target.verify(false)) return true;
        const QFileInfo image(f);
        if (!image.isFile() || !image.isReadable()) {
            QMessageBox::warning(tab, QObject::tr("Chèn ảnh"), QObject::tr("Tệp ảnh không còn đọc được."));
            return true;
        }
        d->command(".uno:InsertGraphic", dung::Document::stringArg("FileName", ss(QUrl::fromLocalFile(f).toString())));
        if (target.tab && target.tab->view()) target.tab->view()->setFocus();
    } else if (id == QLatin1String("ppt.masterBackground")) {
        if (QMessageBox::question(tab,QObject::tr("Nền Slide Master"),
            QObject::tr("Đổi nền của master trong PPTX đã lưu, xuất bản sao mới. Slide/layout có nền riêng sẽ không đổi. "
                        "Nền cũ của master được thay bằng màu đơn sắc trong bản sao; không chỉnh hình hoặc placeholder master. Tiếp tục?"),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return true;
        const QString source=choosePptxSource(tab,snapshot);
        if (source.isEmpty()) return true;
        const auto expectedSource=ppttransition::sourceFingerprint(source);
        if(expectedSource.isEmpty()){
            QMessageBox::warning(tab,QObject::tr("PPTX nguồn"),QObject::tr("Không đọc được tệp nguồn. Chưa tạo bản sao."));
            return true;
        }

        QString error;
        const auto masters=ppttransition::masterEntries(source,&error);
        if (masters.isEmpty()) { QMessageBox::warning(tab,QObject::tr("Slide Master"),error); return true; }
        bool ok=false;
        const QString entry=QInputDialog::getItem(tab,QObject::tr("Slide Master"),QObject::tr("Chọn master trong gói PPTX:"),masters,0,false,&ok);
        if (!ok) return true;
        const auto color=QColorDialog::getColor(Qt::white,tab,QObject::tr("Màu nền master"));
        if (!color.isValid()) return true;
        const QFileInfo src(source);
        const QString dest=QFileDialog::getSaveFileName(tab,QObject::tr("Lưu PPTX mới"),suggestedPptxOutput(tab,QStringLiteral(" - master")),QObject::tr("PowerPoint (*.pptx)"));
        if (dest.isEmpty()) return true;
        const auto result=ppttransition::createMasterBackgroundCopy(source,dest,entry,color.name(QColor::HexRgb).mid(1),expectedSource);
        if (!result.ok) QMessageBox::warning(tab,QObject::tr("Slide Master"),result.error);
        else reportPptxCopy(tab,dest,QObject::tr("Đã đổi nền master trong bản mới. Nguồn giữ nguyên."));
    } else if(id==QLatin1String("ppt.clearAnimationCopy")){
        const QString source=choosePptxSource(tab,snapshot);
        if(source.isEmpty())return true;
        const auto expectedSource=ppttransition::sourceFingerprint(source);
        if(expectedSource.isEmpty()){
            QMessageBox::warning(tab,QObject::tr("PPTX nguồn"),QObject::tr("Không đọc được tệp nguồn. Chưa tạo bản sao."));
            return true;
        }

        QString error;const auto slides=ppttransition::slideEntries(source,&error);
        if(slides.isEmpty()){QMessageBox::warning(tab,QObject::tr("Xóa Animation"),error);return true;}
        bool ok=false;
        const int page=QInputDialog::getInt(tab,QObject::tr("Xóa Animation"),QObject::tr("Từ slide:"),qBound(1,d->currentPart()+1,int(slides.size())),1,int(slides.size()),1,&ok);
        if(!ok)return true;
        const int last=QInputDialog::getInt(tab,QObject::tr("Xóa Animation"),QObject::tr("Đến slide (tối đa 100 slide mỗi lần):"),page,page,qMin(page+99,int(slides.size())),1,&ok);
        if(!ok)return true;
        if(QMessageBox::question(tab,QObject::tr("Xóa toàn bộ Animation"),
            QObject::tr("Slide %1–%2: xóa toàn bộ timing, kể cả hiệu ứng phức tạp và trigger. Slide không có timing được giữ nguyên. Nội dung slide và Transition được giữ; áp dụng vào bản làm việc, có thể quay lại phiên bản trước. Tiếp tục?").arg(page).arg(last),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return true;
        QTemporaryDir output;
        if(!output.isValid()){QMessageBox::warning(tab,QObject::tr("Xóa Animation"),QObject::tr("Không tạo được bản làm việc tạm."));return true;}
        const auto dest=output.filePath(QStringLiteral("applied.pptx"));
        const auto result=ppttransition::createClearAnimationRangeCopy(source,dest,page,last,expectedSource);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Xóa Animation"),result.error);
        else emit tab->applyPresentationRequested(dest,page-1,-1);
    } else if (animationQuick) {
        const QString source = choosePptxSource(tab,snapshot);
        if (source.isEmpty()) return true;
        const auto expectedSource=ppttransition::sourceFingerprint(source);
        if(expectedSource.isEmpty()){
            QMessageBox::warning(tab,QObject::tr("PPTX nguồn"),QObject::tr("Không đọc được tệp nguồn. Chưa tạo bản sao."));
            return true;
        }

        QString error;
        const auto slides = ppttransition::slideEntries(source, &error);
        if (slides.isEmpty()) { QMessageBox::warning(tab, QObject::tr("Animation"), error); return true; }
        const int page=qBound(1,d->currentPart()+1,int(slides.size()));
        const bool rowEdit=id.startsWith(QLatin1String("ppt.animationEdit.row."));
        const auto rowParts=id.split(QLatin1Char('.'));bool rowOk=false,partOk=false,targetOk=false;
        const int requestedRow=rowEdit&&rowParts.size()==6?rowParts[4].toInt(&rowOk):-1;
        const int requestedSlide=rowEdit&&rowParts.size()==6?rowParts[3].toInt(&partOk):-1;
        const unsigned requestedTarget=rowEdit&&rowParts.size()==6?rowParts[5].toUInt(&targetOk):0;
        if(rowEdit&&(!rowOk||!partOk||!targetOk||requestedSlide!=page-1||requestedRow<0||!requestedTarget))return true;
        const bool editRequested=id==QLatin1String("ppt.animationEdit")||rowEdit;
        const bool replaceRequested=id==QLatin1String("ppt.animationReplace");
        bool hasTiming=false;
        const auto shapes = ppttransition::slideShapes(source,page,&error,true,&hasTiming);
        if (shapes.isEmpty()) { QMessageBox::warning(tab, QObject::tr("Animation"), error); return true; }
        const bool replacing=replaceRequested&&hasTiming;
        const bool editing=hasTiming&&!replacing;
        const bool appendMode=editing&&!editRequested;
        QList<ppttransition::AnimationOptions> existing;
        if(editing){
            const auto loaded=ppttransition::readAnimationSequence(source,page,&existing);
            if(!loaded.ok){QMessageBox::information(tab,QObject::tr("Chỉnh Animation"),loaded.error);return true;}
        }
        if(rowEdit&&(!editing||requestedRow>=existing.size()||existing[requestedRow].shapeId!=requestedTarget)){
            QMessageBox::information(tab,QObject::tr("Animation"),QObject::tr("Danh sách hiệu ứng đã thay đổi. Mở lại bảng Animation để chọn dòng mới."));return true;
        }
        tab->showAnimationPane(true);
        QDialog dialog(tab); dialog.setWindowTitle((editing?QObject::tr("Chỉnh Animation · Slide %1"):replacing?QObject::tr("Thay danh sách Animation · Slide %1"):QObject::tr("Bảng Animation · Slide %1")).arg(page));
        const auto* animationScreen=tab->screen();
        const QSize available=animationScreen?animationScreen->availableGeometry().size():QSize(1024,720);
        dialog.resize(qMin(1000,qMax(320,available.width()-48)),qMin(650,qMax(240,available.height()-80)));
        dialog.setStyleSheet(QStringLiteral(R"(
QDialog{background:#F4F8FF;} QListWidget{background:white;border:1px solid #DCE5F2;border-radius:8px;padding:5px;}
QListWidget::item{padding:10px;border-radius:5px;} QListWidget::item:selected{background:#FDF0EA;color:#C45530;}
QPushButton{background:white;border:1px solid #DCE5F2;border-radius:7px;padding:7px 12px;}
QPushButton:hover{background:#FDF0EA;border-color:#C45530;} QPushButton:disabled{color:#A9B4CA;}
QPushButton#AnimationPrimary{background:#C45530;color:white;font-weight:700;}
)"));
        auto* root = new QVBoxLayout(&dialog);
        auto* heading = new QLabel(appendMode?QObject::tr("Thêm vào danh sách hiện có · chọn đối tượng và hiệu ứng"):QObject::tr("1. Chọn đối tượng · 2. Chọn hiệu ứng · 3. Sắp thứ tự"), &dialog);
        heading->setStyleSheet(QStringLiteral("font-weight:700;font-size:15px;color:#17294D;")); heading->setWordWrap(true);root->addWidget(heading);
        if(replacing){
            auto* replaceHint=new QLabel(QObject::tr("Tạo danh sách mới thay cho toàn bộ Animation cũ của slide này, không phải sửa từng hiệu ứng. Hủy để giữ nguyên. Chưa thay đổi tài liệu cho đến khi Áp dụng và xác nhận."),&dialog);
            replaceHint->setWordWrap(true);replaceHint->setStyleSheet(QStringLiteral("color:#92400E;background:#FFF7ED;padding:8px;border-radius:6px;"));root->addWidget(replaceHint);
        }
        // Keep settings and playback order side by side. Scroll only the
        // settings, so the sequence and Apply button stay available on laptops.
        auto* columns=new QSplitter(Qt::Horizontal,&dialog);
        columns->setChildrenCollapsible(false);
        auto* settingsScroll=new QScrollArea(columns);
        settingsScroll->setWidgetResizable(true);
        settingsScroll->setFrameShape(QFrame::NoFrame);
        settingsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* settingsBody=new QWidget;
        auto* settingsLayout=new QVBoxLayout(settingsBody);
        settingsLayout->setContentsMargins(4,4,8,4);
        auto* sequenceBody=new QWidget(columns);
        auto* sequenceLayout=new QVBoxLayout(sequenceBody);
        sequenceLayout->setContentsMargins(8,4,4,4);
        settingsScroll->setWidget(settingsBody);
        columns->addWidget(settingsScroll);columns->addWidget(sequenceBody);
        columns->setStretchFactor(0,0);columns->setStretchFactor(1,1);
        columns->setSizes({380,560});root->addWidget(columns,1);
        auto* settingsTitle=new QLabel(QObject::tr("Thiết lập hiệu ứng"),settingsBody);
        settingsTitle->setStyleSheet(QStringLiteral("font-weight:700;"));settingsLayout->addWidget(settingsTitle);
        auto* sequenceTitle=new QLabel(QObject::tr("Thứ tự phát · Timeline"),sequenceBody);
        sequenceTitle->setStyleSheet(QStringLiteral("font-weight:700;"));sequenceLayout->addWidget(sequenceTitle);
        auto* form = new QFormLayout;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        auto* shape = new QComboBox;
        QHash<QString,int> names;
        for(const auto& item:shapes)++names[item.name];
        for (const auto& item : shapes){
            const auto label=item.name.trimmed().isEmpty()?QObject::tr("Đối tượng %1").arg(item.id):
                names.value(item.name)>1?QStringLiteral("%1 (%2)").arg(item.name).arg(item.id):item.name;
            shape->addItem(label,item.id);
        }
        shape->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        shape->setMinimumContentsLength(12);
        // Resolve the selected object by unique verified source geometry.
        // Never guess from the display name or from an ambiguous overlap.
        if(!editRequested){
            const auto bounds=pptintent::graphicBounds(QString::fromStdString(d->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)));
            if(bounds.isValid()&&d->currentPart()==page-1){
                ft::ZipReader zip;QByteArray xml;QString why;
                QList<ppttransition::NativeGeometry> objects;
                if(zip.open(source,&why)){
                    const auto* entry=zip.find(slides.at(page-1));
                    if(entry&&zip.read(*entry,&xml,&why,32LL*1024*1024)&&ppttransition::nativeGeometry(xml,&objects).ok){
                        const int match=ppttransition::suggestNativeGeometry(objects,bounds.x(),bounds.y(),bounds.width(),bounds.height(),true);
                        if(match>=0){
                            const int index=shape->findData(objects[match].shapeId);
                            if(index>=0)shape->setCurrentIndex(index);
                        }else{
                            shape->setPlaceholderText(QObject::tr("Chọn đối tượng cần thêm Animation"));
                            shape->setCurrentIndex(-1);
                        }
                    }
                }
            }
        }
        auto* effect = new QComboBox;
        const QStringList effectNames{QObject::tr("Xuất hiện / biến mất"),QObject::tr("Mờ dần"),
            QObject::tr("Quét ngang"),QObject::tr("Rèm sọc"),QObject::tr("Vòng tròn"),
            QObject::tr("Hình thoi"),QObject::tr("Tan biến"),QObject::tr("Bánh xe"),
            QObject::tr("Ô bàn cờ"),QObject::tr("Tách đôi"),QObject::tr("Bay từ trái"),
            QObject::tr("Bay từ phải"),QObject::tr("Bay từ trên"),QObject::tr("Bay từ dưới"),QObject::tr("Phóng to / thu nhỏ"),QObject::tr("Xoay và phóng to · tự chạy"),QObject::tr("Motion Path · đường di chuyển"),QObject::tr("Spin · Xoay"),QObject::tr("Grow/Shrink · Tăng giảm kích thước")};
        for(const auto& name:effectNames)effect->addItem(name);
        int initialEffect=id==QLatin1String("ppt.animationAppear")?0:
            id==QLatin1String("ppt.animationFly")||id==QLatin1String("ppt.animationExitFly")?10:
            id==QLatin1String("ppt.animationZoom")||id==QLatin1String("ppt.animationExitZoom")?14:
            id==QLatin1String("ppt.animationWipe")?2:id==QLatin1String("ppt.animationCircle")?4:1;
        if(id.startsWith(QLatin1String("ppt.animationEffect."))||id.startsWith(QLatin1String("ppt.animationExitEffect."))){
            bool ok=false;const int index=id.section(QLatin1Char('.'),-1).toInt(&ok);
            if(!ok||index<0||index>=effect->count())return true;
            initialEffect=index;
        }
        effect->setCurrentIndex(initialEffect);
        auto* direction=new QComboBox;
        direction->addItems({QObject::tr("Xuất hiện"),QObject::tr("Biến mất")});
        direction->setCurrentIndex(id.startsWith(QLatin1String("ppt.animationExit"))?1:0);
        auto effectIndex=[](const ppttransition::AnimationOptions& o){
            return o.spinDegrees?17:o.scalePercent?18:!o.motionPath.isEmpty()?16:o.filter!=ppttransition::AnimationFilter::None?int(o.filter)+1:(o.fade?1:0);
        };
        auto* duration = new QDoubleSpinBox; duration->setRange(0.1,10.0); duration->setDecimals(3); duration->setSingleStep(0.1); duration->setValue(0.5); duration->setSuffix(QObject::tr(" giây"));
        auto* trigger=new QComboBox;
        trigger->addItems({QObject::tr("Khi nhấp chuột"),QObject::tr("Cùng hiệu ứng trước"),QObject::tr("Sau hiệu ứng trước"),QObject::tr("Khi vào slide")});
        auto* delay = new QDoubleSpinBox; delay->setRange(0,30); delay->setDecimals(3); delay->setSingleStep(0.1); delay->setSuffix(QObject::tr(" giây"));
        duration->setEnabled(effect->currentIndex()>0);
        QObject::connect(effect, &QComboBox::currentIndexChanged, duration, [duration](int n) { duration->setEnabled(n>0); });
        form->addRow(QObject::tr("Đối tượng"),shape); form->addRow(QObject::tr("Hiệu ứng"),effect);
        form->addRow(QObject::tr("Kiểu"),direction);
        auto* pathInput=new QLineEdit(QStringLiteral("M 0 0 L 0.25 0 E"),&dialog);
        pathInput->setMaxLength(4096);pathInput->setToolTip(QObject::tr("Đường di chuyển tương đối theo chiều rộng/cao slide: M 0 0 L 0.25 0 E là sang phải 25% slide. Hỗ trợ L, C, Z, E."));
        auto* drawPath=new QPushButton(QObject::tr("Vẽ đường di chuyển…"),&dialog);
        form->addRow(QObject::tr("Motion Path"),pathInput);form->addRow(QString(),drawPath);
        auto* spinAmount=new QSpinBox(&dialog);spinAmount->setRange(-3600,3600);spinAmount->setValue(360);spinAmount->setSuffix(QObject::tr("°"));
        auto* scaleAmount=new QSpinBox(&dialog);scaleAmount->setRange(1,1000);scaleAmount->setValue(150);scaleAmount->setSuffix(QStringLiteral("%"));
        form->addRow(QObject::tr("Góc xoay"),spinAmount);form->addRow(QObject::tr("Kích thước đích"),scaleAmount);
        auto* reverseEffect=new QCheckBox(QObject::tr("Tự đảo chiều"),&dialog);
        reverseEffect->setToolTip(QObject::tr("Phát xuôi rồi ngược; tổng thời gian gấp đôi thời lượng nhập."));
        auto* holdEffect=new QCheckBox(QObject::tr("Giữ trạng thái cuối"),&dialog);holdEffect->setChecked(true);
        auto* repeatEffect=new QSpinBox(&dialog);repeatEffect->setRange(1,20);repeatEffect->setValue(1);repeatEffect->setSuffix(QObject::tr(" lần"));
        form->addRow(QObject::tr("Số lần lặp"),repeatEffect);
        auto* smoothStart=new QSpinBox(&dialog);auto* smoothEnd=new QSpinBox(&dialog);
        for(auto* field:{smoothStart,smoothEnd}){field->setRange(0,100);field->setSuffix(QStringLiteral("%"));}
        smoothStart->setToolTip(QObject::tr("Tỷ lệ thời gian tăng tốc từ đầu hiệu ứng."));smoothEnd->setToolTip(QObject::tr("Tỷ lệ thời gian giảm tốc cuối hiệu ứng."));
        form->addRow(QObject::tr("Smooth Start"),smoothStart);form->addRow(QObject::tr("Smooth End"),smoothEnd);
        QObject::connect(smoothStart,&QSpinBox::valueChanged,&dialog,[&](int n){smoothEnd->setMaximum(100-n);});
        QObject::connect(smoothEnd,&QSpinBox::valueChanged,&dialog,[&](int n){smoothStart->setMaximum(100-n);});
        form->addRow(QString(),reverseEffect);form->addRow(QString(),holdEffect);
        auto* advanced=new QToolButton(&dialog);advanced->setText(QObject::tr("Tùy chọn nâng cao"));
        advanced->setCheckable(true);advanced->setChecked(false);advanced->setArrowType(Qt::RightArrow);
        advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);advanced->setAutoRaise(true);
        form->insertRow(form->rowCount()-5,advanced);
        auto showField=[&](QWidget* field,bool visible){
            field->setVisible(visible);if(auto* label=form->labelForField(field))label->setVisible(visible);
        };
        auto updatePathControls=[&]{
            const int kind=effect->currentIndex();const bool emphasis=kind>=16;
            showField(direction,!emphasis);showField(pathInput,kind==16);showField(drawPath,kind==16);
            showField(spinAmount,kind==17);showField(scaleAmount,kind==18);
            showField(advanced,emphasis);
            const bool details=emphasis&&advanced->isChecked();
            for(QWidget* field:{static_cast<QWidget*>(repeatEffect),static_cast<QWidget*>(smoothStart),static_cast<QWidget*>(smoothEnd),static_cast<QWidget*>(reverseEffect),static_cast<QWidget*>(holdEffect)})
                showField(field,details);
            advanced->setArrowType(advanced->isChecked()?Qt::DownArrow:Qt::RightArrow);
            direction->setEnabled(!emphasis);
            if(kind==0)duration->setEnabled(false);
        };
        QObject::connect(advanced,&QToolButton::toggled,&dialog,[&](bool){updatePathControls();});
        QObject::connect(drawPath,&QPushButton::clicked,&dialog,[&]{
            ft::ZipReader zip;QString error;QByteArray slideXml,presXml;
            if(!zip.open(source,&error)){QMessageBox::warning(&dialog,QObject::tr("Motion Path"),error);return;}
            const auto* entry=zip.find(slides.at(page-1));
            const auto* pres=zip.find(QStringLiteral("ppt/presentation.xml"));
            QList<ppttransition::NativeGeometry> objects;
            if(!entry||!pres||!zip.read(*entry,&slideXml,&error,32LL*1024*1024)||
               !zip.read(*pres,&presXml,&error,32LL*1024*1024)||
               !ppttransition::nativeGeometry(slideXml,&objects).ok){
                QMessageBox::warning(&dialog,QObject::tr("Motion Path"),QObject::tr("Không đọc được hình học slide."));return;
            }
            const auto pageEmu=slideshow::nativePageEmu(presXml);
            QPointF center;bool found=false;
            for(const auto& g:objects)if(g.shapeId==shape->currentData().toUInt()){
                center=QPointF(g.x+g.w/2.,g.y+g.h/2.);found=true;break;
            }
            if(!found||pageEmu.width()<=0||pageEmu.height()<=0){
                QMessageBox::information(&dialog,QObject::tr("Motion Path"),QObject::tr("Đối tượng không có tọa độ trực tiếp đã xác minh. Có thể nhập đường tương đối thủ công."));return;
            }
            QDialog editor(&dialog);editor.setWindowTitle(QObject::tr("Vẽ Motion Path · %1").arg(shape->currentText()));editor.resize(760,540);
            auto* layout=new QVBoxLayout(&editor);
            auto* hint=new QLabel(&editor);hint->setWordWrap(true);layout->addWidget(hint);
            auto* modes=new QHBoxLayout;auto* mode=new QComboBox(&editor);
            mode->addItems({QObject::tr("Đường thẳng"),QObject::tr("Nhiều điểm"),QObject::tr("Bézier bậc ba")});
            auto* closed=new QCheckBox(QObject::tr("Khép kín"),&editor);
            auto* undo=new QPushButton(QObject::tr("Bỏ điểm cuối"),&editor);
            auto* reset=new QPushButton(QObject::tr("Vẽ lại"),&editor);
            modes->addWidget(mode);modes->addWidget(closed);modes->addWidget(undo);modes->addWidget(reset);layout->addLayout(modes);
            auto* presetsRow=new QHBoxLayout;
            auto* pathPreset=new QComboBox(&editor);
            pathPreset->addItem(QObject::tr("Chọn mẫu quỹ đạo"),QString());
            pathPreset->addItem(QObject::tr("Sang phải"),QStringLiteral("M 0 0 L 0.25 0 E"));
            pathPreset->addItem(QObject::tr("Sang trái"),QStringLiteral("M 0 0 L -0.25 0 E"));
            pathPreset->addItem(QObject::tr("Lên trên"),QStringLiteral("M 0 0 L 0 -0.25 E"));
            pathPreset->addItem(QObject::tr("Xuống dưới"),QStringLiteral("M 0 0 L 0 0.25 E"));
            pathPreset->addItem(QObject::tr("Chéo lên phải"),QStringLiteral("M 0 0 L 0.2 -0.2 E"));
            pathPreset->addItem(QObject::tr("Chéo xuống phải"),QStringLiteral("M 0 0 L 0.2 0.2 E"));
            pathPreset->addItem(QObject::tr("Zigzag"),QStringLiteral("M 0 0 L 0.08 -0.1 L 0.16 0.1 L 0.24 -0.1 L 0.32 0 E"));
            pathPreset->addItem(QObject::tr("Bậc thang"),QStringLiteral("M 0 0 L 0.1 0 L 0.1 -0.1 L 0.2 -0.1 L 0.2 -0.2 E"));
            pathPreset->addItem(QObject::tr("Tam giác"),QStringLiteral("M 0 0 L 0.12 -0.2 L 0.24 0 Z E"));
            pathPreset->addItem(QObject::tr("Hình chữ nhật"),QStringLiteral("M 0 0 L 0.24 0 L 0.24 -0.16 L 0 -0.16 Z E"));
            pathPreset->addItem(QObject::tr("Cung vòm"),QStringLiteral("M 0 0 C 0.08 -0.25 0.24 -0.25 0.32 0 E"));
            pathPreset->addItem(QObject::tr("Đường chữ S"),QStringLiteral("M 0 0 C 0.12 -0.3 0.2 0.3 0.32 0 E"));
            auto* usePreset=new QPushButton(QObject::tr("Dùng mẫu"),&editor);
            usePreset->setEnabled(false);
            presetsRow->addWidget(pathPreset,1);presetsRow->addWidget(usePreset);layout->addLayout(presetsRow);
            auto* canvas=new MotionPathCanvas(&editor);canvas->page=pageEmu;
            canvas->anchor=QPointF(center.x()/pageEmu.width(),center.y()/pageEmu.height());canvas->load(pathInput->text().trimmed());
            mode->setCurrentIndex(canvas->mode);closed->setChecked(canvas->closed);
            long w=0,h=0;d->documentSize(w,h);
            if(w>0&&h>0&&w<=std::numeric_limits<int>::max()&&h<=std::numeric_limits<int>::max()){
                const auto size=QSize(int(w),int(h)).scaled(960,540,Qt::KeepAspectRatio);
                if(!size.isEmpty()){
                    QImage image(size,QImage::Format_ARGB32_Premultiplied);
                    if(!image.isNull()){image.fill(Qt::white);if(d->paintPartTile(image.bits(),page-1,size.width(),size.height(),0,0,int(w),int(h)))canvas->image=std::move(image);}
                }
            }
            layout->addWidget(canvas,1);
            auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&editor);layout->addWidget(buttons);
            canvas->changed=[&]{
                QPainterPath parsed;buttons->button(QDialogButtonBox::Ok)->setEnabled(dung::pptmodel::parseMotionPath(canvas->pathText(),&parsed)&&parsed.pointAtPercent(0)==QPointF());
                closed->setEnabled(canvas->editable);undo->setEnabled(canvas->editable&&!canvas->points.isEmpty());
                hint->setText(!canvas->editable?QObject::tr("Đường nhập có cấu trúc phức tạp: giữ nguyên hoặc bấm Vẽ lại. Không tự chuyển đổi làm mất đường gốc."):
                    mode->currentIndex()==2?QObject::tr("Kéo điểm cam để chỉnh độ cong, điểm xanh để chỉnh đích. Chọn 2 điểm điều khiển và điểm cuối khi vẽ mới."):
                    QObject::tr("Nhấp để thêm điểm; kéo điểm xanh để chỉnh vị trí. Chấm xanh lá là tâm đối tượng."));
            };
            QObject::connect(pathPreset,&QComboBox::currentIndexChanged,&editor,[&](int index){usePreset->setEnabled(index>0);});
            QObject::connect(usePreset,&QPushButton::clicked,&editor,[&]{
                const auto value=pathPreset->currentData().toString();
                if(value.isEmpty())return;
                canvas->load(value);
                {QSignalBlocker a(mode),b(closed);mode->setCurrentIndex(canvas->mode);closed->setChecked(canvas->closed);}
                canvas->notify();
            });
            QObject::connect(mode,&QComboBox::currentIndexChanged,&editor,[&](int index){canvas->reset(index);});
            QObject::connect(closed,&QCheckBox::toggled,&editor,[&](bool value){canvas->setClosed(value);});
            QObject::connect(undo,&QPushButton::clicked,&editor,[&]{canvas->undo();});
            QObject::connect(reset,&QPushButton::clicked,&editor,[&]{canvas->reset(mode->currentIndex());});
            QObject::connect(buttons,&QDialogButtonBox::accepted,&editor,&QDialog::accept);
            QObject::connect(buttons,&QDialogButtonBox::rejected,&editor,&QDialog::reject);
            canvas->notify();
            if(editor.exec()==QDialog::Accepted)pathInput->setText(canvas->pathText());
        });
        QObject::connect(effect,&QComboBox::currentIndexChanged,&dialog,[&](int){updatePathControls();});updatePathControls();
        form->addRow(QObject::tr("Bắt đầu"),trigger); form->addRow(QObject::tr("Thời lượng"),duration); form->addRow(QObject::tr("Độ trễ"),delay); settingsLayout->addLayout(form);
        auto* totalTime=new QLabel(&dialog);totalTime->setWordWrap(true);settingsLayout->addWidget(totalTime);
        auto updateTotalTime=[&]{
            const bool emphasis=effect->currentIndex()>=16;
            const qreal seconds=effect->currentIndex()==0?0.001:duration->value()*(emphasis?repeatEffect->value()*(reverseEffect->isChecked()?2:1):1);
            totalTime->setText(QObject::tr("Tổng thời lượng: %1 s · Trễ: %2 s").arg(seconds,0,'f',3).arg(delay->value(),0,'f',3));
        };
        QObject::connect(effect,&QComboBox::currentIndexChanged,&dialog,[&](int){updateTotalTime();});
        QObject::connect(duration,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&](double){updateTotalTime();});
        QObject::connect(delay,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&](double){updateTotalTime();});
        QObject::connect(repeatEffect,&QSpinBox::valueChanged,&dialog,[&](int){updateTotalTime();});
        QObject::connect(reverseEffect,&QCheckBox::toggled,&dialog,[&](bool){updateTotalTime();});updateTotalTime();
        auto* previewRow=new QHBoxLayout;
        auto* preview=new QLabel(&dialog);preview->setFixedSize(200,92);
        preview->setAccessibleName(QObject::tr("Minh họa Animation đối tượng"));
        previewRow->addWidget(preview);
        auto* previewText=new QLabel(QObject::tr("Xem thử kiểu hiệu ứng, không thay đổi slide.\nMô phỏng trên hình mẫu; hiệu ứng ra được xem ngược."),&dialog);
        previewText->setWordWrap(true);
        auto* replayEffect=new QPushButton(QObject::tr("Xem thử"),&dialog);
        previewRow->addWidget(replayEffect);previewRow->addStretch(1);settingsLayout->addLayout(previewRow);settingsLayout->addWidget(previewText);
        QTimer effectTimer;effectTimer.setInterval(20);QElapsedTimer effectClock;
        QImage absent(200,92,QImage::Format_ARGB32_Premultiplied);absent.fill(QColor("#F1F5F9"));
        QImage present=absent.copy();
        {QPainter painter(&present);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);
         painter.setBrush(QColor("#4338CA"));painter.drawRoundedRect(QRectF(27,12,146,68),8,8);
         painter.setPen(Qt::white);painter.drawText(QRectF(27,12,146,68),Qt::AlignCenter,QObject::tr("Ý tưởng"));}
        slideshow::TransitionPlan samplePlan;
        bool sampleExit=false;
        int sampleIndex=1;
        auto drawSample=[&](qreal f){
            QImage frame=absent.copy();QPainter painter(&frame);
            const QRect region(25,10,150,72);
            const qreal progress=sampleExit?1-f:f;
            if(sampleIndex>=10){
                const qreal k=slideshow::smoothStep(progress);
                const QRectF target(27,12,146,68);
                QRectF moved=target;
                if(sampleIndex==10)moved.translate(-173*(1-k),0);
                else if(sampleIndex==11)moved.translate(173*(1-k),0);
                else if(sampleIndex==12)moved.translate(0,-80*(1-k));
                else if(sampleIndex==13)moved.translate(0,80*(1-k));
                else {
                    moved.setSize(target.size()*k);moved.moveCenter(target.center());
                }
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                if(k>0){
                    if(sampleIndex==15){
                        painter.translate(moved.center());painter.rotate(90*(1-progress));painter.translate(-moved.center());
                        painter.setOpacity(progress);
                    }
                    painter.drawImage(moved,present,QRectF(27,12,146,68));
                }
            }else slideshow::paintTransition(painter,QRectF(region),absent.copy(region),present.copy(region),
                samplePlan,progress);
            painter.end();preview->setPixmap(QPixmap::fromImage(frame));
        };
        auto playSample=[&]{
            using K=slideshow::TransitionKind;
            const K kinds[]{K::Cut,K::Fade,K::Wipe,K::Blinds,K::Circle,K::Diamond,K::Dissolve,K::Wheel,K::Checkerboard,K::Split};
            const int ix=effect->currentIndex();if(ix<0||ix>18)return;
            if(ix>=16){effectTimer.stop();preview->setPixmap(QPixmap::fromImage(present));previewText->setText(QObject::tr("Dùng Phát nhóm hoặc Phát thử slide để xem hiệu ứng trên đối tượng thật."));return;}
            previewText->setText(QObject::tr("Mô phỏng trên hình mẫu; hiệu ứng ra được xem ngược."));
            sampleIndex=ix;
            samplePlan={ix<10?kinds[ix]:K::Cut,qRound(duration->value()*1000),-1,0};
            sampleExit=direction->currentIndex()==1;
            effectClock.start();drawSample(0);
            if(ix==0){effectTimer.stop();drawSample(1);}else effectTimer.start();
        };
        QObject::connect(&effectTimer,&QTimer::timeout,&dialog,[&]{
            const qreal f=qMin(qreal(1),qreal(effectClock.elapsed())/qMax(1,samplePlan.durationMs));
            drawSample(f);if(f>=1)effectTimer.stop();
        });
        QObject::connect(replayEffect,&QPushButton::clicked,&dialog,playSample);
        QObject::connect(effect,&QComboBox::currentIndexChanged,&dialog,[&](int){playSample();});
        QObject::connect(direction,&QComboBox::currentIndexChanged,&dialog,[&](int){playSample();});
        preview->setPixmap(QPixmap::fromImage(present));
        auto* modeLabel=new QLabel(&dialog);
        modeLabel->setObjectName(QStringLiteral("PptAnimationEditMode"));
        modeLabel->setWordWrap(true);
        modeLabel->setStyleSheet(QStringLiteral("font-weight:600;color:#334155;background:#E8EEF8;padding:6px;border-radius:5px;"));
        settingsLayout->addWidget(modeLabel);
        auto* newEffect=new QPushButton(QObject::tr("+ Soạn hiệu ứng mới"),&dialog);
        newEffect->setObjectName(QStringLiteral("PptAnimationNewEffect"));
        newEffect->setToolTip(QObject::tr("Thoát chế độ sửa dòng, giữ thông số làm mẫu cho hiệu ứng mới."));
        settingsLayout->addWidget(newEffect);
        auto* buttons = new QHBoxLayout;
        auto* add = new QPushButton(QObject::tr("Thêm vào danh sách"), &dialog); add->setObjectName(QStringLiteral("AnimationPrimary"));
        auto* edit = new QPushButton(QObject::tr("Cập nhật dòng"), &dialog);
        auto* discardEdit=new QPushButton(QObject::tr("Bỏ thay đổi"),&dialog);
        discardEdit->setToolTip(QObject::tr("Khôi phục thông số dòng đang chọn, không xóa hiệu ứng."));
        buttons->addWidget(add); buttons->addWidget(edit); buttons->addWidget(discardEdit);settingsLayout->addLayout(buttons);
        auto* presetRow=new QHBoxLayout;
        auto* preset=new QComboBox(&dialog);
        preset->addItems({QObject::tr("Xuất hiện · từng lần nhấp"),
                          QObject::tr("Mờ dần · từng lần nhấp"),
                          QObject::tr("Mờ dần · lần lượt tự động"),
                          QObject::tr("Mờ dần · đồng thời")});
        if(id==QLatin1String("ppt.animationPresetClick"))preset->setCurrentIndex(0);
        else if(id==QLatin1String("ppt.animationPresetAfter"))preset->setCurrentIndex(2);
        else if(id==QLatin1String("ppt.animationPresetTogether"))preset->setCurrentIndex(3);
        preset->setToolTip(QObject::tr("Xuất hiện tức thì hoặc mờ dần 0,5 giây. Có thể chỉnh riêng từng dòng."));
        auto* presetHint=new QLabel(QObject::tr("19 kiểu hiệu ứng. Chọn Khi vào slide ở dòng đầu để tự chạy Fade, Wipe hoặc Xoay và phóng to; dòng sau dùng Cùng hiệu ứng trước và độ trễ. Hiệu ứng nâng cao chưa phát đầy đủ trong ứng dụng."),&dialog);
        presetHint->setWordWrap(true);
        auto* quick=new QPushButton(QObject::tr("Áp dụng mẫu"),&dialog);
        auto* subset=new QPushButton(QObject::tr("Chọn đối tượng…"),&dialog);
        QList<unsigned> selectedIds;
        if(shapes.size()<=100)for(const auto& item:shapes)selectedIds.append(item.id);
        auto refreshSubset=[&]{
            const bool valid=!selectedIds.isEmpty()&&selectedIds.size()<=100;
            quick->setEnabled(valid);
            subset->setText(selectedIds.size()==shapes.size()?QObject::tr("Tất cả (%1)").arg(shapes.size()):
                selectedIds.isEmpty()?QObject::tr("Chọn đối tượng…"):QObject::tr("Đã chọn %1/%2").arg(selectedIds.size()).arg(shapes.size()));
            subset->setAccessibleName(QObject::tr("Chọn đối tượng dùng Animation nhanh"));
            quick->setToolTip(valid?QObject::tr("Tạo Animation cho %1 đối tượng đã chọn.").arg(selectedIds.size()):
                QObject::tr("Chọn từ 1 đến 100 đối tượng trước."));
        };
        refreshSubset();
        QObject::connect(subset,&QPushButton::clicked,&dialog,[&]{
            QDialog picker(&dialog);picker.setWindowTitle(QObject::tr("Chọn đối tượng dùng mẫu"));picker.resize(390,420);
            auto* column=new QVBoxLayout(&picker);
            auto* hint=new QLabel(QObject::tr("Chỉ các đối tượng được tích mới nhận hiệu ứng. Thứ tự theo danh sách slide."),&picker);
            hint->setWordWrap(true);column->addWidget(hint);
            auto* objects=new QListWidget(&picker);
            for(const auto& item:shapes){
                const int index=shape->findData(item.id);
                auto* row=new QListWidgetItem(index>=0?shape->itemText(index):item.name,objects);
                row->setFlags(row->flags()|Qt::ItemIsUserCheckable);row->setData(Qt::UserRole,item.id);
                row->setCheckState(selectedIds.contains(item.id)?Qt::Checked:Qt::Unchecked);
            }
            auto* tools=new QHBoxLayout;auto* all=new QPushButton(QObject::tr("Chọn tất cả"),&picker);
            auto* none=new QPushButton(QObject::tr("Bỏ chọn"),&picker);
            all->setEnabled(shapes.size()<=100);tools->addWidget(all);tools->addWidget(none);tools->addStretch();
            column->addLayout(tools);column->addWidget(objects,1);
            auto* count=new QLabel(&picker);column->addWidget(count);
            auto* controls=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&picker);
            controls->button(QDialogButtonBox::Ok)->setText(QObject::tr("Dùng các mục đã chọn"));column->addWidget(controls);
            auto checked=[&]{QList<unsigned> result;for(int k=0;k<objects->count();++k)
                if(objects->item(k)->checkState()==Qt::Checked)result.append(objects->item(k)->data(Qt::UserRole).toUInt());return result;};
            auto updateCount=[&]{const auto n=checked().size();count->setText(QObject::tr("%1 đã chọn · tối đa 100").arg(n));
                controls->button(QDialogButtonBox::Ok)->setEnabled(n>0&&n<=100);};
            auto checkAll=[&](Qt::CheckState state){
                {QSignalBlocker block(objects);for(int k=0;k<objects->count();++k)objects->item(k)->setCheckState(state);}
                updateCount();
            };
            QObject::connect(all,&QPushButton::clicked,&picker,[&]{checkAll(Qt::Checked);});
            QObject::connect(none,&QPushButton::clicked,&picker,[&]{checkAll(Qt::Unchecked);});
            QObject::connect(objects,&QListWidget::itemChanged,&picker,[&](QListWidgetItem*){updateCount();});
            QObject::connect(controls,&QDialogButtonBox::accepted,&picker,&QDialog::accept);
            QObject::connect(controls,&QDialogButtonBox::rejected,&picker,&QDialog::reject);
            updateCount();
            if(picker.exec()==QDialog::Accepted){selectedIds=checked();refreshSubset();}
        });
        settingsLayout->addWidget(new QLabel(QObject::tr("Animation nhanh"),&dialog));
        settingsLayout->addWidget(preset);
        presetRow->addWidget(subset,1);presetRow->addWidget(quick);settingsLayout->addLayout(presetRow);
        settingsLayout->addWidget(presetHint);
        settingsLayout->addStretch(1);
        auto* list = new AnimationOrderList(&dialog); list->setSelectionMode(QAbstractItemView::SingleSelection);
        list->setDragDropMode(QAbstractItemView::InternalMove);
        list->setDefaultDropAction(Qt::MoveAction);
        list->setDragDropOverwriteMode(false);
        list->setDropIndicatorShown(true);
        list->setToolTip(QObject::tr("Kéo thả dòng để đổi thứ tự phát"));
        sequenceLayout->addWidget(list,1);
        // Select or adjust the active timeline bar; the validated sequence
        // remains the source of truth for timing and playback order.
        auto* timelineCaption=new QLabel(&dialog);
        timelineCaption->setWordWrap(true);
        auto* timelineGraphic=new AnimationTimelineGraphic(&dialog);
        timelineGraphic->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        timelineGraphic->setFixedHeight(104);
        timelineGraphic->setAlignment(Qt::AlignCenter);
        timelineGraphic->setScaledContents(true);
        timelineGraphic->setAccessibleName(QObject::tr("Biểu đồ thời gian Animation của nhóm nhấp đang chọn"));
        timelineGraphic->setToolTip(QObject::tr("Kéo trực tiếp thanh để chỉnh độ trễ; kéo mép phải để chỉnh thời lượng. Bước 50 ms; giữ Alt để chỉnh từng mili giây."));
        timelineGraphic->setCursor(Qt::PointingHandCursor);
        timelineGraphic->rowSelected=[list](int row){if(row>=0&&row<list->count()){list->setCurrentRow(row);list->scrollToItem(list->item(row));}};
        auto* timelineScaleRow=new QHBoxLayout;
        auto* timelineScale=new QComboBox(&dialog);
        timelineScale->setAccessibleName(QObject::tr("Mức thu phóng Timeline"));
        timelineScale->addItem(QObject::tr("Toàn nhóm"),0);
        for(const int seconds:{1,2,5,10,20})timelineScale->addItem(QObject::tr("%1 giây").arg(seconds),seconds*1000);
        timelineScale->setToolTip(QObject::tr("Phóng to vùng thời gian quanh hiệu ứng đang chọn. Chọn Toàn nhóm để xem tổng thể."));
        timelineScaleRow->addWidget(new QLabel(QObject::tr("Khung thời gian"),&dialog));
        timelineScaleRow->addWidget(timelineScale);
        auto* previousGroup=new QPushButton(QObject::tr("‹ Nhóm"),&dialog);
        auto* nextGroup=new QPushButton(QObject::tr("Nhóm ›"),&dialog);
        auto* groupPicker=new QComboBox(&dialog);
        groupPicker->setAccessibleName(QObject::tr("Nhóm Animation"));
        groupPicker->setToolTip(QObject::tr("Chuyển trực tiếp tới một nhóm phát Animation."));
        timelineScaleRow->addStretch();
        timelineScaleRow->addWidget(previousGroup);timelineScaleRow->addWidget(groupPicker);timelineScaleRow->addWidget(nextGroup);
        sequenceLayout->addWidget(timelineCaption);sequenceLayout->addLayout(timelineScaleRow);
        sequenceLayout->addWidget(timelineGraphic);
        auto* historyRow=new QHBoxLayout;
        auto* undoDraft=new QPushButton(QObject::tr("↶ Hoàn tác"),&dialog);
        auto* redoDraft=new QPushButton(QObject::tr("↷ Làm lại"),&dialog);
        undoDraft->setObjectName(QStringLiteral("PptAnimationDraftUndo"));
        redoDraft->setObjectName(QStringLiteral("PptAnimationDraftRedo"));
        undoDraft->setToolTip(QObject::tr("Hoàn tác thay đổi danh sách hoặc Timeline đang soạn, chưa sửa tệp."));
        redoDraft->setToolTip(QObject::tr("Làm lại thay đổi vừa hoàn tác."));
        undoDraft->setEnabled(false);redoDraft->setEnabled(false);
        auto* previewDraft=new QPushButton(QObject::tr("▶ Phát thử slide"),&dialog);
        previewDraft->setToolTip(QObject::tr("Mở bản nháp Animation trong bộ phát OOXML, không lưu hoặc thay đổi tài liệu đang chỉnh."));
        auto* previewGroup=new QPushButton(QObject::tr("▶ Phát nhóm"),&dialog);
        previewGroup->setToolTip(QObject::tr("Phát lại riêng nhóm đang chọn, giữ trạng thái cuối của các nhóm trước."));
        historyRow->addWidget(undoDraft);historyRow->addWidget(redoDraft);historyRow->addStretch(1);historyRow->addWidget(previewGroup);historyRow->addWidget(previewDraft);
        sequenceLayout->addLayout(historyRow);
        auto* order = new QHBoxLayout;
        auto* up = new QPushButton(QObject::tr("↑ Lên"), &dialog); auto* down = new QPushButton(QObject::tr("↓ Xuống"), &dialog);
        auto* remove = new QPushButton(QObject::tr("Xóa dòng"), &dialog);
        order->addWidget(up); order->addWidget(down); order->addStretch(); order->addWidget(remove); sequenceLayout->addLayout(order);
        auto* note = new QLabel(QObject::tr("Kéo thả để đổi thứ tự. Dòng đầu chọn khi nhấp chuột hoặc khi vào slide. Tự chạy hỗ trợ Fade, Wipe, Xoay và phóng to vào; dòng sau chọn Cùng hiệu ứng trước. Thời gian tính từ lần nhấp của nhóm. Đây là timeline dự kiến."), &dialog); note->setWordWrap(true); sequenceLayout->addWidget(note);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel); bb->button(QDialogButtonBox::Ok)->setText(QObject::tr("Áp dụng")); root->addWidget(bb);
        QList<ppttransition::AnimationOptions> effects=existing;
        bool appendPending=appendMode;
        auto updateEditMode=[&](int row){
            const bool selected=row>=0&&row<effects.size();
            modeLabel->setText(selected?QObject::tr("Đang chỉnh hiệu ứng số %1").arg(row+1):
                QObject::tr("Đang soạn hiệu ứng mới"));
            add->setVisible(!selected);
            edit->setVisible(selected);
            discardEdit->setVisible(selected);
            newEffect->setVisible(selected||(!appendPending&&editing&&effects.isEmpty()));
        };
        auto read = [&] {
            ppttransition::AnimationOptions o; o.shapeId=shape->currentData().toUInt(); o.fade=effect->currentIndex()==1; o.exit=direction->currentIndex()==1;
            if(effect->currentIndex()==16){o.exit=false;o.motionPath=pathInput->text().trimmed();if(o.motionPath.isEmpty())o.motionPath=QStringLiteral("INVALID");}
            else if(effect->currentIndex()==17){o.exit=false;o.spinDegrees=spinAmount->value();if(!o.spinDegrees)o.spinDegrees=3601;}
            else if(effect->currentIndex()==18){o.exit=false;o.scalePercent=scaleAmount->value();}
            else if(effect->currentIndex()>1)o.filter=static_cast<ppttransition::AnimationFilter>(effect->currentIndex()-1);
            if(ppttransition::emphasisEffect(o)){o.autoReverse=reverseEffect->isChecked();o.holdFinal=holdEffect->isChecked();o.repeatCount=repeatEffect->value();o.smoothStart=smoothStart->value();o.smoothEnd=smoothEnd->value();}
            o.durationMs=qRound(duration->value()*1000); o.delayMs=qRound(delay->value()*1000); o.trigger=ppttransition::AnimationTrigger(trigger->currentIndex()); return o;
        };
        auto sameEffect=[](const ppttransition::AnimationOptions& x,const ppttransition::AnimationOptions& y){
            return x.shapeId==y.shapeId&&x.fade==y.fade&&x.exit==y.exit&&x.filter==y.filter&&x.motionPath==y.motionPath&&x.spinDegrees==y.spinDegrees&&x.scalePercent==y.scalePercent&&x.autoReverse==y.autoReverse&&x.holdFinal==y.holdFinal&&x.repeatCount==y.repeatCount&&x.smoothStart==y.smoothStart&&x.smoothEnd==y.smoothEnd&&
                x.trigger==y.trigger&&x.delayMs==y.delayMs&&(!ppttransition::timedEffect(x)||x.durationMs==y.durationMs);
        };
        auto drawTimeline=[&]{
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=ppttransition::planAnimation(effects,&plan);
            timelineGraphic->visibleRows.clear();timelineGraphic->visibleBars.clear();
            timelineGraphic->selectedRow=-1;
            timelineGraphic->selectedBar=QRectF();
            timelineGraphic->setVisible(valid.ok&&!plan.isEmpty());
            timelineCaption->setVisible(valid.ok&&!plan.isEmpty());
            const bool available=valid.ok&&!plan.isEmpty();
            timelineScale->setEnabled(available);
            {
                const QSignalBlocker block(groupPicker);
                groupPicker->clear();
                if(available){
                    for(int k=0;k<plan.size();++k){
                        if(k>0&&plan[k].click==plan[k-1].click)continue;
                        groupPicker->addItem(QObject::tr("Nhóm %1").arg(plan[k].click),k);
                    }
                    const int selected=qBound(0,list->currentRow(),int(plan.size())-1);
                    int index=0;
                    while(index+1<groupPicker->count()&&groupPicker->itemData(index+1).toInt()<=selected)++index;
                    groupPicker->setCurrentIndex(index);
                }
            }
            groupPicker->setEnabled(available);
            previousGroup->setEnabled(available&&groupPicker->currentIndex()>0);
            nextGroup->setEnabled(available&&groupPicker->currentIndex()+1<groupPicker->count());
            if(!available)return;
            const int selected=qBound(0,list->currentRow(),int(plan.size())-1);
            const int click=plan[selected].click;
            QList<int> group;int total=0;
            for(int k=0;k<plan.size();++k)if(plan[k].click==click){
                group.append(k);total=qMax(total,plan[k].endMs);
            }
            const int shown=qMin(4,int(group.size()));
            const int offset=qBound(0,int(group.indexOf(selected))-shown/2,qMax(0,int(group.size())-shown));
            const int w=560,h=104,axisLeft=76,axisRight=w-16,axisWidth=axisRight-axisLeft;
            QPixmap pix(w,h);pix.fill(QColor("#FFFFFF"));
            QPainter painter(&pix);painter.setRenderHint(QPainter::Antialiasing);
            const int requestedSpan=timelineScale->currentData().toInt();
            const int fullSpan=qMax(1000,total);
            // Keep both handles of the selected effect visible, including
            // long effects in a small requested time window.
            const int span=requestedSpan>0?qMin(fullSpan,qMax(requestedSpan,plan[selected].endMs-plan[selected].startMs+200)):fullSpan;
            const int origin=requestedSpan>0?qBound(0,(plan[selected].startMs+plan[selected].endMs-span)/2,fullSpan-span):0;
            timelineGraphic->spanMs=span;timelineGraphic->originMs=origin;
            painter.setPen(QColor("#64748B"));auto font=painter.font();font.setPixelSize(10);painter.setFont(font);
            for(int tick=0;tick<=4;++tick){
                const int x=axisLeft+axisWidth*tick/4;
                painter.setPen(QColor("#E2E8F0"));painter.drawLine(x,18,x,h-5);
                painter.setPen(QColor("#64748B"));
                const QString label=QString::number((origin+span*tick/4.0)/1000.0,'f',span<=2000?2:1)+QStringLiteral("s");
                painter.drawText(QRectF(x-25,0,50,17),Qt::AlignCenter,label);
            }
            for(int k=0;k<shown;++k){
                const int row=group[offset+k];const int y=22+k*19;
                timelineGraphic->visibleRows.append(row);
                const auto& p=plan[row];const auto& o=effects[row];
                painter.setPen(QColor("#334155"));
                painter.drawText(QRectF(3,y,70,16),Qt::AlignLeft|Qt::AlignVCenter,
                    QObject::tr("Dòng %1").arg(row+1));
                if(p.endMs<origin||p.startMs>origin+span)continue;
                const qreal x=axisLeft+qreal(axisWidth)*(p.startMs-origin)/span;
                const qreal end=axisLeft+qreal(axisWidth)*(p.endMs-origin)/span;
                const qreal left=qBound(qreal(axisLeft),x,qreal(axisRight-3));
                const QRectF bar(left,y+2,qBound(qreal(3),end-left,qreal(axisRight)-left),12);
                timelineGraphic->visibleBars.insert(row,bar);
                painter.setBrush(ppttransition::emphasisEffect(o)?QColor("#2563EB"):o.exit?QColor("#B45309"):QColor("#0F766E"));
                painter.setPen(row==selected?QPen(QColor("#172554"),2):QPen(Qt::NoPen));
                painter.drawRoundedRect(bar,3,3);
                if(row==list->currentRow()){
                    timelineGraphic->selectedRow=row;
                    timelineGraphic->selectedBar=bar;
                    timelineGraphic->selectedTimed=ppttransition::timedEffect(o);
                    timelineGraphic->selectedEndVisible=p.endMs<=origin+span;
                    if(timelineGraphic->selectedTimed&&timelineGraphic->selectedEndVisible){
                        painter.setPen(QPen(QColor("#FFFFFF"),2));
                        painter.drawLine(QPointF(bar.right()-2,bar.top()+2),QPointF(bar.right()-2,bar.bottom()-2));
                    }
                }
            }
            painter.end();
            timelineGraphic->setPixmap(pix);
            timelineCaption->setText((effects.first().trigger==ppttransition::AnimationTrigger::SlideStart?
                QObject::tr("Khi vào slide · nhóm %1 · %2 hiệu ứng · %3 giây%4"):
                QObject::tr("Nhấp %1 · %2 hiệu ứng · %3 giây%4"))
                .arg(click).arg(group.size()).arg(total/1000.0,0,'f',2)
                .arg(group.size()>shown?QObject::tr(" · đang xem %1–%2").arg(offset+1).arg(offset+shown):QString()));
        };
        QObject::connect(timelineScale,&QComboBox::currentIndexChanged,&dialog,[&](int){drawTimeline();});
        auto selectGroup=[&](int index){
            if(index<0||index>=groupPicker->count())return;
            const int row=groupPicker->itemData(index).toInt();
            if(timelineGraphic->rowSelected)timelineGraphic->rowSelected(row);
            // A pending form edit can veto the selection; restore the
            // picker to the actual selection instead of showing stale state.
            drawTimeline();
        };
        QObject::connect(groupPicker,qOverload<int>(&QComboBox::activated),&dialog,selectGroup);
        QObject::connect(previousGroup,&QPushButton::clicked,&dialog,[&]{selectGroup(groupPicker->currentIndex()-1);});
        QObject::connect(nextGroup,&QPushButton::clicked,&dialog,[&]{selectGroup(groupPicker->currentIndex()+1);});
        auto updateTimeline=[&] {
            QList<ppttransition::AnimationTiming> plan;
            const auto result=ppttransition::planAnimation(effects,&plan);
            for(int i=0;i<effects.size() && i<list->count();++i){
                const auto& o=effects[i];const int ix=shape->findData(o.shapeId);
                const QString time=result.ok?(effects.first().trigger==ppttransition::AnimationTrigger::SlideStart?
                    QObject::tr("Tự chạy · nhóm %1 · %2–%3 s"):QObject::tr("Nhấp %1 · %2–%3 s")).arg(plan[i].click)
                    .arg(plan[i].startMs/1000.0,0,'f',2).arg(plan[i].endMs/1000.0,0,'f',2):QObject::tr("Chưa hợp lệ");
                list->item(i)->setText(QObject::tr("%1. %2 · %3 · %4 · %5")
                    .arg(i+1).arg(shape->itemText(ix)).arg((!ppttransition::emphasisEffect(o)?direction->itemText(o.exit?1:0)+QStringLiteral(" · "):QString())+effect->itemText(effectIndex(o)))
                    .arg(trigger->itemText(int(o.trigger)),time));
            }
            bb->button(QDialogButtonBox::Ok)->setEnabled(result.ok||effects.isEmpty());
            bb->button(QDialogButtonBox::Ok)->setText(appendPending?QObject::tr("Thêm và áp dụng"):
                effects.isEmpty()?(editing?QObject::tr("Xóa hết Animation"):QObject::tr("Áp dụng hiệu ứng này")):QObject::tr("Áp dụng %1 hiệu ứng").arg(effects.size()));
            drawTimeline();
            note->setText(effects.isEmpty()?(editing?QObject::tr("Đã bỏ tất cả hiệu ứng khỏi danh sách. Áp dụng để xác nhận xóa trên slide này."):QObject::tr("Bấm Áp dụng để tạo một hiệu ứng hoặc + Thêm để soạn nhiều hiệu ứng.")):
                result.ok?QObject::tr("Timeline dự kiến theo từng lần nhấp. Mỗi đối tượng có tối đa một hiệu ứng vào rồi một hiệu ứng ra, không chồng thời gian. Chưa phát thử trực tiếp; kiểm tra trong PowerPoint sau khi xuất."):result.error);
        };
        int formRow=-1;
        auto pendingRowEdit=[&]{
            return formRow>=0&&formRow<effects.size()&&!sameEffect(read(),effects[formRow]);
        };
        auto allowSequenceChange=[&]{
            if(!pendingRowEdit())return true;
            note->setText(QObject::tr("Cập nhật dòng đang chỉnh hoặc bấm Bỏ thay đổi trước khi thao tác khác."));
            return false;
        };
        list->canReorder=allowSequenceChange;
        auto launchDraftPreview=[&](bool onlyGroup){
            if(!allowSequenceChange())return;
            const QString playerRoot=QCoreApplication::applicationDirPath()+"/ppt-native";
            const QString executable=playerRoot+"/dung-pptnativeprobe.exe";
            if(!QFileInfo(executable).isFile()){
                note->setText(QObject::tr("Thiếu bộ phát OOXML. Cài hoặc Repair Dũng Office để phát thử."));return;
            }
            auto candidate=effects;
            if(appendPending||candidate.isEmpty())candidate.append(read());
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=ppttransition::planAnimation(candidate,&plan);
            if(!valid.ok){note->setText(valid.error);return;}
            int selectedGroup=-1;
            if(onlyGroup){
                const int row=list->currentRow();
                if(row<0||row>=plan.size()){note->setText(QObject::tr("Chọn một hiệu ứng trong nhóm cần phát."));return;}
                selectedGroup=0;
                for(int k=1;k<=row;++k)if(plan[k].click!=plan[k-1].click)++selectedGroup;
            }
            const auto handoff=std::make_shared<QTemporaryDir>();
            const QString copy=handoff->filePath("animation-preview.pptx");
            if(!handoff->isValid()){
                note->setText(QObject::tr("Không tạo được thư mục xem thử."));return;
            }
            // Apply only to a disposable package. Never reload the editor or
            // modify its undo history when previewing an uncommitted draft.
            const auto result=(editing||replacing)?
                ppttransition::createReplaceAnimationSequenceCopy(source,copy,page,candidate,expectedSource):
                ppttransition::createAnimationSequenceCopy(source,copy,page,candidate,expectedSource);
            if(!result.ok){note->setText(result.error);return;}
            ft::ZipReader zip;QString why;QByteArray xml;
            if(!zip.open(copy,&why)){note->setText(why);return;}
            const auto* entry=zip.find(slides.at(page-1));
            dung::pptmodel::TimingTree timing;
            QVector<dung::pptmodel::AnimationGroup> groups;
            if(!entry||!zip.read(*entry,&xml,&why,32LL*1024*1024)||
               !dung::pptmodel::readTimingTree(xml,&timing)||
               !dung::pptmodel::compileAnimationGroups(timing,&groups)){
                note->setText(QObject::tr("Bộ phát OOXML chưa hỗ trợ đầy đủ chuỗi này. Không thay bằng Fade hoặc bỏ qua hiệu ứng."));return;
            }
            auto* process=new QProcess(qApp);
            const QPointer<QPushButton> button(previewDraft),groupButton(previewGroup);
            const QPointer<QLabel> status(note);
            previewDraft->setEnabled(false);previewGroup->setEnabled(false);
            process->setWorkingDirectory(playerRoot);
            process->setProgram(executable);
            QStringList args{copy,QString::number(page-1)};
            if(onlyGroup)args<<QStringLiteral("--preview-group")<<QString::number(selectedGroup);
            process->setArguments(args);
            QObject::connect(process,&QProcess::finished,process,[process,handoff,button,groupButton,status](int code,QProcess::ExitStatus state){
                if(button)button->setEnabled(true);if(groupButton)groupButton->setEnabled(true);
                if(status)status->setText(state==QProcess::NormalExit&&code==0?
                    QObject::tr("Đã đóng bản phát thử. Bản nháp chưa được lưu."):
                    QObject::tr("Bộ phát thử kết thúc bất thường. Bản nháp vẫn được giữ nguyên."));
                process->deleteLater();
            });
            QObject::connect(process,&QProcess::errorOccurred,process,[process,handoff,button,groupButton,status](QProcess::ProcessError error){
                if(error!=QProcess::FailedToStart)return;
                if(button)button->setEnabled(true);if(groupButton)groupButton->setEnabled(true);
                if(status)status->setText(QObject::tr("Không khởi động được bộ phát thử OOXML."));
                process->deleteLater();
            });
            note->setText(onlyGroup?QObject::tr("Phát thử nhóm %1. Space: dừng/phát; ←/→: tua 0,1 giây; Shift: 1 giây; Ctrl: 16 ms; R: phát lại; Esc: đóng. Chưa lưu bản nháp.").arg(selectedGroup+1):QObject::tr("Phát thử slide %1. Nhấp chuột để chạy nhóm tiếp theo; Esc để đóng. Chưa lưu bản nháp.").arg(page));
            process->start();
        };
        QObject::connect(previewDraft,&QPushButton::clicked,&dialog,[&]{launchDraftPreview(false);});
        QObject::connect(previewGroup,&QPushButton::clicked,&dialog,[&]{launchDraftPreview(true);});
        auto refresh = [&](int row) {
            formRow=-1;
            { QSignalBlocker block(list);list->clear();
              for(int i=0;i<effects.size();++i){auto* item=new QListWidgetItem(list);item->setData(Qt::UserRole,i);}
              updateTimeline();
            }
            list->setCurrentRow(row);
            drawTimeline();
            edit->setEnabled(row>=0);remove->setEnabled(row>=0);
            up->setEnabled(row>0);down->setEnabled(row>=0&&row+1<effects.size());
            updateEditMode(row);
        };
        // History is local to this editor; no file writes or document reloads.
        struct DraftState {
            QList<ppttransition::AnimationOptions> effects;
            int row=-1;
        };
        QList<DraftState> undoStates,redoStates;
        auto updateHistoryButtons=[&]{
            undoDraft->setEnabled(!undoStates.isEmpty());
            redoDraft->setEnabled(!redoStates.isEmpty());
        };
        auto snapshotDraft=[&]()->DraftState{return {effects,list->currentRow()};};
        auto equalSequence=[&](const QList<ppttransition::AnimationOptions>& previous){
            if(previous.size()!=effects.size())return false;
            for(int i=0;i<effects.size();++i)if(!sameEffect(previous[i],effects[i]))return false;
            return true;
        };
        auto recordDraft=[&](const DraftState& previous){
            if(equalSequence(previous.effects))return;
            undoStates.append(previous);
            if(undoStates.size()>50)undoStates.removeFirst();
            redoStates.clear();updateHistoryButtons();
        };
        auto restoreDraft=[&](const DraftState& state){
            effects=state.effects;
            appendPending=false;
            refresh(effects.isEmpty()?-1:qBound(0,state.row,int(effects.size())-1));
        };
        QObject::connect(undoDraft,&QPushButton::clicked,&dialog,[&]{
            if(undoStates.isEmpty()||!allowSequenceChange())return;
            redoStates.append(snapshotDraft());
            restoreDraft(undoStates.takeLast());updateHistoryButtons();
            note->setText(QObject::tr("Đã hoàn tác thay đổi trong danh sách đang soạn."));
        });
        QObject::connect(redoDraft,&QPushButton::clicked,&dialog,[&]{
            if(redoStates.isEmpty()||!allowSequenceChange())return;
            undoStates.append(snapshotDraft());
            restoreDraft(redoStates.takeLast());updateHistoryButtons();
            note->setText(QObject::tr("Đã làm lại thay đổi trong danh sách đang soạn."));
        });
        // Preview and commit share the same proposal and validation. Mouse
        // movement never changes the draft sequence or writes the document.
        auto proposeTiming=[&](int row,int deltaMs,bool resizeEnd,
                QList<ppttransition::AnimationOptions>& proposed,
                QList<ppttransition::AnimationTiming>& plan)->ppttransition::Result{
            if(row!=list->currentRow()||row<0||row>=effects.size())
                return {false,QObject::tr("Chọn lại hiệu ứng trước khi kéo.")};
            if(!sameEffect(read(),effects[row]))
                return {false,QObject::tr("Cập nhật thông số đang sửa trước khi kéo Timeline.")};
            proposed=effects;
            auto& o=proposed[row];
            if(resizeEnd){
                if(!ppttransition::timedEffect(o))return {false,QObject::tr("Hiệu ứng tức thời không có thời lượng.")};
                o.durationMs=qBound(100,o.durationMs+qRound(deltaMs/((o.autoReverse?2.0:1.0)*o.repeatCount)),10000);
            }else o.delayMs=qBound(0,o.delayMs+deltaMs,30000);
            return ppttransition::planAnimation(proposed,&plan);
        };
        timelineGraphic->timingPreview=[&](int row,int deltaMs,bool resizeEnd,QRectF& bar,QString& message){
            QList<ppttransition::AnimationOptions> proposed;
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=proposeTiming(row,deltaMs,resizeEnd,proposed,plan);
            if(!valid.ok){message=valid.error;return false;}
            const auto& o=proposed.at(row);
            const auto& timing=plan.at(row);
            const qreal start=76+468.0*(timing.startMs-timelineGraphic->originMs)/qMax(1,timelineGraphic->spanMs);
            const qreal end=76+468.0*(timing.endMs-timelineGraphic->originMs)/qMax(1,timelineGraphic->spanMs);
            const qreal left=qBound(76.0,start,541.0);
            bar=QRectF(left,timelineGraphic->selectedBar.y(),qBound(3.0,end-left,544.0-left),12);
            message=QObject::tr("%1: %2 s · Thả chuột để cập nhật")
                .arg(resizeEnd?QObject::tr("Thời lượng"):QObject::tr("Độ trễ"))
                .arg((resizeEnd?o.durationMs*(o.autoReverse?2:1)*o.repeatCount:o.delayMs)/1000.0,0,'f',3);
            return true;
        };
        timelineGraphic->timingDragged=[&](int row,int deltaMs,bool resizeEnd){
            QList<ppttransition::AnimationOptions> proposed;
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=proposeTiming(row,deltaMs,resizeEnd,proposed,plan);
            if(!valid.ok){note->setText(valid.error);return;}
            if(sameEffect(proposed.at(row),effects[row]))return;
            const auto previous=snapshotDraft();
            effects=proposed;
            recordDraft(previous);
            refresh(row);
            note->setText(QObject::tr("Đã chỉnh Timeline. Bấm Áp dụng để lưu vào slide."));
        };
        auto syncOrder=[&] {
            if(list->count()!=effects.size())return false;
            QList<ppttransition::AnimationOptions> ordered;QSet<int> seen;
            for(int i=0;i<list->count();++i){
                bool ok=false;const int index=list->item(i)->data(Qt::UserRole).toInt(&ok);
                if(!ok || index<0 || index>=effects.size() || seen.contains(index))return false;
                ordered.append(effects[index]);seen.insert(index);
            }
            effects=ordered;return true;
        };
        list->orderChanged=[&] {
            const int selected=list->currentRow();
            const auto previous=snapshotDraft();
            if(!syncOrder()){
                refresh(qBound(-1,selected,int(effects.size())-1));
                note->setText(QObject::tr("Không xác minh được thứ tự kéo thả. Đã giữ thứ tự trước đó."));
                return;
            }
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=ppttransition::planAnimation(effects,&plan);
            if(!valid.ok){
                effects=previous.effects;
                refresh(qBound(0,previous.row,int(effects.size())-1));
                note->setText(valid.error);
                return;
            }
            recordDraft(previous);
            refresh(selected);
        };
        auto duplicate = [&](const ppttransition::AnimationOptions& candidate, int except) {
            for (int i=0;i<effects.size();++i)
                if (i!=except && effects[i].shapeId==candidate.shapeId && effects[i].exit==candidate.exit && !ppttransition::emphasisEffect(effects[i])&&!ppttransition::emphasisEffect(candidate)) return true;
            return false;
        };
        QObject::connect(list,&QListWidget::currentRowChanged,&dialog,[&](int row) {
            if(row!=formRow&&!allowSequenceChange()){
                QSignalBlocker block(list);
                list->setCurrentRow(formRow);
                return;
            }
            formRow=row;
            drawTimeline();
            edit->setEnabled(row>=0); remove->setEnabled(row>=0); up->setEnabled(row>0); down->setEnabled(row>=0 && row+1<effects.size());
            if (row<0 || row>=effects.size()){updateEditMode(row);return;}
            if(appendPending){
                appendPending=false;
                bb->button(QDialogButtonBox::Ok)->setText(QObject::tr("Áp dụng %1 hiệu ứng").arg(effects.size()));
            }
            const auto& o=effects[row];
            // Populate the whole form before starting one coherent sample.
            // Effect/direction signals otherwise start a preview with stale timing.
            {
                QSignalBlocker blockEffect(effect),blockDirection(direction);
                shape->setCurrentIndex(shape->findData(o.shapeId));
                effect->setCurrentIndex(effectIndex(o));
                direction->setCurrentIndex(o.exit?1:0);
                pathInput->setText(o.motionPath.isEmpty()?QStringLiteral("M 0 0 L 0.25 0 E"):o.motionPath);spinAmount->setValue(o.spinDegrees?o.spinDegrees:360);scaleAmount->setValue(o.scalePercent?o.scalePercent:150);reverseEffect->setChecked(o.autoReverse);holdEffect->setChecked(o.holdFinal);repeatEffect->setValue(o.repeatCount);
                {QSignalBlocker a(smoothStart),b(smoothEnd);smoothStart->setMaximum(100);smoothEnd->setMaximum(100);smoothStart->setValue(o.smoothStart);smoothEnd->setValue(o.smoothEnd);smoothStart->setMaximum(100-o.smoothEnd);smoothEnd->setMaximum(100-o.smoothStart);}
                {QSignalBlocker blockAdvanced(advanced);advanced->setChecked(o.autoReverse||!o.holdFinal||o.repeatCount>1||o.smoothStart||o.smoothEnd);}
                updatePathControls();
                duration->setValue(o.durationMs/1000.0);
                delay->setValue(o.delayMs/1000.0);
                trigger->setCurrentIndex(int(o.trigger));
                duration->setEnabled(effect->currentIndex()>0);
            }
            updateEditMode(row);
            updateTotalTime();playSample();
        });
        QObject::connect(discardEdit,&QPushButton::clicked,&dialog,[&]{
            if(formRow>=0&&formRow<effects.size()){
                const int row=formRow;
                refresh(row);
                note->setText(QObject::tr("Đã khôi phục thông số của hiệu ứng đang chọn."));
            }
        });
        QObject::connect(newEffect,&QPushButton::clicked,&dialog,[&]{
            const int row=list->currentRow();
            if(row>=0&&row<effects.size()&&!sameEffect(read(),effects[row])){
                note->setText(QObject::tr("Bấm Cập nhật dòng trước khi soạn hiệu ứng mới."));
                return;
            }
            appendPending=true;
            list->setCurrentRow(-1);
            trigger->setCurrentIndex(!effects.isEmpty()&&effects.first().trigger==ppttransition::AnimationTrigger::SlideStart?1:0);
            updateEditMode(-1);
            bb->button(QDialogButtonBox::Ok)->setText(QObject::tr("Thêm và áp dụng"));
            note->setText(QObject::tr("Chọn đối tượng, hiệu ứng rồi thêm vào danh sách hoặc áp dụng ngay."));
            shape->setFocus();
        });
        QObject::connect(add,&QPushButton::clicked,&dialog,[&] {
            const auto o=read();
            if (effects.size()>=100 || duplicate(o,-1)) { QMessageBox::information(&dialog,QObject::tr("Animation"),QObject::tr("Đối tượng đã có hiệu ứng cùng loại vào/ra hoặc danh sách đủ 100 dòng.")); return; }
            auto proposed=effects;proposed.append(o);
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=ppttransition::planAnimation(proposed,&plan);
            if(!valid.ok){note->setText(valid.error);return;}
            const auto previous=snapshotDraft();
            appendPending=false;
            effects=proposed;recordDraft(previous);refresh(int(effects.size())-1);
        });
        QObject::connect(edit,&QPushButton::clicked,&dialog,[&] {
            const int row=list->currentRow(); if(row<0) return; const auto o=read();
            if(duplicate(o,row)) { QMessageBox::information(&dialog,QObject::tr("Animation"),QObject::tr("Đối tượng đã có hiệu ứng cùng loại vào/ra ở dòng khác.")); return; }
            auto proposed=effects;proposed[row]=o;
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=ppttransition::planAnimation(proposed,&plan);
            if(!valid.ok){note->setText(valid.error);return;}
            const auto previous=snapshotDraft();
            effects=proposed;recordDraft(previous);refresh(row);
        });
        QObject::connect(quick,&QPushButton::clicked,&dialog,[&] {
            if(!allowSequenceChange())return;
            QList<ppttransition::Shape> chosen;
            const auto selection=ppttransition::selectPresetShapes(shapes,selectedIds,&chosen);
            if(!selection.ok){QMessageBox::warning(&dialog,QObject::tr("Animation nhanh"),selection.error);return;}
            QList<ppttransition::AnimationOptions> candidate;
            const auto valid=ppttransition::makeAnimationPreset(chosen,ppttransition::AnimationPreset(preset->currentIndex()),&candidate);
            if(!valid.ok){QMessageBox::warning(&dialog,QObject::tr("Animation nhanh"),valid.error);return;}
            if(!effects.isEmpty() && QMessageBox::question(&dialog,QObject::tr("Animation nhanh"),
                QObject::tr("Thay danh sách đang soạn bằng mẫu %1?").arg(preset->currentText()),
                QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            const auto previous=snapshotDraft();
            appendPending=false;
            effects=candidate;recordDraft(previous);
            refresh(0);
        });
        auto changeOrder=[&](int delta){
            const int row=list->currentRow(),next=row+delta;
            if(row<0||next<0||next>=effects.size()||!allowSequenceChange())return;
            auto proposed=effects;proposed.swapItemsAt(row,next);
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=ppttransition::planAnimation(proposed,&plan);
            if(!valid.ok){note->setText(valid.error);return;}
            const auto previous=snapshotDraft();
            effects=proposed;recordDraft(previous);refresh(next);
        };
        QObject::connect(up,&QPushButton::clicked,&dialog,[&]{changeOrder(-1);});
        QObject::connect(down,&QPushButton::clicked,&dialog,[&]{changeOrder(1);});
        QObject::connect(remove,&QPushButton::clicked,&dialog,[&] {
            const int row=list->currentRow();
            if(row<0||row>=effects.size()||!allowSequenceChange())return;
            auto proposed=effects;proposed.removeAt(row);
            if(!proposed.isEmpty()){
                // Removing the first row of a click group must leave an
                // explicit click boundary, not an orphaned With/After trigger.
                if(effects[row].trigger==ppttransition::AnimationTrigger::SlideStart&&row==0){
                    proposed[0].trigger=ppttransition::AnimationTrigger::SlideStart;
                }else if(effects[row].trigger==ppttransition::AnimationTrigger::Click&&row<proposed.size()&&
                   proposed[row].trigger!=ppttransition::AnimationTrigger::Click){
                    if(QMessageBox::question(&dialog,QObject::tr("Xóa hiệu ứng"),
                        QObject::tr("Hiệu ứng kế tiếp sẽ bắt đầu khi nhấp chuột để giữ nhóm phát. Tiếp tục?"),
                        QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
                    proposed[row].trigger=ppttransition::AnimationTrigger::Click;
                }
                QList<ppttransition::AnimationTiming> plan;
                const auto valid=ppttransition::planAnimation(proposed,&plan);
                if(!valid.ok){note->setText(valid.error);return;}
            }
            const auto previous=snapshotDraft();
            effects=proposed;recordDraft(previous);refresh(qMin(row,int(effects.size())-1));
        });
        QObject::connect(bb,&QDialogButtonBox::accepted,&dialog,[&]{
            if(!syncOrder()){QMessageBox::warning(&dialog,QObject::tr("Animation"),QObject::tr("Thứ tự chưa hợp lệ; chưa xuất."));return;}
            if(editing&&effects.isEmpty()&&!appendPending){
                if(QMessageBox::question(&dialog,QObject::tr("Xóa Animation"),
                    QObject::tr("Xóa tất cả Animation trên slide %1? Các slide khác giữ nguyên.").arg(page),
                    QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes)dialog.accept();
                return;
            }
            const int selected=list->currentRow();
            if(selected>=0&&selected<effects.size()&&!sameEffect(read(),effects[selected])){
                const auto answer=QMessageBox::question(&dialog,QObject::tr("Cập nhật dòng Animation"),
                    QObject::tr("Thông số của dòng %1 đã thay đổi. Áp dụng thay đổi này vào dòng đang chọn trước khi lưu?").arg(selected+1),
                    QMessageBox::Yes|QMessageBox::No|QMessageBox::Cancel,QMessageBox::Yes);
                if(answer==QMessageBox::Cancel)return;
                if(answer==QMessageBox::Yes){
                    const auto changed=read();
                    if(duplicate(changed,selected)){
                        QMessageBox::information(&dialog,QObject::tr("Animation"),QObject::tr("Đối tượng đã có hiệu ứng cùng loại vào/ra ở dòng khác."));return;
                    }
                    auto proposed=effects;proposed[selected]=changed;
                    QList<ppttransition::AnimationTiming> validation;
                    const auto validChange=ppttransition::planAnimation(proposed,&validation);
                    if(!validChange.ok){note->setText(validChange.error);return;}
                    effects=proposed;refresh(selected);
                }
            }
            auto candidate=effects;
            if(appendPending){
                const auto o=read();
                if(candidate.size()>=100||duplicate(o,-1)){
                    QMessageBox::information(&dialog,QObject::tr("Animation"),QObject::tr("Đối tượng đã có hiệu ứng cùng loại vào/ra hoặc danh sách đủ 100 dòng."));return;
                }
                candidate.append(o);
            }else if(candidate.isEmpty())candidate.append(read());
            QList<ppttransition::AnimationTiming> plan;
            const auto valid=ppttransition::planAnimation(candidate,&plan);
            if(!valid.ok){note->setText(valid.error);return;}
            if(replacing && QMessageBox::question(&dialog,QObject::tr("Thay toàn bộ Animation"),
                QObject::tr("Thay toàn bộ Animation cũ trên slide %1 bằng %2 hiệu ứng mới? Các slide khác không thay đổi.").arg(page).arg(candidate.size()),
                QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            effects=candidate;
            dialog.accept();
        }); QObject::connect(bb,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        refresh(editing&&!appendMode?(rowEdit?requestedRow:0):-1);
        if(appendMode&&!effects.isEmpty()&&effects.first().trigger==ppttransition::AnimationTrigger::SlideStart)
            trigger->setCurrentIndex(int(ppttransition::AnimationTrigger::WithPrevious));
        if (appendPending){
            bb->button(QDialogButtonBox::Ok)->setText(QObject::tr("Thêm và áp dụng"));
            note->setText(QObject::tr("Chọn đối tượng và hiệu ứng, rồi bấm Thêm và áp dụng; hoặc + Thêm để soạn nhiều hiệu ứng. Chọn một dòng để chỉnh sửa."));
        }
        if (dialog.exec()!=QDialog::Accepted || (effects.isEmpty()&&!editing)) return true;
        // Opening and applying an untouched editor should not replace the document or its undo history.
        if(editing&&effects.size()==existing.size()){
            bool same=true;
            for(int i=0;i<effects.size();++i){
                const auto& x=effects[i];const auto& y=existing[i];
                if(!sameEffect(x,y)){
                    same=false;break;
                }
            }
            if(same)return true;
        }
        QTemporaryDir output;
        if(!output.isValid()){QMessageBox::warning(tab,QObject::tr("Animation"),QObject::tr("Không tạo được bản làm việc tạm."));return true;}
        const auto dest=output.filePath(QStringLiteral("applied.pptx"));
        const auto result=effects.isEmpty()?ppttransition::createClearAnimationCopy(source,dest,page,expectedSource):
            (replacing||editing)?ppttransition::createReplaceAnimationSequenceCopy(source,dest,page,effects,expectedSource):
            ppttransition::createAnimationSequenceCopy(source,dest,page,effects,expectedSource);
        if(!result.ok)QMessageBox::warning(tab,QObject::tr("Animation"),result.error);
        else emit tab->applyPresentationRequested(dest,page-1,effects.isEmpty()?-1:1);
    } else if (transitionQuick) {
         const QString source = choosePptxSource(tab,snapshot);
        if (source.isEmpty()) return true;
        const auto expectedSource=ppttransition::sourceFingerprint(source);
        if(expectedSource.isEmpty()){
            QMessageBox::warning(tab,QObject::tr("PPTX nguồn"),QObject::tr("Không đọc được tệp nguồn. Chưa tạo bản sao."));
            return true;
        }

        QString error;
        const auto slides = ppttransition::slideEntries(source, &error);
        if (slides.isEmpty()) { QMessageBox::warning(tab, QObject::tr("Transition"), error); return true; }
        QDialog dialog(tab); dialog.setWindowTitle(QObject::tr("Transition · Slide hiện tại"));
        auto* root = new QVBoxLayout(&dialog);
        auto* form = new QFormLayout;
        auto* page = new QSpinBox; page->setRange(1, slides.size()); page->setValue(qBound(1, d->currentPart()+1, int(slides.size())));
        auto* rangeEnd=new QSpinBox;rangeEnd->setRange(1,slides.size());rangeEnd->setValue(page->value());
        QObject::connect(page,qOverload<int>(&QSpinBox::valueChanged),&dialog,[rangeEnd](int first){rangeEnd->setMinimum(first);if(rangeEnd->value()<first)rangeEnd->setValue(first);});
        auto* all=new QCheckBox(QObject::tr("Áp dụng cho tất cả slide"));
        QObject::connect(all,&QCheckBox::toggled,&dialog,[page,rangeEnd,slides](bool enabled){
            if(enabled){page->setValue(1);rangeEnd->setValue(int(slides.size()));}
            page->setEnabled(!enabled);rangeEnd->setEnabled(!enabled);
        });
        auto* effect = new QComboBox;
        effect->addItems({QObject::tr("Không hiệu ứng"), QObject::tr("Mờ dần"), QObject::tr("Đẩy sang trái"), QObject::tr("Quét sang trái"), QObject::tr("Hòa tan"),
            QObject::tr("Đẩy sang phải"),QObject::tr("Đẩy lên trên"),QObject::tr("Đẩy xuống dưới"),
            QObject::tr("Quét sang phải"),QObject::tr("Quét lên trên"),QObject::tr("Quét xuống dưới"),
            QObject::tr("Morph · chuyển động đối tượng"),
            QObject::tr("Cover · phủ sang trái"),QObject::tr("Cover · phủ sang phải"),QObject::tr("Cover · phủ lên trên"),QObject::tr("Cover · phủ xuống dưới"),
            QObject::tr("Pull · kéo sang trái"),QObject::tr("Pull · kéo sang phải"),QObject::tr("Pull · kéo lên trên"),QObject::tr("Pull · kéo xuống dưới"),
            QObject::tr("Cover · chéo trái trên"),
            QObject::tr("Cover · chéo phải trên"),
            QObject::tr("Cover · chéo trái dưới"),
            QObject::tr("Cover · chéo phải dưới"),
            QObject::tr("Pull · chéo trái trên"),
            QObject::tr("Pull · chéo phải trên"),
            QObject::tr("Pull · chéo trái dưới"),
            QObject::tr("Pull · chéo phải dưới"),
            QObject::tr("Split · ngang mở ra"),
            QObject::tr("Split · ngang thu vào"),
            QObject::tr("Split · dọc mở ra"),
            QObject::tr("Split · dọc thu vào"),
            QObject::tr("Blinds · rèm ngang"),
            QObject::tr("Blinds · rèm dọc"),
            QObject::tr("Checkerboard · ngang"),
            QObject::tr("Checkerboard · dọc"),
            QObject::tr("Circle · vòng tròn"),
            QObject::tr("Diamond · hình thoi"),
            QObject::tr("Wheel · 1 nan"),
            QObject::tr("Wheel · 2 nan"),
            QObject::tr("Wheel · 3 nan"),
            QObject::tr("Wheel · 4 nan"),
            QObject::tr("Wheel · 8 nan")});
        int initialTransition=id==QLatin1String("ppt.transitionPush")?2:id==QLatin1String("ppt.transitionWipe")?3:id==QLatin1String("ppt.transitionDissolve")?4:1;
        if(id.startsWith(QLatin1String("ppt.transitionEffect."))){
            bool ok=false;const int index=id.section(QLatin1Char('.'),-1).toInt(&ok);
            if(!ok||index<0||index>=effect->count())return true;
            initialTransition=index;
        }
        auto timingAt=[&](int part){
            ft::ZipReader zip;QString why;QByteArray xml;
            if(part>=0&&part<slides.size()&&zip.open(source,&why)){
                const auto* entry=zip.find(slides[part]);
                if(entry&&zip.read(*entry,&xml,&why,32LL*1024*1024))return slideshow::nativeSlideTiming(xml);
            }
            return slideshow::NativeSlideTiming{};
        };
        const auto originalTiming=timingAt(page->value()-1);
        const int morphIndex=int(ppttransition::Effect::Morph);
        if(originalTiming.morphMs>0&&id==QLatin1String("ppt.transition"))initialTransition=morphIndex;
        effect->setCurrentIndex(initialTransition);
        auto* speed = new QComboBox; speed->addItems({QObject::tr("Chậm"), QObject::tr("Vừa"), QObject::tr("Nhanh")}); speed->setCurrentIndex(1);
        auto* morphDuration=new QSpinBox(&dialog);
        morphDuration->setRange(100,10000);morphDuration->setSingleStep(100);
        morphDuration->setSuffix(QStringLiteral(" ms"));
        morphDuration->setValue(originalTiming.morphMs>=100?qMin(10000,originalTiming.morphMs):2000);
        auto* click = new QCheckBox(QObject::tr("Chuyển khi bấm chuột")); click->setChecked(true);
        auto* seconds = new QSpinBox; seconds->setRange(0, 600); seconds->setSpecialValueText(QObject::tr("Tắt tự chuyển"));
        if(id==QLatin1String("ppt.transitionNote"))seconds->setValue(5);
        form->addRow(QObject::tr("Từ slide"),page);form->addRow(QObject::tr("Đến slide"),rangeEnd);form->addRow(all);
        rangeEnd->setMinimum(page->value());
        form->addRow(QObject::tr("Hiệu ứng"), effect);
        form->addRow(QObject::tr("Tốc độ"), speed);
        form->addRow(QObject::tr("Thời lượng Morph"),morphDuration);
        auto* preserveAdvance=new QCheckBox(QObject::tr("Giữ cách tự chuyển của Morph đã có"),&dialog);
        preserveAdvance->setChecked(true);
        preserveAdvance->setToolTip(QObject::tr("Khi sửa Morph đã có, giữ nguyên bấm chuột, thời điểm tự chuyển và tốc độ cũ. Slide chưa có Morph vẫn dùng thiết lập bên dưới."));
        form->addRow(preserveAdvance);
        form->addRow(click); form->addRow(QObject::tr("Tự chuyển sau (giây)"), seconds); root->addLayout(form);
        auto syncMorphControls=[&]{
            const bool morph=effect->currentIndex()==morphIndex;
            speed->setEnabled(!morph);morphDuration->setEnabled(morph);
            if(auto* label=form->labelForField(morphDuration))label->setVisible(morph);
            morphDuration->setVisible(morph);
            preserveAdvance->setVisible(morph);
            if(auto* label=form->labelForField(speed))label->setVisible(!morph);
            speed->setVisible(!morph);
        };
        QObject::connect(effect,&QComboBox::currentIndexChanged,&dialog,[&](int){syncMorphControls();});
        syncMorphControls();
        auto* sample=new QLabel(&dialog);sample->setFixedSize(320,180);sample->setAlignment(Qt::AlignCenter);
        sample->setAccessibleName(QObject::tr("Xem trước Transition trên slide thực tế"));
        auto* previewRow=new QHBoxLayout;previewRow->addWidget(sample);
        auto* previewTools=new QVBoxLayout;
        auto* replay=new QPushButton(QObject::tr("Xem lại"),&dialog);previewTools->addWidget(replay);
        auto* description=new QLabel(QObject::tr("Đang chuẩn bị hình ảnh slide…"),&dialog);
        description->setWordWrap(true);previewTools->addWidget(description);previewTools->addStretch();
        previewRow->addLayout(previewTools,1);root->addLayout(previewRow);
        auto makeFrame=[](bool second){
            QImage img(320,180,QImage::Format_ARGB32_Premultiplied);
            img.fill(second?QColor("#134E4A"):QColor("#172554"));
            QPainter painter(&img);painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);painter.setBrush(second?QColor("#5EEAD4"):QColor("#A5B4FC"));
            painter.drawRoundedRect(QRectF(208,29,83,122),12,12);
            painter.setPen(Qt::white);auto font=painter.font();font.setPixelSize(25);font.setBold(true);painter.setFont(font);
            painter.drawText(QRectF(22,40,175,65),Qt::AlignLeft|Qt::AlignVCenter,second?QObject::tr("Kết quả"):QObject::tr("Ý tưởng"));
            font.setPixelSize(13);font.setBold(false);painter.setFont(font);
            painter.drawText(QRectF(24,110,160,26),Qt::AlignLeft|Qt::AlignVCenter,second?QObject::tr("Slide 2"):QObject::tr("Slide 1"));
            return img;
        };
        QImage before=makeFrame(false),after=makeFrame(true);
        QHash<int,QImage> previewCache;
        QPointer<DocumentTab> previewTab(tab);
        auto renderPart=[&](int part)->QImage{
            if(!previewTab||previewTab->document()!=d||part<0||part>=d->partCount())return {};
            if(previewCache.contains(part))return previewCache.value(part);
            long w=0,h=0;d->documentSize(w,h);
            if(w<=0||h<=0||w>std::numeric_limits<int>::max()||h>std::numeric_limits<int>::max())return {};
            const QSize size=QSize(int(w),int(h)).scaled(640,360,Qt::KeepAspectRatio);
            if(size.isEmpty())return {};
            QImage native(size,QImage::Format_ARGB32_Premultiplied);
            if(native.isNull())return {};
            native.fill(Qt::white);
            if(!d->paintPartTile(native.bits(),part,size.width(),size.height(),0,0,int(w),int(h)))return {};
            QImage frame(320,180,QImage::Format_ARGB32_Premultiplied);frame.fill(Qt::black);
            QPainter painter(&frame);painter.setRenderHint(QPainter::SmoothPixmapTransform);
            const auto fit=size.scaled(frame.size(),Qt::KeepAspectRatio);
            painter.drawImage(QRect(QPoint((320-fit.width())/2,(180-fit.height())/2),fit),native);
            painter.end();
            if(previewCache.size()>=12)previewCache.clear();
            previewCache.insert(part,frame);return frame;
        };
        QTimer timer;timer.setInterval(16);QElapsedTimer clock;slideshow::TransitionPlan plan;
        slideshow::MorphScene morphFrom,morphTo;
        slideshow::MorphPaintPlan morphPaint;
        int morphPreviewPart=-1;
        bool playingMorph=false;
        QRectF morphViewport;
        auto clearMorphPreview=[&]{
            playingMorph=false;morphPreviewPart=-1;morphFrom={};morphTo={};morphPaint={};
        };
        auto prepareMorphPreview=[&]()->QString{
            const int target=page->value()-1;
            if(target<1)return QObject::tr("Morph cần slide trước đó.");
            if(morphPreviewPart==target&&morphPaint.valid)return {};
            clearMorphPreview();
            if(!previewTab||previewTab->document()!=d||!d->importSnapshotCurrent()||
                source!=QString::fromStdString(dung::toUtf8(d->workingCopy())))
                return QObject::tr("Cần mở bản PPTX đã lưu để xem Morph thật. Bản chưa lưu không được xuất lại chỉ để xem trước.");
            if(!d->supportsSlideLayers())return QObject::tr("Engine hiện tại chưa hỗ trợ lớp đối tượng.");
            int previous=target-1;
            static const QRegularExpression hidden(QStringLiteral("\\\"visible\\\"\\s*:\\s*\\\"?0"));
            while(previous>=0&&QString::fromStdString(d->partInfo(previous)).contains(hidden))--previous;
            if(previous<0)return QObject::tr("Không có slide trước đang hiển thị.");
            ft::ZipReader zip;QString error;QByteArray presentation;
            if(!zip.open(source,&error))return error.isEmpty()?QObject::tr("Không đọc được PPTX."):error;
            const auto* pres=zip.find(QStringLiteral("ppt/presentation.xml"));
            if(!pres||!zip.read(*pres,&presentation,&error,4LL*1024*1024))return QObject::tr("Không đọc được kích thước slide gốc.");
            const auto emu=slideshow::nativePageEmu(presentation);
            if(!emu.isValid()||emu.isEmpty())return QObject::tr("Kích thước slide không hợp lệ.");
            const QSize pixels=emu.toSize().scaled(QSize(640,360),Qt::KeepAspectRatio);
            if(pixels.isEmpty())return QObject::tr("Kích thước xem trước không hợp lệ.");
            QHash<QString,QString> digests;
            QHash<QString,slideshow::MorphMediaPreview> mediaCache;
            auto load=[&](int part,bool initial,slideshow::MorphScene* scene){
                const auto* entry=zip.find(slides[part]);QByteArray xml;
                if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024))return false;
                QVector<slideshow::MorphObject> objects;
                QHash<QString,slideshow::MorphMediaPreview> media;
                const auto keys=slideshow::morphMediaKeys(zip,slides[part],digests,&media,&mediaCache);
                if(!slideshow::morphObjects(xml,&objects,keys,media))return false;
                return slideshow::loadMorphScene(*d,source,slides[part],part,emu,objects,initial,pixels.width(),pixels.height(),scene,&error);
            };
            slideshow::MorphScene from,to;
            if(!load(previous,false,&from)||!load(target,true,&to))return error.isEmpty()?QObject::tr("Không tách được đối tượng Morph."):error;
            auto prepared=slideshow::prepareMorphPaint(from,to,slideshow::matchMorphObjects(from.objects,to.objects));
            if(!prepared.valid)return QObject::tr("Không tạo được cặp đối tượng Morph.");
            // Independently verify the rendered endpoints before offering a live preview.
            auto verify=[&](qreal f,const QImage& reference){
                QImage frame(pixels,QImage::Format_ARGB32_Premultiplied);frame.fill(Qt::black);
                QPainter p(&frame);
                const bool ok=slideshow::paintMorph(p,QRectF(QPointF(),QSizeF(pixels)),from,to,prepared,f);
                p.end();
                return ok&&slideshow::morphFrameMatches(frame,reference);
            };
            if(!verify(0,from.nativeFinal)||!verify(1,to.nativeInitial))return QObject::tr("Hình đầu hoặc cuối không khớp slide gốc.");
            morphFrom=std::move(from);morphTo=std::move(to);morphPaint=std::move(prepared);
            morphPreviewPart=target;
            const QSize fit=pixels.scaled(QSize(320,180),Qt::KeepAspectRatio);
            morphViewport=QRectF((320-fit.width())/2.0,(180-fit.height())/2.0,fit.width(),fit.height());
            return {};
        };
        QTimer previewDelay;previewDelay.setSingleShot(true);previewDelay.setInterval(120);
        auto loadFrames=[&]{
            const int target=page->value()-1;
            int previous=target-1;
            static const QRegularExpression hidden(QStringLiteral("\\\"visible\\\"\\s*:\\s*\\\"?0"));
            while(previous>=0&&QString::fromStdString(d->partInfo(previous)).contains(hidden))--previous;
            auto next=renderPart(target);
            QImage old;
            if(previous>=0)old=renderPart(previous);
            else{old=QImage(320,180,QImage::Format_ARGB32_Premultiplied);old.fill(Qt::black);}
            if(!old.isNull()&&!next.isNull()){
                before=old;after=next;
                description->setText(previous>=0?
                    QObject::tr("Slide %1 → %2. Xem trước từ tài liệu đang mở (hình tĩnh).").arg(previous+1).arg(target+1):
                    QObject::tr("Mở đầu từ màn đen → slide %1. Xem trước hình tĩnh.").arg(target+1));
            }else{
                before=makeFrame(false);after=makeFrame(true);
                description->setText(QObject::tr("Không render được slide thật. Đang dùng hình minh họa."));
            }
        };
        auto draw=[&](qreal f){
            QImage frame(320,180,QImage::Format_ARGB32_Premultiplied);frame.fill(Qt::black);
            QPainter painter(&frame);
            if(playingMorph){
                if(!slideshow::paintMorph(painter,morphViewport,morphFrom,morphTo,morphPaint,f)){
                    painter.end();timer.stop();playingMorph=false;
                    sample->setPixmap(QPixmap::fromImage(after));
                    description->setText(QObject::tr("Không render được Morph. Hiển thị ảnh đích tĩnh, không thay bằng Fade."));return;
                }
            }else slideshow::paintTransition(painter,QRectF(0,0,320,180),before,after,plan,f);
            painter.end();sample->setPixmap(QPixmap::fromImage(frame));
        };
        auto play=[&]{
            if(effect->currentIndex()==morphIndex){
                timer.stop();playingMorph=false;
                sample->setPixmap(QPixmap::fromImage(after));
                description->setText(page->value()<2?
                    QObject::tr("Morph cần slide trước. Chọn slide 2 trở đi."):
                    QObject::tr("Slide %1 · Morph %2 ms. Bấm Xem lại để xem chuyển động đối tượng thực tế trước khi áp dụng.").arg(page->value()).arg(morphDuration->value()));
                replay->setEnabled(page->value()>1);return;
            }
            playingMorph=false;replay->setEnabled(true);
            using K=slideshow::TransitionKind;
            const int ms[]={1100,700,350};
            const int duration=ms[qBound(0,speed->currentIndex(),2)];
            const slideshow::TransitionPlan choices[]{
                {},{K::Fade,duration,0,0},{K::Push,duration,1,0},{K::Wipe,duration,1,0},{K::Dissolve,duration,0,0},
                {K::Push,duration,-1,0},{K::Push,duration,0,1},{K::Push,duration,0,-1},
                {K::Wipe,duration,-1,0},{K::Wipe,duration,0,1},{K::Wipe,duration,0,-1}, {},
                {K::Cover,duration,1,0},{K::Cover,duration,-1,0},{K::Cover,duration,0,1},{K::Cover,duration,0,-1},
                {K::Pull,duration,1,0},{K::Pull,duration,-1,0},{K::Pull,duration,0,1},{K::Pull,duration,0,-1},
                {K::Cover,duration,1,1},
                {K::Cover,duration,-1,1},
                {K::Cover,duration,1,-1},
                {K::Cover,duration,-1,-1},
                {K::Pull,duration,1,1},
                {K::Pull,duration,-1,1},
                {K::Pull,duration,1,-1},
                {K::Pull,duration,-1,-1},
                {K::Split,duration,0,0,4},
                {K::Split,duration,0,-1,4},
                {K::Split,duration,1,0,4},
                {K::Split,duration,1,-1,4},
                {K::Blinds,duration,0,0,4},
                {K::Blinds,duration,1,0,4},
                {K::Checkerboard,duration,1,0,4},
                {K::Checkerboard,duration,0,0,4},
                {K::Circle,duration,0,0,4},
                {K::Diamond,duration,0,0,4},
                {K::Wheel,duration,0,0,1},
                {K::Wheel,duration,0,0,2},
                {K::Wheel,duration,0,0,3},
                {K::Wheel,duration,0,0,4},
                {K::Wheel,duration,0,0,8}};
            plan=choices[qBound(0,effect->currentIndex(),int(sizeof(choices)/sizeof(choices[0]))-1)];timer.stop();
            if(plan.kind==K::Cut){draw(1);return;}
            clock.start();draw(0);timer.start();
        };
        QObject::connect(&timer,&QTimer::timeout,&dialog,[&]{
            const int duration=playingMorph?morphDuration->value():plan.durationMs;
            const auto f=qMin(qreal(1),qreal(clock.elapsed())/qMax(1,duration));draw(f);if(f>=1)timer.stop();
        });
        QObject::connect(replay,&QPushButton::clicked,&dialog,[&]{
            if(effect->currentIndex()!=morphIndex){play();return;}
            timer.stop();previewDelay.stop();
            replay->setEnabled(false);
            description->setText(QObject::tr("Đang tách lớp đối tượng Morph…"));
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const auto error=prepareMorphPreview();
            QApplication::restoreOverrideCursor();
            replay->setEnabled(true);
            if(!error.isEmpty()){
                playingMorph=false;sample->setPixmap(QPixmap::fromImage(after));
                description->setText(QObject::tr("Chưa xem được Morph thật: %1").arg(error));return;
            }
            playingMorph=true;clock.start();
            description->setText(QObject::tr("Morph thật · %1 ms · %2 → %3 đối tượng").arg(morphDuration->value()).arg(morphFrom.objects.size()).arg(morphTo.objects.size()));
            draw(0);if(playingMorph)timer.start();
        });
        QObject::connect(effect,&QComboBox::currentIndexChanged,&dialog,[&](int){play();});
        QObject::connect(speed,&QComboBox::currentIndexChanged,&dialog,[&](int){play();});
        QObject::connect(morphDuration,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&](int){if(effect->currentIndex()==morphIndex)play();});
        QObject::connect(&previewDelay,&QTimer::timeout,&dialog,[&]{loadFrames();play();});
        QObject::connect(page,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&](int){
            timer.stop();clearMorphPreview();description->setText(QObject::tr("Đang tải slide đã chọn…"));previewDelay.start();
        });
        loadFrames();play();
        auto* note = new QLabel(QObject::tr("Chọn hiệu ứng rồi áp dụng vào bản làm việc. Ctrl+S khi cần lưu; có thể quay lại phiên bản trước bằng nút Quay lại hiệu ứng. Tối đa 100 slide mỗi lần.")); note->setWordWrap(true); root->addWidget(note);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); root->addWidget(bb);
        QObject::connect(bb, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(bb, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return true;
        QTemporaryDir output;
        if(!output.isValid()){QMessageBox::warning(tab,QObject::tr("Transition"),QObject::tr("Không tạo được bản làm việc tạm."));return true;}
        const auto dest=output.filePath(QStringLiteral("applied.pptx"));
        ppttransition::Options o; o.effect = ppttransition::Effect(effect->currentIndex()); o.speed = speed->currentIndex(); o.onClick = click->isChecked(); o.autoAdvanceMs = seconds->value()*1000;
        o.morphDurationMs=morphDuration->value();
        o.preserveMorphAdvance=preserveAdvance->isChecked();
        const auto result = ppttransition::createRangeCopy(source,dest,page->value(),rangeEnd->value(),o,expectedSource);
        if (!result.ok) QMessageBox::warning(tab, QObject::tr("Transition"), result.error);
        else emit tab->applyPresentationRequested(dest,page->value()-1,0);
    }
    return true;
}
