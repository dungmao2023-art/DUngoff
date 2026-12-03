#include <QHash>
#include <QLineF>
// SPDX-License-Identifier: MPL-2.0
#include "PdfToolsDialog.h"
#include "../shell/PanelMotion.h"
#include "../shell/InspectorLayout.h"
#include "PdfOcr.h"
#include "PdfTextEdit.h"
#include "PdfEditSession.h"
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextCharFormat>
#include <QColor>
#include <QColorDialog>
#include <optional>
#include <memory>
#include <QApplication>
#include <QClipboard>
#include <QSaveFile>

#include <QCheckBox>
#include <QDesktopServices>
#include <QUrl>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QProgressDialog>
#include <QStringList>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QToolTip>
#include <QListWidget>
#include <QIcon>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QAbstractItemView>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTabWidget>
#include <QTabBar>
#include <QThread>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QTemporaryDir>
#include <QTimer>
#include <QPixmap>
#include <QPainter>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QSplitter>
#include <QScrollArea>
#include <QScrollBar>
#include <QResizeEvent>
#include <QWheelEvent>
#include "../print/PrintRender.h"

using namespace dungpdf;

namespace {
// Refresh metadata on each check; QFileInfo caches its observations.
struct PdfSourceSnapshot {
    QString path, canonical;
    qint64 size = -1;
    QDateTime modified, birth;
    explicit PdfSourceSnapshot(const QString& source) : path(source) {
        const QFileInfo f(path);
        if (!f.isFile() || !f.isReadable()) return;
        canonical = f.canonicalFilePath();
        size = f.size();
        modified = f.lastModified();
        birth = f.birthTime();
    }
    bool unchanged() const {
        const QFileInfo f(path);
        return !canonical.isEmpty() && size >= 0 && modified.isValid() &&
            f.isFile() && f.isReadable() && f.canonicalFilePath() == canonical &&
            f.size() == size && f.lastModified() == modified && f.birthTime() == birth;
    }
};
// Keep wheel scrolling native; Ctrl+wheel changes magnification instead.
class PdfPageScroll final : public QScrollArea {
public:
    explicit PdfPageScroll(QWidget* parent=nullptr):QScrollArea(parent){}
    std::function<void()> resized;
    std::function<void(int)> zoomStep;
protected:
    void resizeEvent(QResizeEvent* event) override{
        QScrollArea::resizeEvent(event);
        if(resized)resized();
    }
    void wheelEvent(QWheelEvent* event) override{
        if((event->modifiers()&Qt::ControlModifier)&&zoomStep){
            const int delta=event->angleDelta().y();
            if(delta)zoomStep(delta>0?1:-1);
            event->accept();return;
        }
        QScrollArea::wheelEvent(event);
    }
};
// A single rendered page with true PDF text geometry. No document edits.
class PdfTextCanvas final : public QWidget {
public:
    explicit PdfTextCanvas(QWidget* parent=nullptr):QWidget(parent){
        setFocusPolicy(Qt::StrongFocus);setMinimumSize(220,240);setCursor(Qt::IBeamCursor);
    }
    std::function<void(QPointF,QPointF)> select;
    std::function<void()> copySelection;
    std::function<void()> undoEdit,redoEdit,saveEdit,findText,cancelMode;
    std::function<void(int)> turnPage;
    std::function<void()> clearSelection;
    std::function<void()> contextChanged;
    void notifyContext(){if(contextChanged)contextChanged();}
    bool hasSelectedImage()const{return imageMode&&!imageBounds.isEmpty();}
    void showSelectedImage(const QRectF& bounds){
        if(!imageMode)return;
        imageBounds=imageOriginal=bounds;
        imageDragging=false;update();notifyContext();
    }
    bool pageHasText()const{return !page.text.trimmed().isEmpty();}
    std::function<void(QPointF)> placeNote;
    std::function<QRectF(QPointF)> pickImage;
    std::function<void(QPointF,QRectF)> applyImage;
    std::function<void(QRectF)> requestImagePreview;
    std::function<void()> cancelImagePreview;
    void setLiveImage(QImage image){if(imageDragging){liveImage=std::move(image);setProperty("pdfLivePreviewFrames",property("pdfLivePreviewFrames").toInt()+1);update();}}
    void resetLiveImage(){liveImage={};if(cancelImagePreview)cancelImagePreview();}
    void setImageMode(bool on){resetLiveImage();imageMode=on;imageDragging=false;imageBounds={};update();notifyContext();}
    QRectF imageFrame()const{
        const auto r=imageRect();
        return QRectF(r.left()+imageBounds.x()*r.width(),r.top()+imageBounds.y()*r.height(),
                      imageBounds.width()*r.width(),imageBounds.height()*r.height());
    }
    void setNoteMode(bool on){noteMode=on;drag=false;setCursor(on?Qt::CrossCursor:Qt::IBeamCursor);update();}
    bool hasPage() const{return !page.image.isNull();}
    void setStagedImage(QImage image){stagedImage=std::move(image);setSelection({});update();}
    QSize naturalSize() const{return page.image.size();}
    QList<QRectF> markupBounds() const{
        QList<QRectF> result;
        if(selection.size()>256)return result;
        for(const auto& poly:selection){
            const auto rect=poly.boundingRect();
            if(poly.size()<4||poly.size()>5||rect.isEmpty()||rect.left()<0||rect.top()<0||rect.right()>1||rect.bottom()>1)return {};
            // Do not replace a slanted or arbitrary polygon by an inaccurate box.
            for(const auto& p:poly){
                if((qAbs(p.x()-rect.left())>1e-6&&qAbs(p.x()-rect.right())>1e-6)||
                   (qAbs(p.y()-rect.top())>1e-6&&qAbs(p.y()-rect.bottom())>1e-6))return {};
            }
            result.append(rect);
        }
        return result;
    }
    QString selectedText;
    std::function<void()> inlineCancelled;
    std::function<void(bool)> inlineStateChanged;
    std::function<void()> inlineDraftChanged;
    std::function<void()> inlineNativePreviewChanged;
    QImage inlineNativeImage;
    void setInlineNativeImage(QImage image){inlineNativeImage=std::move(image);update();}
    QColor inlineColor()const{return draftColor;}
    double inlineScale()const{return draftScale;}
    void setInlineScale(double scale){if(inlineEditing()){draftScale=scale;positionInline();inlineField->setFocus();if(inlineDraftChanged)inlineDraftChanged();if(inlineNativePreviewChanged)inlineNativePreviewChanged();}}
    void setInlineColor(QColor color){
        if(!inlineEditing()||!color.isValid())return;
        draftColor=color;
        applyInlineStyle(color);
        inlineField->setFocus();if(inlineDraftChanged)inlineDraftChanged();if(inlineNativePreviewChanged)inlineNativePreviewChanged();
    }
    std::function<void(QPointF)> editObjectAt;
    bool directTextMode=false;
    void setDirectTextMode(bool active){directTextMode=active;drag=false;setCursor(active?Qt::PointingHandCursor:Qt::IBeamCursor);update();}
    bool inlineEditing()const{return inlineField&& !inlineField->isHidden();}
    QString inlineDraft()const{return inlineEditing()?inlineField->text():QString();}
    bool applyingInline()const{return inlineApplying;}
    bool inlineDirty()const{return inlineEditing()&&(inlineField->text()!=initialText||draftColor!=initialColor||draftScale!=initialScale);}
    void closeInline(){
        if(inlineField)inlineField->hide();
        inlineNativeImage={};update();
        inlineApply={};draftColor=initialColor={};initialText.clear();draftScale=initialScale=1.;if(inlineStateChanged)inlineStateChanged(false);
        if(inlineDraftChanged)inlineDraftChanged();if(inlineNativePreviewChanged)inlineNativePreviewChanged();
    }
    bool beginInline(const QString& value,const QRectF& bounds,QColor color,double scale,std::function<bool(QString,QColor,double)> apply){
        if(!hasPage()||bounds.isEmpty()||!apply)return false;
        if(!inlineField){
            inlineField=new QLineEdit(this);
            inlineField->setObjectName(QStringLiteral("pdfInlineTextEditor"));
            inlineField->setAccessibleName(tr("Sửa chữ trực tiếp trên trang PDF"));
            inlineField->setStyleSheet(QStringLiteral("QLineEdit{background:white;color:#17294D;border:2px solid #2563EB;padding:2px;}"));
            inlineField->installEventFilter(this);
            QObject::connect(inlineField,&QLineEdit::returnPressed,this,[this]{commitInline();});
            QObject::connect(inlineField,&QLineEdit::textChanged,this,[this]{if(inlineDraftChanged)inlineDraftChanged();if(inlineNativePreviewChanged)inlineNativePreviewChanged();});
        }
        inlineBounds=bounds;inlineApply=std::move(apply);draftColor=initialColor=color;initialText=value;draftScale=initialScale=scale;
        applyInlineStyle(color);
        // Never truncate existing PDF text merely by opening the editor.
        inlineField->setMaxLength(qMax(500, int(value.size())));
        inlineField->setText(value);positionInline();
        inlineField->show();inlineField->raise();inlineField->setFocus();inlineField->selectAll();
        if(inlineStateChanged)inlineStateChanged(true);
        if(inlineDraftChanged)inlineDraftChanged();if(inlineNativePreviewChanged)inlineNativePreviewChanged();
        return true;
    }
    bool commitInline(){
        if(inlineApplying)return false;
        if(!inlineEditing())return true;
        if(!inlineDirty()){closeInline();setFocus();return true;}
        const auto value=inlineField->text();
        if(!pdfedit::editableText(value)){
            inlineField->setFocus();
            QToolTip::showText(inlineField->mapToGlobal(QPoint(0,inlineField->height())),
                tr("Nhập chữ in được trên một dòng (1–500 ký tự). Bản nháp vẫn được giữ."),inlineField);
            return false;
        }
        // The callback can close the editor or enter a nested event loop.
        const auto apply=inlineApply;const auto color=draftColor;const auto scale=draftScale;
        QScopedValueRollback<bool> guard(inlineApplying,true);
        if(inlineNativePreviewChanged)inlineNativePreviewChanged();
        if(apply&&apply(value,color,scale)){
            if(inlineEditing())closeInline();
            setFocus();return true;
        }
        if(inlineEditing())inlineField->setFocus();
        return false;
    }
    void setPage(printrender::PagePreview p){closeInline();resetLiveImage();imageDragging=false;imageBounds={};stagedImage={};page=std::move(p);selectedText.clear();selection.clear();drag=false;update();notifyContext();}
    void setSelection(const printrender::PageSelection& s){selection=s.bounds;selectedText=s.text;update();notifyContext();}
protected:
    bool eventFilter(QObject* object,QEvent* event)override{
        if(object==inlineField&&event->type()==QEvent::KeyPress){
            auto* key=static_cast<QKeyEvent*>(event);
            if(inlineApplying&&(key->key()==Qt::Key_Escape||key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter))return true;
            if(key->key()==Qt::Key_Escape){
                closeInline();setFocus();if(inlineCancelled)inlineCancelled();return true;
            }
        }
        return QWidget::eventFilter(object,event);
    }
    void resizeEvent(QResizeEvent* event)override{
        QWidget::resizeEvent(event);
        if(inlineEditing())positionInline();
    }
    QRectF imageRect()const{
        if(page.image.isNull())return {};
        const auto size=QSizeF(page.image.size()).scaled(QSizeF(this->size()),Qt::KeepAspectRatio);
        return QRectF(QPointF((width()-size.width())/2,(height()-size.height())/2),size);
    }
    QPointF point(QPointF p)const{
        const auto r=imageRect();
        return QPointF(qBound(0.0,(p.x()-r.left())/r.width(),1.0),qBound(0.0,(p.y()-r.top())/r.height(),1.0));
    }
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),QColor(235,238,243));
        const auto r=imageRect();if(r.isEmpty())return;
        p.drawImage(r,!inlineNativeImage.isNull()?inlineNativeImage:!liveImage.isNull()?liveImage:stagedImage.isNull()?page.image:stagedImage);
        p.save();p.translate(r.topLeft());p.scale(r.width(),r.height());p.setPen(Qt::NoPen);
        p.setBrush(QColor(255,195,0,100));if(stagedImage.isNull())for(const auto& polygon:page.matches)p.drawPolygon(polygon);
        p.setBrush(QColor(35,115,235,110));for(const auto& polygon:selection)p.drawPolygon(polygon);
        p.restore();
        if(drag){p.setBrush(QColor(35,115,235,35));p.setPen(QColor(35,115,235));p.drawRect(QRectF(start,current).normalized());}
        if(imageMode&&!imageBounds.isEmpty()){
            const auto frame=imageFrame();
            p.setPen(QPen(QColor(37,99,235),2));p.setBrush(QColor(37,99,235,32));p.drawRect(frame);
            p.setBrush(Qt::white);p.drawRect(QRectF(frame.bottomRight()-QPointF(5,5),QSizeF(10,10)));
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(e->button()!=Qt::LeftButton||!imageRect().contains(e->position()))return;
        if(inlineEditing()){inlineField->setFocus();return;}
        setFocus();
        if(imageMode){
            if(imageRect().isEmpty())return;
            const QPointF hit=point(e->position());
            const auto handle=imageFrame().bottomRight();
            const bool resize=!imageBounds.isEmpty()&&QLineF(handle,e->position()).length()<=12;
            if(!resize&&!imageBounds.contains(hit)){
                imageBounds=pickImage?pickImage(hit):QRectF();
                imageOriginal=imageBounds;
                notifyContext();
            }
            if(imageBounds.isEmpty()){update();return;}
            resetLiveImage();imageGestureStart=hit;imageGestureBase=imageBounds;imageResizing=resize;imageDragging=true;update();return;
        }
        if(noteMode){if(placeNote)placeNote(point(e->position()));return;}
        if(directTextMode&&editObjectAt){editObjectAt(point(e->position()));return;}
        if(clearSelection)clearSelection();
        start=current=e->position();drag=true;selectedText.clear();selection.clear();update();
    }
    void mouseDoubleClickEvent(QMouseEvent* e)override{
        if(e->button()!=Qt::LeftButton||noteMode||inlineEditing()||!editObjectAt||!imageRect().contains(e->position()))return;
        drag=false;editObjectAt(point(e->position()));e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        if(imageDragging){
            const auto bounds=pdfedit::imageGestureBounds(imageGestureBase,point(e->position())-imageGestureStart,imageResizing);
            if(bounds!=imageBounds){imageBounds=bounds;if(requestImagePreview)requestImagePreview(bounds);update();}
            return;
        }
        if(drag){current=e->position();update();}
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(imageDragging&&e->button()==Qt::LeftButton){
            imageDragging=false;resetLiveImage();
            imageBounds=pdfedit::imageGestureBounds(imageGestureBase,point(e->position())-imageGestureStart,imageResizing);
            const auto before=imageOriginal;const auto after=imageBounds;
            update();
            if(!after.isEmpty()&&after!=before&&applyImage)applyImage(before.center(),after);
            return;
        }
        if(!drag||e->button()!=Qt::LeftButton)return;
        drag=false;update();if(select&&!imageRect().isEmpty())select(point(start),point(e->position()));
    }
    void keyPressEvent(QKeyEvent* e)override{
        // Never allow a pending gesture frame to survive a keyboard action.
        if(imageDragging){
            if(e->key()==Qt::Key_Escape){imageDragging=false;resetLiveImage();imageBounds={};if(cancelMode)cancelMode();update();}
            e->accept();return;
        }
        if(e->matches(QKeySequence::Copy)){if(copySelection)copySelection();e->accept();return;}
        if(e->matches(QKeySequence::Undo)&&undoEdit){undoEdit();e->accept();return;}
        if(e->matches(QKeySequence::Redo)&&redoEdit){redoEdit();e->accept();return;}
        if(e->matches(QKeySequence::Save)&&saveEdit){saveEdit();e->accept();return;}
        if(e->matches(QKeySequence::Find)&&findText){findText();e->accept();return;}
        if(e->key()==Qt::Key_Escape&&(directTextMode||noteMode||drag||!selectedText.isEmpty())){
            drag=false;setSelection({});if(clearSelection)clearSelection();if(cancelMode)cancelMode();e->accept();return;
        }
        if(e->modifiers()==Qt::ControlModifier&&turnPage&&(e->key()==Qt::Key_PageUp||e->key()==Qt::Key_PageDown)){
            turnPage(e->key()==Qt::Key_PageUp?-1:1);e->accept();return;
        }
        QWidget::keyPressEvent(e);
    }
private:
    void applyInlineStyle(QColor color){
        const QColor foreground=color.isValid()?color:QColor(QStringLiteral("#17294D"));
        const double luminance=0.2126*foreground.redF()+0.7152*foreground.greenF()+0.0722*foreground.blueF();
        const QString background=luminance>0.60?QStringLiteral("#182334"):QStringLiteral("#FFFFFF");
        inlineField->setStyleSheet(QStringLiteral("QLineEdit{background:%1;color:%2;border:2px solid #2563EB;padding:2px;}").arg(background,foreground.name()));
    }
    void positionInline(){
        const auto r=imageRect();
        if(!inlineField||r.isEmpty())return;
        const auto b=inlineBounds;
        const int x=qBound(0,qRound(r.left()+b.left()*r.width()),qMax(0,width()-100));
        const double relative=draftScale/initialScale;
        const int w=qMin(qMax(100,qRound(b.width()*r.width()*relative)+20),width()-x);
        const int heightPx=qBound(22,qRound(b.height()*r.height()*relative)+8,120);
        const int y=qBound(0,qRound(r.top()+b.top()*r.height())-4,qMax(0,height()-heightPx));
        auto font=inlineField->font();font.setPixelSize(qBound(12,heightPx-8,64));inlineField->setFont(font);
        inlineField->setGeometry(x,y,w,heightPx);
    }
    QLineEdit* inlineField=nullptr;
    QRectF inlineBounds;
    std::function<bool(QString,QColor,double)> inlineApply;
    bool inlineApplying=false;
    double draftScale=1.,initialScale=1.;
    QColor draftColor,initialColor;
    QString initialText;
    printrender::PagePreview page;
    QImage stagedImage,liveImage;
    QList<QPolygonF> selection;
    QPointF start,current;bool drag=false,noteMode=false;
    bool imageMode=false,imageDragging=false,imageResizing=false;
    QRectF imageBounds,imageOriginal,imageGestureBase;
    QPointF imageGestureStart;
};
QString human(qint64 b) {
    if (b < 1024) return QStringLiteral("%1 B").arg(b);
    if (b < 1024 * 1024) return QStringLiteral("%1 KB").arg(b / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(b / (1024.0 * 1024.0), 0, 'f', 1);
}
}  // namespace

void PdfToolsDialog::run(QWidget* parent, Tab tab, const QString& initialPath) {
    if (tab != Search && tab != Ocr && findQpdf().isEmpty()) {
        QMessageBox::warning(parent, tr("Công cụ PDF"),
                             tr("Không tìm thấy thành phần qpdf đi kèm (thư mục \"qpdf\" cạnh chương trình). "
                                "Hãy cài đặt lại Dũng Office."));
        return;
    }
    PdfToolsDialog dlg(parent);
    if (!initialPath.isEmpty()) {
        for (QLineEdit* e : {dlg.m_splitFile, dlg.m_rotFile, dlg.m_cmpFile, dlg.m_infoFile, dlg.m_numFile, dlg.m_stampFile, dlg.m_blankFile, dlg.m_orderFile, dlg.m_ocrFile, dlg.m_searchFile, dlg.m_noteFormFile})
            if (e) e->setText(initialPath);
        dlg.m_mergeList->addItem(initialPath);
    }
    // Only the active tool inspects the source. In particular, opening the
    // reader must not launch six qpdf page-count subprocesses or password prompts.
    dlg.m_tabs->setCurrentIndex(tab);
    dlg.exec();
}

PdfToolsDialog* PdfToolsDialog::createEmbeddedReader(QWidget* parent,const QString& path) {
    if(!printrender::available())return nullptr; // loadReader validates and opens the source once
    auto* reader=new PdfToolsDialog(parent,true);
    reader->setWindowFlags(Qt::Widget);
    reader->setObjectName(QStringLiteral("EmbeddedPdfReader"));
    reader->m_readerPath=path;
    reader->m_searchFile->setText(path);
    reader->m_tabs->setCurrentIndex(Search);
    if(!reader->m_readerReady){delete reader;return nullptr;}
    return reader;
}
void PdfToolsDialog::reject(){
    if(m_embedded)return; // Escape must never close a document tab.
    if(!m_confirmClose||m_confirmClose())QDialog::reject();
}
PdfToolsDialog::PdfToolsDialog(QWidget* parent,bool embedded) : QDialog(parent),m_embedded(embedded) {
    setWindowTitle(tr("Công cụ PDF"));
    resize(1060, 680);
    auto* lay = new QVBoxLayout(this);
    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildMerge(), tr("Gộp"));
    m_tabs->addTab(buildSplit(), tr("Tách"));
    m_tabs->addTab(buildRotate(), tr("Xoay"));
    m_tabs->addTab(buildCompress(), tr("Nén"));
    m_tabs->addTab(buildInfo(), tr("Thông tin"));
    m_tabs->addTab(buildNumber(), tr("Đánh số trang"));
    m_tabs->addTab(buildStamp(), tr("Đóng dấu"));
    m_tabs->addTab(buildImages(), tr("Ảnh → PDF"));
    m_tabs->addTab(buildBlank(), tr("Trang trắng"));
    m_tabs->addTab(buildReorder(), tr("Sắp xếp / xóa trang"));
    m_tabs->addTab(buildOcr(), tr("OCR · TXT / PDF"));
    m_tabs->addTab(buildSearch(),tr("Tìm chữ PDF"));
    m_tabs->addTab(buildNoteForm(),tr("Chú thích / Form"));
    m_tabs->tabBar()->hide();
    auto* heading=new QHBoxLayout;
    auto* activeTitle=new QLabel(this);
    auto titleFont=activeTitle->font();titleFont.setBold(true);titleFont.setPointSizeF(qMax(12.0,titleFont.pointSizeF()+2));activeTitle->setFont(titleFont);
    auto* toggleTools=new QPushButton(tr("Ẩn công cụ"),this);toggleTools->setCheckable(true);
    heading->addWidget(activeTitle);heading->addStretch();heading->addWidget(toggleTools);lay->addLayout(heading);
    auto* work=new QHBoxLayout;lay->addLayout(work,1);
    auto* tools=new QListWidget(this);m_toolList=tools;tools->setObjectName("pdfToolList");tools->setFixedWidth(180);tools->setAccessibleName(tr("Danh mục công cụ PDF"));
    auto group=[&](const QString& label){
        auto* item=new QListWidgetItem(label,tools);
        auto font=item->font();font.setBold(true);item->setFont(font);
        item->setFlags(Qt::NoItemFlags);
    };
    auto item=[&](Tab tab,const QString& label){
        auto* entry=new QListWidgetItem(label,tools);entry->setData(Qt::UserRole,int(tab));entry->setSizeHint(QSize(160,28));
    };
    group(tr("Đọc và chỉnh sửa"));
    item(Search,tr("Đọc / sửa chữ"));item(NoteForm,tr("Chú thích / Form"));item(Ocr,tr("OCR · Nhận dạng chữ"));
    group(tr("Quản lý trang"));
    item(Reorder,tr("Sắp xếp / xóa"));item(Merge,tr("Gộp PDF"));item(Split,tr("Tách PDF"));
    item(Rotate,tr("Xoay trang"));item(Blank,tr("Trang trắng"));
    group(tr("Tạo và xuất PDF"));
    item(Number,tr("Đánh số trang"));item(Stamp,tr("Đóng dấu"));item(Images,tr("Ảnh → PDF"));
    item(Compress,tr("Nén PDF"));item(Info,tr("Thông tin PDF"));
    work->addWidget(tools);work->addWidget(m_tabs,1);
    connect(tools,&QListWidget::currentItemChanged,this,[=](QListWidgetItem* selected,QListWidgetItem*){
        if(selected&&selected->data(Qt::UserRole).isValid())m_tabs->setCurrentIndex(selected->data(Qt::UserRole).toInt());
    });
    auto syncTool=[=](int index){
        QSignalBlocker blocker(tools);
        for(int row=0;row<tools->count();++row){
            const auto* entry=tools->item(row);
            if(entry->data(Qt::UserRole).isValid()&&entry->data(Qt::UserRole).toInt()==index){
                tools->setCurrentRow(row);activeTitle->setText(entry->text());break;
            }
        }
    };
    connect(m_tabs,&QTabWidget::currentChanged,this,syncTool);
    connect(toggleTools,&QPushButton::toggled,this,[=](bool hidden){
        tools->setVisible(!hidden);toggleTools->setText(hidden?tr("Hiện công cụ"):tr("Ẩn công cụ"));
    });
    syncTool(m_tabs->currentIndex());
    connect(m_tabs,&QTabWidget::currentChanged,this,[this](int index){
        QLineEdit* file=nullptr;QLabel* label=nullptr;
        switch(index){
        case Split:file=m_splitFile;label=m_splitInfo;break;
        case Rotate:file=m_rotFile;label=m_rotInfo;break;
        case Number:file=m_numFile;label=m_numInfo;break;
        case Stamp:file=m_stampFile;label=m_stampInfo;break;
        case Blank:file=m_blankFile;label=m_blankInfo;break;
        case Reorder:file=m_orderFile;label=m_orderInfo;break;
        case Info:
            if(m_infoText->text().isEmpty()&&!m_infoFile->text().isEmpty()){
                auto i=info(m_infoFile->text(),m_passwords.value(m_infoFile->text()));
                if(i.needPassword&&askPassword(m_infoFile->text()))i=info(m_infoFile->text(),m_passwords.value(m_infoFile->text()));
                m_infoText->setText(i.ok?tr("Số trang: %1\nDung lượng: %2\nĐặt mật khẩu: %3").arg(i.pages).arg(human(i.bytes)).arg(i.encrypted?tr("có"):tr("không")):i.error);
            }
            break;
        default:break;
        }
        if(file&&label&&label->text().isEmpty()&&!file->text().isEmpty())refreshPageCount(file->text(),label);
    });
    auto* note = new QLabel(tr("Tệp gốc luôn giữ nguyên. Chế độ Sửa nhiều lần cần bấm Lưu bản cuối."), this);
    note->setStyleSheet("color:#555");
    lay->addWidget(note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(bb);
    if(m_embedded){
        activeTitle->hide();toggleTools->hide();tools->hide();note->hide();bb->hide();
        lay->setContentsMargins(0,0,0,0);
    }
}

QString PdfToolsDialog::pickPdf() {
    return QFileDialog::getOpenFileName(this, tr("Chọn tệp PDF"), QString(), tr("Tệp PDF (*.pdf)"));
}

QWidget* PdfToolsDialog::fileRow(QLineEdit** edit, const std::function<void()>& onChosen) {
    auto* w = new QWidget(this);
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    *edit = new QLineEdit(w);
    (*edit)->setReadOnly(true);
    auto* b = new QPushButton(tr("Chọn..."), w);
    QLineEdit* e = *edit;
    connect(b, &QPushButton::clicked, this, [this, e, onChosen] {
        const QString p = pickPdf();
        if (p.isEmpty()) return;
        e->setText(p);
        if (onChosen) onChosen();
    });
    h->addWidget(e, 1);
    h->addWidget(b);
    return w;
}

Input PdfToolsDialog::inputFor(const QString& path) const {
    return Input{path, m_passwords.value(path)};
}

bool PdfToolsDialog::askPassword(const QString& path) {
    bool ok = false;
    const QString pw = QInputDialog::getText(this, tr("Tệp có mật khẩu"),
                                             tr("Nhập mật khẩu để mở \"%1\". Mật khẩu chỉ giữ trong phiên hộp thoại; "
                                                "phiên bản qpdf hiện tại nhận qua đối số tiến trình, có thể bị tiến trình cùng người dùng nhìn thấy.").arg(QFileInfo(path).fileName()),
                                             QLineEdit::Password, QString(), &ok);
    if (!ok) return false;
    m_passwords.insert(path, pw);
    return true;
}

Result PdfToolsDialog::runWithPasswords(const QStringList& paths, const std::function<Result()>& op) {
    Result r;
    QStringList encrypted;
    // Preflight every input before any output is created. Do not retry a writing
    // operation automatically: split may have already published some pages.
    QStringList checked;
    for(const QString& path:paths){
        if(checked.contains(path))continue;
        checked<<path;
        dungpdf::Info i;
        for(int attempt=0;attempt<4;++attempt){
            i=info(path,m_passwords.value(path));
            if(!i.needPassword)break;
            if(attempt==3||!askPassword(path)){
                r.error=tr("Đã dừng: chưa xác minh được mật khẩu PDF nguồn.");return r;
            }
        }
        if(!i.ok){r.error=i.error;r.needPassword=i.needPassword;return r;}
        if(i.encrypted)encrypted<<QFileInfo(path).fileName();
    }
    if(!encrypted.isEmpty()){
        const auto shown=encrypted.mid(0,8).join(QLatin1Char('\n'));
        QString message=tr("%1 tệp nguồn đang được mã hóa:\n%2").arg(encrypted.size()).arg(shown);
        if(encrypted.size()>8)message+=tr("\n… và %1 tệp khác.").arg(encrypted.size()-8);
        message+=tr("\n\nBản xuất có thể không còn mật khẩu hoặc giới hạn quyền. Tệp nguồn giữ nguyên. "
                    "Chỉ tiếp tục nếu bạn có quyền tạo bản sao không được bảo vệ. Tiếp tục xuất?");
        if(QMessageBox::question(this,tr("Xác nhận xuất PDF có mật khẩu"),message,
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes){
            r.error=tr("Đã hủy trước khi xuất PDF; chưa tạo tệp kết quả.");return r;
        }
    }
    QEventLoop loop;
    QThread* th=QThread::create([&]{r=op();});
    connect(th,&QThread::finished,&loop,&QEventLoop::quit);
    setEnabled(false);th->start();loop.exec();th->wait();delete th;setEnabled(true);
    return r;
}

void PdfToolsDialog::showResult(const Result& r, const QString& okTitle) {
    if (!r.ok) {
        QString message=r.error.isEmpty()?tr("Có lỗi không rõ."):r.error;
        if(!r.files.isEmpty())message+=tr("\n\nĐã xuất %1 tệp trước khi gặp lỗi:\n%2").arg(r.files.size())
            .arg(r.files.mid(0,8).join(QLatin1Char('\n')));
        if(!r.backup.isEmpty())message+=tr("\n\nBản sao lưu hoàn chỉnh:\n%1").arg(r.backup);
        QMessageBox::warning(this,tr("Không thực hiện được"),message);
        return;
    }
    QString msg = tr("Đã lưu:\n%1").arg(r.files.size() > 8 ? tr("%1 tệp trong thư mục đã chọn").arg(r.files.size())
                                                            : r.files.join('\n'));
    if (!r.backup.isEmpty()) msg += tr("\n\nBản cũ đã được sao lưu tại:\n%1").arg(r.backup);
    if (!r.warnings.isEmpty()) msg += tr("\n\nLưu ý:\n%1").arg(r.warnings.join('\n'));
    QMessageBox box(this);
    box.setWindowTitle(okTitle); box.setText(msg);
    auto* open = box.addButton(r.files.size() == 1 ? tr("Xem bản PDF kết quả") : tr("Mở thư mục kết quả"), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Ok);
    open->setEnabled(!r.files.isEmpty());
    box.exec();
    if (box.clickedButton() == open && !r.files.isEmpty()) {
        const QString path = r.files.size() == 1 ? r.files.first() : QFileInfo(r.files.first()).absolutePath();
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) QMessageBox::warning(this, tr("Xem kết quả"), tr("Không mở được tệp hoặc thư mục."));
    }
}

void PdfToolsDialog::refreshPageCount(const QString& path, QLabel* label) {
    if (!label) return;
    dungpdf::Info i = info(path, m_passwords.value(path));
    if (i.needPassword && askPassword(path)) i = info(path, m_passwords.value(path));
    label->setText(i.ok ? tr("%1 trang, %2%3").arg(i.pages).arg(human(i.bytes))
        .arg(i.encrypted?tr(" · Có mật khẩu/mã hóa"):QString()) : i.error);
}

// Export tools always create new files. Do not infer overwrite permission from
// existence after the native save dialog: another process may have created the name.
static QString pickDest(QWidget* p, const QString& src, const QString& label) {
    QFileDialog dialog(p,QObject::tr("Lưu bản PDF mới (không ghi đè)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilter(QObject::tr("Tệp PDF (*.pdf)"));
    dialog.setDefaultSuffix(QStringLiteral("pdf"));
    dialog.setOption(QFileDialog::DontConfirmOverwrite);
    const QFileInfo suggested(suggestOutputPath(src,label));
    dialog.setDirectory(suggested.absolutePath());
    dialog.selectFile(suggested.fileName());
    if(dialog.exec()!=QDialog::Accepted||dialog.selectedFiles().size()!=1)return {};
    const auto path=QDir::cleanPath(dialog.selectedFiles().first());
    if(path.isEmpty())return {};
    if(!path.endsWith(QStringLiteral(".pdf"),Qt::CaseInsensitive)){
        QMessageBox::warning(p,QObject::tr("Lưu bản PDF mới"),QObject::tr("Hãy sử dụng phần mở rộng .pdf."));
        return {};
    }
    const QFileInfo target(path);
    if(target.exists()||target.isSymLink()){
        QMessageBox::warning(p,QObject::tr("Lưu bản PDF mới"),QObject::tr("Tên này đã tồn tại. Hãy chọn tên khác để giữ nguyên mọi tệp cũ."));
        return {};
    }
    return path;
}

QWidget* PdfToolsDialog::buildMerge() {
    auto* w = new QWidget(this);
    auto* v = new QVBoxLayout(w);
    v->addWidget(new QLabel(tr("Thêm các tệp PDF theo thứ tự cần gộp:"), w));
    m_mergeList = new QListWidget(w);
    v->addWidget(m_mergeList, 1);
    auto* h = new QHBoxLayout;
    auto* add = new QPushButton(tr("Thêm..."), w);
    auto* rem = new QPushButton(tr("Bớt"), w);
    auto* up = new QPushButton(tr("Lên"), w);
    auto* dn = new QPushButton(tr("Xuống"), w);
    auto* go = new QPushButton(tr("Gộp..."), w);
    for (auto* b : {add, rem, up, dn}) h->addWidget(b);
    h->addStretch(1);
    h->addWidget(go);
    v->addLayout(h);
    connect(add, &QPushButton::clicked, this, [this] {
        const QStringList fs = QFileDialog::getOpenFileNames(this, tr("Chọn các tệp PDF"), QString(), tr("Tệp PDF (*.pdf)"));
        for (const QString& f : fs) m_mergeList->addItem(f);
    });
    connect(rem, &QPushButton::clicked, this, [this] { delete m_mergeList->takeItem(m_mergeList->currentRow()); });
    auto move = [this](int d) {
        const int r = m_mergeList->currentRow(), n = r + d;
        if (r < 0 || n < 0 || n >= m_mergeList->count()) return;
        m_mergeList->insertItem(n, m_mergeList->takeItem(r));
        m_mergeList->setCurrentRow(n);
    };
    connect(up, &QPushButton::clicked, this, [move] { move(-1); });
    connect(dn, &QPushButton::clicked, this, [move] { move(1); });
    connect(go, &QPushButton::clicked, this, [this] {
        QStringList paths;
        for (int i = 0; i < m_mergeList->count(); ++i) paths << m_mergeList->item(i)->text();
        if (paths.size() < 2) { QMessageBox::information(this, tr("Gộp"), tr("Cần ít nhất hai tệp.")); return; }
        const QString dest = pickDest(this, paths.first(), tr("gộp"));
        if (dest.isEmpty()) return;
        const bool replace = false;
        const Result r = runWithPasswords(paths, [this, paths, dest, replace] {
            QList<Input> ins;
            for (const QString& p : paths) ins << inputFor(p);
            return merge(ins, dest, replace);
        });
        showResult(r, tr("Gộp xong"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildSplit() {
    auto* w = new QWidget(this);
    auto* f = new QFormLayout(w);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_splitFile, [this] { refreshPageCount(m_splitFile->text(), m_splitInfo); }));
    m_splitInfo = new QLabel(w);
    f->addRow(QString(), m_splitInfo);
    m_splitKeep = new QRadioButton(tr("Lấy một số trang ra một tệp mới"), w);
    auto* each = new QRadioButton(tr("Tách mỗi trang thành một tệp riêng"), w);
    m_splitKeep->setChecked(true);
    f->addRow(m_splitKeep);
    m_splitPages = new QLineEdit(w);
    m_splitPages->setPlaceholderText(tr("Ví dụ: 1-3,5,8-"));
    f->addRow(tr("Các trang:"), m_splitPages);
    f->addRow(each);
    auto* go = new QPushButton(tr("Thực hiện..."), w);
    f->addRow(go);
    connect(go, &QPushButton::clicked, this, [this, each] {
        const QString src = m_splitFile->text();
        if (src.isEmpty()) { QMessageBox::information(this, tr("Tách"), tr("Hãy chọn tệp PDF.")); return; }
        if (each->isChecked()) {
            const QString dir = QFileDialog::getExistingDirectory(this, tr("Chọn thư mục lưu các trang"),
                                                                  QFileInfo(src).absolutePath());
            if (dir.isEmpty()) return;
            showResult(runWithPasswords({src}, [this, src, dir] { return splitEach(inputFor(src), dir); }),
                       tr("Tách xong"));
        } else {
            const QString spec = m_splitPages->text().trimmed();
            if (spec.isEmpty()) { QMessageBox::information(this, tr("Tách"), tr("Hãy nhập các trang cần lấy.")); return; }
            const QString dest = pickDest(this, src, tr("trích"));
            if (dest.isEmpty()) return;
            const bool replace = false;
            showResult(runWithPasswords({src}, [this, src, spec, dest, replace] {
                           return extract(inputFor(src), spec, dest, replace);
                       }),
                       tr("Tách xong"));
        }
    });
    return w;
}

QWidget* PdfToolsDialog::buildReorder() {
    auto* w = new QWidget(this);
    auto* f = new QFormLayout(w);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_orderFile, [this] {
        m_orderSpec->clear();
        refreshPageCount(m_orderFile->text(), m_orderInfo);
    }));
    m_orderInfo = new QLabel(w);
    f->addRow(QString(), m_orderInfo);
    auto* visual=new QPushButton(tr("Quản lý trang trực quan…"),w);
    visual->setToolTip(tr("Kéo thả, xem hình thu nhỏ, bỏ trang và lưu một bản PDF mới."));
    f->addRow(visual);
    connect(visual,&QPushButton::clicked,this,[this]{
        const QString src=m_orderFile->text();
        if(src.isEmpty()){QMessageBox::information(this,tr("Quản lý trang"),tr("Hãy chọn PDF."));return;}
        const auto source=dungpdf::fingerprint(src);
        const auto inf=info(src,m_passwords.value(src));
        if(!inf.ok||source.size()!=32||inf.encrypted||inf.pages<1||inf.pages>200){
            QMessageBox::information(this,tr("Quản lý trang"),tr("Chỉ hỗ trợ trực quan PDF không mã hóa, từ 1 đến 200 trang. Với tài liệu khác, dùng cách nhập số trang bên dưới."));return;
        }
        const PdfSourceSnapshot snapshot(src);
        if(!snapshot.unchanged()||dungpdf::fingerprint(src)!=source){QMessageBox::warning(this,tr("Quản lý trang"),tr("Tệp nguồn đã thay đổi."));return;}
        QDialog dlg(this);dlg.setWindowTitle(tr("Quản lý trang PDF"));dlg.resize(870,650);
        auto* root=new QVBoxLayout(&dlg);
        auto* hint=new QLabel(tr("Kéo thả để đổi thứ tự. Chọn một hoặc nhiều trang để bỏ. Tệp gốc không thay đổi."),&dlg);
        hint->setWordWrap(true);root->addWidget(hint);
        auto* split=new QSplitter(Qt::Horizontal,&dlg);root->addWidget(split,1);
        auto* pages=new QListWidget(split);
        pages->setIconSize(QSize(92,120));pages->setSelectionMode(QAbstractItemView::ExtendedSelection);
        pages->setDragDropMode(QAbstractItemView::InternalMove);pages->setDefaultDropAction(Qt::MoveAction);
        pages->setDragDropOverwriteMode(false);pages->setAlternatingRowColors(true);
        pages->setAccessibleName(tr("Danh sách trang PDF theo thứ tự xuất"));
        auto* preview=new QLabel(split);preview->setAlignment(Qt::AlignCenter);preview->setMinimumSize(260,320);
        preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);preview->setWordWrap(true);
        split->addWidget(pages);split->addWidget(preview);split->setStretchFactor(0,1);split->setStretchFactor(1,2);
        QHash<int,QIcon> cached;
        auto restore=[&]{
            QSignalBlocker guard(pages);pages->clear();
            for(int k=1;k<=inf.pages;++k){
                auto* item=new QListWidgetItem(tr("Trang gốc %1").arg(k),pages);
                item->setData(Qt::UserRole,k);item->setIcon(cached.value(k));
                item->setSizeHint(QSize(160,126));
            }
        };
        restore();
        auto* tools=new QHBoxLayout;root->addLayout(tools);
        auto* up=new QPushButton(tr("↑ Lên"),&dlg);auto* down=new QPushButton(tr("↓ Xuống"),&dlg);
        auto* remove=new QPushButton(tr("Bỏ trang đã chọn"),&dlg);auto* reset=new QPushButton(tr("Khôi phục tất cả"),&dlg);
        for(auto* b:{up,down,remove,reset})tools->addWidget(b);
        tools->addStretch();
        auto* status=new QLabel(&dlg);root->addWidget(status);
        auto* bb=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel,&dlg);
        bb->button(QDialogButtonBox::Save)->setText(tr("Lưu PDF mới…"));root->addWidget(bb);
        bool stale=false;
        auto refresh=[&]{
            const auto selected=pages->selectedItems();const int row=pages->currentRow();
            const bool one=selected.size()==1&&row>=0;
            up->setEnabled(!stale&&one&&row>0);down->setEnabled(!stale&&one&&row+1<pages->count());
            remove->setEnabled(!stale&&!selected.isEmpty()&&selected.size()<pages->count());
            reset->setEnabled(!stale);bb->button(QDialogButtonBox::Save)->setEnabled(!stale&&pages->count()>0);
            status->setText(stale?tr("Nguồn đã thay đổi. Đóng và mở lại công cụ."):
                tr("Giữ %1/%2 trang · đã chọn %3").arg(pages->count()).arg(inf.pages).arg(selected.size()));
        };
        auto markStale=[&]{stale=true;preview->clear();preview->setText(tr("Tệp nguồn đã thay đổi."));refresh();};
        auto showPage=[&]{
            if(stale||!snapshot.unchanged()){markStale();return;}
            const auto* item=pages->currentItem();if(!item){preview->clear();return;}
            const int page=item->data(Qt::UserRole).toInt();
            QString error;
            const auto img=printrender::renderPage(src,page,QSize(640,680),&error);
            if(!snapshot.unchanged()){markStale();return;}
            if(img.isNull()){preview->setText(tr("Trang %1 · %2").arg(page).arg(error));return;}
            preview->setPixmap(QPixmap::fromImage(img).scaled(preview->size().boundedTo(QSize(640,680)),Qt::KeepAspectRatio,Qt::SmoothTransformation));
        };
        connect(pages,&QListWidget::currentRowChanged,&dlg,[&](int){showPage();refresh();});
        connect(pages,&QListWidget::itemSelectionChanged,&dlg,refresh);
        connect(pages->model(),&QAbstractItemModel::rowsMoved,&dlg,[&]{refresh();});
        auto move=[&](int delta){
            const int from=pages->currentRow(),to=from+delta;
            if(stale||pages->selectedItems().size()!=1||from<0||to<0||to>=pages->count())return;
            {QSignalBlocker guard(pages);auto* item=pages->takeItem(from);pages->insertItem(to,item);pages->setCurrentRow(to);}
            refresh();
        };
        connect(up,&QPushButton::clicked,&dlg,[&]{move(-1);});
        connect(down,&QPushButton::clicked,&dlg,[&]{move(1);});
        connect(remove,&QPushButton::clicked,&dlg,[&]{
            const auto selected=pages->selectedItems();if(stale||selected.isEmpty()||selected.size()>=pages->count())return;
            const int row=pages->currentRow();
            {QSignalBlocker guard(pages);for(auto* item:selected)delete pages->takeItem(pages->row(item));pages->setCurrentRow(qBound(0,row,pages->count()-1));}
            showPage();refresh();
        });
        connect(reset,&QPushButton::clicked,&dlg,[&]{if(stale)return;restore();pages->setCurrentRow(0);refresh();});
        // Load thumbnails in small event-loop steps. No unbounded image cache.
        QTimer thumbTimer;thumbTimer.setInterval(35);int next=1;
        connect(&thumbTimer,&QTimer::timeout,&dlg,[&]{
            if(stale||!snapshot.unchanged()){thumbTimer.stop();markStale();return;}
            if(next>inf.pages){thumbTimer.stop();return;}
            const int page=next++;
            const auto img=printrender::renderPage(src,page,QSize(92,120));
            if(!snapshot.unchanged()){thumbTimer.stop();markStale();return;}
            if(img.isNull())return;
            const QIcon icon(QPixmap::fromImage(img));cached.insert(page,icon);
            for(int k=0;k<pages->count();++k)if(pages->item(k)->data(Qt::UserRole).toInt()==page){pages->item(k)->setIcon(icon);break;}
        });
        connect(bb,&QDialogButtonBox::accepted,&dlg,[&]{if(!stale&&pages->count()>0)dlg.accept();});
        connect(bb,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
        pages->setCurrentRow(0);refresh();if(printrender::available())thumbTimer.start();
        if(dlg.exec()!=QDialog::Accepted)return;
        thumbTimer.stop();
        QList<int> keep;for(int k=0;k<pages->count();++k)keep.append(pages->item(k)->data(Qt::UserRole).toInt());
        if(!snapshot.unchanged()||dungpdf::fingerprint(src)!=source){
            QMessageBox::warning(this,tr("Quản lý trang"),tr("Nguồn đã thay đổi. Không xuất bản sao."));return;
        }
        if(keep.size()<inf.pages&&QMessageBox::question(this,tr("Xác nhận bỏ trang"),
            tr("Giữ %1/%2 trang theo thứ tự mới? Tệp nguồn không thay đổi. Đây không phải xóa thông tin mật.").arg(keep.size()).arg(inf.pages),
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        const QString dest=pickDest(this,src,tr("quản lý trang"));if(dest.isEmpty())return;
        showResult(runWithPasswords({src},[=]{return dungpdf::organizePages(inputFor(src),keep,inf.pages,source,dest);}),tr("Quản lý trang xong"));
    });
    m_orderSpec = new QLineEdit(w);
    m_orderSpec->setPlaceholderText(tr("VD: 3,1-2,4-"));
    auto* mode=new QComboBox(w);
    mode->addItem(tr("Sắp xếp lại (giữ mọi trang)"),false);
    mode->addItem(tr("Xóa các trang đã nhập"),true);
    f->addRow(tr("Thao tác:"),mode);
    f->addRow(tr("Danh sách trang:"),m_orderSpec);
    auto* note = new QLabel(tr("Nhập các trang theo thứ tự mong muốn. Mỗi trang phải xuất hiện đúng một lần. Không sửa tệp gốc."), w);
    note->setWordWrap(true);
    f->addRow(note);
    auto* go = new QPushButton(tr("Lưu bản đã sắp xếp..."), w);
    f->addRow(go);
    connect(mode,QOverload<int>::of(&QComboBox::currentIndexChanged),w,[=]{
        const bool remove=mode->currentData().toBool();
        m_orderSpec->clear();
        m_orderSpec->setPlaceholderText(remove?tr("VD: 2,5-7"):tr("VD: 3,1-2,4-"));
        note->setText(remove?tr("Nhập những trang cần xóa. Trang còn lại giữ thứ tự gốc. Không được xóa tất cả. Đây không phải công cụ xóa thông tin mật (redaction)."):
            tr("Nhập thứ tự mới, mỗi trang đúng một lần. Không sửa tệp gốc."));
        go->setText(remove?tr("Lưu bản đã xóa trang..."):tr("Lưu bản đã sắp xếp..."));
    });
    connect(go,&QPushButton::clicked,this,[this,mode]{
        const QString src=m_orderFile->text(),spec=m_orderSpec->text().trimmed();
        const bool remove=mode->currentData().toBool();
        if(src.isEmpty()||spec.isEmpty()){QMessageBox::information(this,tr("Trang PDF"),tr("Hãy chọn PDF và nhập danh sách trang."));return;}
        const auto identity=fingerprint(src);
        if(identity.size()!=32){QMessageBox::warning(this,tr("Trang PDF"),tr("Không đọc được PDF nguồn."));return;}
        int expectedPages=0;
        if(remove){
            auto inf=info(src,m_passwords.value(src));
            if(inf.needPassword&&askPassword(src))inf=info(src,m_passwords.value(src));
            if(!inf.ok){QMessageBox::warning(this,tr("Xóa trang"),inf.error);return;}
            if(fingerprint(src)!=identity){QMessageBox::warning(this,tr("Xóa trang"),tr("PDF nguồn đã thay đổi. Hãy chọn lại danh sách trang."));return;}
            const auto plan=planRemovePages(spec,inf.pages);
            if(!plan.ok){QMessageBox::warning(this,tr("Xóa trang"),plan.error);return;}
            expectedPages=inf.pages;
            const auto shown=plan.keepSpec.size()>160?plan.keepSpec.left(160)+QStringLiteral("…"):plan.keepSpec;
            if(QMessageBox::question(this,tr("Xác nhận xóa trang"),
                tr("Xóa %1/%2 trang, giữ %3 trang (%4). Chỉ tạo bản PDF mới, tệp gốc giữ nguyên. Tiếp tục?")
                    .arg(plan.removed).arg(expectedPages).arg(plan.retained).arg(shown),
                QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        }
        const QString dest=pickDest(this,src,remove?tr("xóa trang"):tr("sắp xếp"));
        if(dest.isEmpty())return;
        if(m_orderFile->text()!=src||fingerprint(src)!=identity){
            QMessageBox::warning(this,tr("Trang PDF"),tr("PDF nguồn đã thay đổi. Hãy chọn lại danh sách trang."));return;
        }
        showResult(runWithPasswords({src},[this,src,spec,dest,remove,expectedPages,identity]{
            return remove?removePages(inputFor(src),spec,expectedPages,dest,identity):reorder(inputFor(src),spec,dest,false,identity);
        }),remove?tr("Xóa trang xong"):tr("Sắp xếp xong"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildRotate() {
    auto* w = new QWidget(this);
    auto* f = new QFormLayout(w);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_rotFile, [this] { refreshPageCount(m_rotFile->text(), m_rotInfo); }));
    m_rotInfo = new QLabel(w);
    f->addRow(QString(), m_rotInfo);
    m_rotPages = new QLineEdit(w);
    m_rotPages->setPlaceholderText(tr("Để trống = tất cả; ví dụ: 1-3,5"));
    f->addRow(tr("Các trang:"), m_rotPages);
    m_rotAngle = new QComboBox(w);
    m_rotAngle->addItem(tr("Quay phải 90°"), 90);
    m_rotAngle->addItem(tr("Quay 180°"), 180);
    m_rotAngle->addItem(tr("Quay trái 90°"), -90);
    f->addRow(tr("Góc xoay:"), m_rotAngle);
    auto* go = new QPushButton(tr("Xoay..."), w);
    f->addRow(go);
    connect(go, &QPushButton::clicked, this, [this] {
        const QString src = m_rotFile->text();
        if (src.isEmpty()) { QMessageBox::information(this, tr("Xoay"), tr("Hãy chọn tệp PDF.")); return; }
        const QString dest = pickDest(this, src, tr("xoay"));
        if (dest.isEmpty()) return;
        const bool replace = false;
        const QString spec = m_rotPages->text().trimmed();
        const int deg = m_rotAngle->currentData().toInt();
        showResult(runWithPasswords({src}, [this, src, spec, deg, dest, replace] {
                       return rotate(inputFor(src), spec, deg, dest, replace);
                   }),
                   tr("Xoay xong"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildCompress() {
    auto* w = new QWidget(this);
    auto* f = new QFormLayout(w);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_cmpFile, nullptr));
    auto* hint = new QLabel(tr("Nén không làm mất nội dung (nén lại dữ liệu, không giảm chất lượng ảnh). "
                               "Tệp đã nén sẵn có thể giảm rất ít."), w);
    hint->setWordWrap(true);
    f->addRow(hint);
    auto* go = new QPushButton(tr("Nén..."), w);
    f->addRow(go);
    connect(go, &QPushButton::clicked, this, [this] {
        const QString src = m_cmpFile->text();
        if (src.isEmpty()) { QMessageBox::information(this, tr("Nén"), tr("Hãy chọn tệp PDF.")); return; }
        const QString dest = pickDest(this, src, tr("nén"));
        if (dest.isEmpty()) return;
        const bool replace = false;
        Result r = runWithPasswords({src}, [this, src, dest, replace] { return compress(inputFor(src), dest, replace); });
        if (r.ok && !r.files.isEmpty()) {
            const qint64 a = QFileInfo(src).size(), b = QFileInfo(r.files.first()).size();
            r.warnings << tr("Dung lượng: %1 → %2").arg(human(a), human(b));
        }
        showResult(r, tr("Nén xong"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildInfo() {
    auto* w = new QWidget(this);
    auto* f = new QFormLayout(w);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_infoFile, [this] {
        const QString p = m_infoFile->text();
        dungpdf::Info i = info(p, m_passwords.value(p));
        if (i.needPassword && askPassword(p)) i = info(p, m_passwords.value(p));
        m_infoText->setText(i.ok ? tr("Số trang: %1\nDung lượng: %2\nĐặt mật khẩu: %3")
                                       .arg(i.pages).arg(human(i.bytes)).arg(i.encrypted ? tr("có") : tr("không"))
                                 : i.error);
    }));
    m_infoText = new QLabel(w);
    m_infoText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    f->addRow(m_infoText);
    return w;
}

// ---- Đánh số trang, đóng dấu, ảnh -> PDF, trang trắng ----

namespace {
void fillPositions(QComboBox* c, bool withDiagonal) {
    c->addItem(QObject::tr("Dưới giữa"), int(Position::BottomCenter));
    c->addItem(QObject::tr("Dưới phải"), int(Position::BottomRight));
    c->addItem(QObject::tr("Dưới trái"), int(Position::BottomLeft));
    c->addItem(QObject::tr("Trên giữa"), int(Position::TopCenter));
    c->addItem(QObject::tr("Trên phải"), int(Position::TopRight));
    c->addItem(QObject::tr("Trên trái"), int(Position::TopLeft));
    c->addItem(QObject::tr("Giữa trang"), int(Position::Center));
    if (withDiagonal) c->insertItem(0, QObject::tr("Chéo giữa trang"), int(Position::Diagonal));
}
// Preview from the SAME PDF operation as saving, to a private temporary directory.
// Only the current page is rendered; auto regeneration is opt-in and capped for large sources.
class OperationPreview : public QWidget {
public:
    using Generate = std::function<Result(const QString&)>;
    explicit OperationPreview(QWidget* parent, Generate generate, std::function<QString()> source)
        : QWidget(parent), generate_(std::move(generate)), source_(std::move(source)) {
        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(8, 0, 0, 0);
        auto* title = new QLabel(tr("Xem trước PDF đầu ra"), this);
        title->setStyleSheet(QStringLiteral("font-weight:700;"));
        root->addWidget(title);
        auto* bar = new QHBoxLayout;
        auto* go = new QPushButton(tr("Cập nhật"), this);
        automatic_ = new QCheckBox(tr("Tự cập nhật"), this);
        automatic_->setToolTip(tr("Tạo bản PDF tạm sau khi ngừng chỉnh khoảng 0,7 giây. Chỉ tự cập nhật tệp dưới 10 MB, tối đa 30 trang."));
        bar->addWidget(go); bar->addWidget(automatic_); bar->addStretch();
        root->addLayout(bar);
        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true); scroll->setAlignment(Qt::AlignCenter);
        image_ = new QLabel(scroll); image_->setAlignment(Qt::AlignCenter); image_->setWordWrap(true);
        image_->setMinimumSize(220, 180);
        scroll->setWidget(image_); root->addWidget(scroll, 1);
        auto* nav = new QHBoxLayout;
        nav->addWidget(new QLabel(tr("Trang:"), this));
        page_ = new QSpinBox(this); page_->setRange(1, 1); page_->setEnabled(false);
        nav->addWidget(page_); nav->addStretch(1); root->addLayout(nav);
        message_ = new QLabel(this); message_->setWordWrap(true); root->addWidget(message_);
        timer_ = new QTimer(this); timer_->setSingleShot(true); timer_->setInterval(700);
        connect(go, &QPushButton::clicked, this, [this] { timer_->stop(); refresh(false); });
        connect(automatic_, &QCheckBox::toggled, this, [this](bool checked) {
            if (checked) changed(); else timer_->stop();
        });
        connect(timer_, &QTimer::timeout, this, [this] { if (isVisible() && automatic_->isChecked()) refresh(true); });
        connect(page_, &QSpinBox::valueChanged, this, [this](int) { render(); });
        if (!printrender::available() || !temp_.isValid()) {
            go->setEnabled(false); automatic_->setEnabled(false);
            message_->setText(tr("Không có bộ vẽ PDF hoặc thư mục tạm. Vẫn có thể lưu bằng công cụ PDF."));
        } else {
            message_->setText(tr("Chọn tệp và thông số, sau đó cập nhật để xem bản PDF thật. Tệp nguồn không bị sửa."));
        }
    }
    void changed() {
        if (busy_) return;
        fresh_ = false;
        page_->setEnabled(false);
        image_->clear();
        message_->setText(tr("Thông số đã thay đổi. Cần cập nhật xem trước."));
        if (automatic_->isChecked() && isVisible()) timer_->start();
    }
private:
    void refresh(bool autoMode) {
        if (busy_ || !temp_.isValid() || !printrender::available()) return;
        const QString src = source_();
        fresh_ = false; page_->setEnabled(false); image_->clear();
        if (src.isEmpty() || !QFileInfo(src).isFile()) { message_->setText(tr("Hãy chọn PDF nguồn.")); return; }
        if (autoMode) {
            if (QFileInfo(src).size() > 10 * 1024 * 1024) {
                message_->setText(tr("Tệp lớn: bấm Cập nhật để tạo xem trước thủ công.")); return;
            }
            const auto input = dungpdf::info(src);
            if (!input.ok || input.pages > 30 || input.encrypted) {
                message_->setText(tr("Tệp dài, có mật khẩu hoặc chưa đọc được: bấm Cập nhật thủ công.")); return;
            }
        }
        busy_ = true;
        message_->setText(tr("Đang tạo PDF xem trước…"));
        const QString candidate = temp_.filePath(QStringLiteral("preview-%1.pdf").arg(++generation_));
        const Result result = generate_(candidate);
        busy_ = false;
        if (!result.ok) {
            QFile::remove(candidate);
            message_->setText(result.error.isEmpty() ? tr("Không tạo được xem trước.") : result.error);
            return;
        }
        const auto info = printrender::pdfInfo(candidate);
        if (!info.ok || info.pages < 1) {
            QFile::remove(candidate);
            message_->setText(tr("Không đọc được PDF xem trước: %1").arg(info.error));
            return;
        }
        if (!current_.isEmpty()) QFile::remove(current_);
        current_ = candidate; fresh_ = true;
        page_->setRange(1, info.pages); page_->setEnabled(true);
        render();
        message_->setText(tr("Bản PDF tạm đã cập nhật (%1 trang). Bấm Lưu để xuất bản chính thức.").arg(info.pages));
    }
    void render() {
        if (!fresh_) return;
        QString error;
        const QImage img = printrender::renderPage(current_, page_->value(), QSize(460, 540), &error);
        if (img.isNull()) image_->setText(tr("Không vẽ được trang: %1").arg(error));
        else image_->setPixmap(QPixmap::fromImage(img));
    }
    QTemporaryDir temp_;
    Generate generate_;
    std::function<QString()> source_;
    QCheckBox* automatic_{};
    QSpinBox* page_{};
    QLabel *image_{}, *message_{};
    QTimer* timer_{};
    QString current_;
    int generation_ = 0;
    bool busy_ = false, fresh_ = false;
};

}  // namespace

QWidget* PdfToolsDialog::buildNumber() {
    auto* w = new QWidget(this);
    auto* root = new QHBoxLayout(w);
    auto* form = new QWidget(w);
    auto* f = new QFormLayout(form);
    root->addWidget(form, 1);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_numFile, [this] { refreshPageCount(m_numFile->text(), m_numInfo); }));
    m_numInfo = new QLabel(w);
    f->addRow(QString(), m_numInfo);
    m_numFormat = new QLineEdit(QStringLiteral("{n}"), w);
    m_numFormat->setPlaceholderText(tr("Ví dụ: Trang {n}/{total}"));
    f->addRow(tr("Mẫu chữ:"), m_numFormat);
    m_numPos = new QComboBox(w);
    fillPositions(m_numPos, false);
    f->addRow(tr("Vị trí:"), m_numPos);
    m_numStart = new QSpinBox(w);
    m_numStart->setRange(0, 100000);
    m_numStart->setValue(1);
    f->addRow(tr("Số bắt đầu:"), m_numStart);
    m_numSize = new QDoubleSpinBox(w);
    m_numSize->setRange(4, 72);
    m_numSize->setValue(11);
    f->addRow(tr("Cỡ chữ:"), m_numSize);
    m_numPages = new QLineEdit(QStringLiteral("1-"), w);
    m_numPages->setPlaceholderText(tr("Ví dụ: 1- hoặc 2-10"));
    f->addRow(tr("Các trang được đánh số:"), m_numPages);
    auto* hint = new QLabel(tr("{n} = số trang, {total} = số cuối cùng. Hỗ trợ chữ tiếng Việt một dòng nếu có phông phù hợp."), w);
    hint->setStyleSheet("color:#555");
    f->addRow(hint);
    auto options = [this] {
        NumberOptions o;
        o.format = m_numFormat->text();
        o.pos = Position(m_numPos->currentData().toInt());
        o.start = m_numStart->value();
        o.fontSize = m_numSize->value();
        o.pages = m_numPages->text().trimmed().isEmpty() ? QStringLiteral("1-") : m_numPages->text().trimmed();
        return o;
    };
    auto* preview = new OperationPreview(w, [this, options](const QString& dest) {
        const QString src = m_numFile->text(); const auto o = options();
        return runWithPasswords({src}, [this, src, o, dest] { return addPageNumbers(inputFor(src), o, dest); });
    }, [this] { return m_numFile->text(); });
    root->addWidget(preview, 1);
    for (auto* e : {m_numFile, m_numFormat, m_numPages}) connect(e, &QLineEdit::textChanged, preview, [preview] { preview->changed(); });
    connect(m_numPos, &QComboBox::currentIndexChanged, preview, [preview] { preview->changed(); });
    connect(m_numStart, &QSpinBox::valueChanged, preview, [preview] { preview->changed(); });
    connect(m_numSize, &QDoubleSpinBox::valueChanged, preview, [preview] { preview->changed(); });
    auto* go = new QPushButton(tr("Lưu PDF đánh số..."), w);
    f->addRow(go);
    connect(go, &QPushButton::clicked, this, [this] {
        const QString src = m_numFile->text();
        if (src.isEmpty()) { QMessageBox::information(this, tr("Đánh số trang"), tr("Hãy chọn tệp PDF.")); return; }
        const QString fmt = m_numFormat->text();
        NumberOptions o;
        o.format = fmt;
        o.pos = Position(m_numPos->currentData().toInt());
        o.start = m_numStart->value();
        o.fontSize = m_numSize->value();
        o.pages = m_numPages->text().trimmed().isEmpty() ? QStringLiteral("1-") : m_numPages->text().trimmed();
        const QString dest = pickDest(this, src, tr("đánh số"));
        if (dest.isEmpty()) return;
        const bool replace = false;
        showResult(runWithPasswords({src}, [this, src, o, dest, replace] { return addPageNumbers(inputFor(src), o, dest, replace); }),
                   tr("Đánh số xong"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildStamp() {
    auto* w = new QWidget(this);
    auto* root = new QHBoxLayout(w);
    auto* form = new QWidget(w);
    auto* f = new QFormLayout(form);
    root->addWidget(form, 1);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_stampFile, [this] { refreshPageCount(m_stampFile->text(), m_stampInfo); }));
    m_stampInfo = new QLabel(w);
    f->addRow(QString(), m_stampInfo);
    m_stampText = new QLineEdit(w);
    m_stampText->setPlaceholderText(tr("Ví dụ: BẢN SAO / DỰ THẢO"));
    m_stampText->setMaxLength(200);
    f->addRow(tr("Chữ đóng dấu:"), m_stampText);
    // Ảnh đóng dấu (JPEG/PNG)
    auto* imgRow = new QWidget(w);
    auto* ih = new QHBoxLayout(imgRow);
    ih->setContentsMargins(0, 0, 0, 0);
    m_stampImage = new QLineEdit(imgRow);
    m_stampImage->setReadOnly(true);
    auto* pick = new QPushButton(tr("Chọn ảnh..."), imgRow);
    auto* clr = new QPushButton(tr("Bỏ"), imgRow);
    ih->addWidget(m_stampImage, 1);
    ih->addWidget(pick);
    ih->addWidget(clr);
    f->addRow(tr("Hoặc ảnh (JPEG/PNG):"), imgRow);
    connect(pick, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, tr("Chọn ảnh đóng dấu"), QString(), tr("Ảnh (*.png *.jpg *.jpeg)"));
        if (!p.isEmpty()) m_stampImage->setText(p);
    });
    connect(clr, &QPushButton::clicked, this, [this] { m_stampImage->clear(); });
    m_stampPos = new QComboBox(w);
    fillPositions(m_stampPos, true);
    m_stampPos->addItem(tr("Tùy chỉnh vị trí"), int(Position::Custom));
    f->addRow(tr("Vị trí:"), m_stampPos);
    m_stampX = new QDoubleSpinBox(w); m_stampY = new QDoubleSpinBox(w);
    for (auto* v : {m_stampX, m_stampY}) { v->setRange(0, 100); v->setValue(50); v->setSuffix(QStringLiteral(" %")); v->setEnabled(false); }
    f->addRow(tr("Từ trái (0–100%):"), m_stampX);
    f->addRow(tr("Từ trên (0–100%):"), m_stampY);
    connect(m_stampPos, &QComboBox::currentIndexChanged, w, [this] {
        const bool custom = m_stampPos->currentData().toInt() == int(Position::Custom);
        m_stampX->setEnabled(custom); m_stampY->setEnabled(custom);
    });
    auto* overlayNote = new QLabel(tr("Chèn chữ/ảnh lên trang (lớp phủ). Không xóa hay sửa chữ gốc; không dùng để che dữ liệu mật."), w);
    overlayNote->setWordWrap(true); f->addRow(overlayNote);
    m_stampSize = new QDoubleSpinBox(w);
    m_stampSize->setRange(6, 200);
    m_stampSize->setValue(48);
    f->addRow(tr("Cỡ chữ:"), m_stampSize);
    m_stampOpacity = new QDoubleSpinBox(w);
    m_stampOpacity->setRange(0.05, 1.0);
    m_stampOpacity->setSingleStep(0.05);
    m_stampOpacity->setValue(0.3);
    f->addRow(tr("Độ đậm (0.05–1):"), m_stampOpacity);
    m_stampWidth = new QDoubleSpinBox(w);
    m_stampWidth->setRange(5, 100);
    m_stampWidth->setValue(30);
    f->addRow(tr("Bề rộng ảnh (% trang):"), m_stampWidth);
    m_stampPages = new QLineEdit(QStringLiteral("1-"), w);
    f->addRow(tr("Các trang:"), m_stampPages);
    auto options = [this] {
        StampOptions o;
        o.text = m_stampText->text(); o.imagePath = m_stampImage->text();
        o.pos = Position(m_stampPos->currentData().toInt()); o.fontSize = m_stampSize->value();
        o.opacity = m_stampOpacity->value(); o.widthPercent = m_stampWidth->value();
        o.xPercent = m_stampX->value(); o.yPercent = m_stampY->value();
        o.pages = m_stampPages->text().trimmed().isEmpty() ? QStringLiteral("1-") : m_stampPages->text().trimmed();
        return o;
    };
    auto* preview = new OperationPreview(w, [this, options](const QString& dest) {
        const QString src = m_stampFile->text(); const auto o = options();
        return runWithPasswords({src}, [this, src, o, dest] { return stamp(inputFor(src), o, dest); });
    }, [this] { return m_stampFile->text(); });
    root->addWidget(preview, 1);
    for (auto* e : {m_stampFile, m_stampText, m_stampImage, m_stampPages}) connect(e, &QLineEdit::textChanged, preview, [preview] { preview->changed(); });
    connect(m_stampPos, &QComboBox::currentIndexChanged, preview, [preview] { preview->changed(); });
    for (auto* s : {m_stampSize, m_stampOpacity, m_stampWidth, m_stampX, m_stampY}) connect(s, &QDoubleSpinBox::valueChanged, preview, [preview] { preview->changed(); });
    auto* go = new QPushButton(tr("Lưu PDF đóng dấu..."), w);
    f->addRow(go);
    connect(go, &QPushButton::clicked, this, [this] {
        const QString src = m_stampFile->text();
        if (src.isEmpty()) { QMessageBox::information(this, tr("Đóng dấu"), tr("Hãy chọn tệp PDF.")); return; }
        const QString text = m_stampText->text(), img = m_stampImage->text();
        if (text.isEmpty() && img.isEmpty()) {
            QMessageBox::information(this, tr("Đóng dấu"), tr("Hãy nhập chữ đóng dấu hoặc chọn một ảnh."));
            return;
        }
        StampOptions o;
        o.text = text;
        o.imagePath = img;
        o.pos = Position(m_stampPos->currentData().toInt());
        o.fontSize = m_stampSize->value();
        o.opacity = m_stampOpacity->value();
        o.widthPercent = m_stampWidth->value();
        o.xPercent = m_stampX->value(); o.yPercent = m_stampY->value();
        o.pages = m_stampPages->text().trimmed().isEmpty() ? QStringLiteral("1-") : m_stampPages->text().trimmed();
        const QString dest = pickDest(this, src, tr("đóng dấu"));
        if (dest.isEmpty()) return;
        const bool replace = false;
        showResult(runWithPasswords({src}, [this, src, o, dest, replace] { return stamp(inputFor(src), o, dest, replace); }),
                   tr("Đóng dấu xong"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildImages() {
    auto* w = new QWidget(this);
    auto* v = new QVBoxLayout(w);
    v->addWidget(new QLabel(tr("Thêm ảnh JPG/PNG theo thứ tự trang (mỗi ảnh một trang):"), w));
    m_imgList = new QListWidget(w);
    v->addWidget(m_imgList, 1);
    m_imgA4 = new QCheckBox(tr("Đặt mỗi ảnh vào trang A4 (giữ tỉ lệ). Bỏ chọn: trang đúng cỡ ảnh."), w);
    v->addWidget(m_imgA4);
    auto* h = new QHBoxLayout;
    auto* add = new QPushButton(tr("Thêm ảnh..."), w);
    auto* rem = new QPushButton(tr("Bớt"), w);
    auto* up = new QPushButton(tr("Lên"), w);
    auto* dn = new QPushButton(tr("Xuống"), w);
    auto* go = new QPushButton(tr("Tạo PDF..."), w);
    for (auto* b : {add, rem, up, dn}) h->addWidget(b);
    h->addStretch(1);
    h->addWidget(go);
    v->addLayout(h);
    connect(add, &QPushButton::clicked, this, [this] {
        const QStringList fs = QFileDialog::getOpenFileNames(this, tr("Chọn ảnh"), QString(), tr("Ảnh (*.png *.jpg *.jpeg)"));
        for (const QString& f : fs) m_imgList->addItem(f);
    });
    connect(rem, &QPushButton::clicked, this, [this] { delete m_imgList->takeItem(m_imgList->currentRow()); });
    auto move = [this](int d) {
        const int r = m_imgList->currentRow(), n = r + d;
        if (r < 0 || n < 0 || n >= m_imgList->count()) return;
        m_imgList->insertItem(n, m_imgList->takeItem(r));
        m_imgList->setCurrentRow(n);
    };
    connect(up, &QPushButton::clicked, this, [move] { move(-1); });
    connect(dn, &QPushButton::clicked, this, [move] { move(1); });
    connect(go, &QPushButton::clicked, this, [this] {
        QStringList imgs;
        for (int i = 0; i < m_imgList->count(); ++i) imgs << m_imgList->item(i)->text();
        if (imgs.isEmpty()) { QMessageBox::information(this, tr("Ảnh → PDF"), tr("Hãy thêm ít nhất một ảnh.")); return; }
        const QString dest=pickDest(this,QFileInfo(imgs.first()).absolutePath()+QStringLiteral("/")+
            QFileInfo(imgs.first()).completeBaseName()+QStringLiteral(".pdf"),tr("từ ảnh"));
        if (dest.isEmpty()) return;
        ImageOptions o;
        o.fitA4 = m_imgA4->isChecked();
        const bool replace = false;
        showResult(runWithPasswords({}, [imgs, o, dest, replace] { return imagesToPdf(imgs, o, dest, replace); }),
                   tr("Tạo PDF xong"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildBlank() {
    auto* w = new QWidget(this);
    auto* f = new QFormLayout(w);
    f->addRow(tr("Tệp PDF:"), fileRow(&m_blankFile, [this] { refreshPageCount(m_blankFile->text(), m_blankInfo); }));
    m_blankInfo = new QLabel(w);
    f->addRow(QString(), m_blankInfo);
    auto* hint = new QLabel(tr("Chỉ nhận ra trang hoàn toàn không có nội dung. Trang trông trắng nhưng là ảnh quét "
                               "hoặc có ô tô nền trắng sẽ KHÔNG được nhận ra. Bấm \"Kiểm tra\" để xem danh sách trước khi bỏ."), w);
    hint->setWordWrap(true);
    f->addRow(hint);
    auto* check = new QPushButton(tr("Kiểm tra"), w);
    auto* rem = new QPushButton(tr("Bỏ các trang trắng..."), w);
    f->addRow(check);
    f->addRow(rem);
    auto pagesText = [](const QList<int>& b) {
        QStringList l;
        for (int i : b) l << QString::number(i + 1);
        return l.join(QStringLiteral(", "));
    };
    connect(check, &QPushButton::clicked, this, [this, pagesText] {
        const QString src = m_blankFile->text();
        if (src.isEmpty()) { QMessageBox::information(this, tr("Trang trắng"), tr("Hãy chọn tệp PDF.")); return; }
        BlankReport r = findBlankPages(inputFor(src));
        if (r.needPassword && askPassword(src)) r = findBlankPages(inputFor(src));
        if (!r.ok) { QMessageBox::warning(this, tr("Trang trắng"), r.error.isEmpty() ? tr("Có lỗi không rõ.") : r.error); return; }
        QString msg = r.blank.isEmpty() ? tr("Không có trang trắng (trong %1 trang).").arg(r.pages)
                                        : tr("Trang trắng (%1/%2): %3").arg(r.blank.size()).arg(r.pages).arg(pagesText(r.blank));
        if (!r.notes.isEmpty()) msg += tr("\n\nLưu ý:\n%1").arg(r.notes.join('\n'));
        QMessageBox::information(this, tr("Trang trắng"), msg);
    });
    connect(rem, &QPushButton::clicked, this, [this, pagesText] {
        const QString src = m_blankFile->text();
        if (src.isEmpty()) { QMessageBox::information(this, tr("Trang trắng"), tr("Hãy chọn tệp PDF.")); return; }
        const PdfSourceSnapshot snapshot(src);
        BlankReport confirmed = findBlankPages(inputFor(src));
        if (confirmed.needPassword && askPassword(src)) confirmed = findBlankPages(inputFor(src));
        if (!confirmed.ok || !snapshot.unchanged()) {
            QMessageBox::warning(this,tr("Trang trắng"),confirmed.error.isEmpty()?tr("Tệp nguồn đã thay đổi hoặc không đọc được."):confirmed.error);
            return;
        }
        if (confirmed.blank.isEmpty() || confirmed.blank.size() >= confirmed.pages) {
            QMessageBox::information(this,tr("Trang trắng"),confirmed.blank.isEmpty()?tr("Không có trang trắng để bỏ."):tr("Không bỏ mọi trang của tài liệu."));
            return;
        }
        const QString prompt=tr("Bỏ %1/%2 trang: %3?\nCòn %4 trang. Bản gốc giữ nguyên.\n\n%5")
            .arg(confirmed.blank.size()).arg(confirmed.pages).arg(pagesText(confirmed.blank))
            .arg(confirmed.pages-confirmed.blank.size()).arg(confirmed.notes.join('\n'));
        if(QMessageBox::question(this,tr("Xác nhận bỏ trang trắng"),prompt,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        const QString dest = pickDest(this, src, tr("bỏ trang trắng"));
        if (dest.isEmpty()) return;
        if(!snapshot.unchanged()||m_blankFile->text()!=src){
            QMessageBox::warning(this,tr("Trang trắng"),tr("Tệp nguồn đã thay đổi. Hãy kiểm tra lại trước khi xuất."));
            return;
        }
        showResult(runWithPasswords({src}, [this, src, dest, snapshot, confirmed] {
            if(!snapshot.unchanged()){
                Result r;r.error=tr("Tệp nguồn đã thay đổi; chưa xuất bản sao.");return r;
            }
            return removeBlankPages(inputFor(src), dest, false, &confirmed);
        }),tr("Đã bỏ trang trắng"));
    });
    return w;
}

QWidget* PdfToolsDialog::buildOcr() {
    auto* w = new QWidget(this);
    auto* root = new QVBoxLayout(w);
    auto* form = new QFormLayout;
    auto* page = new QSpinBox(w); page->setRange(1, 1);m_ocrFirst=page;page->setObjectName("pdfOcrFirst");
    auto* last = new QSpinBox(w); last->setRange(1, 1);m_ocrLast=last;last->setObjectName("pdfOcrLast");
    auto* lang = new QComboBox(w);
    lang->addItem(tr("Tiếng Việt + English"), QStringLiteral("vie+eng"));
    lang->addItem(tr("Tiếng Việt"), QStringLiteral("vie"));
    lang->addItem(tr("English"), QStringLiteral("eng"));
    form->addRow(tr("PDF nguồn:"), fileRow(&m_ocrFile, {}));m_ocrFile->setObjectName("pdfOcrSource");
    form->addRow(tr("Từ trang:"), page);
    form->addRow(tr("Đến trang:"), last);
    form->addRow(tr("Ngôn ngữ:"), lang);
    auto* layout = new QComboBox(w);
    layout->addItem(tr("Tự động (nhiều cột/trang văn bản)"), 3);
    layout->addItem(tr("Một khối văn bản"), 6);
    layout->addItem(tr("Một dòng chữ"), 7);
    layout->addItem(tr("Chữ rải rác (biểu mẫu, nhãn)"), 11);
    layout->setToolTip(tr("Chọn theo bố cục ảnh. Không tự động nhận bảng hay khôi phục định dạng."));
    form->addRow(tr("Bố cục nhận dạng:"), layout);
    auto* keepPages=new QCheckBox(tr("Giữ cả tài liệu, chỉ thay các trang OCR"),w);keepPages->setChecked(true);form->addRow(tr("Khi xuất PDF:"),keepPages);
    root->addLayout(form);
    auto* note = new QLabel(tr("OCR cục bộ theo khoảng trang (tối đa 20 trang mỗi lượt): nhận dạng từ ảnh trang PDF, không gửi ra mạng, không sửa tệp nguồn. Cần cài Tesseract và dữ liệu ngôn ngữ tương ứng. Kết quả có thể sai, hãy đối chiếu bản gốc."), w);
    note->setWordWrap(true); root->addWidget(note);
    auto* status = new QLabel(w); status->setWordWrap(true); root->addWidget(status);
    auto* row = new QHBoxLayout;
    auto* go = new QPushButton(tr("Nhận dạng khoảng trang"), w);
    auto* pdf = new QPushButton(tr("Tạo PDF tìm kiếm được…"), w);
    auto* copy = new QPushButton(tr("Sao chép"), w);
    auto* save = new QPushButton(tr("Lưu TXT…"), w);
    row->addWidget(go); row->addWidget(pdf); row->addWidget(copy); row->addWidget(save); row->addStretch(); root->addLayout(row);
    auto* openOcr=new QPushButton(tr("Mở PDF OCR vừa lưu"),w);openOcr->hide();
    auto* backReader=new QPushButton(tr("Quay lại đọc PDF"),w);backReader->setObjectName("pdfOcrBack");
    auto* links=new QHBoxLayout;links->addWidget(backReader);links->addWidget(openOcr);links->addStretch();root->addLayout(links);
    auto published=std::make_shared<QString>();
    connect(backReader,&QPushButton::clicked,w,[=]{m_searchFile->setText(m_ocrFile->text());m_tabs->setCurrentIndex(Search);});
    connect(openOcr,&QPushButton::clicked,w,[=]{
        if(published->isEmpty()||!printrender::pdfInfo(*published).ok){openOcr->hide();status->setText(tr("Không mở được PDF OCR đã lưu."));return;}
        m_searchFile->setText(*published);m_tabs->setCurrentIndex(Search);
    });
    auto* output = new QPlainTextEdit(w); output->setPlaceholderText(tr("Văn bản OCR sẽ hiện tại đây và có thể sửa.")); root->addWidget(output, 1);
    const QString exe = dungpdf::findTesseract();
    const bool ready = !exe.isEmpty() && printrender::available();
    status->setText(ready ? tr("Tesseract: %1").arg(exe) : tr("Thiếu Tesseract trong PATH hoặc bộ vẽ QtPdf. Cài rồi mở lại công cụ."));
    go->setEnabled(ready);
    const bool pdfReady = ready && !findQpdf().isEmpty();
    pdf->setEnabled(pdfReady);
    pdf->setToolTip(pdfReady
        ? tr("Tạo bản sao ảnh trang với lớp chữ OCR ẩn; không giữ cấu trúc vector hoặc liên kết.")
        : tr("Tạo PDF cần QtPdf, Tesseract và qpdf. Nhận dạng TXT không cần qpdf."));
    connect(m_ocrFile, &QLineEdit::textChanged, w, [=] {
        output->clear();published->clear();openOcr->hide();
        const auto inf = printrender::pdfInfo(m_ocrFile->text());
        if (inf.ok) { page->setMaximum(inf.pages); last->setMaximum(inf.pages); page->setValue(1); last->setValue(1); status->setText(tr("PDF có %1 trang.").arg(inf.pages)); }
        else { page->setMaximum(1); last->setMaximum(1); status->setText(inf.error); }
    });
    connect(page, &QSpinBox::valueChanged, w, [=](int value) { if (last->value() < value) last->setValue(value); output->clear(); });
    connect(last, &QSpinBox::valueChanged, w, [=] { output->clear(); });
    connect(lang, &QComboBox::currentIndexChanged, w, [=] { output->clear(); });
    connect(layout, &QComboBox::currentIndexChanged, w, [=] { output->clear(); });
    auto runOcr = [=](bool pdfMode) {
        if (pdfMode && findQpdf().isEmpty()) {
            status->setText(tr("Thiếu qpdf để tạo PDF. Bạn vẫn có thể nhận dạng và lưu TXT."));
            return;
        }
        if (!pdfMode) output->clear();
        else{published->clear();openOcr->hide();}
        if (m_ocrFile->text().isEmpty()) { status->setText(tr("Hãy chọn tệp PDF.")); return; }
        const auto source = m_ocrFile->text();
        const PdfSourceSnapshot snapshot(source);
        if (!snapshot.unchanged()) { status->setText(tr("Không xác minh được PDF nguồn.")); return; }
        const auto inf = printrender::pdfInfo(source);
        if (!inf.ok) { status->setText(inf.error); return; }
        const int first = page->value(), end = last->value();
        const auto rangeError = dungpdf::validateOcrRange(first, end, inf.pages);
        if (!rangeError.isEmpty()) { status->setText(rangeError); return; }
        const QString language = lang->currentData().toString();
        const int segmentation = layout->currentData().toInt();
        if (!dungpdf::validOcrLayout(segmentation)) { status->setText(tr("Bố cục OCR không hợp lệ.")); return; }
        QString destination;
        const bool retain=pdfMode&&keepPages->isChecked();
        const QByteArray identity=retain?dungpdf::fingerprint(source):QByteArray();
        if(retain&&identity.size()!=32){status->setText(tr("Không xác minh được nguồn."));return;}
        if (pdfMode) {
            if (QMessageBox::question(this,tr("PDF có thể tìm kiếm"),
                (retain?tr("Tạo PDF mới giữ toàn bộ số trang, thay các trang đã chọn bằng ảnh kèm lớp chữ OCR ẩn. "):tr("Tạo PDF mới chỉ gồm khoảng trang đã chọn, dưới dạng ảnh kèm lớp chữ OCR ẩn. "))+
                   tr("Chữ có thể nhận sai; các trang OCR mất vector. Cấu trúc tài liệu, liên kết, biểu mẫu, chữ ký và nội dung tương tác có thể mất. Tệp nguồn không đổi. Tiếp tục?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
            destination = QFileDialog::getSaveFileName(this,tr("Lưu PDF OCR mới"),suggestOutputPath(source,tr("OCR")),tr("PDF (*.pdf)"));
            if (destination.isEmpty()) return;
            if (!destination.endsWith(QLatin1String(".pdf"),Qt::CaseInsensitive)) destination += QStringLiteral(".pdf");
            if (QFileInfo::exists(destination) || QFileInfo(destination).isSymLink()) {
                status->setText(tr("Chọn tệp PDF mới chưa tồn tại.")); return;
            }
        }
        if (!snapshot.unchanged()) { status->setText(tr("PDF nguồn đã thay đổi; hãy chọn lại tệp.")); return; }
        QTemporaryDir temp;
        if (!temp.isValid()) { status->setText(tr("Không tạo được thư mục tạm.")); return; }
        const QString image = temp.filePath(QStringLiteral("ocr.png"));
        QStringList recognized;
        QList<Input> pdfPages;
        QString failure;
        bool sourceChanged = false;
        const int count = end - first + 1;
        // Separate modal progress window: keep the source dialog disabled throughout.
        QProgressDialog progress(tr("Đang chuẩn bị OCR…"), tr("Dừng"), 0, count);
        progress.setWindowTitle(tr("Nhận dạng PDF"));
        progress.setWindowModality(Qt::ApplicationModal);
        progress.setAutoClose(false);
        progress.setAutoReset(false);
        progress.setMinimumDuration(0);
        setEnabled(false);
        progress.show();
        progress.setValue(0);
        for (int p = first; p <= end; ++p) {
            if (progress.wasCanceled()) break;
            if (!snapshot.unchanged()) { sourceChanged = true; break; }
            progress.setLabelText(tr("Trang %1 · %2/%3").arg(p).arg(p-first+1).arg(count));
            QString err;
            const QImage img = printrender::renderPage(source, p, QSize(3000,3000), &err);
            if (!snapshot.unchanged()) { sourceChanged = true; break; }
            if (img.isNull() || !img.save(image, "PNG")) {
                failure = tr("Trang %1: %2").arg(p).arg(err.isEmpty() ? tr("Không lưu được ảnh tạm.") : err);
                break;
            }
            dungpdf::OcrResult result;
            QEventLoop loop;
            const QString pagePdf = temp.filePath(QStringLiteral("page-%1.pdf").arg(p));
            const int dpi = qBound(70,qRound(img.dotsPerMeterX()*0.0254),2400);
            QThread* worker = QThread::create([&] {
                if (!pdfMode) result = dungpdf::recognizeImage(image, language, segmentation);
                else {
                    result = dungpdf::searchableImagePdf(image, language, dpi, pagePdf, segmentation);
                    if (result.ok && !QThread::currentThread()->isInterruptionRequested()) {
                        const auto verified = dungpdf::info(pagePdf);
                        if (!verified.ok || verified.pages != 1) result = {false,{},tr("PDF OCR một trang không qua kiểm tra.")};
                    }
                }
            });
            connect(worker, &QThread::finished, &loop, &QEventLoop::quit);
            connect(&progress, &QProgressDialog::canceled, worker, &QThread::requestInterruption);
            // The progress dialog may have been cancelled before the worker started.
            if (progress.wasCanceled()) { delete worker; break; }
            worker->start();
            loop.exec();
            worker->wait();
            delete worker;
            if (progress.wasCanceled()) break;
            if (!result.ok) { failure = tr("Trang %1: %2").arg(p).arg(result.error); break; }
            if (pdfMode) pdfPages.append(Input{pagePdf,{}});
            else recognized.append(count == 1 ? result.text : tr("===== Trang %1 =====\n%2").arg(p).arg(result.text));
            progress.setValue(pdfMode ? pdfPages.size() : recognized.size());
        }
        const bool cancelled = progress.wasCanceled();
        progress.hide();
        setEnabled(true);
        if (sourceChanged || !snapshot.unchanged()) {
            status->setText(tr("PDF nguồn đã thay đổi trong khi OCR. Đã bỏ kết quả lượt này; hãy chọn lại tệp."));
            return;
        }
        if (pdfMode) {
            if (cancelled || !failure.isEmpty() || pdfPages.size()!=count) {
                status->setText(cancelled ? tr("Đã hủy. Không tạo PDF đầu ra.") : tr("Không tạo PDF: %1").arg(failure));
                return;
            }
            QStringList paths;
            for (const auto& in : pdfPages) paths << in.path;
            if(retain)paths.prepend(source);
            const auto result = runWithPasswords(paths,[&] {
                if(retain)return dungpdf::replacePageRange({source,{}},first,pdfPages,identity,destination);
                if (pdfPages.size()==1) return dungpdf::extract(pdfPages.first(),QStringLiteral("1"),destination,false);
                return dungpdf::merge(pdfPages,destination,false);
            });
            if(result.ok){*published=destination;openOcr->show();}
            status->setText(result.ok ? tr("Đã lưu PDF OCR %1 trang: %2. Kiểm tra lại chữ nhận dạng.").arg(retain?inf.pages:count).arg(destination) : result.error);
            return;
        }
        output->setPlainText(recognized.join(QStringLiteral("\n\n")));
        if (cancelled) status->setText(tr("Đã dừng. Giữ lại %1/%2 trang đã nhận dạng.").arg(recognized.size()).arg(count));
        else if (!failure.isEmpty()) status->setText(tr("%1 · Giữ lại %2/%3 trang đã nhận dạng.").arg(failure).arg(recognized.size()).arg(count));
        else status->setText(tr("Đã nhận dạng %1/%2 trang. Kiểm tra lại chữ và số trước khi sử dụng.").arg(recognized.size()).arg(count));
    };
    connect(go,&QPushButton::clicked,w,[=]{runOcr(false);});
    connect(pdf,&QPushButton::clicked,w,[=]{runOcr(true);});
    connect(copy, &QPushButton::clicked, w, [=] { QApplication::clipboard()->setText(output->toPlainText()); });
    connect(save, &QPushButton::clicked, w, [=] {
        if (output->toPlainText().isEmpty()) { status->setText(tr("Chưa có văn bản để lưu.")); return; }
        const QString dest = QFileDialog::getSaveFileName(this, tr("Lưu văn bản OCR"), QStringLiteral("OCR.txt"), tr("Văn bản UTF-8 (*.txt)"));
        if (dest.isEmpty()) return;
        if (!dest.endsWith(QLatin1String(".txt"), Qt::CaseInsensitive) || QFileInfo::exists(dest) || QFileInfo(dest).isSymLink()) { status->setText(tr("Chọn tên TXT mới, không ghi đè tệp có sẵn.")); return; }
        QFile file(dest);
        const QByteArray data = output->toPlainText().toUtf8();
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { status->setText(tr("Không tạo được tệp TXT mới: %1").arg(file.errorString())); return; }
        if (file.write(data) != data.size() || !file.flush()) {
            file.close();
            const bool removed = file.remove();
            status->setText(removed ? tr("Không lưu được văn bản.") : tr("Ghi TXT không đầy đủ; không sử dụng tệp vừa tạo."));
            return;
        }
        file.close();
        status->setText(tr("Đã lưu %1").arg(dest));
    });
    return w;
}

QWidget* PdfToolsDialog::buildSearch() {
    auto* w=new QWidget(this);
    auto* root=new QVBoxLayout(w);
    auto* form=new QFormLayout;
    auto* first=new QSpinBox(w);first->setRange(1,1);
    auto* last=new QSpinBox(w);last->setRange(1,1);
    auto* query=new QLineEdit(w);query->setObjectName("pdfSearchQuery");query->setMaxLength(256);
    query->setPlaceholderText(tr("Nhập từ hoặc cụm từ"));
    auto* match=new QCheckBox(tr("Phân biệt hoa/thường"),w);
    auto* sourceRow=fileRow(&m_searchFile,{});sourceRow->setObjectName("pdfReaderSourceRow");
    m_searchFile->setObjectName("pdfReaderSource");
    form->addRow(tr("PDF nguồn:"),sourceRow);root->addLayout(form);
    auto* searchPanel=new QWidget(w);searchPanel->setObjectName("pdfSearchPanel");auto* searchLayout=new QVBoxLayout(searchPanel);
    searchLayout->setContentsMargins(0,0,0,0);
    auto* terms=new QHBoxLayout;
    terms->addWidget(new QLabel(tr("Từ khóa:"),w));terms->addWidget(query,1);
    terms->addWidget(match);searchLayout->addLayout(terms);
    auto* range=new QHBoxLayout;
    range->addWidget(new QLabel(tr("Từ trang:"),w));range->addWidget(first);
    range->addWidget(new QLabel(tr("Đến trang:"),w));range->addWidget(last);range->addStretch();
    searchLayout->addLayout(range);root->addWidget(searchPanel);
    searchPanel->hide();
    auto* note=new QLabel(tr("Đọc và kéo chọn chữ trực tiếp trên trang, không cần tìm từ khóa. Tìm kiếm trong lớp chữ (tối đa 200 trang/lượt). PDF chỉ có ảnh cần OCR."),w);
    note->setWordWrap(true);root->addWidget(note);
    if(m_embedded)note->hide(); // tooltips and status already provide contextual guidance
    auto* actions=new QHBoxLayout;
    auto* browse=new QPushButton(tr("Đọc / sửa trực tiếp"),w);
    auto* go=new QPushButton(tr("Tìm trong PDF"),w);go->setObjectName(QStringLiteral("pdfSearchSubmit"));
    auto* findToggle=new QPushButton(tr("Tìm chữ…"),w);findToggle->setObjectName("pdfSearchToggle");findToggle->setCheckable(true);
    auto* showText=new QPushButton(tr("Xem chữ trích xuất"),w);showText->setObjectName("pdfTextToggle");showText->setCheckable(true);
    actions->addWidget(browse);actions->addWidget(findToggle);actions->addWidget(showText);actions->addStretch();
    auto* startSession=new QPushButton(tr("Sửa nhiều lần"),w);startSession->setObjectName("pdfSessionStart");
    auto* finishSession=new QPushButton(tr("Lưu bản cuối"),w);finishSession->setObjectName("pdfSessionSave");finishSession->hide();
    auto* cancelSession=new QPushButton(tr("Hủy phiên"),w);cancelSession->setObjectName("pdfSessionCancel");cancelSession->hide();
    auto* undoSession=new QPushButton(tr("Hoàn tác"),w);undoSession->setObjectName("pdfSessionUndo");undoSession->hide();
    auto* redoSession=new QPushButton(tr("Làm lại"),w);redoSession->setObjectName("pdfSessionRedo");redoSession->hide();
    actions->addWidget(startSession);actions->addWidget(finishSession);actions->addWidget(cancelSession);
    auto* ocrPage=new QPushButton(tr("OCR trang này"),w);ocrPage->setObjectName("pdfReaderOcrPage");ocrPage->setEnabled(false);
    ocrPage->setToolTip(tr("Nhận dạng chữ trên trang đang đọc, dùng cho tài liệu scan."));
    actions->insertWidget(3,ocrPage);
    auto* historyBar=new QHBoxLayout;historyBar->addWidget(undoSession);historyBar->addWidget(redoSession);historyBar->addStretch();
    undoSession->setToolTip(tr("Quay lại bản trước trong phiên (tối đa 5 bước, giới hạn dung lượng). Phím tắt trên trang: %1").arg(QKeySequence(QKeySequence::Undo).toString(QKeySequence::NativeText)));
    redoSession->setToolTip(tr("Áp dụng lại chỉnh sửa vừa hoàn tác. Phím tắt trên trang: %1").arg(QKeySequence(QKeySequence::Redo).toString(QKeySequence::NativeText)));
    finishSession->setToolTip(tr("Lưu bản PDF cuối. Phím tắt trên trang: %1").arg(QKeySequence(QKeySequence::Save).toString(QKeySequence::NativeText)));
    findToggle->setToolTip(tr("Tìm chữ trong PDF. Phím tắt trên trang: %1").arg(QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText)));
    startSession->setToolTip(tr("Chỉnh sửa trong thư mục tạm, chỉ lưu một bản PDF cuối."));
    range->addWidget(go);
    connect(findToggle,&QPushButton::toggled,w,[=](bool on){
        searchPanel->setVisible(on);findToggle->setText(on?tr("Ẩn tìm kiếm"):tr("Tìm chữ…"));
        if(on)query->setFocus();
    });
    root->addLayout(actions);root->addLayout(historyBar);
    if(m_embedded){
        // The tab owns the source; don't allow silently switching to another file.
        sourceRow->hide();form->setRowVisible(sourceRow,false);
        browse->hide();ocrPage->hide();
        startSession->setText(tr("Bắt đầu chỉnh sửa"));
        cancelSession->setText(tr("Bỏ thay đổi"));
        finishSession->setText(tr("Lưu PDF"));
    }
    browse->setEnabled(printrender::available());go->setEnabled(printrender::available());
    auto* status=new QLabel(w);status->setWordWrap(true);status->setTextFormat(Qt::PlainText);root->addWidget(status);
    auto* list=new QListWidget(w);list->setObjectName("pdfReaderPageList");list->setAccessibleName(tr("Trang PDF hoặc kết quả tìm"));
    list->setMinimumWidth(120);list->setMaximumWidth(240);list->hide();
    auto* pageListToggle=new QPushButton(tr("Danh sách trang"),w);pageListToggle->setObjectName("pdfPageListToggle");pageListToggle->setCheckable(true);
    pageListToggle->setToolTip(tr("Hiện hoặc ẩn danh sách trang và kết quả tìm kiếm để dành chỗ đọc PDF."));
    connect(pageListToggle,&QPushButton::toggled,w,[=](bool on){shell::revealPanel(list,on,true,[=]{list->setVisible(on);});pageListToggle->setText(on?tr("Ẩn danh sách"):tr("Danh sách trang"));});
    auto* nav=new QHBoxLayout;
    auto* previous=new QPushButton(tr("← Trước"),w);auto* next=new QPushButton(tr("Sau →"),w);next->setObjectName("pdfNextPage");
    previous->setToolTip(tr("Trang trước (Ctrl+Page Up trên trang PDF)"));next->setToolTip(tr("Trang sau (Ctrl+Page Down trên trang PDF)"));
    auto* jump=new QSpinBox(w);jump->setObjectName("pdfPageNumber");jump->setRange(1,1);jump->setPrefix(tr("Trang "));
    jump->setAccessibleName(tr("Số trang cần mở"));
    auto* openPage=new QPushButton(tr("Đến trang"),w);
    openPage->setObjectName(QStringLiteral("pdfReaderJump"));
    previous->setEnabled(false);next->setEnabled(false);jump->setEnabled(false);openPage->setEnabled(false);
    nav->addWidget(previous);nav->addWidget(next);nav->addStretch();nav->addWidget(jump);nav->addWidget(openPage);nav->addWidget(pageListToggle);root->addLayout(nav);
    auto* text=new QPlainTextEdit(w);text->setObjectName("pdfExtractedText");text->setReadOnly(true);
    text->setPlaceholderText(tr("Chọn trang để đọc, kéo chọn chữ trên ảnh PDF hoặc sao chép chữ trích xuất."));
    text->setToolTip(tr("Chữ trích xuất được chuẩn hóa Unicode NFC; tô sáng tối đa 1.000 vị trí trên trang, không sửa PDF."));
    auto* canvas=new PdfTextCanvas(w);canvas->setObjectName("pdfPageCanvas");
    auto* scroll=new PdfPageScroll(w);
    scroll->setWidgetResizable(false);scroll->setAlignment(Qt::AlignCenter);
    scroll->setMinimumSize(240,220);scroll->setWidget(canvas);
    auto* zoom=new QComboBox(w);zoom->setObjectName(QStringLiteral("pdfReaderZoom"));zoom->setAccessibleName(tr("Mức thu phóng trang PDF"));
    zoom->addItem(tr("Vừa trang"),0);
    zoom->addItem(tr("Vừa chiều rộng"),-1);
    for(int percent:{100,125,150,200,250,300})zoom->addItem(QString::number(percent)+QStringLiteral("%"),percent);
    auto* zoomOut=new QPushButton(QStringLiteral("−"),w);zoomOut->setAccessibleName(tr("Thu nhỏ PDF"));
    auto* zoomIn=new QPushButton(QStringLiteral("+"),w);zoomIn->setAccessibleName(tr("Phóng to PDF"));
    nav->insertWidget(2,zoomOut);nav->insertWidget(3,zoom);nav->insertWidget(4,zoomIn);
    auto fitPage=[=]{
        const QSize view=scroll->viewport()->size();
        const QSize natural=canvas->naturalSize();
        if(natural.isEmpty()||view.width()<10||view.height()<10){
            canvas->setFixedSize(qMax(1,view.width()),qMax(1,view.height()));return;
        }
        // Reserve scrollbar space when fitting width to avoid oscillation.
        const int availableW=qMax(1,view.width()-20),availableH=qMax(1,view.height()-4);
        const int mode=zoom->currentData().toInt();
        QSize target=natural;
        if(mode==0)target.scale(QSize(availableW,availableH),Qt::KeepAspectRatio);
        else {
            const int width=mode==-1?availableW:qBound(1,availableW*mode/100,4096);
            target.scale(QSize(width,4096),Qt::KeepAspectRatio);
        }
        canvas->setFixedSize(target.expandedTo(QSize(1,1)));
    };
    scroll->resized=fitPage;
    auto refreshZoom=[=]{zoomOut->setEnabled(zoom->currentIndex()>0);zoomIn->setEnabled(zoom->currentIndex()+1<zoom->count());};
    auto stepZoom=[=](int delta){zoom->setCurrentIndex(qBound(0,zoom->currentIndex()+delta,zoom->count()-1));};
    scroll->zoomStep=stepZoom;
    connect(zoom,QOverload<int>::of(&QComboBox::currentIndexChanged),w,[=]{fitPage();refreshZoom();});
    connect(zoomOut,&QPushButton::clicked,w,[=]{stepZoom(-1);});
    connect(zoomIn,&QPushButton::clicked,w,[=]{stepZoom(1);});
    refreshZoom();
    auto* split=new QSplitter(Qt::Horizontal,w);split->addWidget(list);split->addWidget(scroll);split->addWidget(text);split->setStretchFactor(0,0);split->setStretchFactor(1,3);split->setStretchFactor(2,1);root->addWidget(split,3);list->hide();
    text->hide();
    connect(showText,&QPushButton::toggled,w,[=](bool on){shell::revealPanel(text,on,false,[=]{text->setVisible(on);});showText->setText(on?tr("Ẩn chữ trích xuất"):tr("Xem chữ trích xuất"));fitPage();});
    auto* bottom=new QHBoxLayout;root->addLayout(bottom);
    auto* copy=new QPushButton(tr("Sao chép"),w);copy->setToolTip(tr("Sao chép chữ đã chọn (Ctrl+C)"));copy->setEnabled(false);bottom->addWidget(copy);
    auto snapshot=std::make_shared<std::optional<PdfSourceSnapshot>>();
    auto pageCache=std::make_shared<printrender::PagePreviewCache>();
    auto* edit=new QPushButton(tr("Sửa chữ trên trang"),w);edit->setObjectName(QStringLiteral("pdfEditText"));edit->setToolTip(tr("Nhấp đúp vào đối tượng chữ hoặc kéo chọn nguyên đoạn rồi bấm nút. Enter áp dụng, Esc hủy."));actions->insertWidget(0,edit);edit->setEnabled(false);
    auto* directText=new QPushButton(tr("Sửa PDF trực tiếp"),w);
    directText->setObjectName(QStringLiteral("pdfDirectEditMode"));directText->setCheckable(true);directText->setEnabled(false);
    directText->setToolTip(tr("Bật chế độ sửa chữ: nhấp một lần vào chữ trên trang, Enter áp dụng, Esc hủy."));
    actions->insertWidget(0,directText);
    auto* textColor=new QPushButton(tr("Màu chữ"),w);textColor->setObjectName(QStringLiteral("pdfTextColor"));textColor->setEnabled(false);actions->insertWidget(2,textColor);
    auto* textSize=new QPushButton(tr("Cỡ chữ"),w);textSize->setObjectName(QStringLiteral("pdfTextSize"));textSize->setEnabled(false);actions->insertWidget(3,textSize);
    canvas->inlineStateChanged=[=](bool active){textColor->setEnabled(active);textSize->setEnabled(active);};
    connect(textSize,&QPushButton::clicked,w,[=]{
        if(!canvas->inlineEditing())return;
        bool ok=false;const int percent=QInputDialog::getInt(this,tr("Cỡ chữ PDF"),tr("Tỷ lệ so với cỡ chữ gốc (%)"),qRound(canvas->inlineScale()*100),50,200,5,&ok);
        if(ok){canvas->setInlineScale(percent/100.);canvas->notifyContext();}
    });
    connect(textColor,&QPushButton::clicked,w,[=]{
        if(!canvas->inlineEditing())return;
        const auto current=canvas->inlineColor();
        const auto color=QColorDialog::getColor(current.isValid()?current:QColor(Qt::black),this,tr("Màu chữ PDF"));
        if(color.isValid()){canvas->setInlineColor(color);canvas->notifyContext();}
    });
    auto* annotate=new QPushButton(tr("Thêm ghi chú"),w);annotate->setObjectName("pdfAddNote");annotate->setCheckable(true);annotate->setEnabled(false);bottom->addWidget(annotate);
    auto* addText=new QPushButton(tr("Chèn chữ"),w);addText->setObjectName("pdfInsertText");addText->setCheckable(true);addText->setEnabled(false);bottom->addWidget(addText);
    auto* imageToggle=new QPushButton(tr("Công cụ ảnh…"),w);imageToggle->setObjectName(QStringLiteral("pdfImageToolsToggle"));imageToggle->setCheckable(true);
    imageToggle->setToolTip(pdfedit::available()?tr("Hiện nhóm chèn, thay, chỉnh và xóa ảnh"):tr("Bản này chưa có backend PDFium chỉnh sửa ảnh; công cụ ảnh không khả dụng."));
    bottom->addWidget(imageToggle);
    auto* imagePanel=new QWidget(w);imagePanel->setObjectName(QStringLiteral("pdfImageToolsPanel"));
    auto* imageTools=new QHBoxLayout(imagePanel);imageTools->setContentsMargins(0,0,0,0);root->addWidget(imagePanel);
    imagePanel->hide();
    imageTools->addWidget(new QLabel(tr("Ảnh:"),imagePanel));
    auto* insertImage=new QPushButton(tr("Chèn ảnh"),w);insertImage->setCheckable(true);insertImage->setEnabled(false);imageTools->addWidget(insertImage);
    auto* moveImage=new QPushButton(tr("Chỉnh ảnh"),w);moveImage->setObjectName(QStringLiteral("pdfMoveImage"));moveImage->setCheckable(true);moveImage->setEnabled(false);imageTools->addWidget(moveImage);
    auto* replaceImage=new QPushButton(tr("Thay ảnh"),w);replaceImage->setCheckable(true);replaceImage->setEnabled(false);imageTools->addWidget(replaceImage);
    auto* deleteImage=new QPushButton(tr("Xóa ảnh"),w);deleteImage->setObjectName("pdfDeleteImage");deleteImage->setCheckable(true);deleteImage->setEnabled(false);imageTools->addWidget(deleteImage);imageTools->addStretch();
    connect(imageToggle,&QPushButton::toggled,w,[=](bool on){
        if(!on){insertImage->setChecked(false);moveImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);}
        imagePanel->setVisible(on);imageToggle->setText(on?tr("Ẩn công cụ ảnh"):tr("Công cụ ảnh…"));
    });
    auto imageStart=std::make_shared<std::optional<QPointF>>();
    auto imageAssetIndex=std::make_shared<int>(-1);
    auto imageAssetBounds=std::make_shared<QRectF>();
    auto imageIdentity=std::make_shared<QByteArray>();
    auto* highlight=new QPushButton(tr("Tô sáng"),w);auto* underline=new QPushButton(tr("Gạch chân"),w);
    highlight->setEnabled(false);underline->setEnabled(false);bottom->addWidget(highlight);bottom->addWidget(underline);bottom->addStretch();
    // Embedded reader: use the existing action widgets, not duplicate commands.
    // A fixed-width pane updates from cached canvas state; no PDF queries on mouse move.
    if(m_embedded){
        auto* contextPane=new QWidget(split);
        contextPane->setObjectName(QStringLiteral("PdfContextSidebar"));
        contextPane->setMinimumWidth(180);contextPane->setMaximumWidth(240);
        auto* contextLayout=new QVBoxLayout(contextPane);
        contextLayout->setContentsMargins(8,8,8,8);contextLayout->setSpacing(5);
        auto* title=new QLabel(tr("Định dạng PDF"),contextPane);
        title->setStyleSheet(QStringLiteral("font-weight:700;color:#9B3744;"));
        title->setWordWrap(true);contextLayout->addWidget(title);
        auto* contextLabel=new QLabel(contextPane);
        contextLabel->setObjectName(QStringLiteral("PdfContextTitle"));contextLabel->setWordWrap(true);
        contextLayout->addWidget(contextLabel);
        auto* textProperties=new QWidget(contextPane);
        textProperties->setObjectName(QStringLiteral("PdfContextTextProperties"));
        auto* propertiesLayout=new QVBoxLayout(textProperties);
        propertiesLayout->setContentsMargins(0,0,0,0);propertiesLayout->setSpacing(4);
        propertiesLayout->addWidget(new QLabel(tr("Cỡ chữ (% so với gốc)"),textProperties));
        auto* scalePreset=new QComboBox(textProperties);
        scalePreset->setObjectName(QStringLiteral("PdfContextScalePreset"));
        for(int percent:{50,75,90,100,110,125,150,175,200})
            scalePreset->addItem(QString::number(percent)+QStringLiteral("%"),percent);
        propertiesLayout->addWidget(scalePreset);
        connect(scalePreset,qOverload<int>(&QComboBox::activated),w,[=](int index){
            if(canvas->inlineEditing()&&scalePreset->itemData(index).isValid()){
                canvas->setInlineScale(scalePreset->itemData(index).toInt()/100.);
                canvas->notifyContext();
            }
        });
        propertiesLayout->addWidget(new QLabel(tr("Màu chữ nhanh"),textProperties));
        auto* colors=new QHBoxLayout;colors->setSpacing(3);
        QList<QPushButton*> swatches;
        const QList<QColor> palette{QColor("#000000"),QColor("#334155"),QColor("#B91C1C"),QColor("#1D4ED8"),QColor("#15803D")};
        for(const auto& color:palette){
            auto* swatch=new QPushButton(textProperties);swatch->setFixedSize(24,24);
            swatch->setFocusPolicy(Qt::NoFocus);swatch->setCheckable(true);
            swatch->setProperty("pdfTextPresetColor",color);
            swatch->setAccessibleName(tr("Màu chữ %1").arg(color.name()));
            swatch->setToolTip(swatch->accessibleName());
            swatch->setStyleSheet(QStringLiteral("QPushButton{background:%1;border:1px solid #AAB4C0;border-radius:4px;} QPushButton:checked{border:3px solid #D97706;}").arg(color.name()));
            colors->addWidget(swatch);swatches<<swatch;
            connect(swatch,&QPushButton::clicked,w,[=]{
                if(canvas->inlineEditing()){
                    canvas->setInlineColor(color);
                    canvas->notifyContext();
                }
            });
        }
        colors->addStretch(1);propertiesLayout->addLayout(colors);
        contextLayout->addWidget(textProperties);textProperties->hide();
        auto* applyText=new QPushButton(tr("Áp dụng chữ (Enter)"),contextPane);
        applyText->setObjectName(QStringLiteral("PdfContextApplyText"));
        applyText->setFocusPolicy(Qt::NoFocus);
        connect(applyText,&QPushButton::clicked,w,[canvas]{canvas->commitInline();});
        const QList<QPushButton*> tools{applyText,textSize,textColor,edit,copy,highlight,underline,directText,addText,annotate,imageToggle};
        auto* toolGrid=new QGridLayout;toolGrid->setSpacing(4);contextLayout->addLayout(toolGrid);
        for(int i=0;i<tools.size();++i){auto* button=tools[i];
            toolGrid->addWidget(button,i/2,i%2);
            button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        }
        // Reuse the original image mode group, with a vertical layout.
        imageTools->setDirection(QBoxLayout::TopToBottom);
        contextLayout->addWidget(imagePanel);
        auto* more=new QPushButton(tr("Tất cả công cụ"),contextPane);
        more->setCheckable(true);contextLayout->addWidget(more);contextLayout->addStretch(1);
        auto* contextToggle=new QPushButton(tr("Gợi ý"),w);
        contextToggle->setObjectName(QStringLiteral("PdfContextToggle"));
        contextToggle->setCheckable(true);nav->addWidget(contextToggle);
        split->addWidget(contextPane);split->setStretchFactor(split->indexOf(contextPane),0);
        auto* timer=new QTimer(contextPane);timer->setSingleShot(true);timer->setInterval(0);
        const auto refresh=[=]{
            if(contextPane->isHidden())return;
            const bool editing=canvas->inlineEditing();
            textProperties->setVisible(editing);
            if(editing){
                const QSignalBlocker block(scalePreset);
                const int percent=qRound(canvas->inlineScale()*100);
                int index=scalePreset->findData(percent);
                if(index<0){scalePreset->addItem(QString::number(percent)+QStringLiteral("%"),percent);index=scalePreset->count()-1;}
                scalePreset->setCurrentIndex(index);
                for(auto* swatch:swatches){
                    const QSignalBlocker guard(swatch);
                    swatch->setChecked(swatch->property("pdfTextPresetColor").value<QColor>()==canvas->inlineColor());
                }
            }
            const bool hasText=!canvas->selectedText.isEmpty();
            const bool images=canvas->hasSelectedImage()||imageToggle->isChecked();
            contextLabel->setText(!canvas->hasPage()?tr("Chưa mở trang PDF"):
                editing?tr("Đang chỉnh sửa khối chữ"):
                canvas->hasSelectedImage()?tr("Đang chọn hình ảnh"):
                images?tr("Chọn ảnh trên trang"):
                hasText?tr("Đang chọn văn bản"):
                !canvas->pageHasText()?tr("Trang không có lớp chữ · có thể cần OCR từ thanh công cụ"):
                tr("Chọn chữ hoặc hình ảnh trên trang."));
            const QList<QPushButton*> recommended=editing?QList<QPushButton*>{applyText,textSize,textColor}:
                images?QList<QPushButton*>{directText,imageToggle}:
                hasText?QList<QPushButton*>{edit,copy,highlight,underline}:
                QList<QPushButton*>{directText,imageToggle,addText,annotate};
            QStringList layoutKey;
            for(auto* button:tools){
                const bool visible=(recommended.contains(button)||more->isChecked())&&(button!=applyText||editing);
                button->setVisible(visible);
                if(visible)layoutKey<<button->text();
            }
            // PDF context callbacks are frequent. Re-layout only when the
            // visible action set or label changes, not on every mouse event.
            if(contextPane->property("actionLayoutKey").toStringList()!=layoutKey){
                for(auto* button:tools)toolGrid->removeWidget(button);
                int cursor=0;
                for(auto* button:tools)if(!button->isHidden())
                    sidebar::placeInspectorButton(toolGrid,button,cursor,164);
                contextPane->setProperty("actionLayoutKey",layoutKey);
            }
            // Keep the active image mode accessible until explicitly closed.
            if(imageToggle->isChecked())imageToggle->show();
        };
        connect(timer,&QTimer::timeout,w,refresh);
        canvas->contextChanged=[timer]{timer->start();};
        canvas->inlineStateChanged=[=](bool active){textColor->setEnabled(active);textSize->setEnabled(active);timer->start();};
        connect(more,&QPushButton::toggled,w,[timer](bool){timer->start();});
        connect(imageToggle,&QPushButton::toggled,w,[timer](bool){timer->start();});
        connect(contextToggle,&QPushButton::toggled,w,[=](bool on){
            shell::revealPanel(contextPane,on,false,[=]{contextPane->setVisible(on);});
            if(on)timer->start();
            fitPage();
        });
        contextToggle->setChecked(true);timer->start();
    }
    auto selectionIdentity=std::make_shared<QByteArray>();
    canvas->clearSelection=[=]{canvas->closeInline();selectionIdentity->clear();copy->setEnabled(false);edit->setEnabled(false);highlight->setEnabled(false);underline->setEnabled(false);};
    auto enterMode=[=]{directText->setChecked(false);canvas->setSelection({});canvas->clearSelection();canvas->setFocus(Qt::OtherFocusReason);};
    canvas->cancelMode=[=]{
        directText->setChecked(false);annotate->setChecked(false);insertImage->setChecked(false);moveImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);addText->setChecked(false);
        canvas->setNoteMode(false);status->setText(tr("Đã hủy thao tác. Kéo chọn chữ hoặc chọn công cụ khác."));
    };
    connect(directText,&QPushButton::toggled,w,[=](bool active){
        if(active){annotate->setChecked(false);addText->setChecked(false);insertImage->setChecked(false);moveImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);imageToggle->setChecked(false);canvas->clearSelection();canvas->setFocus(Qt::OtherFocusReason);}
        canvas->setDirectTextMode(active);
        canvas->notifyContext();
        if(active)status->setText(tr("Chế độ sửa PDF: nhấp vào chữ cần sửa. Enter áp dụng, Esc hủy."));
    });
    connect(annotate,&QPushButton::toggled,w,[=](bool active){
        if(active){addText->setChecked(false);insertImage->setChecked(false);moveImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);enterMode();}
        canvas->setNoteMode(active||insertImage->isChecked()||moveImage->isChecked()||replaceImage->isChecked()||deleteImage->isChecked()||addText->isChecked());
        if(active)status->setText(tr("Nhấp vào vị trí muốn đặt ghi chú trên trang. Nhấn Esc hoặc bấm lại nút để hủy."));
    });
    connect(insertImage,&QPushButton::toggled,w,[=](bool active){
        if(active){addText->setChecked(false);annotate->setChecked(false);moveImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);enterMode();}
        canvas->setNoteMode(active||annotate->isChecked()||moveImage->isChecked()||replaceImage->isChecked()||deleteImage->isChecked()||addText->isChecked());
        if(active)status->setText(tr("Nhấp vào vị trí muốn đặt tâm ảnh trên trang. Nhấn Esc hoặc bấm lại nút để hủy."));
    });
    connect(moveImage,&QPushButton::toggled,w,[=](bool active){
        imageStart->reset();*imageAssetIndex=-1;imageIdentity->clear();canvas->setImageMode(active);
        if(active){addText->setChecked(false);annotate->setChecked(false);insertImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);enterMode();}
        canvas->setNoteMode(active||annotate->isChecked()||insertImage->isChecked()||replaceImage->isChecked()||deleteImage->isChecked()||addText->isChecked());
        if(active)status->setText(tr("Nhấp chọn ảnh, kéo để di chuyển hoặc kéo góc dưới phải để đổi kích thước. Thả chuột để áp dụng. Esc hủy."));
    });
    connect(replaceImage,&QPushButton::toggled,w,[=](bool active){
        if(active){addText->setChecked(false);annotate->setChecked(false);insertImage->setChecked(false);moveImage->setChecked(false);deleteImage->setChecked(false);enterMode();}
        canvas->setNoteMode(active||annotate->isChecked()||insertImage->isChecked()||moveImage->isChecked()||deleteImage->isChecked()||addText->isChecked());
        if(active)status->setText(tr("Nhấp vào ảnh cần thay. Ảnh mới sẽ vừa khung ảnh cũ, giữ tỷ lệ."));
    });
    connect(deleteImage,&QPushButton::toggled,w,[=](bool active){
        if(active){addText->setChecked(false);annotate->setChecked(false);insertImage->setChecked(false);moveImage->setChecked(false);replaceImage->setChecked(false);enterMode();}
        canvas->setNoteMode(active||annotate->isChecked()||insertImage->isChecked()||moveImage->isChecked()||replaceImage->isChecked()||addText->isChecked());
        if(active)status->setText(tr("Nhấp vào ảnh cần xóa trên trang. Nhấn Esc hoặc bấm lại nút để hủy."));
    });
    connect(addText,&QPushButton::toggled,w,[=](bool active){
        if(active){annotate->setChecked(false);insertImage->setChecked(false);moveImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);enterMode();}
        canvas->setNoteMode(active||annotate->isChecked()||insertImage->isChecked()||moveImage->isChecked()||replaceImage->isChecked()||deleteImage->isChecked());
        if(active)status->setText(tr("Nhấp vào vị trí chèn chữ mới. Nhấn Esc để hủy."));
    });
    if(!pdfedit::available())edit->setToolTip(tr("Bản cài chưa có PDFium Editing SDK."));
    auto session=std::make_shared<PdfEditSession>();
    struct RamEdits {
        QVector<pdfedit::ObjectChanges> history{pdfedit::ObjectChanges{}};
        int cursor=0;
        bool pending()const{return cursor>0&&!history[cursor].isEmpty();}
        void reset(){history.clear();history.append(pdfedit::ObjectChanges{});cursor=0;}
        void commit(const pdfedit::ObjectChanges& changes){
            while(history.size()>cursor+1)history.removeLast();
            history.append(changes);++cursor;
            // Keep the original revision and the most recent edits.
            if(history.size()>32){history.removeAt(1);--cursor;}
        }
    };
    auto ram=std::make_shared<RamEdits>();
    auto browsing=std::make_shared<bool>(false);
    auto initializedPath=std::make_shared<QString>();
    auto refreshNav=[=]{
        const int row=list->currentRow();
        const int current=row>=0?list->item(row)->data(Qt::UserRole).toInt():0;
        previous->setEnabled(row>0||(*browsing&&current>1));
        next->setEnabled(row>=0&&(row+1<list->count()||(*browsing&&current<jump->maximum())));
        ocrPage->setEnabled(row>=0&&!session->active());
        if(row>=0){QSignalBlocker guard(jump);jump->setValue(list->item(row)->data(Qt::UserRole).toInt());}
    };
    auto clear=[=](bool clearCache=true){if(clearCache)pageCache->clear();selectionIdentity->clear();highlight->setEnabled(false);underline->setEnabled(false);snapshot->reset();*browsing=false;list->clear();text->setExtraSelections({});text->clear();canvas->setPage({});directText->setChecked(false);directText->setEnabled(false);copy->setEnabled(false);edit->setEnabled(false);annotate->setChecked(false);annotate->setEnabled(false);insertImage->setChecked(false);insertImage->setEnabled(false);moveImage->setChecked(false);moveImage->setEnabled(false);replaceImage->setChecked(false);replaceImage->setEnabled(false);deleteImage->setChecked(false);deleteImage->setEnabled(false);addText->setChecked(false);addText->setEnabled(false);status->clear();refreshNav();};
    auto openRange=[=](int page){
        if(canvas->inlineDirty()&&!canvas->applyingInline()){
            status->setText(tr("Enter áp dụng hoặc Esc hủy chữ đang nhập trước khi chuyển trang."));return;
        }
        if(ram->pending()&&(!session->active()||m_searchFile->text()!=session->current)){status->setText(tr("Nguồn bản nháp PDF không còn khớp."));return;}
        const QString path=m_searchFile->text();
        const PdfSourceSnapshot source(path);
        // The raster cache belongs to an unchanged revision, not to the
        // 200-page list window. Reuse it on direct jumps in reading mode.
        const bool sameRevision=*browsing&&snapshot->has_value()&&
            snapshot->value().path==source.path&&snapshot->value().canonical==source.canonical&&
            snapshot->value().size==source.size&&snapshot->value().modified==source.modified&&
            snapshot->value().birth==source.birth&&source.unchanged();
        if(sameRevision&&page>=1&&page<=jump->maximum()){
            // In-window jumps use the existing list and avoid reloading
            // metadata or rebuilding widgets. A jump to the current page
            // is a no-op, preserving the user's scroll and selection.
            for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toInt()==page){
                list->setCurrentRow(i);refreshNav();return;
            }
        }
        clear(!sameRevision);
        const auto info=printrender::pdfInfo(path);
        if(!info.ok||!source.unchanged()){
            pageCache->clear();
            status->setText(info.error.isEmpty()?tr("PDF nguồn đã thay đổi."):info.error);return;
        }
        if(page<1||page>info.pages){pageCache->clear();return;}
        // Populate a bounded page window. Jump can reach any page of the
        // document, including pages beyond the first 200.
        const int a=((page-1)/200)*200+1,b=qMin(a+199,info.pages);
        *snapshot=source;*browsing=true;
        {QSignalBlocker guard(list);
            for(int p=a;p<=b;++p){auto* item=new QListWidgetItem(tr("Trang %1").arg(p),list);item->setData(Qt::UserRole,p);}
        }
        status->setText(tr("Đọc trực tiếp · trang %1–%2 / %3. Kéo chọn chữ trên trang để sao chép hoặc sửa.").arg(a).arg(b).arg(info.pages));
        jump->setMaximum(info.pages);jump->setEnabled(true);openPage->setEnabled(true);
        list->setCurrentRow(page-a);refreshNav();
    };
    connect(browse,&QPushButton::clicked,w,[=]{openRange(qMax(1,jump->value()));});
    connect(openPage,&QPushButton::clicked,w,[=]{openRange(jump->value());});
    connect(previous,&QPushButton::clicked,w,[=]{
        const int row=list->currentRow();if(row>0)list->setCurrentRow(row-1);
        else if(*browsing&&row==0&&jump->value()>1)openRange(jump->value()-1);
    });
    connect(next,&QPushButton::clicked,w,[=]{
        const int row=list->currentRow();if(row>=0&&row+1<list->count())list->setCurrentRow(row+1);
        else if(*browsing&&row>=0&&jump->value()<jump->maximum())openRange(jump->value()+1);
    });
    canvas->turnPage=[=](int delta){auto* button=delta<0?previous:next;if(button->isEnabled())button->click();};
    connect(ocrPage,&QPushButton::clicked,w,[=]{
        if(session->active()||!snapshot->has_value()||!snapshot->value().unchanged()||!list->currentItem())return;
        const auto path=snapshot->value().path;
        const int current=list->currentItem()->data(Qt::UserRole).toInt();
        m_ocrFile->setText(path);
        m_ocrFirst->setValue(current);m_ocrLast->setValue(current);
        m_tabs->setCurrentIndex(Ocr);
    });
    auto rejectStale=[=]{
        const auto draft=canvas->inlineDraft();
        const bool hadDraft=canvas->inlineEditing();
        clear();status->setText(tr("PDF nguồn đã thay đổi. Hãy tìm lại."));
        if(hadDraft&&!draft.isEmpty()){
            QMessageBox box(QMessageBox::Warning,tr("Sửa chữ PDF"),
                tr("Nguồn PDF đã thay đổi. Chưa áp dụng bản nháp. Có thể sao chép chữ từ phần Chi tiết."),QMessageBox::Ok,this);
            box.setDetailedText(draft);box.exec();
        }
    };
    auto copyCurrent=[=]{
        if(ram->pending()){status->setText(tr("Lưu bản nháp trước khi sao chép lớp chữ PDF."));return;}
        if(!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
        if(!canvas->selectedText.isEmpty())QApplication::clipboard()->setText(canvas->selectedText);
    };
    connect(copy,&QPushButton::clicked,w,copyCurrent);
    canvas->copySelection=copyCurrent;
    auto switchReader=[=](const QString& path,int page,int pages){
        {QSignalBlocker fileGuard(m_searchFile),firstGuard(first),lastGuard(last),queryGuard(query);
            m_searchFile->setText(path);*initializedPath=path;query->clear();
            first->setMaximum(qMax(1,pages));last->setMaximum(qMax(1,pages));
            first->setValue(1);last->setValue(qBound(1,pages,200));
        }
        openRange(qBound(1,page,pages));
    };
    // While a local text draft exists, preserve the precise enabled state
    // of controls which can discard it. Do not rerun session setup on typing.
    auto draftLocks=std::make_shared<QHash<QWidget*,bool>>();
    auto syncDirty=[=]{
        const bool inlineDirty=canvas->inlineDirty();
        const bool changed=session->changes>0||ram->pending()||inlineDirty;
        if(inlineDirty&&draftLocks->isEmpty()){
            const QList<QWidget*> controls{previous,next,jump,openPage,list,browse,sourceRow,startSession,
                ocrPage,findToggle,go,query,first,last,match,edit,directText,annotate,addText,
                insertImage,moveImage,replaceImage,deleteImage,highlight,underline,undoSession,redoSession};
            for(auto* control:controls){
                draftLocks->insert(control,control->isEnabledTo(w));
                control->setEnabled(false);
            }
            if(m_toolList){draftLocks->insert(m_toolList,m_toolList->isEnabled());m_toolList->setEnabled(false);}
        }else if(!inlineDirty&&!draftLocks->isEmpty()){
            const auto saved=*draftLocks;draftLocks->clear();
            for(auto it=saved.cbegin();it!=saved.cend();++it)it.key()->setEnabled(it.value());
        }
        finishSession->setEnabled(session->active()&&changed);
        if(m_embedded&&m_readerDirty!=changed){m_readerDirty=changed;emit readerChanged();}
    };
    canvas->inlineDraftChanged=syncDirty;
    auto syncSession=[=]{
        const bool active=session->active();
        const bool pending=ram->pending();
        if(pending){findToggle->setChecked(false);showText->setChecked(false);insertImage->setChecked(false);replaceImage->setChecked(false);deleteImage->setChecked(false);copy->setEnabled(false);highlight->setEnabled(false);underline->setEnabled(false);annotate->setChecked(false);addText->setChecked(false);}
        findToggle->setEnabled(!pending);showText->setEnabled(!pending);go->setEnabled(!pending);
        // Navigation is independent of the draft history. Only source-based
        // tools (search, copy, markup, image mutations) remain locked.
        refreshNav();
        directText->setEnabled(canvas->hasPage()&&pdfedit::available());
        const bool noteReady=canvas->hasPage()&&!pending&&!findQpdf().isEmpty();
        annotate->setEnabled(noteReady);addText->setEnabled(noteReady);imageToggle->setEnabled(canvas->hasPage());
        insertImage->setEnabled(canvas->hasPage()&&pdfedit::available()&&(active||noteReady));moveImage->setEnabled(canvas->hasPage()&&pdfedit::available()&&(active||noteReady));replaceImage->setEnabled(insertImage->isEnabled());deleteImage->setEnabled(moveImage->isEnabled());
        sourceRow->setEnabled(!active);ocrPage->setEnabled(!active&&list->currentItem());
        if(m_toolList){
            m_toolList->setEnabled(!active);
            m_toolList->setToolTip(active?tr("Lưu bản cuối hoặc hủy phiên để chuyển công cụ PDF khác."):QString());
        }
        startSession->setVisible(!active);finishSession->setVisible(active);cancelSession->setVisible(active);
        syncDirty();
        undoSession->setVisible(active);redoSession->setVisible(active);
        undoSession->setEnabled(active&&(ram->cursor>0||session->canUndo()));redoSession->setEnabled(active&&(ram->cursor+1<ram->history.size()||(!pending&&session->canRedo())));
        m_searchFile->setToolTip(active?tr("Phiên chỉnh sửa tạm của %1").arg(session->original):m_searchFile->text());

    };
    auto editDest=[=](const QString& source,const QString& label){
        if(ram->pending()){status->setText(tr("Lưu bản nháp chữ trước khi dùng công cụ khác."));return QString();}
        ram->reset();
        if(!session->active()){
            const auto dest=pickDest(this,source,label);
            return !dest.isEmpty()&&m_destinationCheck&&!m_destinationCheck(dest)?QString():dest;
        }
        if(source!=session->current||dungpdf::fingerprint(source)!=session->identity){
            status->setText(tr("Bản đang sửa đã thay đổi. Không thể ghi thêm."));return QString();
        }
        return session->directory->filePath(QStringLiteral("edit-%1.pdf").arg(++session->serial));
    };
    auto endSession=[=](const QString& path){
        const auto prior=*ram;ram->reset();
        const int page=qMax(1,jump->value());
        const auto info=printrender::pdfInfo(path);
        if(!info.ok){*ram=prior;QMessageBox::warning(this,tr("Phiên PDF"),info.error);return false;}
        switchReader(path,page,info.pages);
        if(!snapshot->has_value()||snapshot->value().path!=path||!snapshot->value().unchanged()||!canvas->hasPage()){
            // Restore the journal before reopening the previous page so its
            // preview is rendered with the retained changes, not clean bytes.
            *ram=prior;
            const auto oldInfo=printrender::pdfInfo(session->current);
            if(oldInfo.ok)switchReader(session->current,page,oldInfo.pages);
            syncSession();return false;
        }
        session->directory.reset();session->original.clear();session->current.clear();session->identity.clear();session->serial=0;session->changes=0;
        session->history.clear();session->cursor=-1;
        syncSession();return true;
    };
    auto exporting=std::make_shared<bool>(false);
    auto exportSession=[=]{
        if(*exporting)return false;
        QScopedValueRollback<bool> exportGuard(*exporting,true);
        if(!canvas->commitInline())return false;
        if(!session->active()||(!session->changes&&!ram->pending()))return true;
        const auto dest=pickDest(this,session->original,tr("Đã chỉnh sửa"));if(dest.isEmpty())return false;
        if(m_destinationCheck&&!m_destinationCheck(dest))return false;
        // Export a value-only snapshot. PDFium, qpdf and full-file hashing
        // can be expensive; none of them should run on the GUI thread.
        const auto source=session->current;
        const auto identity=session->identity;
        const auto journal=ram->history[ram->cursor];
        const int revision=session->cursor, draftRevision=ram->cursor;
        const bool pending=ram->pending();
        bool published=false;
        Result result;
        QProgressDialog progress(tr("Đang lưu PDF…"),QString(),0,0,this);
        progress.setCancelButton(nullptr);
        progress.setWindowModality(Qt::ApplicationModal);
        progress.setMinimumDuration(200);
        QEventLoop loop;
        auto* worker=QThread::create([=,&published,&result]{
            if(pending){
                result=pdfedit::replacePageObjects(source,journal,dest,identity);
                published=result.ok;
            }else published=publishVerifiedPdf(source,identity,dest);
        });
        connect(worker,&QThread::finished,&loop,&QEventLoop::quit);
        const bool enabled=isEnabled();setEnabled(false);
        worker->start();loop.exec();worker->wait();delete worker;
        progress.hide();setEnabled(enabled);
        if(!published&&pending){showResult(result,tr("Lưu bản PDF"));return false;}
        if(!published){
            QMessageBox::warning(this,tr("Lưu bản cuối"),tr("Không lưu được bản cuối. Phiên chỉnh sửa vẫn được giữ."));return false;
        }
        if(!session->active()||session->current!=source||session->identity!=identity||
           session->cursor!=revision||ram->cursor!=draftRevision){
            QMessageBox::warning(this,tr("Lưu bản cuối"),tr("Đã xuất %1 nhưng phiên đang mở đã thay đổi. Không đóng phiên hiện tại.").arg(dest));
            return false;
        }
        if(!endSession(dest)){
            // A verified file was published, but the reader could not reopen it.
            QMessageBox::warning(this,tr("Lưu bản cuối"),tr("Đã lưu %1; chưa mở lại được. Phiên vẫn được giữ.").arg(dest));
            return false;
        }
        if(m_embedded){m_readerPath=dest;emit readerSaved(dest);}
        status->setText(tr("Đã lưu bản cuối: %1. Tệp gốc không đổi.").arg(dest));return true;
    };
    connect(startSession,&QPushButton::clicked,w,[=]{
        if(canvas->inlineDirty())return;
        if(!snapshot->has_value()||!snapshot->value().unchanged()){status->setText(tr("Mở PDF trước khi bắt đầu phiên."));return;}
        const auto source=snapshot->value().path;const auto identity=dungpdf::fingerprint(source);
        if(identity.size()!=32){rejectStale();return;}
        auto directory=std::make_unique<QTemporaryDir>();
        if(!directory->isValid()){status->setText(tr("Không tạo được thư mục tạm."));return;}
        // Snapshot the original into the private work directory so an
        // external modification cannot corrupt the first Undo revision.
        const auto initial=directory->filePath(QStringLiteral("initial.pdf"));
        if(!QFile::copy(source,initial)||dungpdf::fingerprint(initial)!=identity||
           dungpdf::fingerprint(source)!=identity){status->setText(tr("Không tạo được bản làm việc an toàn."));return;}
        const int page=qMax(1,jump->value()),pages=jump->maximum();
        session->directory=std::move(directory);session->original=source;session->current=initial;session->identity=identity;
        session->history.append({initial,identity,0,page});session->cursor=0;
        switchReader(initial,page,pages);
        if(!snapshot->has_value()||snapshot->value().path!=initial||!snapshot->value().unchanged()||!canvas->hasPage()){
            // Do not lock the UI into a session whose initial page did not load.
            session->directory.reset();session->original.clear();session->current.clear();
            session->identity.clear();session->history.clear();session->cursor=-1;
            switchReader(source,page,pages);syncSession();
            status->setText(tr("Không mở được bản làm việc; vẫn giữ PDF ban đầu."));return;
        }
        syncSession();status->setText(tr("Đang sửa nhiều lần. Bấm Lưu bản cuối khi hoàn tất. Tệp gốc không đổi."));
    });
    struct RamRaster {QString path;QByteArray identity;pdfedit::ObjectChanges changes;QImage image;QVector<QRectF> textBounds;};
    auto rasters=std::make_shared<QHash<int,RamRaster>>();
    auto previewSource=std::make_shared<pdfedit::PreviewSource>();
    auto ensureNativeSource=[=](const QString& path,const QByteArray& identity){
        if(previewSource->matches(path,identity))return true;
        QString error;
        if(previewSource->load(path,identity,&error))return true;
        status->setText(error);return false;
    };
    auto sameChanges=[](const pdfedit::ObjectChanges& a,const pdfedit::ObjectChanges& b){
        if(a.text.size()!=b.text.size()||a.images.size()!=b.images.size()||a.deletedImages.size()!=b.deletedImages.size()||a.assets.size()!=b.assets.size())return false;
        for(qsizetype i=0;i<a.assets.size();++i){const auto& x=a.assets[i];const auto& y=b.assets[i];if(x.page!=y.page||x.selected!=y.selected||x.center!=y.center||x.widthPercent!=y.widthPercent||x.overrideBounds!=y.overrideBounds||x.pixels.cacheKey()!=y.pixels.cacheKey())return false;}
        for(qsizetype i=0;i<a.deletedImages.size();++i)if(a.deletedImages[i].page!=b.deletedImages[i].page||a.deletedImages[i].selected!=b.deletedImages[i].selected)return false;
        for(int i=0;i<a.text.size();++i){
            const auto& x=a.text[i];const auto& y=b.text[i];
            if(x.page!=y.page||x.oldText!=y.oldText||x.newText!=y.newText||x.selected!=y.selected||x.fillColor!=y.fillColor||x.scale!=y.scale)return false;
        }
        for(int i=0;i<a.images.size();++i){
            const auto& x=a.images[i];const auto& y=b.images[i];
            if(x.page!=y.page||x.selected!=y.selected||x.bounds!=y.bounds)return false;
        }
        return true;
    };
    auto changesForPage=[](const pdfedit::ObjectChanges& changes,int page){
        pdfedit::ObjectChanges local;
        for(const auto& change:changes.text)if(change.page==page)local.text.append(change);
        for(const auto& change:changes.images)if(change.page==page)local.images.append(change);
        for(const auto& change:changes.deletedImages)if(change.page==page)local.deletedImages.append(change);
        for(const auto& change:changes.assets)if(change.page==page)local.assets.append(change);
        return local;
    };
    auto showRam=[=](const pdfedit::ObjectChanges& changes,QRectF imageDirty=QRectF(),std::optional<pdfedit::TextChange> textTarget=std::nullopt){
        if(changes.size()>256){status->setText(tr("Tối đa 256 đối tượng trong một phiên chỉnh sửa PDF."));return false;}
        const int page=list->currentItem()?list->currentItem()->data(Qt::UserRole).toInt():0;
        const auto local=changesForPage(changes,page);
        if(local.isEmpty()){
            if(!session->active()||!previewSource->matches(session->current,session->identity))previewSource->clear();
            canvas->setStagedImage({});return true;
        }
        if(!session->active()||!snapshot->has_value()||snapshot->value().path!=session->current||!snapshot->value().unchanged())return false;
        const auto cached=rasters->constFind(page);
        const bool cacheCurrent=cached!=rasters->cend()&&cached->path==session->current&&cached->identity==session->identity&&
           cached->image.size()==canvas->naturalSize();
        if(cacheCurrent&&sameChanges(cached->changes,local)){
            canvas->setStagedImage(cached->image);return true;
        }
        // Reuse a dirty rectangle only for a verified single-object mutation.
        // The previous raster must match the exact preceding journal state.
        QRect patch;QImage previousRaster;
        pdfedit::ObjectChanges before;
        if(cacheCurrent&&(!imageDirty.isEmpty()||textTarget)){ 
            before=changesForPage(ram->history[ram->cursor],page);
            if(sameChanges(cached->changes,before)){
                if(textTarget)previousRaster=cached->image;
                const auto size=canvas->naturalSize();
                const QRect full(QPoint(0,0),size);
                patch=QRectF(imageDirty.x()*size.width(),imageDirty.y()*size.height(),
                             imageDirty.width()*size.width(),imageDirty.height()*size.height()).toAlignedRect()
                    .adjusted(-8,-8,8,8).intersected(full);
                if(!patch.isEmpty()&&qint64(patch.width())*patch.height()<qint64(size.width())*size.height()*3/5)
                    previousRaster=cached->image;
            }
        }
        // Cache one immutable source revision; the worker owns a value-only
        // copy of the journal and never touches widgets or the session.
        const auto path=session->current;
        const auto identity=session->identity;
        const auto pixels=canvas->naturalSize();
        pdfedit::TextPreview preview;
        QVector<QRectF> nativeTextBounds;
        QProgressDialog progress(tr("Đang cập nhật trang PDF…"),QString(),0,0,this);
        progress.setCancelButton(nullptr);progress.setWindowModality(Qt::ApplicationModal);
        progress.setMinimumDuration(200);
        QEventLoop loop;
        auto* worker=QThread::create([=,&preview,&nativeTextBounds]{
            auto collectBounds=[&]{nativeTextBounds=previewSource->textBoundsForPage(local,page);};
            if(!previewSource->matches(path,identity)&&!previewSource->load(path,identity,&preview.error))return;
            QRect renderPatch=textTarget?QRect():patch;
            if(!previousRaster.isNull()&&textTarget){
                // Only repeated edits of the same existing object qualify.
                // Use exact native glyph bounds, not an estimated font width.
                const auto previous=previewSource->textBounds(before,page,*textTarget);
                if(!previous.isEmpty()){
                    // A tiny render validates and updates the native draft.
                    const auto staged=previewSource->renderRegion(local,page,pixels,QRect(0,0,1,1));
                    if(!staged.error.isEmpty()){preview=staged;return;}
                    const auto next=previewSource->textBounds(local,page,*textTarget);
                    if(!next.isEmpty()){
                        const auto dirty=previous.united(next);
                        renderPatch=QRectF(dirty.x()*pixels.width(),dirty.y()*pixels.height(),
                            dirty.width()*pixels.width(),dirty.height()*pixels.height()).toAlignedRect()
                            .adjusted(-12,-12,12,12).intersected(QRect(QPoint(),pixels));
                        if(qint64(renderPatch.width())*renderPatch.height()>=qint64(pixels.width())*pixels.height()*3/5)
                            renderPatch={};
                    }
                }
            }
            if(!previousRaster.isNull()&&!renderPatch.isEmpty()){
                auto piece=previewSource->renderRegion(local,page,pixels,renderPatch);
                if(piece.error.isEmpty()&&piece.image.size()==renderPatch.size()){
                    QImage composed=previousRaster.copy();
                    QPainter painter(&composed);painter.setCompositionMode(QPainter::CompositionMode_Source);
                    painter.drawImage(renderPatch.topLeft(),piece.image);painter.end();
                    preview.image=std::move(composed);collectBounds();return;
                }
            }
            preview=previewSource->render(local,page,pixels);
            if(preview.error.isEmpty()&&!preview.image.isNull())collectBounds();
        });
        connect(worker,&QThread::finished,&loop,&QEventLoop::quit);
        const bool enabled=isEnabled();setEnabled(false);
        worker->start();loop.exec();worker->wait();delete worker;
        progress.hide();setEnabled(enabled);
        if(!session->active()||session->current!=path||session->identity!=identity||
           !snapshot->has_value()||snapshot->value().path!=path||!snapshot->value().unchanged()||
           !list->currentItem()||list->currentItem()->data(Qt::UserRole).toInt()!=page){
            previewSource->clear();status->setText(tr("Nguồn hoặc trang PDF đã thay đổi."));return false;
        }
        if(!preview.error.isEmpty()||preview.image.isNull()){
            status->setText(preview.error.isEmpty()?tr("Không thể tạo bản xem trước trang PDF. Bản chỉnh sửa chưa được áp dụng."):preview.error);
            return false;
        }
        // At most three additional full page rasters; a revision or text
        // change invalidates only the corresponding page's cached preview.
        if(!rasters->contains(page)&&rasters->size()>=3)rasters->erase(rasters->begin());
        rasters->insert(page,{session->current,session->identity,local,preview.image,std::move(nativeTextBounds)});
        canvas->setStagedImage(preview.image);return true;
    };
    auto navigateHistory=[=](int delta){
        if(*exporting||!session->active())return;
        if(canvas->inlineDirty()){status->setText(tr("Enter áp dụng hoặc Esc hủy bản nháp chữ trước khi đổi lịch sử."));return;}
        const int draft=ram->cursor+delta;
        if(draft>=0&&draft<ram->history.size()){
            if(showRam(ram->history[draft])){ram->cursor=draft;canvas->clearSelection();syncSession();status->setText(tr("Bản nháp chữ · %1 đối tượng chưa lưu.").arg(ram->history[draft].size()));}
            return;
        }
        if(ram->pending())return;
        ram->reset();
        if(!session->active()||(delta<0?!session->canUndo():!session->canRedo()))return;
        const int index=session->cursor+delta;
        const auto rev=session->history.at(index);
        if(dungpdf::fingerprint(rev.path)!=rev.sha){
            QMessageBox::warning(this,tr("Lịch sử PDF"),tr("Bản trong lịch sử không còn nguyên vẹn."));return;
        }
        const auto info=printrender::pdfInfo(rev.path);
        if(!info.ok){QMessageBox::warning(this,tr("Lịch sử PDF"),info.error);return;}
        const auto previous=session->history.at(session->cursor);
        switchReader(rev.path,rev.page,info.pages);
        if(!snapshot->has_value()||snapshot->value().path!=rev.path||!snapshot->value().unchanged()){
            switchReader(previous.path,previous.page,info.pages);
            status->setText(tr("Không mở được bản trong lịch sử."));return;
        }
        if(!session->selectRevision(index)){
            switchReader(previous.path,previous.page,info.pages);
            status->setText(tr("Bản trong lịch sử đã thay đổi."));return;
        }
        syncSession();status->setText(tr("Phiên PDF · %1 chỉnh sửa đang áp dụng.").arg(session->changes));
    };
    connect(undoSession,&QPushButton::clicked,w,[=]{navigateHistory(-1);});
    connect(redoSession,&QPushButton::clicked,w,[=]{navigateHistory(1);});
    connect(finishSession,&QPushButton::clicked,w,[=]{
        if(exportSession()&&m_embedded&&!session->active())startSession->click();
    });
    // Only handle document shortcuts when the page canvas has focus; text
    // fields keep their native undo/redo and editing behavior.
    canvas->undoEdit=[=]{if(session->active()&&undoSession->isEnabled())undoSession->click();};
    canvas->redoEdit=[=]{if(session->active()&&redoSession->isEnabled())redoSession->click();};
    canvas->saveEdit=[=]{if(session->active()&&finishSession->isEnabled())finishSession->click();};
    canvas->findText=[=]{if(canvas->inlineDirty()||ram->pending())return;findToggle->setChecked(true);query->setFocus(Qt::ShortcutFocusReason);query->selectAll();};
    connect(cancelSession,&QPushButton::clicked,w,[=]{
        if(*exporting||!session->active())return;
        if((session->changes||ram->pending()||canvas->inlineDirty())&&QMessageBox::question(this,tr("Hủy phiên PDF"),tr("Bỏ tất cả chỉnh sửa chưa lưu?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        canvas->closeInline();
        if(endSession(session->original)&&m_embedded)startSession->click();
    });
    if(m_embedded){
        m_saveReader=[=](bool copy){
            if(!m_readerDirty){
                if(!copy)return true;
                if(!snapshot->has_value()||!snapshot->value().unchanged())return false;
                const auto source=snapshot->value().path;
                const auto identity=dungpdf::fingerprint(source);
                const auto dest=pickDest(this,m_readerPath,tr("Bản sao"));
                if(dest.isEmpty()||(m_destinationCheck&&!m_destinationCheck(dest)))return false;
                if(!publishVerifiedPdf(source,identity,dest)){
                    QMessageBox::warning(this,tr("Lưu PDF"),tr("Không tạo được bản sao an toàn."));return false;
                }
                // A clean Save As must update the visible source as well.
                if(!endSession(dest)){
                    QMessageBox::warning(this,tr("Lưu PDF"),tr("Đã tạo bản sao nhưng chưa mở lại được: %1").arg(dest));return false;
                }
                m_readerPath=dest;emit readerSaved(dest);startSession->click();emit readerChanged();
                return true;
            }
            const bool ok=exportSession();
            if(ok&&!session->active())startSession->click();
            return ok;
        };
        m_readerRevision=[=]{
            if(ram->pending()||canvas->inlineDirty())return QString();
            if(!snapshot->has_value()||!snapshot->value().unchanged())return QString();
            return snapshot->value().path;
        };
        m_focusReader=[=]{canvas->setFocus(Qt::OtherFocusReason);};
        m_editReader=[=]{
            if(canvas->inlineEditing()){canvas->setFocus(Qt::OtherFocusReason);return;}
            if(!pdfedit::available()){
                status->setText(tr("Bản cài thiếu PDFium Editing SDK; chỉ đọc được PDF."));return;
            }
            if(!session->active())startSession->click();
            if(!session->active()){
                status->setText(tr("Chưa tạo được phiên chỉnh sửa an toàn. PDF nguồn không bị thay đổi."));return;
            }
            if(directText->isEnabled()){
                directText->setChecked(true);
                canvas->setFocus(Qt::OtherFocusReason);
                status->setText(tr("Nhấp vào chữ trên trang để sửa trực tiếp. Enter áp dụng, Esc hủy."));
            }
        };
        m_findReader=[=]{if(canvas->inlineDirty()||ram->pending())return;findToggle->setChecked(true);query->setFocus();query->selectAll();};
        m_copyReader=copyCurrent;
        m_stepReader=[=](int delta){canvas->turnPage(delta);};
        m_zoomReader=[=](int delta){if(delta==0)zoom->setCurrentIndex(2);else stepZoom(delta);};
        m_undoReader=[=](bool redo){navigateHistory(redo?1:-1);};
    }
    m_confirmClose=[=]{
        if(*exporting||canvas->applyingInline())return false;
        if(!canvas->inlineDirty()&&(!session->active()||(!session->changes&&!ram->pending())))return true;
        const auto answer=QMessageBox::warning(this,tr("PDF chưa lưu"),tr("Phiên PDF có chỉnh sửa chưa lưu. Lưu bản cuối trước khi đóng?"),
            QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
        if(answer==QMessageBox::Save)return exportSession();
        return answer==QMessageBox::Discard;
    };
    auto continueEditing=[=](const Result& result,const QString& title,int page){
        if(!result.ok||result.files.size()!=1){showResult(result,title);return;}
        const auto path=result.files.first();
        const auto info=printrender::pdfInfo(path);
        if(!info.ok){showResult(result,title);return;}
        if(session->active()){
            const auto identity=dungpdf::fingerprint(path);
            if(identity.size()!=32){status->setText(tr("Không xác minh được bản sửa mới."));return;}
            // Verify the new revision opens before changing the history.
            const auto previous=session->current;
            switchReader(path,page,info.pages);
            if(!snapshot->has_value()||snapshot->value().path!=path||!snapshot->value().unchanged()){
                switchReader(previous,page,info.pages);
                QFile::remove(path);status->setText(tr("Không mở được bản sửa mới; giữ bản trước."));return;
            }
            session->appendRevision(path,identity,page);syncSession();
            QString message=tr("Đã thực hiện %1 chỉnh sửa. Bấm Lưu bản cuối khi hoàn tất.").arg(session->changes);
            if(!result.warnings.isEmpty())message+=QStringLiteral(" · ")+result.warnings.join(QStringLiteral(" · "));
            status->setText(message);
            return;
        }
        QMessageBox box(this);box.setWindowTitle(title);
        box.setText(tr("Đã lưu bản PDF mới. Tệp gốc vẫn giữ nguyên.\n%1").arg(path));
        if(!result.warnings.isEmpty())box.setInformativeText(result.warnings.join(QLatin1Char('\n')));
        auto* resume=box.addButton(tr("Tiếp tục chỉnh sửa bản mới"),QMessageBox::AcceptRole);
        auto* stay=box.addButton(tr("Ở lại bản hiện tại"),QMessageBox::RejectRole);
        box.setDefaultButton(resume);box.setEscapeButton(stay);box.exec();
        if(box.clickedButton()!=resume)return;
        switchReader(path,page,info.pages);
        if(snapshot->has_value()){
            if(m_embedded){m_readerPath=path;emit readerSaved(path);startSession->click();}
            status->setText(tr("Đang chỉnh sửa bản mới · Trang %1/%2. Tệp trước vẫn được giữ.").arg(qBound(1,page,info.pages)).arg(info.pages));
        }
    };
    auto saveMarkup=[=](dungpdf::MarkupKind kind){
        if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
        const auto source=snapshot->value();
        const auto bounds=canvas->markupBounds();const auto identity=*selectionIdentity;
        if(bounds.isEmpty()||identity.size()!=32||canvas->selectedText.isEmpty())return;
        if(dungpdf::fingerprint(source.path)!=identity){rejectStale();return;}
        const int page=list->currentItem()->data(Qt::UserRole).toInt();
        const auto label=kind==dungpdf::MarkupKind::Highlight?tr("Tô sáng"):tr("Gạch chân");
        const auto dest=editDest(source.path,label);if(dest.isEmpty())return;
        continueEditing(runWithPasswords({source.path},[=]{return addTextMarkup(inputFor(source.path),page,bounds,kind,identity,dest);}),label,page);
    };
    connect(highlight,&QPushButton::clicked,w,[=]{saveMarkup(dungpdf::MarkupKind::Highlight);});
    connect(underline,&QPushButton::clicked,w,[=]{saveMarkup(dungpdf::MarkupKind::Underline);});
    canvas->pickImage=[=](QPointF point){
        imageIdentity->clear();imageStart->reset();*imageAssetIndex=-1;
        if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged())return QRectF();
        const auto source=snapshot->value();
        const auto identity=session->active()&&session->current==source.path?session->identity:dungpdf::fingerprint(source.path);
        const int page=list->currentItem()->data(Qt::UserRole).toInt();
        const auto& journal=ram->history[ram->cursor];
        if(!ensureNativeSource(source.path,identity))return QRectF();
        int assetHit=-1;QRectF assetRect;
        for(int i=0;i<journal.assets.size();++i)if(journal.assets[i].page==page){
            const auto bounds=previewSource->assetBounds(journal.assets[i]);
            if(bounds.contains(point)){
                if(assetHit>=0){status->setText(tr("Có nhiều ảnh bản nháp chồng nhau."));return QRectF();}
                assetHit=i;assetRect=bounds;
            }
        }
        if(assetHit>=0){*imageAssetIndex=assetHit;*imageAssetBounds=assetRect;*imageIdentity=identity;return assetRect;}
        const auto& edits=journal.images;
        int staged=-1;
        for(int i=0;i<edits.size();++i)if(edits[i].page==page&&edits[i].bounds.contains(point)){
            if(staged>=0){status->setText(tr("Ảnh đã sửa chồng nhau."));return QRectF();}
            staged=i;
        }
        if(staged>=0){if(!ensureNativeSource(source.path,identity))return QRectF();*imageIdentity=identity;*imageStart=edits[staged].selected;return edits[staged].bounds;}
        if(!ensureNativeSource(source.path,identity))return QRectF();
        const auto result=previewSource->inspectImage(page,point);
        if(!result.error.isEmpty()){status->setText(result.error);return QRectF();}
        for(const auto& change:edits)if(change.page==page&&result.bounds.contains(change.selected)){
            status->setText(tr("Ảnh đã chuyển khỏi vị trí gốc."));return QRectF();
        }
        for(const auto& deletion:ram->history[ram->cursor].deletedImages)if(deletion.page==page&&result.bounds.contains(deletion.selected)){
            status->setText(tr("Ảnh này đã bị xóa trong bản nháp."));return QRectF();
        }
        for(const auto& asset:ram->history[ram->cursor].assets)if(asset.page==page&&asset.selected&&result.bounds.contains(*asset.selected)){
            status->setText(tr("Lưu bản nháp trước khi di chuyển ảnh thay thế."));return QRectF();
        }
        *imageIdentity=identity;*imageStart=result.bounds.center();
        return result.bounds;
    };
    // One low-resolution native preview at a time, plus one latest pending
    // mouse position. The actual editing journal is never changed here.
    struct DragRequest {
        quint64 generation=0;
        QString path;
        QByteArray identity;
        int page=0;
        QSize pixels;
        pdfedit::ObjectChanges changes;
        pdfedit::PreviewSource source;
    };
    struct DragState {
        quint64 generation=0;
        bool busy=false;
        std::optional<DragRequest> pending;
    };
    auto dragState=std::make_shared<DragState>();
    auto* dragTimer=new QTimer(w);
    dragTimer->setSingleShot(true);dragTimer->setInterval(32);
    canvas->cancelImagePreview=[=]{
        ++dragState->generation;dragState->pending.reset();dragTimer->stop();
    };
    connect(dragTimer,&QTimer::timeout,w,[=]{
        if(dragState->busy||!dragState->pending)return;
        auto request=std::move(*dragState->pending);dragState->pending.reset();
        dragState->busy=true;
        auto result=std::make_shared<pdfedit::TextPreview>();
        auto* worker=QThread::create([request,result]{
            *result=request.source.render(request.changes,request.page,request.pixels);
        });
        connect(worker,&QThread::finished,worker,&QObject::deleteLater);
        connect(worker,&QThread::finished,w,[=]{
            dragState->busy=false;
            if(request.generation==dragState->generation&&session->active()&&
               session->current==request.path&&session->identity==request.identity&&
               snapshot->has_value()&&snapshot->value().unchanged()&&
               list->currentItem()&&list->currentItem()->data(Qt::UserRole).toInt()==request.page&&
               result->error.isEmpty()&&!result->image.isNull())
                canvas->setLiveImage(result->image);
            if(dragState->pending)dragTimer->start();
        });
        worker->start();
    });
    canvas->requestImagePreview=[=](QRectF bounds){
        if(bounds.isEmpty()||!session->active()||!*browsing||(!imageStart->has_value()&&*imageAssetIndex<0)||
           !snapshot->has_value()||snapshot->value().path!=session->current||!snapshot->value().unchanged()||
           !list->currentItem()||*imageIdentity!=session->identity||
           !previewSource->matches(session->current,session->identity))return;
        const int page=list->currentItem()->data(Qt::UserRole).toInt();
        // imageStart is the stable source location, even after prior moves.
        pdfedit::ObjectChanges local;
        for(const auto& change:ram->history[ram->cursor].text)if(change.page==page)local.text.append(change);
        bool replaced=false;
        for(const auto& change:ram->history[ram->cursor].images)if(change.page==page){
            auto copy=change;
            if(imageStart->has_value()&&copy.selected==imageStart->value()){copy.bounds=bounds;replaced=true;}
            local.images.append(copy);
        }
        if(!replaced&&imageStart->has_value())local.images.append({page,imageStart->value(),bounds});
        for(const auto& deletion:ram->history[ram->cursor].deletedImages)if(deletion.page==page)local.deletedImages.append(deletion);
        const auto& assets=ram->history[ram->cursor].assets;
        for(int i=0;i<assets.size();++i)if(assets[i].page==page){
            auto asset=assets[i];if(i==*imageAssetIndex)asset.overrideBounds=bounds;local.assets.append(asset);
        }
        if(local.size()>256)return;
        const auto pixels=canvas->naturalSize().scaled(QSize(1000,1400),Qt::KeepAspectRatio);
        if(pixels.isEmpty())return;
        dragState->pending=DragRequest{++dragState->generation,session->current,session->identity,
                                      page,pixels,std::move(local),*previewSource};
        if(!dragState->busy&&!dragTimer->isActive())dragTimer->start();
    };
    canvas->applyImage=[=](QPointF selected,QRectF bounds){
        if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
        const auto source=snapshot->value();const int page=list->currentItem()->data(Qt::UserRole).toInt();
        const auto identity=*imageIdentity;const auto hit=imageStart->value_or(selected);
        const int assetIndex=*imageAssetIndex;const auto assetBefore=*imageAssetBounds;
        moveImage->setChecked(false);
        if(identity.size()!=32||((!session->active()||session->current!=source.path)&&dungpdf::fingerprint(source.path)!=identity)){rejectStale();return;}
        if(!ensureNativeSource(source.path,identity))return;
        if(assetIndex>=0&&session->active()&&session->current==source.path&&session->identity==identity&&*browsing){
            auto changes=ram->history[ram->cursor];
            if(assetIndex>=changes.assets.size()||changes.assets[assetIndex].page!=page)return;
            changes.assets[assetIndex].overrideBounds=bounds;
            if(!showRam(changes,assetBefore.united(bounds)))return;
            ram->commit(changes);
            canvas->clearSelection();syncSession();
            status->setText(tr("Đã chỉnh ảnh mới trong RAM. Ctrl+Z để hoàn tác."));
            return;
        }
        const auto original=previewSource->inspectImage(page,hit);
        if(!original.error.isEmpty()){status->setText(original.error);return;}
        if(session->active()&&session->current==source.path&&session->identity==identity&&*browsing){
            auto changes=ram->history[ram->cursor];
            QRectF dirty=original.bounds.united(bounds);
            int existing=-1;
            for(int i=0;i<changes.images.size();++i)
                if(changes.images[i].page==page&&changes.images[i].selected==original.bounds.center()){
                    dirty=dirty.united(changes.images[i].bounds);existing=i;break;
                }
            if(bounds==original.bounds){if(existing>=0)changes.images.removeAt(existing);}
            else if(existing>=0)changes.images[existing].bounds=bounds;
            else changes.images.append({page,original.bounds.center(),bounds});
            if(!showRam(changes,dirty))return;
            ram->commit(changes);
            canvas->clearSelection();syncSession();
            status->setText(tr("RAM · %1 đối tượng chữ/ảnh đã sửa, chưa ghi PDF.").arg(changes.size()));
            return;
        }
        const double width=qAbs(original.bounds.width()-bounds.width())<.000001?0.:bounds.width()*100.;
        const auto dest=editDest(source.path,tr("Chỉnh ảnh"));if(dest.isEmpty())return;
        continueEditing(pdfedit::moveImage(source.path,page,hit,bounds.center(),width,identity,dest),tr("Chỉnh ảnh PDF"),page);
    };
    auto stageAsset=[=](int page,const QString& path,std::optional<QPointF> selected,QPointF center,double width,int assetIndex=-1,QRectF fitBounds=QRectF()){
        QString error;
        auto pixels=pdfedit::loadImagePixels(path,&error);
        if(pixels.isNull()){status->setText(error);return;}
        auto changes=ram->history[ram->cursor];
        if(selected){
            for(int i=0;i<changes.images.size();++i)if(changes.images[i].page==page&&changes.images[i].selected==*selected){
                fitBounds=changes.images[i].bounds;changes.images.removeAt(i);break;
            }
            for(const auto& deletion:changes.deletedImages)if(deletion.page==page&&deletion.selected==*selected){status->setText(tr("Ảnh đã bị xóa."));return;}
        }
        int existing=assetIndex;
        if(existing<0&&selected)for(int i=0;i<changes.assets.size();++i)if(changes.assets[i].page==page&&changes.assets[i].selected==selected){existing=i;break;}
        if(existing>=0){
            if(existing>=changes.assets.size()||changes.assets[existing].page!=page)return;
            if(fitBounds.isEmpty())fitBounds=previewSource->assetBounds(changes.assets[existing]);
            selected=changes.assets[existing].selected;
        }
        pdfedit::ObjectChanges::ImageAsset asset{page,selected,center,width,std::move(pixels)};
        if(!fitBounds.isEmpty()){
            const auto natural=previewSource->assetBounds(asset);
            if(natural.isEmpty()){status->setText(tr("Không xác định được tỷ lệ ảnh thay thế."));return;}
            const double scale=qMin(fitBounds.width()/natural.width(),fitBounds.height()/natural.height());
            asset.overrideBounds=QRectF(QPointF(),natural.size()*scale);
            asset.overrideBounds.moveCenter(fitBounds.center());
        }
        if(existing>=0)changes.assets[existing]=asset;else changes.assets.append(asset);
        if(changes.assetBytes()>64LL*1024*1024){status->setText(tr("Ảnh trong bản nháp vượt 64 MiB. Lưu PDF để tiếp tục."));return;}
        // Bound retained image history as well as current journal. Images are
        // shared by value, so count unique pixel buffers across revisions.
        QHash<qint64,qint64> buffers;
        for(int i=0;i<=ram->cursor;++i)for(const auto& a:ram->history[i].assets)buffers.insert(a.pixels.cacheKey(),a.pixels.sizeInBytes());
        for(const auto& a:changes.assets)buffers.insert(a.pixels.cacheKey(),a.pixels.sizeInBytes());
        qint64 total=0;for(auto bytes:buffers)total+=bytes;
        if(total>128LL*1024*1024){status->setText(tr("Lịch sử ảnh vượt 128 MiB. Lưu PDF để giải phóng bộ nhớ."));return;}
        if(!showRam(changes))return;
        ram->commit(changes);
        canvas->clearSelection();syncSession();
        status->setText(tr("Đã cập nhật ảnh trong RAM · Ctrl+Z hoàn tác, Lưu PDF để xuất bản."));
    };
    canvas->placeNote=[=](QPointF point){
        if(addText->isChecked()){
            addText->setChecked(false);
            if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
            const auto source=snapshot->value();const auto identity=dungpdf::fingerprint(source.path);
            const int page=list->currentItem()->data(Qt::UserRole).toInt();
            if(identity.size()!=32||!source.unchanged()){rejectStale();return;}
            bool ok=false;
            const auto value=QInputDialog::getText(this,tr("Chèn chữ PDF"),tr("Nội dung một dòng, tối đa 200 ký tự:"),QLineEdit::Normal,QString(),&ok);
            if(!ok||value.trimmed().isEmpty())return;
            const int size=QInputDialog::getInt(this,tr("Cỡ chữ"),tr("Cỡ chữ (pt):"),12,6,72,1,&ok);
            if(!ok)return;
            if(!source.unchanged()||dungpdf::fingerprint(source.path)!=identity){rejectStale();return;}
            const auto dest=editDest(source.path,tr("Chèn chữ"));if(dest.isEmpty())return;
            continueEditing(runWithPasswords({source.path},[=]{return dungpdf::insertPageText(inputFor(source.path),page,point.x(),point.y(),value,size,identity,dest);}),tr("Chèn chữ PDF"),page);
            return;
        }
        if(deleteImage->isChecked()){
            deleteImage->setChecked(false);
            if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
            const auto source=snapshot->value();const auto identity=dungpdf::fingerprint(source.path);
            const int page=list->currentItem()->data(Qt::UserRole).toInt();
            if(identity.size()!=32||!source.unchanged()){rejectStale();return;}
            if(QMessageBox::question(this,tr("Xóa ảnh PDF"),tr("Xóa đối tượng ảnh tại vị trí đã chọn? Tệp gốc vẫn giữ nguyên."),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            if(!source.unchanged()||dungpdf::fingerprint(source.path)!=identity){rejectStale();return;}
            if(session->active()&&session->current==source.path&&session->identity==identity&&*browsing){
                if(!ensureNativeSource(source.path,identity))return;
                auto changes=ram->history[ram->cursor];
                int assetHit=-1;
                for(int i=0;i<changes.assets.size();++i)if(changes.assets[i].page==page&&previewSource->assetBounds(changes.assets[i]).contains(point)){
                    if(assetHit>=0){status->setText(tr("Có nhiều ảnh bản nháp chồng nhau."));return;}
                    assetHit=i;
                }
                if(assetHit>=0){
                    const auto asset=changes.assets[assetHit];
                    QRectF dirty=previewSource->assetBounds(asset);
                    if(asset.selected){
                        const auto original=previewSource->inspectImage(page,*asset.selected);
                        if(!original.error.isEmpty()){status->setText(original.error);return;}
                        dirty=dirty.united(original.bounds);
                        changes.deletedImages.append({page,*asset.selected});
                    }
                    changes.assets.removeAt(assetHit);
                    if(!showRam(changes,dirty))return;
                    ram->commit(changes);
                    canvas->clearSelection();syncSession();
                    status->setText(tr("Đã xóa ảnh bản nháp. Ctrl+Z để hoàn tác."));
                    return;
                }
                int moved=-1;
                for(int i=0;i<changes.images.size();++i)if(changes.images[i].page==page&&changes.images[i].bounds.contains(point)){
                    if(moved>=0){status->setText(tr("Có nhiều ảnh chồng nhau."));return;}
                    moved=i;
                }
                const auto hit=moved>=0?changes.images[moved].selected:point;
                const auto selected=previewSource->inspectImage(page,hit);
                if(!selected.error.isEmpty()){status->setText(selected.error);return;}
                const auto center=selected.bounds.center();
                for(const auto& deletion:changes.deletedImages)if(deletion.page==page&&deletion.selected==center){
                    status->setText(tr("Ảnh này đã bị xóa."));return;
                }
                for(const auto& asset:changes.assets)if(asset.page==page&&asset.selected&&*asset.selected==center){status->setText(tr("Lưu hoặc hoàn tác ảnh thay thế trước khi xóa."));return;}
                QRectF dirty=selected.bounds;
                if(moved>=0){dirty=dirty.united(changes.images[moved].bounds);changes.images.removeAt(moved);}
                else for(const auto& change:changes.images)if(change.page==page&&change.selected==center){
                    status->setText(tr("Ảnh đã chuyển vị trí. Chọn vị trí mới để xóa."));return;
                }
                changes.deletedImages.append({page,center});
                if(!showRam(changes,dirty))return;
                ram->commit(changes);
                canvas->clearSelection();syncSession();
                status->setText(tr("Đã xóa ảnh trong RAM. Ctrl+Z để hoàn tác; Lưu PDF để xuất bản."));
                return;
            }
            const auto dest=editDest(source.path,tr("Xóa ảnh"));if(dest.isEmpty())return;
            continueEditing(runWithPasswords({source.path},[=]{return pdfedit::removeImage(source.path,page,point,identity,dest);}),tr("Xóa ảnh PDF"),page);
            return;
        }
        if(replaceImage->isChecked()){
            replaceImage->setChecked(false);
            if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
            const auto source=snapshot->value();const auto identity=dungpdf::fingerprint(source.path);
            const int page=list->currentItem()->data(Qt::UserRole).toInt();
            if(identity.size()!=32||!source.unchanged()){rejectStale();return;}
            const auto image=QFileDialog::getOpenFileName(this,tr("Chọn ảnh thay thế"),QString(),tr("Ảnh (*.png *.jpg *.jpeg)"));
            if(image.isEmpty())return;
            if(!source.unchanged()||dungpdf::fingerprint(source.path)!=identity){rejectStale();return;}
            if(session->active()&&session->current==source.path&&session->identity==identity&&*browsing){
                if(!ensureNativeSource(source.path,identity))return;
                const auto& changes=ram->history[ram->cursor];
                int assetHit=-1;QRectF fit;
                for(int k=0;k<changes.assets.size();++k)if(changes.assets[k].page==page){
                    const auto r=previewSource->assetBounds(changes.assets[k]);
                    if(r.contains(point)){if(assetHit>=0){status->setText(tr("Có nhiều ảnh chồng nhau."));return;}assetHit=k;fit=r;}
                }
                if(assetHit>=0){
                    stageAsset(page,image,changes.assets[assetHit].selected,fit.center(),30,assetHit,fit);return;
                }
                int moved=-1;
                for(int k=0;k<changes.images.size();++k)if(changes.images[k].page==page&&changes.images[k].bounds.contains(point)){
                    if(moved>=0){status->setText(tr("Có nhiều ảnh chồng nhau."));return;}moved=k;
                }
                const auto original=previewSource->inspectImage(page,moved>=0?changes.images[moved].selected:point);
                if(!original.error.isEmpty()){status->setText(original.error);return;}
                stageAsset(page,image,original.bounds.center(),original.bounds.center(),30);
                return;
            }
            const auto dest=editDest(source.path,tr("Thay ảnh"));if(dest.isEmpty())return;
            continueEditing(runWithPasswords({source.path},[=]{return pdfedit::replaceImage(source.path,page,point,image,identity,dest);}),tr("Thay ảnh PDF"),page);
            return;
        }
        const bool imageMode=insertImage->isChecked();
        insertImage->setChecked(false);annotate->setChecked(false);
        if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
        const auto source=snapshot->value();
        const auto identity=dungpdf::fingerprint(source.path);
        const int page=list->currentItem()->data(Qt::UserRole).toInt();
        if(identity.size()!=32||!source.unchanged()){rejectStale();return;}
        if(imageMode){
            const auto image=QFileDialog::getOpenFileName(this,tr("Chọn ảnh chèn vào PDF"),QString(),tr("Ảnh (*.png *.jpg *.jpeg)"));
            if(image.isEmpty())return;
            bool accepted=false;
            const int width=QInputDialog::getInt(this,tr("Kích thước ảnh"),tr("Chiều rộng (% trang). Giữ tỷ lệ ảnh."),30,5,100,5,&accepted);
            if(!accepted)return;
            if(!source.unchanged()||dungpdf::fingerprint(source.path)!=identity){rejectStale();return;}
            if(session->active()&&session->current==source.path&&session->identity==identity&&*browsing){
                stageAsset(page,image,std::nullopt,point,width);return;
            }
            const auto dest=editDest(source.path,tr("Chèn ảnh"));if(dest.isEmpty())return;
            continueEditing(runWithPasswords({source.path},[=]{return pdfedit::insertImage(source.path,page,image,point,width,identity,dest);}),tr("Chèn ảnh PDF"),page);
            return;
        }
        bool ok=false;
        const auto content=QInputDialog::getMultiLineText(this,tr("Ghi chú PDF"),
            tr("Nhập ghi chú tiếng Việt cho trang %1 (tối đa 2.000 ký tự).").arg(page),QString(),&ok);
        if(!ok)return;
        if(content.trimmed().isEmpty()||content.size()>2000){status->setText(tr("Ghi chú phải có từ 1 đến 2.000 ký tự."));return;}
        if(!source.unchanged()||dungpdf::fingerprint(source.path)!=identity){rejectStale();return;}
        const auto dest=editDest(source.path,tr("Ghi chú"));if(dest.isEmpty())return;
        continueEditing(runWithPasswords({source.path},[=]{return addTextNote(inputFor(source.path),page,point.x()*100,point.y()*100,content,dest,identity,true);}),tr("Ghi chú PDF"),page);
    };
    // Invalidate the preview as soon as a normal external file update becomes
    // observable. Recheck at point of use even if the timer has not run.
    auto* freshness=new QTimer(w);
    freshness->setInterval(750);
    connect(freshness,&QTimer::timeout,w,[=]{
        if(w->isVisible()&&!*exporting&&!canvas->applyingInline()&&snapshot->has_value()&&!snapshot->value().unchanged())rejectStale();
    });
    freshness->start();
    // Native live text preview: one worker and one latest pending draft.
    // The committed RAM journal is not modified until Enter.
    struct TextLiveRequest {
        quint64 generation=0;
        QString path;
        QByteArray identity;
        int page=0;
        QSize pixels;
        pdfedit::ObjectChanges changes;
        pdfedit::PreviewSource source;
    };
    struct TextLiveState {
        quint64 generation=0;
        bool busy=false;
        std::optional<TextLiveRequest> pending;
    };
    auto textLive=std::make_shared<TextLiveState>();
    auto* textLiveTimer=new QTimer(w);
    textLiveTimer->setSingleShot(true);textLiveTimer->setInterval(140);
    auto textLiveTarget=std::make_shared<std::optional<pdfedit::TextChange>>();
    connect(textLiveTimer,&QTimer::timeout,w,[=]{
        if(textLive->busy||!textLive->pending)return;
        auto request=std::move(*textLive->pending);textLive->pending.reset();textLive->busy=true;
        auto result=std::make_shared<pdfedit::TextPreview>();
        auto* worker=QThread::create([request,result]{*result=request.source.render(request.changes,request.page,request.pixels);});
        connect(worker,&QThread::finished,worker,&QObject::deleteLater);
        connect(worker,&QThread::finished,w,[=]{
            textLive->busy=false;
            if(request.generation==textLive->generation&&canvas->inlineEditing()&&!canvas->applyingInline()&&
               session->active()&&session->current==request.path&&session->identity==request.identity&&
               snapshot->has_value()&&snapshot->value().unchanged()&&list->currentItem()&&
               list->currentItem()->data(Qt::UserRole).toInt()==request.page&&result->error.isEmpty()&&!result->image.isNull())
                canvas->setInlineNativeImage(result->image);
            if(textLive->pending)textLiveTimer->start();
        });
        worker->start();
    });
    canvas->inlineNativePreviewChanged=[=]{
        ++textLive->generation;textLive->pending.reset();textLiveTimer->stop();
        if(!canvas->inlineEditing()){canvas->setInlineNativeImage({});textLiveTarget->reset();return;}
        if(!canvas->inlineDirty()||canvas->applyingInline()){canvas->setInlineNativeImage({});return;}
        if(!canvas->inlineDirty()||canvas->applyingInline()||!textLiveTarget->has_value()||
           !session->active()||!*browsing||!snapshot->has_value()||!snapshot->value().unchanged()||
           snapshot->value().path!=session->current||!list->currentItem()||
           !previewSource->matches(session->current,session->identity)||!pdfedit::editableText(canvas->inlineDraft()))return;
        auto target=textLiveTarget->value();
        if(list->currentItem()->data(Qt::UserRole).toInt()!=target.page)return;
        target.newText=canvas->inlineDraft();target.fillColor=canvas->inlineColor();target.scale=canvas->inlineScale();
        auto local=changesForPage(ram->history[ram->cursor],target.page);
        const bool original=target.newText.normalized(QString::NormalizationForm_C)==target.oldText.normalized(QString::NormalizationForm_C)&&!target.fillColor.isValid()&&target.scale==1.;
        int existing=-1;
        for(int i=0;i<local.text.size();++i)if(local.text[i].oldText==target.oldText&&local.text[i].selected==target.selected){existing=i;break;}
        if(original){if(existing>=0)local.text.removeAt(existing);}
        else if(existing>=0)local.text[existing]=target;
        else local.text.append(target);
        if(local.size()>256)return;
        const auto pixels=canvas->naturalSize().scaled(QSize(1000,1400),Qt::KeepAspectRatio);
        if(pixels.isEmpty())return;
        textLive->pending=TextLiveRequest{textLive->generation,session->current,session->identity,target.page,pixels,std::move(local),*previewSource};
        if(!textLive->busy)textLiveTimer->start();
    };
    canvas->inlineCancelled=[=]{status->setText(tr("Đã hủy bản nháp chữ; PDF không thay đổi."));};
    connect(edit,&QPushButton::clicked,w,[=]{
        if(!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
        if(!list->currentItem()||canvas->selectedText.isEmpty())return;
        const auto source=snapshot->value();const int page=list->currentItem()->data(Qt::UserRole).toInt();const QString old=canvas->selectedText;
        if(!pdfedit::editableText(old)){
            status->setText(tr("Đối tượng chữ này nằm ngoài phạm vi sửa native (một dòng, tối đa 500 ký tự)."));return;
        }
        const auto identity=*selectionIdentity;
        const bool verifiedPrivate=session->active()&&session->current==source.path&&session->identity==identity&&*browsing;
        if(identity.size()!=32||(!verifiedPrivate&&dungpdf::fingerprint(source.path)!=identity)){rejectStale();return;}
        const auto bounds=canvas->markupBounds();
        QRectF line;
        for(const auto& rect:bounds){
            if(!line.isEmpty()&&(rect.bottom()<=line.top()||rect.top()>=line.bottom())){
                status->setText(tr("Chọn nguyên một đối tượng chữ trên một dòng để sửa."));return;
            }
            line=line.united(rect);
        }
        if(line.isEmpty()){status->setText(tr("Chọn nguyên một đối tượng chữ trên một dòng để sửa."));return;}
        const auto selected=line.center();
        QString currentText=old;QColor currentColor;double currentScale=1.;
        auto sameTarget=[=](const pdfedit::TextChange& change){return change.page==page&&change.oldText==old&&change.selected&&
            QLineF(*change.selected,selected).length()<.00001;};
        for(const auto& change:ram->history[ram->cursor].text)if(sameTarget(change)){currentText=change.newText;currentColor=change.fillColor;currentScale=change.scale;}
        const auto apply=[=](QString replacement,QColor fillColor,double scale)->bool{
            if(replacement.normalized(QString::NormalizationForm_C)==currentText.normalized(QString::NormalizationForm_C)&&fillColor==currentColor&&scale==currentScale){
                status->setText(tr("Nội dung không đổi."));return true;
            }
            if(!snapshot->has_value()||snapshot->value().path!=source.path||!source.unchanged()||
                !list->currentItem()||list->currentItem()->data(Qt::UserRole).toInt()!=page||
                (!(session->active()&&session->current==source.path&&session->identity==identity&&*browsing)&&
                 dungpdf::fingerprint(source.path)!=identity)){
                rejectStale();return false;
            }
            if(session->active()&&session->current==source.path&&session->identity==identity&&*browsing){
                auto changes=ram->history[ram->cursor];
                // Preserve object ordering so repeated edits on the same
                // native text object can update the retained draft directly.
                int existing=-1;
                for(int i=0;i<changes.text.size();++i)if(sameTarget(changes.text[i])){existing=i;break;}
                const bool original= replacement.normalized(QString::NormalizationForm_C)==old.normalized(QString::NormalizationForm_C)&&!fillColor.isValid()&&scale==1.;
                if(original){
                    if(existing>=0)changes.text.removeAt(existing);
                }else if(existing>=0){changes.text[existing].newText=replacement;changes.text[existing].fillColor=fillColor;changes.text[existing].scale=scale;}
                else changes.text.append({page,old,replacement,selected,fillColor,scale});
                const auto target=existing>=0&&!original
                    ?std::optional<pdfedit::TextChange>(changes.text[existing]):std::nullopt;
                if(!showRam(changes,{},target))return false;
                ram->commit(changes);
                canvas->clearSelection();syncSession();
                status->setText(tr("RAM · %1 đối tượng đã sửa, chưa ghi PDF. Nhấp đúp để sửa tiếp, Lưu PDF để xuất bản.").arg(changes.size()));
                return true;
            }
            if(fillColor.isValid()||scale!=1.){status->setText(tr("Bắt đầu phiên chỉnh sửa PDF trước khi đổi màu hoặc cỡ chữ."));return false;}
            const auto dest=editDest(source.path,tr("Sửa chữ"));if(dest.isEmpty())return false;
            if(!source.unchanged()){rejectStale();return false;}
            // PDFium rejects encrypted sources and validates the original
            // content identity itself. Keep its full-file rewrite and qpdf
            // validation off the UI thread; only publish a successful result.
            Result result;
            QProgressDialog progress(tr("Đang áp dụng chỉnh sửa PDF…"),QString(),0,0,this);
            progress.setCancelButton(nullptr);progress.setWindowModality(Qt::ApplicationModal);
            progress.setMinimumDuration(200);
            QEventLoop loop;
            QThread* worker=QThread::create([&result,source,page,old,replacement,dest,identity,selected]{
                result=pdfedit::replaceObject(source.path,page,old,replacement,dest,identity,selected);
            });
            connect(worker,&QThread::finished,&loop,&QEventLoop::quit);
            const bool enabled=isEnabled();setEnabled(false);
            worker->start();loop.exec();worker->wait();delete worker;
            progress.hide();setEnabled(enabled);
            continueEditing(result,tr("Sửa chữ PDF"),page);
            return result.ok&&result.files.size()==1;
        };
        QRectF inlineRect=line;
        const auto cached=rasters->constFind(page);
        if(cached!=rasters->cend()&&cached->path==source.path&&cached->identity==identity){
            for(int i=0;i<cached->changes.text.size()&&i<cached->textBounds.size();++i)
                if(sameTarget(cached->changes.text[i])&&cached->changes.text[i].newText==currentText&&!cached->textBounds[i].isEmpty())inlineRect=cached->textBounds[i];
        }
        if(canvas->beginInline(currentText,inlineRect,currentColor,currentScale,apply)){
            if(session->active()&&session->current==source.path&&session->identity==identity&&*browsing&&ensureNativeSource(source.path,identity))
                *textLiveTarget=pdfedit::TextChange{page,old,currentText,selected,currentColor,currentScale};
            else textLiveTarget->reset();
            status->setText(tr("Nhập trực tiếp trên trang · Enter áp dụng · Esc hủy. Áp dụng hoặc hủy trước khi chuyển trang hoặc đổi công cụ."));
        }
    });

    struct ObjectCache {QString path;int page=0;QByteArray identity;pdfedit::TextInventory inventory;};
    auto objects=std::make_shared<ObjectCache>();
    canvas->editObjectAt=[=](QPointF point){
        if(!pdfedit::available()){status->setText(tr("Bản cài chưa có PDFium Editing SDK."));return;}
        if(!list->currentItem()||!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
        const auto path=snapshot->value().path;
        const int page=list->currentItem()->data(Qt::UserRole).toInt();
        const auto identity=session->active()&&session->current==path?session->identity:dungpdf::fingerprint(path);
        if(identity.size()!=32){rejectStale();return;}
        if(objects->path!=path||objects->page!=page||objects->identity!=identity){
            if(!ensureNativeSource(path,identity))return;
            objects->inventory=previewSource->inspectText(page);
            objects->path=path;objects->page=page;objects->identity=identity;
        }
        if(!snapshot->value().unchanged()){rejectStale();return;}
        if(!objects->inventory.error.isEmpty()){status->setText(objects->inventory.error);return;}
        int index=-1;
        bool ambiguousText=false;
        // Hit test against the visible draft bounds, but keep the immutable
        // original selection for safe PDFium mutation and final export.
        const auto cached=rasters->constFind(page);
        const auto& journal=ram->history[ram->cursor];
        for(int i=0;i<objects->inventory.objects.size();++i){
            const auto& object=objects->inventory.objects[i];
            QRectF visible=object.bounds;
            if(cached!=rasters->cend()&&cached->path==path&&cached->identity==identity){
                for(int k=0;k<cached->changes.text.size()&&k<cached->textBounds.size();++k){
                    const auto& change=cached->changes.text[k];
                    if(change.oldText!=object.text||!change.selected||QLineF(*change.selected,object.bounds.center()).length()>=.00001)continue;
                    bool active=false;
                    for(const auto& current:journal.text)if(current.page==page&&current.oldText==change.oldText&&
                        current.selected==change.selected&&current.newText==change.newText&&current.fillColor==change.fillColor&&current.scale==change.scale){active=true;break;}
                    if(active&&!cached->textBounds[k].isEmpty())visible=cached->textBounds[k];
                }
            }
            if(visible.contains(point)){
                if(index>=0){index=-1;ambiguousText=true;break;}
                index=i;
            }
        }
        if(index<0){
            // An explicit click in direct edit mode may hit an image instead
            // of text. Never reinterpret overlapping text or a dirty draft.
            // The existing picker validates the source/journal and rejects
            // ambiguous hits; selecting an image does not mutate the PDF.
            if(m_embedded&&canvas->directTextMode&&!ambiguousText&&!canvas->inlineDirty()&&
               imageToggle->isEnabled()&&moveImage->isEnabled()&&canvas->pickImage){
                const auto hit=canvas->pickImage(point);
                if(!hit.isEmpty()){
                    imageToggle->setChecked(true);
                    moveImage->setChecked(true);
                    // The mode switch clears the prior target. Revalidate
                    // with the normal image picker before showing handles.
                    const auto confirmed=canvas->pickImage(point);
                    if(!confirmed.isEmpty()){
                        canvas->showSelectedImage(confirmed);
                        status->setText(tr("Đã chọn ảnh. Kéo để di chuyển, kéo góc để đổi kích thước hoặc chọn công cụ ảnh bên phải."));
                        return;
                    }
                    moveImage->setChecked(false);
                    imageToggle->setChecked(false);
                    directText->setChecked(true);
                }
            }
            status->setText(objects->inventory.objects.isEmpty()
                ?tr("Trang này không có đối tượng chữ có thể sửa. Nếu là ảnh scan, dùng OCR; chữ dạng đường nét hoặc font không hỗ trợ chưa sửa được.")
                :tr("Không xác định được một đối tượng chữ độc lập tại vị trí này. Thử phóng to rồi nhấp vào chữ."));
            return;
        }
        const auto object=objects->inventory.objects.at(index);
        printrender::PageSelection selection;selection.text=object.text;selection.bounds.append(QPolygonF(object.bounds));
        canvas->setSelection(selection);*selectionIdentity=identity;
        copy->setEnabled(true);edit->setEnabled(true);
        highlight->setEnabled(false);underline->setEnabled(false);
        edit->click();
    };
    canvas->select=[=](QPointF from,QPointF to){
        if(ram->pending()){status->setText(tr("Nhấp đúp vào vị trí chữ gốc để sửa tiếp, hoặc Lưu PDF."));return;}
        selectionIdentity->clear();highlight->setEnabled(false);underline->setEnabled(false);
        const auto* item=list->currentItem();
        if(!item){canvas->setSelection({});copy->setEnabled(false);edit->setEnabled(false);return;}
        if(!snapshot->has_value()||!snapshot->value().unchanged()){rejectStale();return;}
        const auto path=snapshot->value().path;
        // Private revisions already have a verified content identity. Defer
        // the expensive full-file hash to the actual mutation, which still
        // verifies the bytes before applying. External files keep both checks.
        const bool privateRevision=session->active()&&path==session->current&&session->identity.size()==32;
        const auto identity=privateRevision?session->identity:dungpdf::fingerprint(path);
        const auto selected=printrender::selectText(path,item->data(Qt::UserRole).toInt(),from,to);
        if(!snapshot->value().unchanged()){rejectStale();return;}
        canvas->setSelection(selected);copy->setEnabled(!selected.text.isEmpty());
        const bool verified=identity.size()==32&&!selected.text.isEmpty()&&
            (privateRevision||dungpdf::fingerprint(path)==identity);
        edit->setEnabled(verified&&pdfedit::available());
        if(verified){
            *selectionIdentity=identity;
            const bool markable=!canvas->markupBounds().isEmpty()&&!findQpdf().isEmpty();
            highlight->setEnabled(markable);underline->setEnabled(markable);
        }
        if(!selected.error.isEmpty())status->setText(selected.error);
    };
    auto loadReader=[=]{
        clear();
        *initializedPath=m_searchFile->text();
        const auto info=printrender::pdfInfo(m_searchFile->text());
        first->setMaximum(qMax(1,info.pages));last->setMaximum(qMax(1,info.pages));
        first->setValue(1);last->setValue(qBound(1,info.pages,200));
        jump->setMaximum(qMax(1,info.pages));jump->setValue(1);
        jump->setEnabled(info.ok);openPage->setEnabled(info.ok);
        status->setText(info.ok?tr("%1 trang.").arg(info.pages):info.error);
        if(info.ok)openRange(1);
        if(m_embedded){
            m_readerReady=info.ok&&canvas->hasPage();
            if(m_readerReady&&!session->active())startSession->click();
            if(m_readerReady&&session->active()&&pdfedit::available()&&directText->isEnabled()){
                directText->setChecked(true);
            }else if(m_readerReady&&!pdfedit::available()){
                status->setText(tr("Đọc PDF · bản cài chưa có PDFium Editing SDK."));
            }
        }
    };
    connect(m_searchFile,&QLineEdit::textChanged,w,[=]{
        if(m_tabs->currentIndex()==Search)loadReader();
    });
    connect(m_tabs,&QTabWidget::currentChanged,w,[=](int index){
        if(index==Search&&*initializedPath!=m_searchFile->text())loadReader();
    });
    // Changing search options must not discard the page in normal reading mode.
    // Existing search results, however, must be invalidated before a new search.
    auto invalidateSearch=[=]{if(canvas->inlineDirty()||ram->pending())return;if(!*browsing&&snapshot->has_value())openRange(qMax(1,jump->value()));};
    connect(query,&QLineEdit::textChanged,w,invalidateSearch);
    connect(first,&QSpinBox::valueChanged,w,invalidateSearch);
    connect(last,&QSpinBox::valueChanged,w,invalidateSearch);
    connect(match,&QCheckBox::toggled,w,invalidateSearch);
    connect(go,&QPushButton::clicked,w,[=]{
        if(canvas->inlineDirty()||ram->pending())return;
        const int readingPage=qMax(1,jump->value());
        const QString path=m_searchFile->text(),needle=query->text();
        if(needle.trimmed().isEmpty()){status->setText(tr("Nhập chữ cần tìm."));query->setFocus();return;}
        const int a=first->value(),b=last->value();const bool cs=match->isChecked();
        const PdfSourceSnapshot source(path);
        printrender::TextSearch result;
        QProgressDialog progress(tr("Đang tìm chữ PDF…"),tr("Dừng"),0,0);
        progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumDuration(0);
        QEventLoop loop;
        QThread* worker=QThread::create([&]{result=printrender::searchText(path,needle,a,b,cs);});
        connect(worker,&QThread::finished,&loop,&QEventLoop::quit);
        connect(&progress,&QProgressDialog::canceled,worker,&QThread::requestInterruption);
        setEnabled(false);progress.show();worker->start();loop.exec();worker->wait();delete worker;
        const bool cancelled=progress.wasCanceled();progress.hide();setEnabled(true);
        if(cancelled||!result.ok){status->setText(cancelled?tr("Đã dừng tìm kiếm."):result.error);return;}
        if(!source.unchanged()||m_searchFile->text()!=path||query->text()!=needle||first->value()!=a||last->value()!=b||match->isChecked()!=cs){
            status->setText(tr("Nguồn hoặc điều kiện tìm đã thay đổi. Hãy tìm lại."));return;
        }
        if(result.hits.isEmpty()){
            if(!*browsing)openRange(readingPage);
            status->setText(result.textPages?tr("Không tìm thấy chữ. Vẫn giữ trang đang đọc."):tr("Không có lớp chữ trong vùng tìm. Hãy thử OCR."));return;
        }
        clear();*snapshot=source;
        pageListToggle->setChecked(true);
        for(const auto& hit:result.hits){
            auto* item=new QListWidgetItem(tr("Trang %1 · %2 lần · %3").arg(hit.page).arg(hit.occurrences).arg(hit.snippet),list);
            item->setData(Qt::UserRole,hit.page);
        }
        status->setText(tr("%1 trang có kết quả / %2 trang đã đọc. %3 trang có lớp chữ.").arg(result.hits.size()).arg(result.scanned).arg(result.textPages));
        if(!result.textPages)status->setText(status->text()+tr(" Hãy thử OCR."));
        if(list->count())list->setCurrentRow(0);
    });
    connect(query,&QLineEdit::returnPressed,go,&QPushButton::click);
    connect(list,&QListWidget::currentItemChanged,w,[=](QListWidgetItem* item,QListWidgetItem* prior){
        if(item&&prior&&canvas->inlineDirty()&&!canvas->applyingInline()){
            const QSignalBlocker guard(list);
            list->setCurrentItem(prior);
            status->setText(tr("Enter áp dụng hoặc Esc hủy chữ đang nhập trước khi chuyển trang."));
            return;
        }
        // The draft journal belongs to the session, not the current page.
        selectionIdentity->clear();highlight->setEnabled(false);underline->setEnabled(false);
        text->setExtraSelections({});text->clear();canvas->setPage({});directText->setChecked(false);directText->setEnabled(false);copy->setEnabled(false);edit->setEnabled(false);annotate->setChecked(false);annotate->setEnabled(false);insertImage->setChecked(false);insertImage->setEnabled(false);moveImage->setChecked(false);moveImage->setEnabled(false);replaceImage->setChecked(false);replaceImage->setEnabled(false);deleteImage->setChecked(false);deleteImage->setEnabled(false);addText->setChecked(false);addText->setEnabled(false);refreshNav();if(!item)return;
        if(!snapshot->has_value()||!snapshot->value().unchanged()){
            rejectStale();return;
        }
        const QString needleForPage=*browsing?QString():query->text();
        const int page=item->data(Qt::UserRole).toInt();
        printrender::PagePreview preview;
        const bool cached=*browsing&&pageCache->get(page,&preview);
        if(!cached)preview=printrender::previewText(snapshot->value().path,page,QSize(1800,2520),needleForPage,match->isChecked());
        if(!snapshot->value().unchanged()){rejectStale();return;}
        if(!cached&&*browsing)pageCache->put(page,preview);
        const QString extracted=preview.text;
        if(!preview.error.isEmpty())status->setText(preview.error);
        else {canvas->setPage(std::move(preview));fitPage();
            scroll->verticalScrollBar()->setValue(0);scroll->horizontalScrollBar()->setValue(0);
            annotate->setEnabled(canvas->hasPage()&&!findQpdf().isEmpty());
            directText->setEnabled(canvas->hasPage()&&pdfedit::available());
            const bool imageReady=canvas->hasPage()&&pdfedit::available()&&!findQpdf().isEmpty();
            insertImage->setEnabled(imageReady);
            imageToggle->setToolTip(imageReady?tr("Hiện nhóm chèn, thay, chỉnh và xóa ảnh"):
                tr("Chỉnh ảnh cần trang PDF đã tải, PDFium Edit và qpdf."));
            moveImage->setEnabled(insertImage->isEnabled());replaceImage->setEnabled(insertImage->isEnabled());deleteImage->setEnabled(insertImage->isEnabled());addText->setEnabled(annotate->isEnabled());}
        text->setPlainText(extracted.normalized(QString::NormalizationForm_C));
        const auto needle=needleForPage.trimmed().normalized(QString::NormalizationForm_C);
        const auto offsets=printrender::highlightOffsets(text->toPlainText(),needle,match->isChecked());
        QList<QTextEdit::ExtraSelection> highlights;
        for(auto pos:offsets){
            if(pos+needle.size()>=text->document()->characterCount())continue;
            QTextEdit::ExtraSelection hit;
            hit.cursor=QTextCursor(text->document());
            hit.cursor.setPosition(int(pos));
            hit.cursor.setPosition(int(pos+needle.size()),QTextCursor::KeepAnchor);
            hit.format.setBackground(QColor(255,224,130));
            hit.format.setForeground(QColor(25,25,25));
            highlights.append(hit);
        }
        text->setExtraSelections(highlights);
        if(!highlights.isEmpty()){text->setTextCursor(highlights.first().cursor);text->ensureCursorVisible();}
        else text->moveCursor(QTextCursor::Start);
        if(ram->pending()){
            if(!showRam(ram->history[ram->cursor])){
                // Do not display an unedited page as if its staged text
                // were applied. The journal is retained for Undo/Save.
                canvas->setPage({});
                status->setText(tr("Chưa render được bản nháp trang này. Chỉnh sửa vẫn được giữ trong RAM."));
            }else status->setText(tr("Trang %1 · %2 đối tượng đã sửa trong tài liệu, chưa lưu.").arg(page).arg(ram->history[ram->cursor].size()));
            syncSession();
        }
    });
    return w;
}

QWidget* PdfToolsDialog::buildNoteForm(){
    auto* w=new QWidget(this);auto* f=new QFormLayout(w);
    f->addRow(tr("PDF nguồn:"),fileRow(&m_noteFormFile,{}));
    auto* page=new QSpinBox(w);page->setRange(1,100000);
    auto* x=new QSpinBox(w);x->setRange(0,100);x->setValue(90);x->setSuffix("%");
    auto* y=new QSpinBox(w);y->setRange(0,100);y->setValue(10);y->setSuffix("%");
    auto* note=new QPlainTextEdit(w);note->setPlaceholderText(tr("Nội dung ghi chú tiếng Việt"));note->setMaximumHeight(100);
    f->addRow(tr("Trang"),page);f->addRow(tr("Vị trí ngang từ trái"),x);f->addRow(tr("Vị trí dọc từ trên"),y);f->addRow(tr("Ghi chú"),note);
    auto* add=new QPushButton(tr("Lưu chú thích PDF"),w);f->addRow(add);
    connect(add,&QPushButton::clicked,this,[=]{
        const QString src=m_noteFormFile->text();if(src.isEmpty())return;
        const auto dest=pickDest(this,src,tr("Chú thích"));if(dest.isEmpty())return;
        const int p=page->value(),xx=x->value(),yy=y->value();const auto content=note->toPlainText();
        showResult(runWithPasswords({src},[=]{return addTextNote(inputFor(src),p,xx,yy,content,dest);}),tr("Chú thích PDF"));
    });
    auto* fields=new QComboBox(w);auto* value=new QLineEdit(w);value->setMaxLength(500);
    auto* scan=new QPushButton(tr("Đọc trường form"),w);f->addRow(scan);f->addRow(tr("Trường"),fields);f->addRow(tr("Giá trị mới"),value);
    auto* fill=new QPushButton(tr("Lưu form PDF"),w);fill->setEnabled(false);f->addRow(fill);
    auto* status=new QLabel(tr("Chú thích thật; điền form chữ một dòng có dấu tiếng Việt. Chưa hỗ trợ XFA, chữ ký, PDF mã hóa. Xuất bản sao mới."),w);status->setWordWrap(true);f->addRow(status);
    const auto formIdentity=std::make_shared<QByteArray>();
    connect(m_noteFormFile,&QLineEdit::textChanged,w,[=]{formIdentity->clear();fields->clear();value->clear();fill->setEnabled(false);});
    connect(fields,&QComboBox::currentIndexChanged,w,[=](int i){value->setText(i>=0?fields->itemData(i).toString():QString());});
    connect(scan,&QPushButton::clicked,this,[=]{
        formIdentity->clear();fields->clear();fill->setEnabled(false);
        const auto src=m_noteFormFile->text();if(src.isEmpty())return;
        const auto result=textFormFields(inputFor(src));
        if(!result.ok){QMessageBox::warning(this,tr("Form PDF"),result.error);return;}
        if(m_noteFormFile->text()!=src||result.sourceSha256.size()!=32)return;
        *formIdentity=result.sourceSha256;
        for(int i=0;i<result.names.size();++i)fields->addItem(result.names.at(i),result.values.at(i));
        fill->setEnabled(fields->count()>0);
    });
    connect(fill,&QPushButton::clicked,this,[=]{
        const auto src=m_noteFormFile->text(),name=fields->currentText(),v=value->text();
        const QByteArray identity=*formIdentity;
        if(src.isEmpty()||name.isEmpty()||identity.size()!=32)return;
        const auto stale=[&]{return m_noteFormFile->text()!=src||*formIdentity!=identity||fingerprint(src)!=identity;};
        const auto reject=[&]{formIdentity->clear();fill->setEnabled(false);
            QMessageBox::warning(this,tr("Form PDF"),tr("PDF nguồn đã thay đổi. Hãy đọc lại trường form trước khi lưu."));};
        if(stale()){reject();return;}
        const auto dest=pickDest(this,src,tr("Điền form"));if(dest.isEmpty())return;
        if(stale()){reject();return;}
        const auto result=runWithPasswords({src},[=]{return fillTextField(inputFor(src),name,v,dest,identity);});
        if(!result.ok&&stale()){formIdentity->clear();fill->setEnabled(false);}
        showResult(result,tr("Form PDF"));
    });
    return w;
}
