// SPDX-License-Identifier: MPL-2.0
#define LOK_USE_UNSTABLE_API
#include <algorithm>
#include "DocumentTab.h"
#include "shell/PanelMotion.h"
#include <QJsonDocument>
#include <QJsonObject>
#include "SavePathPolicy.h"
#include "print/PrintDialog.h"
#include "print/PrintRender.h"
#include "pdf/PdfToolsDialog.h"
#include <QPixmap>
#include <QTemporaryDir>
#include <QThread>
#include <memory>

#include "EngineHost.h"
#include "Theme.h"
#include "ui/Icons.h"
#include "TileView.h"
#include "DataAssistWidgets.h"
#include "tools/dataassist/ExcelBridge.h"
#include <QScrollArea>
#include <QComboBox>
#include <QSignalBlocker>
#include <QCheckBox>
#include <QSet>
#include "ppt/PptIntentContext.h"
#include "shell/SelectionContext.h"
#include "shell/InspectorLayout.h"
#include "tools/dataassist/FormulaCatalog.h"
#include <QSplitter>
#include <QTabWidget>
#include "ppt/SlideThumbs.h"
#include <QElapsedTimer>
#include "ppt/PptEffectVerification.h"
#include "ppt/AnimationPaneModel.h"
#include "ppt/PptTransition.h"
#include "tools/filetools/ZipLite.h"
#include <QDateTime>
#include "ppt/PptActions.h"
#include "recovery/RecoveryStore.h"

#include <LibreOfficeKit/LibreOfficeKitEnums.h>

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QPainter>
#include <QFontMetrics>
#include <QColor>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <functional>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QTabBar>
#include <QTimer>
#include <QScrollBar>
#include <limits>
#include <QVBoxLayout>
#include <QEasingCurve>
#include <QVariantAnimation>
#include <QRegularExpression>
#include <QFile>
#include <QStandardPaths>
#include <QInputDialog>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QShortcut>
#include <QKeySequence>
#include "word/WordCommands.h"
#include "word/WordActions.h"
#include "templates/TemplateLibrary.h"

using dung::DocKind;

namespace {
// Responsive timeline row. The horizontal scale is shared within each
// click group; never display an invented start time for unknown metadata.
// Visual drag only: never let QListWidget move or clone source rows.
// Apply a validated package update after the drag has finished.
class AnimationReorderList final:public QListWidget {
public:
    explicit AnimationReorderList(QWidget* parent):QListWidget(parent){
        setDragDropMode(QAbstractItemView::DragDrop);
        setDefaultDropAction(Qt::MoveAction);setDropIndicatorShown(false);
    }
    std::function<bool()> canReorder;
    std::function<void(int)> reorder;
    std::function<bool()> canResize;
    std::function<void(int)> resizeDuration,shiftDelay;
protected:
    void mousePressEvent(QMouseEvent* event)override{
        const auto pos=event->position().toPoint();
        auto* row=itemAt(pos);
        if(event->button()==Qt::LeftButton&&row&&row==currentItem()&&canResize&&canResize()){
            const auto rect=visualItemRect(row);
            const int scale=qMax(1,row->data(Qt::UserRole+25).toInt());
            const int end=row->data(Qt::UserRole+24).toInt(),start=row->data(Qt::UserRole+23).toInt();
            const int track=qMax(1,rect.width()-16);
            const int edge=qMin(rect.right()-7,rect.left()+8+qRound(qreal(track)*end/scale));
            const int left=rect.left()+8+qRound(qreal(track)*start/scale);
            const bool resize=row->data(Qt::UserRole+12).toBool()&&qAbs(pos.x()-edge)<=8;
            const bool shift=pos.x()>=left-4&&pos.x()<=edge+4;
            if(pos.y()>=rect.top()+58&&pos.y()<=rect.top()+78&&(resize||shift)){
                m_resizeSource=QPersistentModelIndex(currentIndex());m_resizeX=pos.x();m_shiftDelay=!resize;m_resizing=true;
                m_resizeBase=row->data(Qt::UserRole+(resize?11:10)).toInt();m_resizeScale=scale;m_resizeWidth=track;
                m_resizeFactor=resize?qMax(1,row->data(Qt::UserRole+13).toInt())*(row->data(Qt::UserRole+14).toBool()?2:1):1;
                viewport()->setCursor(Qt::SizeHorCursor);event->accept();return;
            }
        }
        QListWidget::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event)override{
        if(m_resizing){
            if(m_resizeSource.isValid()&&QPersistentModelIndex(currentIndex())==m_resizeSource&&resizeDuration&&(event->buttons()&Qt::LeftButton)){
                const qreal delta=qreal(event->position().x()-m_resizeX)*m_resizeScale/(m_resizeWidth*m_resizeFactor);
                const int snap=event->modifiers().testFlag(Qt::AltModifier)?1:50;
                const int value=qBound(m_shiftDelay?0:100,m_resizeBase+qRound(delta/snap)*snap,m_shiftDelay?30000:10000);
                if(m_shiftDelay){if(shiftDelay)shiftDelay(value);}else resizeDuration(value);
            }
            event->accept();return;
        }
        QListWidget::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event)override{
        if(m_resizing){
            m_resizing=false;m_resizeSource=QPersistentModelIndex();viewport()->unsetCursor();event->accept();return;
        }
        viewport()->unsetCursor();QListWidget::mouseReleaseEvent(event);
    }
    void startDrag(Qt::DropActions)override{
        if(!canReorder||!canReorder()||!currentIndex().isValid())return;
        m_source=QPersistentModelIndex(currentIndex());m_destination=QPersistentModelIndex();
        m_marker=-1;
        const QPointer<AnimationReorderList> safe(this);
        auto* drag=new QDrag(this);
        auto* mime=new QMimeData;mime->setData(QStringLiteral("application/x-dung-animation-row"),QByteArray("1"));
        drag->setMimeData(mime);
        const auto action=drag->exec(Qt::MoveAction);
        if(!safe)return;
        const int from=m_source.isValid()?m_source.row():-1;
        const int to=m_destination.isValid()?m_destination.row():-1;
        m_source=QPersistentModelIndex();m_destination=QPersistentModelIndex();m_marker=-1;viewport()->update();
        if(action==Qt::MoveAction&&from>=0&&to>=0&&from!=to&&currentRow()==from&&canReorder&&canReorder()&&reorder){
            const auto callback=reorder;callback(to-from);
        }
    }
    void dragEnterEvent(QDragEnterEvent* event)override{
        if(accepts(event)){event->setDropAction(Qt::MoveAction);event->accept();}
        else event->ignore();
    }
    void dragMoveEvent(QDragMoveEvent* event)override{
        if(!accepts(event)){event->ignore();return;}
        const auto pos=event->position().toPoint();
        if(pos.y()<16)verticalScrollBar()->setValue(verticalScrollBar()->value()-1);
        else if(pos.y()>viewport()->height()-16)verticalScrollBar()->setValue(verticalScrollBar()->value()+1);
        const auto index=indexAt(pos);
        m_marker=index.isValid()?index.row():-1;viewport()->update();
        if(index.isValid()){event->setDropAction(Qt::MoveAction);event->accept();}
        else event->ignore();
    }
    void dragLeaveEvent(QDragLeaveEvent* event)override{
        m_marker=-1;viewport()->update();event->accept();
    }
    void dropEvent(QDropEvent* event)override{
        const auto index=indexAt(event->position().toPoint());
        if(accepts(event)&&index.isValid()&&QPersistentModelIndex(currentIndex())==m_source){
            m_destination=QPersistentModelIndex(index);event->setDropAction(Qt::MoveAction);event->accept();
        }else event->ignore();
        m_marker=-1;viewport()->update();
    }
    void paintEvent(QPaintEvent* event)override{
        QListWidget::paintEvent(event);
        if(m_marker<0||m_marker>=count())return;
        QPainter painter(viewport());painter.setPen(QPen(QColor("#2563EB"),2));
        const QRect r=visualItemRect(item(m_marker)).adjusted(1,1,-1,-1);
        painter.drawRect(r);
    }
private:
    bool accepts(const QDropEvent* event)const{
        return event->source()==this&&m_source.isValid()&&event->mimeData()->hasFormat(QStringLiteral("application/x-dung-animation-row"));
    }
    QPersistentModelIndex m_source,m_destination,m_resizeSource;
    int m_marker=-1,m_resizeX=0,m_resizeBase=0,m_resizeScale=1,m_resizeWidth=1,m_resizeFactor=1;
    bool m_shiftDelay=false,m_resizing=false;
};
class AnimationTimelineRow final:public QWidget {
public:
    AnimationTimelineRow(QString label,QString target,QString details,int start,int end,int scale,bool exit,QWidget* parent=nullptr)
        :QWidget(parent),m_label(std::move(label)),m_target(std::move(target)),m_details(std::move(details)),m_start(start),m_end(end),m_scale(qMax(1,scale)),m_exit(exit){
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAccessibleName(m_label+QStringLiteral(" · ")+m_target+QStringLiteral(" · ")+m_details);
    }
    void setSequenceDraft(int start,int end,int scale,bool draft){
        scale=qMax(1,scale);
        if(m_start==start&&m_end==end&&m_scale==scale&&m_draft==draft)return;
        m_start=start;m_end=end;m_scale=scale;m_draft=draft;update();
    }
    void setNativeTiming(int start,int duration,int scale,bool draft){
        m_start=start;m_end=start+duration;m_scale=qMax(1,scale);m_draft=draft;
        m_details=QObject::tr("%1–%2 s · %3").arg(start/1000.0,0,'f',2)
            .arg(m_end/1000.0,0,'f',2).arg(draft?QObject::tr("Chưa áp dụng"):QObject::tr("Tự chạy"));
        setProperty("nativePreviewStart",start);setProperty("nativePreviewDuration",duration);
        setProperty("nativePreviewScale",m_scale);setProperty("nativePreviewDraft",draft);
        setAccessibleName(m_label+QStringLiteral(" · ")+m_target+QStringLiteral(" · ")+m_details);
        setToolTip(accessibleName());update();
    }
protected:
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const int w=qMax(1,width()-16);
        const QColor foreground=palette().color(QPalette::Text);
        p.setPen(foreground);auto f=p.font();f.setBold(true);p.setFont(f);
        p.drawText(QRect(8,3,w,19),Qt::AlignLeft|Qt::AlignVCenter,QFontMetrics(f).elidedText(m_label,Qt::ElideRight,w));
        f.setBold(false);f.setPointSizeF(qMax(8.0,f.pointSizeF()-1));p.setFont(f);
        p.setPen(palette().color(QPalette::Text));
        p.drawText(QRect(8,23,w,18),Qt::AlignLeft|Qt::AlignVCenter,QFontMetrics(f).elidedText(m_target,Qt::ElideRight,w));
        p.drawText(QRect(8,42,w,18),Qt::AlignLeft|Qt::AlignVCenter,QFontMetrics(f).elidedText(m_details,Qt::ElideRight,w));
        if(m_start<0||m_end<m_start)return;
        const QRectF track(8,64,w,8);
        p.setPen(Qt::NoPen);p.setBrush(QColor("#E2E8F0"));p.drawRoundedRect(track,4,4);
        const qreal x=track.left()+track.width()*m_start/m_scale;
        const qreal end=track.left()+track.width()*m_end/m_scale;
        const qreal left=qMin(x,track.right()-3);
        p.setBrush(m_draft?QColor("#B7791F"):m_exit?QColor("#C65B36"):QColor("#15836D"));
        p.drawRoundedRect(QRectF(left,64,qMin(track.right()-left,qMax(qreal(3),end-left)),8),4,4);
    }
private:
    QString m_label,m_target,m_details;
    int m_start,m_end,m_scale;
    bool m_exit;
    bool m_draft=false;
};
static void refreshNativeTimelinePreview(QListWidget* list,int part){
    if(!list)return;
    auto value=[](const QListWidgetItem* item,int originalRole,int draftRole){
        return item->data(draftRole).isValid()?item->data(draftRole).toInt():item->data(originalRole).toInt();
    };
    int scale=1000;
    for(int i=0;i<list->count();++i){
        const auto* item=list->item(i);
        if(!item->data(Qt::UserRole).toUInt()||item->data(Qt::UserRole+1).toInt()!=part)continue;
        scale=qMax(scale,value(item,Qt::UserRole+2,Qt::UserRole+5)+value(item,Qt::UserRole+3,Qt::UserRole+6));
    }
    for(int i=0;i<list->count();++i){
        auto* item=list->item(i);
        if(!item->data(Qt::UserRole).toUInt()||item->data(Qt::UserRole+1).toInt()!=part)continue;
        auto* row=dynamic_cast<AnimationTimelineRow*>(list->itemWidget(item));if(!row)continue;
        const int start=value(item,Qt::UserRole+2,Qt::UserRole+5),duration=value(item,Qt::UserRole+3,Qt::UserRole+6);
        row->setNativeTiming(start,duration,scale,start!=item->data(Qt::UserRole+2).toInt()||duration!=item->data(Qt::UserRole+3).toInt());
        item->setToolTip(row->accessibleName());
    }
}
// Panel target state is independent of visibility. Keep the engine canvas stable
// and make repeated toggle clicks resolve immediately.
bool panelExpanded(QWidget* panel) {
    return panel && panel->property("panelExpanded").toBool();
}
void initCollapsed(QWidget* panel) {
    panel->setProperty("panelExpanded", false);
    panel->setFixedWidth(0);
    panel->hide();
}
void slidePanel(QWidget* panel, bool open, int fullWidth, QPushButton* handle,
                bool left, const QString& label) {
    if (!panel) return;
    panel->setProperty("panelExpanded", open);
    if (handle) {
        handle->setChecked(open);
        QString clean=label;clean.replace(QLatin1Char('\n'),QLatin1Char(' '));
        handle->setText(clean);
        handle->setToolTip(open ? QObject::tr("Thu gọn bảng %1").arg(clean) : QObject::tr("Mở bảng %1").arg(clean));
    }
    shell::revealPanel(panel,open,left,[=]{
        if(open){panel->setFixedWidth(fullWidth);panel->show();}
        else{panel->hide();panel->setFixedWidth(0);}
    });
}
QPushButton* panelHandle(QWidget* rail, bool left, const QString& label, const QString& name) {
    auto* button = new QPushButton(rail);
    button->setObjectName(name);
    Q_UNUSED(left);
    QString clean=label;clean.replace(QLatin1Char('\n'),QLatin1Char(' '));
    button->setText(clean);
    const bool templates=name==QLatin1String("TemplatePanelHandle");
    const bool design=name==QLatin1String("PptDesignPanelHandle");
    button->setIcon(dung::ui::icon(templates?QStringLiteral("template"):design?QStringLiteral("shape"):QStringLiteral("sum"),theme::kBlueDark));
    button->setIconSize(QSize(17,17));
    button->setAccessibleName(QObject::tr("Mở hoặc ẩn bảng %1").arg(clean));
    button->setToolTip(button->accessibleName());
    button->setCheckable(true);
    button->setFixedHeight(31);
    button->setMinimumWidth(templates?86:110);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::TabFocus);
    button->setStyleSheet(QStringLiteral(R"(
QPushButton { background:white; color:#2864BA; border:1px solid #DCE5F2; border-radius:6px; font-weight:600; padding:4px 10px; text-align:left; }
QPushButton:hover, QPushButton:focus { background:#DCE9FF; border-color:#2864BA; }
QPushButton:checked { background:#DCE9FF; color:#174581; border-color:#2864BA; }
)"));
    return button;
}
} // namespace


QStringList DocumentTab::documentFontFamilies(bool refresh) {
    if (!m_doc || m_doc->readOnly() || m_doc->kind()==dung::DocKind::Drawing) return {};
    if (!refresh && !m_documentFonts.isEmpty()) return m_documentFonts;
    const auto raw=m_doc->commandValues(".uno:CharFontName");
    const auto json=QJsonDocument::fromJson(QByteArray::fromStdString(raw));
    const auto values=json.object().value(QStringLiteral("commandValues")).toObject();
    QStringList names;
    for(auto it=values.begin();it!=values.end();++it)
        if(!it.key().trimmed().isEmpty() && it.value().isArray()) names.append(it.key());
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    // Do not silently reuse an inventory after an explicit failed refresh.
    m_documentFonts=names;
    return m_documentFonts;
}

DocumentTab::DocumentTab(std::unique_ptr<dung::Document> doc, QWidget* parent)
    : QWidget(parent), m_doc(std::move(doc)) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // PDFium is the actual editor for PDF documents. Do not construct a
    // hidden LibreOffice tile canvas, legacy controls, or event sink when
    // the native reader can open the source. Keep the existing document
    // handle for shell metadata until native-only document opening is ready.
    if(m_doc->kind()==DocKind::Drawing&&m_doc->readOnly()&&!m_doc->isNew()){
        const auto path=fromPath(m_doc->originalPath());
        if(path.endsWith(QLatin1String(".pdf"),Qt::CaseInsensitive)){
            m_pdfReader=PdfToolsDialog::createEmbeddedReader(this,path);
            if(m_pdfReader){
                v->addWidget(m_pdfReader,1);
                m_pdfReader->setDestinationCheck([this](const QString& p){return checkSaveConflict(p);});
                connect(m_pdfReader,&PdfToolsDialog::readerChanged,this,[this]{emit titleChanged();emit statusChanged();});
                connect(m_pdfReader,&PdfToolsDialog::readerSaved,this,[this](const QString& p){
                    m_savedPath=p;emit savedTo(p);emit titleChanged();emit statusChanged();
                });
                QTimer::singleShot(0,this,[this]{focusEditor();});
                return;
            }
        }
    }

    // ---- Băng cảnh báo (chỉ đọc / định dạng có rủi ro) ----
    if (m_doc->readOnly()) {
        auto* banner = new QFrame(this);
        banner->setObjectName(QStringLiteral("Banner"));
        auto* bh = new QHBoxLayout(banner);
        bh->setContentsMargins(12, 6, 12, 6);
        QString text;
        text = tr("CHỈ ĐỌC");
        auto* lbl = new QLabel(text.trimmed(), banner);
        lbl->setObjectName(QStringLiteral("BannerText"));
        lbl->setWordWrap(true);
        QString details;for(const auto& warning:m_doc->warnings())details+=qs(warning)+QLatin1Char('\n');
        lbl->setToolTip(details.trimmed());
        bh->addWidget(lbl, 1);
        if (m_doc->readOnly() && m_doc->kind() != DocKind::Drawing) {
            auto* btn = new QPushButton(tr("Lưu thành bản có thể chỉnh sửa…"), banner);
            connect(btn, &QPushButton::clicked, this, [this] { saveAs(); });
            bh->addWidget(btn);
        }
        v->addWidget(banner);
    }

    if (m_doc->kind() == DocKind::Drawing && !m_doc->readOnly()) {
        auto* bar = new QWidget(this);
        auto* layout = new QHBoxLayout(bar); layout->setContentsMargins(12,6,12,6);
        auto* info = new QLabel(tr("Chỉnh trực tiếp trên trang: nhấp đúp vào chữ mà engine nhận diện; dùng Hộp chữ để thêm chữ mới. Ctrl+Z để hoàn tác. Lưu ODG hoặc xuất PDF mới."),bar);
        info->setWordWrap(true); layout->addWidget(info,1);
        m_pdfCompareButton = new QPushButton(tr("Đối chiếu PDF gốc"),bar);
        m_pdfCompareButton->setCheckable(true); m_pdfCompareButton->hide();
        m_pdfCompareButton->setToolTip(tr("Hiện trang gốc cạnh bản chỉnh sửa trực tiếp"));
        layout->addWidget(m_pdfCompareButton);
        bar->setStyleSheet(QStringLiteral("QWidget{background:#F4F8FF;} QLabel{color:#40577D;} QPushButton{background:white;border:1px solid #DCE5F2;border-radius:6px;padding:7px;} QPushButton:checked{background:#2864BA;color:white;}"));
        v->addWidget(bar);
    }

    // ---- Thanh công thức (Excel) ----
    if (m_doc->kind() == DocKind::Spreadsheet) {
        auto* fb = new QWidget(this);
        fb->setObjectName(QStringLiteral("FormulaBar"));
        fb->setAttribute(Qt::WA_StyledBackground, true);
        auto* fh = new QHBoxLayout(fb);
        fh->setContentsMargins(8, 4, 8, 4);
        m_nameBox = new QLineEdit(fb);
        m_nameBox->setFixedWidth(90);
        m_nameBox->setAccessibleName(tr("Địa chỉ ô hoặc vùng Excel"));
        m_nameBox->setToolTip(tr("Nhập ô hoặc vùng trong sheet hiện tại (B12, A1:C5), rồi Enter"));
        auto* fx = new QLabel(QStringLiteral("ƒx"), fb);
        fx->setToolTip(tr("Thanh công thức"));
        fx->setObjectName(QStringLiteral("Fx"));
        m_formula = new QLineEdit(fb);
        m_formula->setAccessibleName(tr("Thanh công thức Excel"));
        m_formula->setPlaceholderText(tr("Nội dung hoặc công thức của ô"));
        m_formula->setToolTip(tr("Sửa nội dung một ô; Enter hoặc rời ô nhập để xác nhận, Esc để huỷ. Nếu vị trí đã thay đổi, nội dung sẽ không bị ghi sang ô khác."));
        m_formula->setReadOnly(m_doc->readOnly());
        fh->addWidget(m_nameBox);
        fh->addWidget(fx);
        fh->addWidget(m_formula, 1);
        auto* nativeGrid=new QPushButton(tr("Xem nhanh"),fb);
        nativeGrid->setObjectName(QStringLiteral("ExcelNativeGrid"));
        nativeGrid->setToolTip(tr("Đọc XLSX trực tiếp bằng lưới native; chỉ đọc bản đã lưu, chưa tính lại công thức."));
        fh->addWidget(nativeGrid);
        connect(nativeGrid,&QPushButton::clicked,this,[this]{excelAction(QStringLiteral("xl:nativeGrid"));});
        v->addWidget(fb);
        connect(m_nameBox, &QLineEdit::returnPressed, this, [this] {
            if (!m_doc || !m_view) return;
            const auto addr=dataassist::bridgeRangeAddress(ss(m_nameBox->text()));
            if (addr.empty()) {
                m_nameBox->setText(qs(m_doc->lastPayload(LOK_CALLBACK_CELL_ADDRESS)));
                QMessageBox::warning(this,tr("Địa chỉ ô"),tr("Nhập địa chỉ hợp lệ trong sheet hiện tại, ví dụ B12 hoặc A1:C5."));
                m_nameBox->setFocus();
                m_nameBox->selectAll();
                return;
            }
            m_doc->command(".uno:GoToCell", dung::Document::stringArg("ToPoint",addr));
            m_view->setFocus();
        });
        // Bind an edit to its initial cell and sheet, not the selection that
        // happens to be current when the user eventually presses Enter.
        struct FormulaEdit {
            bool active = false;
            int part = -1;
            std::string sheet, cell;
        };
        auto edit = std::make_shared<FormulaEdit>();
        connect(m_formula, &QLineEdit::textEdited, this, [this, edit](const QString&) {
            if (edit->active || !m_doc || !m_view || m_doc->readOnly()) return;
            m_doc->waitInputIdle();
            edit->active = true;
            edit->part = m_doc->currentPart();
            edit->sheet = m_doc->partName(edit->part);
            edit->cell = dataassist::bridgeConfirmedCell(ss(m_view->selectedCellRange()),
                m_doc->lastPayload(LOK_CALLBACK_CELL_ADDRESS));
        });
        auto commitFormula = [this, edit](bool focusView) {
            if (!m_doc || !m_view || m_doc->readOnly())return;
            if(!edit->active){if(focusView)m_view->setFocus();return;}
            const QString draft=m_formula->text();
            // Clear before invoking a modal dialog or changing focus to avoid double commits.
            edit->active=false;
            m_doc->waitInputIdle();
            const auto cell=dataassist::bridgeConfirmedCell(ss(m_view->selectedCellRange()),
                m_doc->lastPayload(LOK_CALLBACK_CELL_ADDRESS));
            if (edit->cell.empty() || cell!=edit->cell || m_doc->currentPart()!=edit->part ||
                m_doc->partName(edit->part)!=edit->sheet) {
                m_formula->setText(qs(m_doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)));
                QMessageBox box(QMessageBox::Warning,tr("Thanh công thức"),
                    tr("Không xác minh được ô ban đầu. Chưa ghi dữ liệu vào ô khác. Bạn có thể sao chép nội dung vừa nhập trong phần Chi tiết."),
                    QMessageBox::Ok,this);
                box.setDetailedText(draft);
                box.exec();
                return;
            }
            m_doc->command(".uno:EnterString", dung::Document::stringArg("StringName",ss(draft)));
            m_doc->waitInputIdle();
            if(focusView) m_view->setFocus();
        };
        connect(m_formula,&QLineEdit::editingFinished,this,[commitFormula]{commitFormula(false);});
        connect(m_formula,&QLineEdit::returnPressed,this,[commitFormula]{commitFormula(true);});
        auto* cancelFormula=new QShortcut(QKeySequence(Qt::Key_Escape),m_formula);
        cancelFormula->setContext(Qt::WidgetShortcut);
        connect(cancelFormula,&QShortcut::activated,this,[this,edit]{
            edit->active=false;
            m_formula->setText(qs(m_doc->lastPayload(LOK_CALLBACK_CELL_FORMULA)));
            if(m_view)m_view->setFocus();
        });
    }

    // Compact horizontal panel controls above the canvas, no side rails.
    auto* panelBar=new QWidget(this);
    panelBar->setObjectName(QStringLiteral("DocumentPanelBar"));
    auto* panelActions=new QHBoxLayout(panelBar);panelActions->setContentsMargins(9,4,9,4);panelActions->setSpacing(6);
    panelBar->setStyleSheet(QStringLiteral("QWidget#DocumentPanelBar{background:#F4F8FF;}"));
    v->addWidget(panelBar);
    // ---- Vùng tài liệu (+ danh sách trang chiếu bên trái cho PowerPoint/PDF) ----
    auto* middle = new QHBoxLayout;
    middle->setSpacing(0);
    // Kho mẫu theo loại tài liệu. Chỉ đọc danh mục khi mở; không thay nội dung tài liệu hiện tại.
    const QString ext = m_doc->kind() == DocKind::Text ? QStringLiteral("docx")
                      : m_doc->kind() == DocKind::Spreadsheet ? QStringLiteral("xlsx")
                      : m_doc->kind() == DocKind::Presentation ? QStringLiteral("pptx")
                      : QString();
    if (!ext.isEmpty()) {
        auto* templates = new QWidget(this);
        templates->setObjectName(QStringLiteral("DocumentTemplates"));
        templates->setAttribute(Qt::WA_StyledBackground, true);
        templates->setFixedWidth(228);
        templates->setStyleSheet(QStringLiteral(R"(
QWidget#DocumentTemplates { background:#FBFCFF; border-right:1px solid #DCE5F2; }
QWidget#DocumentTemplates QListWidget { background:white; border:1px solid #DCE5F2; border-radius:8px; }
QWidget#DocumentTemplates QListWidget::item { padding:7px; }
QWidget#DocumentTemplates QListWidget::item:selected { background:#E8F0FF; color:#17294D; }
QWidget#DocumentTemplates QPushButton { background:#2864BA; color:white; border:none; border-radius:8px; padding:8px; font-weight:600; }
QWidget#DocumentTemplates QPushButton:disabled { background:#E8EDF5; color:#6B7A99; }
)"));
        auto* tv = new QVBoxLayout(templates);
        tv->setContentsMargins(10, 10, 10, 10);
        auto* title = new QLabel(tr("Mẫu %1").arg(ext.toUpper()), templates);
        title->setObjectName(QStringLiteral("SectionTitle"));
        tv->addWidget(title);
        auto* search = new QLineEdit(templates);
        search->setPlaceholderText(tr("Tìm mẫu…"));
        tv->addWidget(search);
        auto* list = new QListWidget(templates);
        list->setWordWrap(true);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        tv->addWidget(list, 1);
        auto* hint = new QLabel(tr("Mở mẫu để chỉnh sửa ngay. Khi lưu, chọn tệp mới; không ghi đè mẫu."), templates);
        hint->setWordWrap(true);
        hint->setObjectName(QStringLiteral("SectionNote"));
        const bool presentation=ext==QLatin1String("pptx");
        auto* sourceNote=new QLabel(presentation
            ?tr("Chọn mẫu rồi tạo bản làm việc riêng. Bạn có thể đổi nội dung, màu và hình ảnh trong slide.")
            :tr("Mẫu có thể thay đổi theo thời gian. <a href='https://csdl.dichvucong.gov.vn/'>Tra cứu mẫu hiện hành</a> tại cơ quan nhà nước."),templates);
        sourceNote->setWordWrap(true);sourceNote->setOpenExternalLinks(!presentation);
        sourceNote->setTextFormat(presentation?Qt::PlainText:Qt::RichText);
        tv->addWidget(hint);tv->addWidget(sourceNote);
        auto* use = new QPushButton(tr("Mở mẫu"), templates);
        use->setEnabled(false);
        tv->addWidget(use);
        auto reload = [=] {
            list->clear();
            const auto lib = tpl::installed();
            if (lib.valid) {
                const QString root = QFileInfo(lib.root).canonicalFilePath();
                if (!root.isEmpty()) for (const auto& e : tpl::entries(lib)) {
                    const QFileInfo fi(QDir(lib.root).filePath(e.relPath));
                    if (fi.suffix().compare(ext, Qt::CaseInsensitive) != 0 || !fi.isFile()) continue;
                    const QString path = fi.canonicalFilePath();
                    if (!path.startsWith(root + QLatin1Char('/'))) continue;
                    QString title = fi.completeBaseName();
                    title.remove(QRegularExpression(QStringLiteral("^\\d+[_ ]*")));
                    title.replace(QLatin1Char('_'), QLatin1Char(' '));
                    if (!title.contains(search->text().trimmed(), Qt::CaseInsensitive) &&
                        !e.relPath.contains(search->text().trimmed(), Qt::CaseInsensitive)) continue;
                    auto* item = new QListWidgetItem(title, list);
                    item->setData(Qt::UserRole, e.relPath);
                    item->setToolTip(e.relPath + QStringLiteral(" · ") + e.status);
                }
            }
            hint->setText(list->count() ? tr("%1 mẫu tham khảo · mở và sửa ngay").arg(list->count())
                                        : tr("Không có mẫu phù hợp. Kiểm tra gói mẫu tại Kho mẫu."));
        };
        auto create = [=] {
            auto* item = list->currentItem();
            if (!item) return;
            // Đọc lại gói đang cài: không sử dụng đường dẫn cũ sau khi cập nhật thư viện.
            const auto lib = tpl::installed();
            const QString rel = item->data(Qt::UserRole).toString();
            const QString root = QFileInfo(lib.root).canonicalFilePath();
            const QFileInfo fi(QDir(lib.root).filePath(rel));
            const QString src = fi.canonicalFilePath();
            if (!lib.valid || root.isEmpty() || !src.startsWith(root + QLatin1Char('/')) ||
                !fi.isFile() || fi.suffix().compare(ext, Qt::CaseInsensitive) != 0) {
                QMessageBox::warning(this, tr("Kho mẫu"), tr("Mẫu không còn hợp lệ. Hãy mở lại danh sách."));
                reload(); return;
            }
            const auto listed=tpl::listedTemplatePath(lib,rel);
            if(listed.isEmpty()){reload();return;}
            emit templateCopyRequested(listed);
        };
        connect(search, &QLineEdit::textChanged, this, reload);
        connect(list, &QListWidget::currentItemChanged, this, [=](QListWidgetItem* item, QListWidgetItem*) {
            use->setEnabled(item != nullptr);
        });
        connect(use, &QPushButton::clicked, this, create);
        connect(list, &QListWidget::itemDoubleClicked, this, create);
        middle->addWidget(templates);
        auto* toggle = panelHandle(panelBar, true, tr("Mẫu"), QStringLiteral("TemplatePanelHandle"));
        panelActions->addWidget(toggle);
        initCollapsed(templates);
        connect(toggle, &QPushButton::clicked, this, [=] {
            const bool open = !panelExpanded(templates);
            slidePanel(templates, open, 228, toggle, true, tr("Mẫu"));
            if (open) QTimer::singleShot(0,templates,[=]{if(panelExpanded(templates))reload();});
        });
    }
    if (m_doc->kind()==DocKind::Presentation && !m_doc->readOnly()) {
        auto* guide=new QLabel(tr("Thêm slide → Chèn nội dung → Hiệu ứng → Trình chiếu"),panelBar);
        guide->setObjectName(QStringLiteral("PptQuickStartHint"));
        guide->setStyleSheet(QStringLiteral("color:#80523E;font-size:11px;"));
        guide->setToolTip(tr("Chọn + Slide bên trái, chọn đối tượng trên slide rồi mở tab Hiệu ứng. Dùng Trình chiếu để xem kết quả."));
        panelActions->addWidget(guide);
    }
    panelActions->addStretch(1);
    if (ext.isEmpty())panelBar->hide();
    if (m_doc->kind() == DocKind::Presentation || m_doc->kind() == DocKind::Drawing) {
        m_slides = new QListWidget(this);
        m_slides->setFixedWidth(150);
        m_slides->setIconSize(QSize(128, 96));
        if (m_doc->kind()==DocKind::Presentation) {
            m_slides->setFixedWidth(144);
            m_slides->setViewMode(QListView::IconMode);
            m_slides->setFlow(QListView::TopToBottom);
            m_slides->setWrapping(false);
            m_slides->setMovement(QListView::Static);
            m_slides->setIconSize(QSize(108,80));
            m_slides->setGridSize(QSize(124,108));
            // Every navigator entry has the same fixed grid and icon size.
            // Avoid measuring every item independently for large decks.
            m_slides->setUniformItemSizes(true);
            m_slides->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            m_slideRefresh=new QTimer(this);
            m_slideRefresh->setSingleShot(true);
            m_slideRefresh->setInterval(250);
            connect(m_slideRefresh,&QTimer::timeout,this,[this]{
                if(m_pptNotes||m_pptMaster||m_pendingThumbnails.isEmpty())return;
                // Defer thumbnail work while typing or dragging; one slide per tick.
                if(!isVisible()||!m_slides->isVisible())return; // resumed when navigator/tab becomes visible
                // The editor remains visible behind a window-modal slideshow.
                // Never render its thumbnails while the player needs the same
                // engine and GUI thread for animation. Resume after dismissal.
                if(QApplication::activeModalWidget()){
                    m_slideRefresh->start(500);return;
                }
                if((m_view&&m_view->interactionActive())||!m_doc->inputIdleFor(400)) {
                    m_slideRefresh->start(400);
                    return;
                }
                const int current=m_slides->currentRow();
                int part=-1,best=std::numeric_limits<int>::max();
                // Prefer thumbnails currently in view; never render offscreen
                // slides in a burst just because a large presentation opened.
                for(const int candidate:m_pendingThumbnails){
                    auto* item=m_slides->item(candidate);if(!item)continue;
                    if(candidate!=current&&!m_slides->viewport()->rect().intersects(m_slides->visualItemRect(item)))continue;
                    const int distance=qAbs(candidate-current);
                    if(distance<best){best=distance;part=candidate;}
                }
                if(part<0)return;
                m_pendingThumbnails.remove(part);
                QElapsedTimer thumbClock;thumbClock.start();
                if(part>=0&&part<m_slides->count()&&part<m_doc->partCount()){
                    pptSetThumbnail(m_slides->item(part),m_doc.get(),part);
                    setProperty("pptThumbnailRenderCount",property("pptThumbnailRenderCount").toInt()+1);
                }
                const auto elapsed=thumbClock.elapsed();
                setProperty("pptThumbnailRenderMs",elapsed);
                // Expensive decks must leave more idle time between synchronous
                // engine calls; do not immediately queue the next expensive tile.
                if(!m_pendingThumbnails.isEmpty())
                    m_slideRefresh->start(int(qBound(qint64(180),qint64(elapsed*2),qint64(1200))));
            });
            connect(m_slides->verticalScrollBar(),&QScrollBar::valueChanged,this,[this](int){
                if(!m_slideRefresh||m_pendingThumbnails.isEmpty())return;
                // Scrolling must not bypass the adaptive delay after a costly
                // synchronous thumbnail render. Restart only after scrolling settles.
                const qint64 lastRenderMs=property("pptThumbnailRenderMs").toLongLong();
                const int delay=int(qBound(qint64(250),lastRenderMs*2,qint64(1200)));
                m_slideRefresh->start(delay);
            });
        }
        m_slides->setStyleSheet(QStringLiteral("QListWidget{background:#EEF2F7;border:none;border-right:1px solid #D9E1EC;}"
                                               "QListWidget::item{padding:10px;margin:4px;background:white;border-radius:6px;}"
                                               "QListWidget::item:selected{border:2px solid #1F5FBF;color:#1F5FBF;}"));
        if(m_doc->kind()==DocKind::Presentation){
            auto* navigator=new QWidget(this);
            navigator->setObjectName(QStringLiteral("PptSlideNavigator"));
            navigator->setFixedWidth(144);
            auto* navLayout=new QVBoxLayout(navigator);
            navLayout->setContentsMargins(0,0,0,0);navLayout->setSpacing(4);
            auto* header=new QWidget(navigator);
            auto* headerLayout=new QHBoxLayout(header);
            headerLayout->setContentsMargins(8,5,8,0);
            m_pptSlideCount=new QLabel(tr("Slide"),header);
            m_pptSlideCount->setStyleSheet(QStringLiteral("font-weight:600;color:#334155;"));
            headerLayout->addWidget(m_pptSlideCount,1);
            navLayout->addWidget(header);
            if(!m_doc->readOnly()){
                auto* quick=new QWidget(navigator);
                auto* quickLayout=new QHBoxLayout(quick);
                quickLayout->setContentsMargins(6,0,6,0);quickLayout->setSpacing(4);
                m_pptAddSlide=new QPushButton(tr("+ Slide"),quick);
                m_pptDuplicateSlide=new QPushButton(tr("Nhân bản"),quick);
                m_pptAddSlide->setObjectName(QStringLiteral("PptQuickAddSlide"));
                m_pptDuplicateSlide->setObjectName(QStringLiteral("PptQuickDuplicateSlide"));
                m_pptAddSlide->setToolTip(tr("Thêm slide sau slide đang chọn"));
                m_pptDuplicateSlide->setToolTip(tr("Nhân bản slide đang chọn"));
                for(auto* button:{m_pptAddSlide,m_pptDuplicateSlide}){
                    button->setFocusPolicy(Qt::NoFocus);
                    button->setMinimumHeight(28);
                    button->setStyleSheet(QStringLiteral("QPushButton{background:white;color:#A94728;border:1px solid #E9C7B9;border-radius:5px;padding:3px 4px;} QPushButton:hover{background:#FCEDE6;} QPushButton:disabled{color:#9CA3AF;border-color:#E5E7EB;}"));
                    quickLayout->addWidget(button,1);
                }
                auto command=[this](const QString& uno){
                    if(!m_doc||m_doc->readOnly()||m_pptNotes||m_pptMaster||m_rebuildingParts)return;
                    m_doc->waitInputIdle();
                    if(!m_slides||m_slides->currentRow()<0||m_slides->currentRow()!=m_doc->currentPart())return;
                    runCommand(uno);
                };
                connect(m_pptAddSlide,&QPushButton::clicked,this,[command]{command(QStringLiteral(".uno:InsertPage"));});
                connect(m_pptDuplicateSlide,&QPushButton::clicked,this,[command]{command(QStringLiteral(".uno:DuplicatePage"));});
                navLayout->addWidget(quick);
            }
            m_slides->setFixedWidth(144);
            m_slides->setAccessibleName(tr("Danh sách slide"));
            navLayout->addWidget(m_slides,1);
            middle->addWidget(navigator);
            auto* collapse=new QPushButton(QStringLiteral("‹"),this);
            collapse->setObjectName(QStringLiteral("PptNavigatorToggle"));
            collapse->setAccessibleName(tr("Thu gọn hoặc mở danh sách slide"));
            collapse->setToolTip(tr("Thu gọn danh sách slide"));
            collapse->setFixedSize(18,34);collapse->setCheckable(true);
            collapse->setFocusPolicy(Qt::NoFocus);
            middle->addWidget(collapse,0,Qt::AlignVCenter);
            // A single resize avoids many canvas layouts and tile requests.
            connect(collapse,&QPushButton::toggled,this,[this,navigator,collapse](bool closed){
                navigator->setVisible(!closed);
                collapse->setText(closed?QStringLiteral("›"):QStringLiteral("‹"));
                collapse->setToolTip(closed?tr("Mở danh sách slide"):tr("Thu gọn danh sách slide"));
                if(m_slideRefresh){
                    if(closed)m_slideRefresh->stop();
                    else if(isVisible()&&!m_pptNotes&&!m_pptMaster&&!m_pendingThumbnails.isEmpty())m_slideRefresh->start(int(qBound(qint64(250),property("pptThumbnailRenderMs").toLongLong()*2,qint64(1200))));
                }
                if(m_view)m_view->setFocus();
            });
        }else{
            middle->addWidget(m_slides);
            auto* collapse=new QPushButton(QStringLiteral("‹"),this);
            collapse->setObjectName(QStringLiteral("PdfNavigatorToggle"));
            collapse->setFixedSize(18,34);collapse->setCheckable(true);
            collapse->setAccessibleName(tr("Thu gọn hoặc mở danh sách trang"));
            collapse->setToolTip(tr("Thu gọn danh sách trang"));
            middle->addWidget(collapse,0,Qt::AlignVCenter);
            connect(collapse,&QPushButton::toggled,this,[this,collapse](bool closed){
                m_slides->setVisible(!closed);collapse->setText(closed?QStringLiteral("›"):QStringLiteral("‹"));
                collapse->setToolTip(closed?tr("Mở danh sách trang"):tr("Thu gọn danh sách trang"));
            });
        }
        connect(m_slides, &QListWidget::currentRowChanged, this, [this](int row) {
            if (m_rebuildingParts || row < 0 || row == m_doc->currentPart()) return;
            // Do not render the old thumbnail synchronously on a slide click.
            if(m_slideRefresh&&isVisible()&&!m_pendingThumbnails.isEmpty())m_slideRefresh->start(250);
            m_pptIntentGroup=-1;
            if(m_pptIntentRefresh)m_pptIntentRefresh->stop();
            m_doc->setPart(row);
            m_view->resetForPartChange();
            // Refresh even if the engine does not emit a new context event.
            if(m_pptIntentRefresh)m_pptIntentRefresh->start();
            refreshPdfComparison();
            scheduleAnimationPaneRefresh();
            emit statusChanged();
        });
    }
    m_view = new TileView(m_doc.get(), this);
    connect(m_view,&TileView::nativeGraphicTransformRequested,this,
        [this](int part,const QString& payload,int handle,int dx,int dy,int angle){
            if(m_pptNotes||m_pptMaster||m_rebuildingParts||!isVisible())return;
            applyNativeCanvasTransform(this,part,payload,handle,dx,dy,angle);
        },Qt::QueuedConnection);
    connect(m_view,&TileView::nativeTextEditRequested,this,[this](int part,const QString& payload){
        if(!isVisible()||m_pptNotes||m_pptMaster||m_rebuildingParts||m_doc->currentPart()!=part||
           QString::fromStdString(m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION))!=payload)return;
        if(!showNativeTextSelection())handlePptAction(this,QStringLiteral("ppt.nativeTextEdit"));
    },Qt::QueuedConnection);
    QSplitter* pptSplit=nullptr;
    QWidget* pptPaneHost=nullptr;
    QVBoxLayout* pptPanes=nullptr;
    if(m_doc->kind()==DocKind::Presentation){
        pptSplit=new QSplitter(Qt::Horizontal,this);
        pptSplit->setObjectName(QStringLiteral("PptInspectorSplitter"));
        pptSplit->setHandleWidth(5);
        pptSplit->setOpaqueResize(false);
        pptSplit->setChildrenCollapsible(false);
        pptSplit->addWidget(m_view);
        pptPaneHost=new QWidget(pptSplit);
        pptPaneHost->setObjectName(QStringLiteral("PptInspector"));
        pptPaneHost->setMinimumWidth(208);pptPaneHost->setMaximumWidth(360);
        pptPaneHost->setProperty("preferredInspectorWidth",0);
        connect(pptSplit,&QSplitter::splitterMoved,pptPaneHost,[pptPaneHost,pptSplit](int,int){
            const auto sizes=pptSplit->sizes();
            if(!pptPaneHost->isHidden()&&sizes.size()==2&&sizes[1]>=208)
                pptPaneHost->setProperty("preferredInspectorWidth",qBound(208,sizes[1],360));
        });
        pptPanes=new QVBoxLayout(pptPaneHost);
        pptPanes->setContentsMargins(0,0,0,0);pptPanes->setSpacing(0);
        pptSplit->addWidget(pptPaneHost);
        pptSplit->setStretchFactor(0,1);pptSplit->setStretchFactor(1,0);
        pptPaneHost->hide();
        middle->addWidget(pptSplit,1);
    }else middle->addWidget(m_view,1);
    QWidget* pptRail=nullptr;
    QVBoxLayout* pptRailActions=nullptr;
    QPushButton* pptFormatToggle=nullptr;
    QPushButton* pptLibraryToggle=nullptr;
    QWidget* pptFormatPanel=nullptr;
    if(m_doc->kind()==DocKind::Presentation){
        pptRail=new QWidget(this);
        pptRail->setObjectName(QStringLiteral("PptRightRail"));
        pptRail->setFixedWidth(78);
        pptRail->setAttribute(Qt::WA_StyledBackground,true);
        pptRail->setStyleSheet(QStringLiteral("QWidget#PptRightRail{background:#F6F1EE;border-left:1px solid #E7DDD8;}"));
        pptRailActions=new QVBoxLayout(pptRail);
        pptRailActions->setContentsMargins(2,6,2,6);pptRailActions->setSpacing(4);
    }
    auto rightTab=[&](const QString& label,const QString& name,const QString& iconName){
        auto* button=panelHandle(pptRail,false,label,name);
        button->setIcon(dung::ui::icon(iconName,QColor("#A94728")));
        button->setMinimumWidth(0);button->setFixedSize(72,34);
        button->setText(label);button->setIconSize(QSize(14,14));
        button->setStyleSheet(QStringLiteral(
            "QPushButton{background:transparent;color:#80523E;border:1px solid transparent;border-radius:6px;padding:2px;font-size:10px;text-align:left;}"
            "QPushButton:hover{background:#FCEDE6;border-color:#E7C6B8;}"
            "QPushButton:checked{background:#C45530;color:white;border-color:#C45530;}"));
        pptRailActions->addWidget(button);
        return button;
    };
    if(m_doc->kind()==DocKind::Presentation&&!m_doc->readOnly()){
        pptLibraryToggle=rightTab(tr("Tôi muốn"),QStringLiteral("PptLibraryPanelHandle"),QStringLiteral("template"));
        auto* library=new QScrollArea(pptPaneHost);
        library->setObjectName(QStringLiteral("PptSlideLibrary"));
        library->setWidgetResizable(true);library->setFrameShape(QFrame::NoFrame);
        library->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* body=new QWidget;
        body->setStyleSheet(QStringLiteral(
            "QWidget{background:#FFFFFF;color:#253349;}"
            "QToolButton{background:#F9FAFC;border:1px solid #DCE2EB;border-radius:7px;padding:5px;}"
            "QToolButton:hover,QToolButton:focus{background:#FCEDE6;border-color:#C45530;}"
            "QLineEdit{background:white;border:1px solid #DCE2EB;border-radius:5px;padding:7px;}"));
        auto* libLayout=new QVBoxLayout(body);libLayout->setContentsMargins(8,8,8,8);libLayout->setSpacing(5);
        auto* title=new QLabel(tr("Gợi ý theo đối tượng"),body);title->setMinimumHeight(24);
        title->setStyleSheet(QStringLiteral("font-size:14px;font-weight:700;color:#263449;"));
        auto* titleRow=new QHBoxLayout;titleRow->setContentsMargins(0,0,0,0);titleRow->addWidget(title,1);
        auto* closeIntent=new QToolButton(body);closeIntent->setObjectName(QStringLiteral("PptIntentClose"));closeIntent->setText(QStringLiteral("×"));
        closeIntent->setFixedSize(26,26);closeIntent->setToolTip(tr("Thu gọn bảng Tôi muốn"));
        closeIntent->setAccessibleName(closeIntent->toolTip());
        connect(closeIntent,&QToolButton::clicked,pptLibraryToggle,[pptLibraryToggle]{pptLibraryToggle->setChecked(false);});
        titleRow->addWidget(closeIntent);libLayout->addLayout(titleRow);
        auto* search=new QLineEdit(body);search->setObjectName(QStringLiteral("PptIntentSearch"));
        search->setPlaceholderText(tr("Tôi muốn… (vd: chữ bay vào)"));
        search->setClearButtonEnabled(true);libLayout->addWidget(search);
        auto* category=new QComboBox(body);category->setObjectName(QStringLiteral("PptIntentCategory"));
        category->addItems({tr("Tất cả công cụ"),tr("Animation"),tr("Chuyển cảnh"),tr("Văn bản"),
            tr("Hình ảnh"),tr("Hình khối"),tr("Sơ đồ"),tr("Slide và bố cục"),
            tr("Trình chiếu"),tr("Bảng")});
        category->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        category->setMinimumContentsLength(12);
        libLayout->addWidget(category);
        auto* follow=new QCheckBox(tr("Theo đối tượng đang chọn"),body);
        follow->setToolTip(tr("Tự hiện nhóm phù hợp khi chọn đối tượng. Chọn nhóm thủ công để tạm tắt."));
        follow->setObjectName(QStringLiteral("PptIntentFollowSelection"));
        follow->setChecked(true);libLayout->addWidget(follow);
        auto* contextLabel=new QLabel(tr("Chọn đối tượng trên slide"),body);
        contextLabel->setObjectName(QStringLiteral("PptIntentSelectionStatus"));
        contextLabel->setWordWrap(true);contextLabel->setStyleSheet(QStringLiteral("color:#52647C;font-size:11px;"));
        libLayout->addWidget(contextLabel);
        auto* geometryLabel=new QLabel(body);
        geometryLabel->setObjectName(QStringLiteral("PptIntentGeometry"));
        geometryLabel->setWordWrap(true);
        geometryLabel->setStyleSheet(QStringLiteral("color:#334155;background:#F1F5F9;border-radius:6px;padding:6px;font-size:11px;"));
        geometryLabel->setTextFormat(Qt::PlainText);geometryLabel->hide();
        libLayout->addWidget(geometryLabel);
        auto* resizeBox=new QWidget(body);resizeBox->setObjectName(QStringLiteral("PptIntentResizeBox"));resizeBox->hide();
        auto* resizeGrid=new QGridLayout(resizeBox);resizeGrid->setContentsMargins(0,0,0,0);resizeGrid->setSpacing(4);
        auto* resizeWidth=new QDoubleSpinBox(resizeBox);resizeWidth->setObjectName(QStringLiteral("PptIntentWidth"));
        auto* resizeHeight=new QDoubleSpinBox(resizeBox);resizeHeight->setObjectName(QStringLiteral("PptIntentHeight"));
        for(auto* spin:{resizeWidth,resizeHeight}){
            spin->setRange(.1,100);spin->setDecimals(2);spin->setSuffix(QStringLiteral(" cm"));
            spin->setKeyboardTracking(false);spin->setMinimumWidth(0);
        }
        resizeWidth->setAccessibleName(tr("Chiều rộng vùng chọn"));resizeHeight->setAccessibleName(tr("Chiều cao vùng chọn"));
        resizeGrid->addWidget(new QLabel(tr("Rộng"),resizeBox),0,0);resizeGrid->addWidget(resizeWidth,0,1);
        resizeGrid->addWidget(new QLabel(tr("Cao"),resizeBox),1,0);resizeGrid->addWidget(resizeHeight,1,1);
        auto* lockRatio=new QCheckBox(tr("Giữ tỷ lệ"),resizeBox);lockRatio->setChecked(true);
        resizeGrid->addWidget(lockRatio,2,0,1,2);
        auto* applySize=new QPushButton(tr("Áp dụng kích thước"),resizeBox);
        applySize->setToolTip(tr("Với PPTX có Morph, giữ hiệu ứng gốc nếu vùng chọn khớp duy nhất một hình chưa xoay."));
        applySize->setFocusPolicy(Qt::NoFocus);resizeGrid->addWidget(applySize,3,0,1,2);
        auto changePartner=[resizeBox,lockRatio](QDoubleSpinBox* other,double value,bool fromWidth){
            if(!lockRatio->isChecked())return;
            const double ratio=resizeBox->property("ratio").toDouble();if(ratio<=0)return;
            QSignalBlocker block(other);other->setValue(fromWidth?value/ratio:value*ratio);
        };
        connect(resizeWidth,qOverload<double>(&QDoubleSpinBox::valueChanged),resizeBox,[changePartner,resizeHeight](double value){changePartner(resizeHeight,value,true);});
        connect(resizeHeight,qOverload<double>(&QDoubleSpinBox::valueChanged),resizeBox,[changePartner,resizeWidth](double value){changePartner(resizeWidth,value,false);});
        connect(applySize,&QPushButton::clicked,this,[this,resizeBox,resizeWidth,resizeHeight,lockRatio]{
            if(!m_doc||!m_view||m_view->interactionActive()||m_pptNotes||m_pptMaster||m_rebuildingParts||
               resizeBox->isHidden()||resizeBox->property("graphic").toString().isEmpty())return;
            resizeWidth->interpretText();resizeHeight->interpretText();
            const double ratio=resizeBox->property("ratio").toDouble();
            if(lockRatio->isChecked()&&ratio>0&&qAbs(resizeWidth->value()/resizeHeight->value()/ratio-1)>.02){
                QMessageBox::information(this,tr("Kích thước"),tr("Kích thước vượt giới hạn giữ tỷ lệ."));return;
            }
            const bool submitted=resizePptSelection(this,resizeBox->property("part").toInt(),
                resizeBox->property("graphic").toString(),resizeWidth->value(),resizeHeight->value());
            if(!submitted)QMessageBox::information(this,tr("Kích thước"),tr("Vùng chọn đã thay đổi. Hãy chọn lại đối tượng."));
            resizeBox->setProperty("graphic",QString());
            if(m_pptIntentRefresh)m_pptIntentRefresh->start();
        });
        libLayout->addWidget(resizeBox);
        auto* textBox=new QWidget(body);textBox->setObjectName(QStringLiteral("PptInlineNativeText"));textBox->hide();
        auto* textLayout=new QVBoxLayout(textBox);textLayout->setContentsMargins(0,0,0,0);textLayout->setSpacing(4);
        auto* textTitle=new QLabel(tr("Sửa chữ giữ Morph"),textBox);textTitle->setObjectName(QStringLiteral("PptInlineNativeTextTitle"));textTitle->setWordWrap(true);textLayout->addWidget(textTitle);
        auto* textRuns=new QComboBox(textBox);textRuns->setObjectName(QStringLiteral("PptInlineNativeTextRuns"));
        textRuns->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        textRuns->setMinimumContentsLength(10);textLayout->addWidget(textRuns);
        auto* textEdit=new QLineEdit(textBox);textEdit->setObjectName(QStringLiteral("PptInlineNativeTextValue"));
        textEdit->setMaxLength(65536);textEdit->setAccessibleName(tr("Nội dung đoạn chữ đang chọn"));textLayout->addWidget(textEdit);
        auto* textApply=new QPushButton(tr("Áp dụng chữ"),textBox);textApply->setObjectName(QStringLiteral("PptInlineNativeTextApply"));textApply->setEnabled(false);textLayout->addWidget(textApply);
        auto* textClose=new QPushButton(tr("Đóng công cụ"),textBox);textLayout->addWidget(textClose);
        auto* textBrowse=new QPushButton(tr("Tất cả đối tượng chữ"),textBox);textLayout->addWidget(textBrowse);
        auto* textBatch=new QPushButton(tr("Tìm và thay thế…"),textBox);textLayout->addWidget(textBatch);
        connect(textBatch,&QPushButton::clicked,this,[this]{handlePptAction(this,QStringLiteral("ppt.nativeTextBatchEdit"));});
        connect(textBrowse,&QPushButton::clicked,this,[this]{
            if(hasPendingNativeTextDrafts()){
                QMessageBox::information(this,tr("Bản nháp chữ"),tr("Áp dụng hoặc bỏ bản nháp hiện tại trước khi đổi phạm vi."));return;
            }
            showNativeTextSelection(true);
        });
        auto countDrafts=[=]{
            int count=0;
            for(int i=0;i<textRuns->count();++i)if(textRuns->itemData(i,Qt::UserRole+4).isValid())++count;
            setProperty("nativeTextPending",count>0);
            textApply->setEnabled(count>0&&count<=256);
            textApply->setText(count?tr("Áp dụng chữ (%1)").arg(count):tr("Áp dụng chữ"));
            return count;
        };
        connect(textClose,&QPushButton::clicked,this,[=]{
            if(hasPendingNativeTextDrafts()&&QMessageBox::question(this,tr("Bản nháp chữ"),
                tr("Bỏ tất cả đoạn chữ chưa áp dụng?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            clearAppliedNativeTextDrafts();countDrafts();
        });
        connect(textRuns,qOverload<int>(&QComboBox::currentIndexChanged),textBox,[=](int row){
            const QSignalBlocker block(textEdit);
            const auto draft=textRuns->itemData(row,Qt::UserRole+4);
            textEdit->setText(row>=0?(draft.isValid()?draft:textRuns->itemData(row,Qt::UserRole+3)).toString():QString());
            countDrafts();
        });
        connect(textEdit,&QLineEdit::textEdited,textBox,[=](const QString& value){
            const int row=textRuns->currentIndex();if(row<0)return;
            textRuns->setItemData(row,value==textRuns->itemData(row,Qt::UserRole+3).toString()?QVariant():QVariant(value),Qt::UserRole+4);
            countDrafts();
        });
        connect(textApply,&QPushButton::clicked,this,[=]{
            if(property("pptActionBusy").toBool()||textBox->isHidden()||m_pptMaster||m_pptNotes)return;
            if(!m_doc->canSaveImportedPptx()){
                QMessageBox::warning(this,tr("Chữ chưa áp dụng"),tr("Bản PPTX đã thay đổi ngoài công cụ này. Bản nháp được giữ để bạn sao chép nội dung hoặc bỏ trước khi lưu."));return;
            }
            if(hasPendingNativeTimingDrafts()){
                showAnimationPane(true);QMessageBox::information(this,tr("Animation chưa áp dụng"),tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi sửa chữ."));return;
            }
            const int part=textBox->property("part").toInt(),activePart=m_doc->currentPart();
            if(part<0||part>=m_doc->partCount())return;
            const auto fingerprint=textBox->property("fingerprint").toByteArray();
            QList<ppttransition::NativeTextEdit> edits;
            for(int row=0;row<textRuns->count();++row){
                const auto value=textRuns->itemData(row,Qt::UserRole+4);if(!value.isValid())continue;
                const ppttransition::NativeTextRun expected{textRuns->itemData(row,Qt::UserRole+1).toUInt(),
                    textRuns->itemData(row,Qt::UserRole+2).toString(),textRuns->itemData(row,Qt::UserRole+3).toString()};
                if(value.toString()!=expected.text)edits.append({textRuns->itemData(row,Qt::UserRole).toInt(),expected,value.toString()});
            }
            if(edits.isEmpty()||edits.size()>256)return;
            QPointer<DocumentTab> safe(this);
            struct Busy {QPointer<DocumentTab> tab;~Busy(){if(tab)tab->setProperty("pptActionBusy",false);}} busy{safe};
            setProperty("pptActionBusy",true);m_doc->waitInputIdle();
            if(!safe||activePart!=m_doc->currentPart()||!m_doc->canSaveImportedPptx())return;
            const auto source=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
            QTemporaryDir temp;
            if(!temp.isValid()||fingerprint.size()!=32){QMessageBox::warning(this,tr("Sửa chữ"),tr("Không xác minh được PPTX hoặc thư mục tạm."));return;}
            const auto dest=temp.filePath(QStringLiteral("native-inline-text.pptx"));
            const auto result=ppttransition::createNativeTextBatchCopy(source,dest,part+1,edits,fingerprint);
            if(!result.ok){QMessageBox::warning(this,tr("Sửa chữ"),result.error);return;}
            setProperty("nativeTextApplying",true);
            emit applyPresentationRequested(dest,activePart,0);
            if(safe)setProperty("nativeTextApplying",false);
        });
        libLayout->addWidget(textBox);
        auto* intentHint=new QLabel(body);intentHint->setObjectName(QStringLiteral("PptIntentHint"));
        intentHint->setWordWrap(true);intentHint->setStyleSheet(QStringLiteral("background:#FFF4EA;color:#80523E;border-radius:6px;padding:7px;"));
        libLayout->addWidget(intentHint);
        auto* subtitle=new QLabel(tr("Công cụ nhanh"),body);
        subtitle->setWordWrap(true);subtitle->setStyleSheet(QStringLiteral("color:#68768A;font-weight:600;"));libLayout->addWidget(subtitle);
        auto* grid=new QGridLayout;grid->setSpacing(4);libLayout->addLayout(grid);
        auto* moreTasks=new QPushButton(body);moreTasks->setObjectName(QStringLiteral("PptIntentMoreTasks"));moreTasks->setCheckable(true);
        moreTasks->setFocusPolicy(Qt::NoFocus);libLayout->addWidget(moreTasks);
        struct Tile {int group;QString label,description,id,icon,keywords;};
        const Tile tiles[]{
            {1,tr("Xuất hiện · vào"),tr("Hiện tức thì"),"ppt.animationEffect.0","eye","animation entrance text image shape chu anh hien vao"},
            {1,tr("Mờ dần · vào"),tr("Hiện nhẹ nhàng"),"ppt.animationEffect.1","transition","animation entrance text image shape chu anh hien vao"},
            {1,tr("Quét ngang · vào"),tr("Lộ dần theo chiều ngang"),"ppt.animationEffect.2","transition","animation entrance text image shape chu anh hien vao"},
            {1,tr("Rèm sọc · vào"),tr("Hiện theo dải sọc"),"ppt.animationEffect.3","transition","animation entrance text image shape chu anh hien vao"},
            {1,tr("Vòng tròn · vào"),tr("Hiện từ vùng tròn"),"ppt.animationEffect.4","shape","animation entrance text image shape chu anh hien vao"},
            {1,tr("Hình thoi · vào"),tr("Hiện theo vùng hình thoi"),"ppt.animationEffect.5","shape","animation entrance text image shape chu anh hien vao"},
            {1,tr("Tan biến · vào"),tr("Hiệu ứng phân rã"),"ppt.animationEffect.6","transition","animation entrance text image shape chu anh hien vao"},
            {1,tr("Bánh xe · vào"),tr("Hiện theo vòng quay"),"ppt.animationEffect.7","rotate","animation entrance text image shape chu anh hien vao"},
            {1,tr("Ô bàn cờ · vào"),tr("Hiện từng ô"),"ppt.animationEffect.8","table","animation entrance text image shape chu anh hien vao"},
            {1,tr("Tách đôi · vào"),tr("Hiện từ hai phần"),"ppt.animationEffect.9","transition","animation entrance text image shape chu anh hien vao"},
            {1,tr("Bay từ trái · vào"),tr("Di chuyển từ cạnh trái"),"ppt.animationEffect.10","move-up","animation entrance text image shape chu anh hien vao"},
            {1,tr("Bay từ phải · vào"),tr("Di chuyển từ cạnh phải"),"ppt.animationEffect.11","move-down","animation entrance text image shape chu anh hien vao"},
            {1,tr("Bay từ trên · vào"),tr("Di chuyển từ phía trên"),"ppt.animationEffect.12","move-down","animation entrance text image shape chu anh hien vao"},
            {1,tr("Bay từ dưới · vào"),tr("Di chuyển từ phía dưới"),"ppt.animationEffect.13","move-up","animation entrance text image shape chu anh hien vao"},
            {1,tr("Phóng to · vào"),tr("Tăng kích thước từ tâm"),"ppt.animationEffect.14","zoom-in","animation entrance text image shape chu anh hien vao"},
            {1,tr("Spin · Xoay"),tr("Xoay đối tượng theo góc tùy chỉnh"),"ppt.animationEffect.17","rotate","animation emphasis spin xoay"},
            {1,tr("Grow/Shrink"),tr("Tăng giảm kích thước đối tượng"),"ppt.animationEffect.18","zoom-in","animation emphasis grow shrink phong to thu nho"},
            {1,tr("Motion Path · đường di chuyển"),tr("Vẽ và chỉnh quỹ đạo của đối tượng"),"ppt.animationEffect.16","transition","animation motion path duong di chuyen quy dao chu anh hinh"},
            {1,tr("Biến mất ngay"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.0","eye","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Mờ dần · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.1","transition","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Quét ngang · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.2","transition","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Rèm sọc · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.3","transition","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Vòng tròn · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.4","shape","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Hình thoi · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.5","shape","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Tan biến · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.6","transition","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Bánh xe · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.7","rotate","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Ô bàn cờ · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.8","table","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Tách đôi · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.9","transition","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Bay từ trái · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.10","move-up","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Bay từ phải · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.11","move-down","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Bay từ trên · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.12","move-down","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Bay từ dưới · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.13","move-up","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Thu nhỏ · ra"),tr("Hiệu ứng thoát của đối tượng"),"ppt.animationExitEffect.14","zoom-in","animation exit text image shape chu anh bien mat an ra"},
            {1,tr("Từng ý khi bấm"),tr("Mỗi đối tượng xuất hiện ở một lần nhấp"),"ppt.animationPresetClick","numbering","click tung y lan luot"},
            {1,tr("Tự động lần lượt"),tr("Mờ dần sau hiệu ứng trước"),"ppt.animationPresetAfter","play","auto tu dong lan luot"},
            {1,tr("Hiện cùng lúc"),tr("Mờ dần nhiều đối tượng cùng lúc"),"ppt.animationPresetTogether","transition","dong thoi"},
            {1,tr("Bảng Animation"),tr("Xem danh sách hiệu ứng của slide"),"animation","play","quan ly timeline"},
            {1,tr("Xóa Animation"),tr("Xóa hiệu ứng trong phạm vi slide có xác nhận"),"ppt.clearAnimationCopy","delete","xoa bo"},
            {2,tr("Morph · chuyển động đối tượng"),tr("Tạo Morph từ slide trước hoặc đổi thời lượng Morph"),"ppt.transitionEffect.11","transition","morph bien hinh chuyen dong transition"},
            {2,tr("Ghép đối tượng Morph"),tr("Chọn hai đối tượng giữa hai slide liên tiếp để tạo chuyển động"),"ppt.morphPair","transition","morph ghep doi tuong cap chuyen dong"},
            {2,tr("Không hiệu ứng"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.0","close","transition chuyen slide"},
            {2,tr("Mờ dần"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.1","transition","transition chuyen slide"},
            {2,tr("Đẩy sang trái"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.2","transition","transition chuyen slide"},
            {2,tr("Quét sang trái"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.3","transition","transition chuyen slide"},
            {2,tr("Hòa tan"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.4","transition","transition chuyen slide"},
            {2,tr("Đẩy sang phải"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.5","transition","transition chuyen slide"},
            {2,tr("Đẩy lên trên"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.6","transition","transition chuyen slide"},
            {2,tr("Đẩy xuống dưới"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.7","transition","transition chuyen slide"},
            {2,tr("Quét sang phải"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.8","transition","transition chuyen slide"},
            {2,tr("Quét lên trên"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.9","transition","transition chuyen slide"},
            {2,tr("Quét xuống dưới"),tr("Chọn Transition và tốc độ cho slide"),"ppt.transitionEffect.10","transition","transition chuyen slide"},
            {2,tr("Cover · phủ sang trái"),tr("Trượt slide mới phủ lên slide cũ"),"ppt.transitionEffect.12","transition","cover transition chuyen slide phu"},
            {2,tr("Cover · phủ sang phải"),tr("Trượt slide mới phủ lên slide cũ"),"ppt.transitionEffect.13","transition","cover transition chuyen slide phu"},
            {2,tr("Cover · phủ lên trên"),tr("Trượt slide mới phủ lên slide cũ"),"ppt.transitionEffect.14","transition","cover transition chuyen slide phu"},
            {2,tr("Cover · phủ xuống dưới"),tr("Trượt slide mới phủ lên slide cũ"),"ppt.transitionEffect.15","transition","cover transition chuyen slide phu"},
            {2,tr("Pull · kéo sang trái"),tr("Trượt slide cũ ra để lộ slide mới"),"ppt.transitionEffect.16","transition","pull transition chuyen slide keo"},
            {2,tr("Pull · kéo sang phải"),tr("Trượt slide cũ ra để lộ slide mới"),"ppt.transitionEffect.17","transition","pull transition chuyen slide keo"},
            {2,tr("Pull · kéo lên trên"),tr("Trượt slide cũ ra để lộ slide mới"),"ppt.transitionEffect.18","transition","pull transition chuyen slide keo"},
            {2,tr("Pull · kéo xuống dưới"),tr("Trượt slide cũ ra để lộ slide mới"),"ppt.transitionEffect.19","transition","pull transition chuyen slide keo"},
            {2,tr("Cover · chéo trái trên"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.20","transition","cover transition chuyen slide cheo"},
            {2,tr("Cover · chéo phải trên"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.21","transition","cover transition chuyen slide cheo"},
            {2,tr("Cover · chéo trái dưới"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.22","transition","cover transition chuyen slide cheo"},
            {2,tr("Cover · chéo phải dưới"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.23","transition","cover transition chuyen slide cheo"},
            {2,tr("Pull · chéo trái trên"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.24","transition","pull transition chuyen slide cheo"},
            {2,tr("Pull · chéo phải trên"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.25","transition","pull transition chuyen slide cheo"},
            {2,tr("Pull · chéo trái dưới"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.26","transition","pull transition chuyen slide cheo"},
            {2,tr("Pull · chéo phải dưới"),tr("Chuyển cảnh theo hướng chéo"),"ppt.transitionEffect.27","transition","pull transition chuyen slide cheo"},
            {2,tr("Split · ngang mở ra"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.28","transition","split transition chuyen slide"},
            {2,tr("Split · ngang thu vào"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.29","transition","split transition chuyen slide"},
            {2,tr("Split · dọc mở ra"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.30","transition","split transition chuyen slide"},
            {2,tr("Split · dọc thu vào"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.31","transition","split transition chuyen slide"},
            {2,tr("Blinds · rèm ngang"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.32","transition","blinds transition chuyen slide"},
            {2,tr("Blinds · rèm dọc"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.33","transition","blinds transition chuyen slide"},
            {2,tr("Checkerboard · ngang"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.34","transition","checkerboard transition chuyen slide"},
            {2,tr("Checkerboard · dọc"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.35","transition","checkerboard transition chuyen slide"},
            {2,tr("Circle · vòng tròn"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.36","transition","circle transition chuyen slide"},
            {2,tr("Diamond · hình thoi"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.37","transition","diamond transition chuyen slide"},
            {2,tr("Wheel · 1 nan"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.38","transition","wheel transition chuyen slide"},
            {2,tr("Wheel · 2 nan"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.39","transition","wheel transition chuyen slide"},
            {2,tr("Wheel · 3 nan"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.40","transition","wheel transition chuyen slide"},
            {2,tr("Wheel · 4 nan"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.41","transition","wheel transition chuyen slide"},
            {2,tr("Wheel · 8 nan"),tr("Xem trước và áp dụng hiệu ứng chuyển cảnh"),"ppt.transitionEffect.42","transition","wheel transition chuyen slide"},
            {2,tr("Tự chuyển slide"),tr("Đặt thời gian tự chuyển"),"ppt.transitionNote","play","auto timer"},
            {3,tr("Hộp văn bản"),tr("Vẽ vùng nhập chữ"),"ppt.textbox","textbox","text chen chu"},
            {3,tr("Đổi phông chữ"),tr("Chọn phông có trong engine"),"ppt.fontName","font-name","font"},
            {3,tr("Cỡ chữ"),tr("Đặt kích thước chữ theo pt"),"ppt.fontSize","font-size","size"},
            {3,tr("Màu chữ"),tr("Chọn màu cho chữ"),"ppt.textColor","font-color","color"},
            {3,tr("In đậm"),tr("Nhấn mạnh chữ đã chọn"),".uno:Bold","bold","bold dam text chu"},
            {3,tr("In nghiêng"),tr("Tạo chữ nghiêng"),".uno:Italic","italic","italic nghieng text chu"},
            {3,tr("Gạch chân"),tr("Gạch dưới chữ"),".uno:Underline","underline","underline text chu"},
            {3,tr("Gạch ngang"),tr("Gạch qua chữ"),".uno:Strikeout","strikethrough","strike text chu"},
            {3,tr("Căn trái"),tr("Căn đoạn văn về trái"),".uno:LeftPara","align-left","left text chu"},
            {3,tr("Căn giữa"),tr("Căn đoạn văn vào giữa"),".uno:CenterPara","align-center","center text chu"},
            {3,tr("Căn phải"),tr("Căn đoạn văn về phải"),".uno:RightPara","align-right","right text chu"},
            {3,tr("Gạch đầu dòng"),tr("Danh sách ý dạng bullet"),".uno:DefaultBullet","bullets","bullet text chu"},
            {3,tr("Đánh số"),tr("Danh sách có thứ tự"),".uno:DefaultNumbering","numbering","number text chu"},
            {3,tr("Xóa định dạng"),tr("Bỏ định dạng trực tiếp của chữ đã chọn"),".uno:ResetAttributes","clear-format","clear text chu"},
            {4,tr("Chèn ảnh"),tr("Chọn ảnh từ máy tính"),"ppt.image","image","image picture chen anh"},
            {4,tr("Đổi kích thước"),tr("Chọn ảnh rồi đặt rộng và cao"),"ppt.resizeObject","shape","resize kich thuoc"},
            {4,tr("Xoay"),tr("Chọn ảnh rồi đặt góc xoay"),"ppt.rotateObject","rotate","rotate xoay"},
            {4,tr("Căn chỉnh"),tr("Căn các đối tượng đang chọn"),"ppt.alignObjects","align-left","align"},
            {4,tr("Đưa lên trước"),tr("Đưa ảnh lên một lớp"),"ppt.layerUp","move-up","layer"},
            {4,tr("Đưa xuống sau"),tr("Đưa ảnh xuống một lớp"),"ppt.layerDown","move-down","layer"},
            {4,tr("Nhóm đối tượng"),tr("Gộp các đối tượng đã chọn"),"ppt.group","merge-cells","group"},
            {4,tr("Bỏ nhóm"),tr("Tách nhóm đã chọn"),"ppt.ungroup","shape","ungroup"},
            {5,tr("Đổi kích thước"),tr("Chọn đối tượng rồi đặt rộng và cao"),"ppt.resizeObject","shape","resize kich thuoc"},
            {5,tr("Xoay"),tr("Chọn đối tượng rồi đặt góc xoay"),"ppt.rotateObject","rotate","rotate xoay"},
            {5,tr("Căn chỉnh"),tr("Căn các đối tượng đang chọn"),"ppt.alignObjects","align-left","align"},
            {5,tr("Đưa lên trước"),tr("Đưa đối tượng lên một lớp"),"ppt.layerUp","move-up","layer"},
            {5,tr("Đưa xuống sau"),tr("Đưa đối tượng xuống một lớp"),"ppt.layerDown","move-down","layer"},
            {5,tr("Nhóm đối tượng"),tr("Gộp các đối tượng đã chọn"),"ppt.group","merge-cells","group"},
            {5,tr("Bỏ nhóm"),tr("Tách nhóm đã chọn"),"ppt.ungroup","shape","ungroup"},
            {3,tr("Animation cho chữ"),tr("Chọn hiệu ứng vào hoặc ra"),"category:1","play","text animation chu bay vao xuat hien"},
            {3,tr("Trình bày lần lượt"),tr("Chọn các đối tượng xuất hiện theo lượt"),"ppt.animationPresetClick","numbering","chu text tung y lan luot animation"},
            {5,tr("Animation cho hình"),tr("Chọn hiệu ứng vào hoặc ra"),"category:1","play","shape animation"},
            {4,tr("Animation cho ảnh"),tr("Chọn kiểu vào, ra hoặc trình bày lần lượt"),"category:1","play","image animation"},
            {3,tr("Chèn hộp chữ giữ Morph"),tr("Thêm chữ chỉnh sửa được mà giữ hiệu ứng cũ"),"ppt.nativeInsertShape","edit","them chen chu text morph"},
            {5,tr("Chèn chữ hoặc hình giữ Morph"),tr("Thêm hình chỉnh sửa được mà giữ hiệu ứng cũ"),"ppt.nativeInsertShape","shape","them chen hinh morph"},
            {5,tr("Chọn hình khối"),tr("Mở thư viện hình và kéo để vẽ"),"ppt.shapes","shape","shape hinh khoi"},
            {5,tr("Chữ nhật"),tr("Kéo chuột trên slide để vẽ"),"ppt.shape.0","shape","shape ve hinh"},
            {5,tr("Bo góc"),tr("Kéo chuột trên slide để vẽ"),"ppt.shape.1","shape","shape ve hinh"},
            {5,tr("Elip"),tr("Kéo chuột trên slide để vẽ"),"ppt.shape.2","shape","shape ve hinh"},
            {5,tr("Tam giác"),tr("Kéo chuột trên slide để vẽ"),"ppt.shape.3","shape","shape ve hinh"},
            {5,tr("Hình thoi"),tr("Kéo chuột trên slide để vẽ"),"ppt.shape.4","shape","shape ve hinh"},
            {5,tr("Mũi tên"),tr("Kéo chuột trên slide để vẽ"),"ppt.shape.5","shape","shape ve hinh"},
            {5,tr("Ngôi sao"),tr("Kéo chuột trên slide để vẽ"),"ppt.shape.6","shape","shape ve hinh"},
            {6,tr("Quy trình"),tr("Các bước nối tiếp · tạo bản PPTX chỉnh sửa được"),"ppt.diagramCopy","template","diagram so do"},
            {6,tr("Timeline"),tr("Mốc thời gian · tạo bản PPTX chỉnh sửa được"),"ppt.diagramCopy.timeline","template","diagram so do"},
            {6,tr("Sơ đồ tư duy"),tr("Ý tưởng và các nhánh · tạo bản PPTX chỉnh sửa được"),"ppt.diagramCopy.mindmap","template","diagram so do"},
            {6,tr("Thẻ nội dung"),tr("So sánh các ý · tạo bản PPTX chỉnh sửa được"),"ppt.diagramCopy.cards","template","diagram so do"},
            {6,tr("Phân cấp"),tr("Sơ đồ tổ chức · tạo bản PPTX chỉnh sửa được"),"ppt.diagramCopy.hierarchy","template","diagram so do"},
            {6,tr("Vòng tuần hoàn"),tr("Chu trình · tạo bản PPTX chỉnh sửa được"),"ppt.diagramCopy.cycle","template","diagram so do"},
            {7,tr("Slide mới"),tr("Thêm slide sau slide hiện tại"),".uno:InsertPage","slide-new","slide thiet ke"},
            {7,tr("Nhân bản slide giữ Morph"),tr("Sao chép slide hiện tại mà không xuất lại hiệu ứng"),"ppt.duplicateNative","slide-duplicate","slide nhan ban morph"},
            {7,tr("Nhân bản slide"),tr("Sao chép slide hiện tại"),".uno:DuplicatePage","slide-duplicate","slide thiet ke"},
            {7,tr("Xóa slide"),tr("Xóa slide với xác nhận"),"ppt.deleteSlide","delete","slide thiet ke"},
            {7,tr("Dời lên"),tr("Đổi vị trí slide lên trước"),".uno:MovePageUp","move-up","slide thiet ke"},
            {7,tr("Dời xuống"),tr("Đổi vị trí slide xuống sau"),".uno:MovePageDown","move-down","slide thiet ke"},
            {7,tr("Ẩn slide"),tr("Không chiếu slide này"),".uno:HideSlide","eye-off","slide thiet ke"},
            {7,tr("Hiện slide"),tr("Bỏ ẩn slide"),".uno:ShowSlide","eye","slide thiet ke"},
            {7,tr("Bố cục và màu"),tr("Mở bộ bố cục và bảng màu"),"design","template","slide thiet ke dep mau"},
            {7,tr("Chuyển slide mượt"),tr("Chọn Transition, tốc độ và thời điểm"),"category:2","transition","slide chuyen canh muot transition"},
            {7,tr("Slide Master"),tr("Chỉnh bố cục chung của bản trình chiếu"),"ppt.masterView","template","slide thiet ke"},
            {7,tr("Đến slide"),tr("Chọn số slide cần mở"),"ppt.goto","page-number","slide thiet ke"},
            {8,tr("Chiếu từ đầu"),tr("Trình chiếu toàn màn hình"),"ppt.show","play","presentation trinh chieu"},
            {8,tr("Chiếu từ đây"),tr("Bắt đầu từ slide hiện tại"),"ppt.showHere","play","presentation trinh chieu"},
            {8,tr("Xem trước"),tr("Kiểm tra slide và hiệu ứng"),"ppt.preview","eye","presentation trinh chieu"},
            {4,tr("Chèn ảnh giữ Morph"),tr("Thêm ảnh PNG/JPEG độc lập vào slide, giữ hiệu ứng cũ"),"ppt.nativeInsertPicture","image","chen them anh insert picture morph"},
            {7,tr("Chèn ảnh giữ Morph"),tr("Thêm ảnh vào slide mà không xuất lại"),"ppt.nativeInsertPicture","image","chen them anh morph"},
            {4,tr("Thay ảnh giữ Morph"),tr("Thay ảnh PNG/JPEG nhúng, giữ hiệu ứng và kích thước"),"ppt.nativePictureReplace","image","thay anh change replace picture morph"},
            {4,tr("Vị trí và kích thước giữ Morph"),tr("Di chuyển hoặc đổi kích thước ảnh/hình trong PPTX gốc"),"ppt.nativeGeometryEdit","edit","vi tri toa do kich thuoc anh morph giu hieu ung pptx"},
            {5,tr("Vị trí và kích thước giữ Morph"),tr("Di chuyển hoặc đổi kích thước ảnh/hình trong PPTX gốc"),"ppt.nativeGeometryEdit","edit","vi tri toa do kich thuoc anh morph giu hieu ung pptx"},
            {3,tr("Sửa chữ giữ Morph"),tr("Sửa chữ trong PPTX gốc mà không xuất lại qua engine"),"ppt.nativeTextEdit","edit","sua chu van ban morph giu hieu ung pptx"},
            {3,tr("Định dạng chữ giữ Morph"),tr("Đổi cỡ, đậm hoặc nghiêng mà không xuất lại PPTX"),"ppt.nativeTextStyle","font-size","font size co chu dam nghieng morph"},
            {3,tr("Tìm và thay thế"),tr("Tìm theo tên hoặc nội dung, sửa nhiều đoạn chữ cùng lúc"),"ppt.nativeTextBatchEdit","edit","tim kiem thay the hang loat chu text find replace morph"},
            {3,tr("Xem trước slide"),tr("Kiểm tra chữ và hiệu ứng sau khi áp dụng"),"ppt.preview","play","xem truoc"},
            {1,tr("Xem trước Animation"),tr("Phát hiệu ứng của slide hiện tại"),"ppt.preview","play","animation preview"},
            {1,tr("Kiểm tra tương thích"),tr("Kiểm tra hiệu ứng gốc trước khi sửa"),"ppt.compatibility","eye","morph animation"},
            {2,tr("Xem trước Morph"),tr("Phát chuyển cảnh từ slide trước vào slide này"),"ppt.previewMorph","play","morph xem truoc transition"},
            {8,tr("Kiểm tra tương thích"),tr("Xem Morph, Animation và font thiếu trong PPTX gốc"),"ppt.compatibility","eye","kiem tra loi font morph animation pptx tuong thich compatibility"},
            {2,tr("Kiểm tra Morph gốc"),tr("Xem thời lượng Morph và các slide cần nghiệm thu"),"ppt.compatibility","transition","morph transition goc tuong thich"},
            {8,tr("Chiếu tự động"),tr("Đặt thời gian trình chiếu"),"ppt.showTimed","play","presentation trinh chieu"},
            {8,tr("Kiểu trình chiếu"),tr("Chọn cách trình chiếu đặc biệt"),"ppt.showSignature","transition","presentation trinh chieu"},
            {8,tr("Ghi chú diễn giả"),tr("Chuyển sang vùng ghi chú"),"ppt.notes","text","presentation trinh chieu"},
            {8,tr("Xuất PDF"),tr("Xuất tài liệu PDF"),"exportPdf","pdf","presentation trinh chieu"},
            {9,tr("Bảng 2 cột × 2 hàng"),tr("Chèn bảng vào slide"),".uno:InsertTable#{\"Columns\":{\"type\":\"long\",\"value\":\"2\"},\"Rows\":{\"type\":\"long\",\"value\":\"2\"}}","table","table bang"},
            {9,tr("Bảng 2 cột × 3 hàng"),tr("Chèn bảng vào slide"),".uno:InsertTable#{\"Columns\":{\"type\":\"long\",\"value\":\"2\"},\"Rows\":{\"type\":\"long\",\"value\":\"3\"}}","table","table bang"},
            {9,tr("Bảng 3 cột × 3 hàng"),tr("Chèn bảng vào slide"),".uno:InsertTable#{\"Columns\":{\"type\":\"long\",\"value\":\"3\"},\"Rows\":{\"type\":\"long\",\"value\":\"3\"}}","table","table bang"},
            {9,tr("Bảng 3 cột × 4 hàng"),tr("Chèn bảng vào slide"),".uno:InsertTable#{\"Columns\":{\"type\":\"long\",\"value\":\"3\"},\"Rows\":{\"type\":\"long\",\"value\":\"4\"}}","table","table bang"},
            {9,tr("Bảng 4 cột × 4 hàng"),tr("Chèn bảng vào slide"),".uno:InsertTable#{\"Columns\":{\"type\":\"long\",\"value\":\"4\"},\"Rows\":{\"type\":\"long\",\"value\":\"4\"}}","table","table bang"},
            {9,tr("Bảng 4 cột × 5 hàng"),tr("Chèn bảng vào slide"),".uno:InsertTable#{\"Columns\":{\"type\":\"long\",\"value\":\"4\"},\"Rows\":{\"type\":\"long\",\"value\":\"5\"}}","table","table bang"}
        };
        QList<QToolButton*> cards;
        for(const auto& tile:tiles){
            auto* wrapper=new QWidget(body);
            auto* cardLayout=new QVBoxLayout(wrapper);cardLayout->setContentsMargins(0,0,0,0);cardLayout->setSpacing(0);
            auto* card=new QToolButton(wrapper);
            card->setObjectName(QStringLiteral("PptLibraryCard"));
            card->setText(tile.label);card->setToolTip(tile.description);card->setAccessibleName(tile.label+QStringLiteral(" · ")+tile.description);
            card->setProperty("intentGroup",tile.group);card->setProperty("intentId",tile.id);
            card->setProperty("intentSearch",dataassist::foldVietnamese(tile.label+QLatin1Char(' ')+tile.description+QLatin1Char(' ')+tile.keywords));
            // Reuse artwork across the entire catalog rather than repainting identical icons.
            static QHash<QString,QIcon> intentIcons;
            auto icon=intentIcons.value(tile.icon);
            if(icon.isNull()){icon=dung::ui::icon(tile.icon,QColor("#B34D2D"));intentIcons.insert(tile.icon,icon);}
            card->setIcon(icon);card->setIconSize(QSize(18,18));
            card->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            card->setMinimumHeight(32);card->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            card->setFocusPolicy(Qt::NoFocus);cards<<card;
            cardLayout->addWidget(card);
            // Descriptions remain in tooltips and search; avoid a second row per command.
            wrapper->hide();
            connect(card,&QToolButton::clicked,this,[this,id=tile.id,group=tile.group,category]{
                if(!m_doc||(m_doc->readOnly()&&id!=QLatin1String("ppt.compatibility"))||m_pptNotes||m_pptMaster||m_rebuildingParts)return;
                if(id==QLatin1String("design")){
                    if(auto* b=findChild<QPushButton*>(QStringLiteral("PptDesignPanelHandle")))b->setChecked(true);
                }else if(id==QLatin1String("animation"))showAnimationPane(true);
                else if(id==QLatin1String("category:1")||id==QLatin1String("category:2")){
                    showPptIntent(id.endsWith(QLatin1Char('1'))?1:2);
                }
                else if(id==QLatin1String("exportPdf"))exportPdf();
                else if(id.startsWith(QLatin1String(".uno:"))){
                    if(!m_slides||m_slides->currentRow()!=m_doc->currentPart())return;
                    if(group==3){
                        m_doc->waitInputIdle();
                        if(m_doc->selectionAs("text/plain;charset=utf-8").empty()){
                            QMessageBox::information(this,tr("Text"),tr("Bôi đen chữ cần định dạng trước khi chọn công cụ."));
                            if(m_view)m_view->setFocus();
                            return;
                        }
                    }
                    runCommand(id);
                    if(m_view)m_view->setFocus();
                }else handlePptAction(this,id);
            });
        }
        const QStringList hints{tr("Chọn nhóm ở danh mục hoặc tìm công cụ. Dùng Kiểm tra tương thích để xem Morph, Animation và font gốc."),
            tr("Chọn hiệu ứng vào/ra; kiểm tra đối tượng, thời lượng và độ trễ trước khi áp dụng."),
            tr("Transition áp dụng giữa các slide, không phải cho từng đối tượng."),
            tr("Bôi đen chữ để định dạng; chọn hộp chữ để thêm Animation."),
            tr("Chọn ảnh trên slide để thay kích thước, xoay, căn chỉnh hoặc tạo Animation."),
            tr("Chọn hình; giữ Shift để chọn nhiều hình khi căn chỉnh hoặc nhóm."),
            tr("Chọn kiểu sơ đồ, sau đó nhập nội dung trong công cụ."),
            tr("Thiết kế bố cục, màu, chuyển slide hoặc thêm trang mới."),
            tr("Xem trước hiệu ứng thật, chọn điểm bắt đầu và cách trình chiếu."),
            tr("Chọn số hàng và cột để chèn bảng mới.")};
        auto hasNativeMorph=[this]{
            if(!m_doc)return false;
            for(const auto& risk:m_doc->featureLoss())if(risk.id=="pptx-morph")return true;
            return false;
        };
        auto displayed=std::make_shared<QList<QToolButton*>>();
        auto refill=[this,cards,category,search,grid,subtitle,moreTasks,intentHint,hints,hasNativeMorph,displayed]{
            QString query=dataassist::foldVietnamese(search->text());
            query.remove(QStringLiteral("toi muon"));
            query.remove(QStringLiteral("lam cho"));
            auto words=query.simplified().split(QLatin1Char(' '),Qt::SkipEmptyParts);
            words.removeAll(QStringLiteral("cua"));
            const int group=category->currentIndex();
            const bool overview=group==0&&words.isEmpty();
            const bool nativeMorph=hasNativeMorph();
            intentHint->setText(nativeMorph&&(group==3||group==4||group==5)?
                (m_doc->canSaveImportedPptx()?tr("PPTX có Morph: dùng công cụ giữ Morph để chỉnh nội dung hoặc hình học. Chỉnh trực tiếp qua engine có thể làm mất hiệu ứng khi lưu."):
                 tr("PPTX có Morph đã bị chỉnh trực tiếp qua engine. Chưa bảo toàn được Morph khi lưu; cần quay lại bản PPTX nguyên gốc.")):
                hints.value(group,hints.first()));
            intentHint->setVisible(words.isEmpty()&&(overview||(nativeMorph&&(group==3||group==4||group==5))));
            QList<QToolButton*> matched,ordered;
            for(auto* card:cards){
                const auto hay=card->property("intentSearch").toString();
                bool match=group==0||card->property("intentGroup").toInt()==group;
                const auto id=card->property("intentId").toString();
                if(nativeMorph&&words.isEmpty()&&(id==QLatin1String("ppt.group")||id==QLatin1String("ppt.ungroup")))match=false;
                for(const auto& word:words)if(!hay.contains(word)){match=false;break;}
                if(match)matched<<card;
            }
            if(words.isEmpty()){
                const auto recommendations=overview?
                    QStringList{QStringLiteral("design"),QStringLiteral("animation"),QStringLiteral("ppt.preview"),QStringLiteral("ppt.compatibility")}:
                    pptintent::recommendedCommands(group,nativeMorph);
                for(const auto& id:recommendations){
                    for(auto* card:matched)if(card->property("intentId").toString()==id&&!ordered.contains(card)){ordered<<card;break;}
                }
                if(group==8||group==2){
                    for(auto* card:matched)if(card->property("intentId").toString()==QLatin1String("ppt.compatibility")){
                        if(!ordered.contains(card))ordered.insert(qMin(2,int(ordered.size())),card);
                        break;
                    }
                }
            }
            // One command per global search result, even if it belongs to
            // several object categories. Keep group-specific labels when browsing.
            QSet<QString> seenCommands;
            for(auto* card:ordered)seenCommands.insert(card->property("intentId").toString());
            for(auto* card:matched){
                if(ordered.contains(card))continue;
                const auto id=card->property("intentId").toString();
                if(group==0&&seenCommands.contains(id))continue;
                ordered<<card;seenCommands.insert(id);
            }
            const bool compact=ordered.size()>4;
            const int visible=compact&&!moreTasks->isChecked()?4:int(ordered.size());
            const auto next=ordered.mid(0,visible);
            if(*displayed!=next){
                // Preserve cards that remain in the same row. Search and
                // expanding recommendations should not hide/reparent the
                // entire visible list, which also disrupts keyboard focus.
                for(int i=0;i<displayed->size();++i){
                    auto* card=displayed->at(i);
                    if(i<next.size()&&next.at(i)==card)continue;
                    grid->removeWidget(card->parentWidget());
                    if(!next.contains(card))card->parentWidget()->hide();
                }
                for(int i=0;i<next.size();++i){
                    if(i<displayed->size()&&displayed->at(i)==next.at(i))continue;
                    auto* wrapper=next[i]->parentWidget();
                    grid->addWidget(wrapper,i,0);wrapper->show();
                }
                *displayed=next;
            }
            moreTasks->setVisible(compact);
            moreTasks->setText(moreTasks->isChecked()?QObject::tr("Thu gọn phương án"):QObject::tr("Xem thêm %1 phương án").arg(qMax(0,int(ordered.size())-4)));
            subtitle->setText(overview?QObject::tr("Tất cả công cụ · %1/%2").arg(visible).arg(ordered.size()):
                ordered.isEmpty()?QObject::tr("Không có phương án phù hợp. Thử từ khóa khác."):
                compact&&!moreTasks->isChecked()?QObject::tr("Gợi ý phù hợp · %1/%2").arg(visible).arg(ordered.size()):
                QObject::tr("%1 phương án · Chọn để thiết lập").arg(visible));
        };
        auto resetMore=[moreTasks]{QSignalBlocker block(moreTasks);moreTasks->setChecked(false);};
        connect(search,&QLineEdit::textChanged,this,[this,category,follow,refill,resetMore,library](const QString& value){
            library->verticalScrollBar()->setValue(0);
            resetMore();
            // A search spans every category. Suppress the redundant refill from
            // currentIndexChanged; a cleared search resumes cached selection.
            {
                QSignalBlocker block(category);
                if(!value.trimmed().isEmpty()){
                    if(!category->property("intentSearching").toBool())
                        category->setProperty("intentBeforeSearch",category->currentIndex());
                    category->setProperty("intentSearching",true);
                    category->setCurrentIndex(0);
                }else if(category->property("intentSearching").toBool()){
                    const int previous=category->property("intentBeforeSearch").toInt();
                    category->setProperty("intentSearching",false);
                    const int target=follow->isChecked()?(m_pptIntentGroup<0?7:m_pptIntentGroup):previous;
                    if(target>=0&&target<category->count())category->setCurrentIndex(target);
                }
            }
            refill();
            if(m_pptIntentRefresh)m_pptIntentRefresh->start();
        });
        connect(category,&QComboBox::currentIndexChanged,this,[this,refill,resetMore,library](int){
            resetMore();refill();library->verticalScrollBar()->setValue(0);
            if(m_pptIntentRefresh)m_pptIntentRefresh->start();
        });
        connect(category,qOverload<int>(&QComboBox::activated),this,[this,category,follow,search,refill,resetMore](int){
            category->setProperty("intentSearching",false);
            follow->setChecked(false);
            // Selecting a group explicitly exits global search, rather than
            // silently filtering the chosen group by the previous query.
            if(!search->text().isEmpty()){
                QSignalBlocker block(search);
                search->clear();
                resetMore();
                refill();
            }
            if(m_pptIntentRefresh)m_pptIntentRefresh->start();
        });
        connect(moreTasks,&QPushButton::toggled,this,[refill](bool){refill();});
        connect(follow,&QCheckBox::toggled,this,[this,category,search,refill,resetMore](bool on){
            if(!on)return;
            category->setProperty("intentSearching",false);
            if(!search->text().isEmpty()){
                QSignalBlocker block(search);
                search->clear();
                resetMore();
                refill();
            }
            if(m_pptIntentRefresh)m_pptIntentRefresh->start();
        });
        category->setCurrentIndex(7); // Slide tools until a real selection context arrives.
        refill();
        libLayout->addStretch(1);library->setWidget(body);pptPanes->addWidget(library);library->hide();
        connect(pptLibraryToggle,&QPushButton::toggled,library,&QWidget::setVisible);
        pptFormatToggle=rightTab(tr("Định dạng"),QStringLiteral("PptFormatPanelHandle"),QStringLiteral("shape"));
        auto* formatScroll=new QScrollArea(pptPaneHost);
        formatScroll->setObjectName(QStringLiteral("PptFormatScroll"));
        formatScroll->setFrameShape(QFrame::NoFrame);formatScroll->setWidgetResizable(true);
        formatScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        pptFormatPanel=new QWidget(formatScroll);
        pptFormatPanel->setObjectName(QStringLiteral("PptFormatPanel"));
        pptFormatPanel->setMinimumWidth(0);
        pptFormatPanel->setAttribute(Qt::WA_StyledBackground,true);
        pptFormatPanel->setStyleSheet(QStringLiteral(
            "QWidget#PptFormatPanel{background:#FBFAF9;border-left:1px solid #E7DDD8;}"
            "QPushButton{background:white;border:1px solid #E7DDD8;border-radius:6px;padding:7px;text-align:left;}"
            "QPushButton:hover{background:#FCEDE6;border-color:#C45530;}"));
        auto* layout=new QVBoxLayout(pptFormatPanel);
        layout->setContentsMargins(10,10,10,10);layout->setSpacing(7);
        auto* heading=new QLabel(tr("Định dạng đối tượng"),pptFormatPanel);
        heading->setStyleSheet(QStringLiteral("font-size:15px;font-weight:700;color:#A94728;"));
        auto* formatTitleRow=new QHBoxLayout;formatTitleRow->addWidget(heading,1);
        auto* closeFormat=new QToolButton(pptFormatPanel);closeFormat->setText(QStringLiteral("×"));
        closeFormat->setToolTip(tr("Thu gọn bảng định dạng"));closeFormat->setAccessibleName(closeFormat->toolTip());
        connect(closeFormat,&QToolButton::clicked,pptFormatToggle,[pptFormatToggle]{pptFormatToggle->setChecked(false);});
        formatTitleRow->addWidget(closeFormat);layout->addLayout(formatTitleRow);
        auto* hint=new QLabel(tr("Chọn hình hoặc ảnh. Shift: chọn nhiều."),pptFormatPanel);
        hint->setWordWrap(true);layout->addWidget(hint);
        QGridLayout* sectionGrid=nullptr;int sectionIndex=0;
        auto section=[&](const QString& name){
            auto* label=new QLabel(name,pptFormatPanel);
            label->setStyleSheet(QStringLiteral("font-weight:600;color:#80523E;padding-top:4px;"));
            layout->addWidget(label);sectionGrid=new QGridLayout;sectionGrid->setSpacing(5);layout->addLayout(sectionGrid);sectionIndex=0;
        };
        auto action=[&](const QString& label,const QString& id,const QString& iconName){
            auto* button=new QPushButton(label,pptFormatPanel);
            button->setIcon(dung::ui::icon(iconName,QColor("#A94728")));
            button->setFocusPolicy(Qt::NoFocus);
            sidebar::placeInspectorButton(sectionGrid,button,sectionIndex,188);
            connect(button,&QPushButton::clicked,this,[this,id]{
                if(!m_pptNotes&&!m_pptMaster&&!m_doc->readOnly())handlePptAction(this,id);
            });
        };
        section(tr("Kích thước và vị trí"));
        action(tr("Đổi kích thước…"),QStringLiteral("ppt.resizeObject"),QStringLiteral("shape"));
        action(tr("Xoay đối tượng…"),QStringLiteral("ppt.rotateObject"),QStringLiteral("rotate"));
        action(tr("Căn chỉnh…"),QStringLiteral("ppt.alignObjects"),QStringLiteral("align-left"));
        section(tr("Sắp xếp và nhóm"));
        action(tr("Đưa lên trước"),QStringLiteral("ppt.layerUp"),QStringLiteral("move-up"));
        action(tr("Đưa xuống sau"),QStringLiteral("ppt.layerDown"),QStringLiteral("move-down"));
        action(tr("Nhóm đối tượng"),QStringLiteral("ppt.group"),QStringLiteral("merge-cells"));
        action(tr("Bỏ nhóm"),QStringLiteral("ppt.ungroup"),QStringLiteral("table"));
        layout->addStretch(1);
        formatScroll->setWidget(pptFormatPanel);
        pptPanes->addWidget(formatScroll);formatScroll->hide();
        connect(pptFormatToggle,&QPushButton::toggled,formatScroll,&QWidget::setVisible);
    }
    if(m_doc->kind()==DocKind::Presentation&&!m_doc->readOnly()){
        m_view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_view,&QWidget::customContextMenuRequested,this,[this](const QPoint& pos){
            if(m_pptNotes||m_pptMaster||m_doc->readOnly())return;
            auto* menu=new QMenu(m_view);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            auto action=[this,menu](const QString& title,const QString& id){
                auto* item=menu->addAction(title);
                connect(item,&QAction::triggered,this,[this,id]{
                    if(m_pptNotes||m_pptMaster||m_doc->readOnly())return;
                    if(id.startsWith(QLatin1String(".uno:")))runCommand(id);
                    else handlePptAction(this,id);
                });
            };
            const bool selected=m_view->graphicSelectionContains(pos);
            if(selected){
                action(tr("Đổi kích thước…"),QStringLiteral("ppt.resizeObject"));
                action(tr("Xoay đối tượng…"),QStringLiteral("ppt.rotateObject"));
                action(tr("Căn chỉnh…"),QStringLiteral("ppt.alignObjects"));
                action(tr("Đưa lên trước"),QStringLiteral("ppt.layerUp"));
                action(tr("Đưa xuống sau"),QStringLiteral("ppt.layerDown"));
                action(tr("Nhóm đối tượng"),QStringLiteral("ppt.group"));
                action(tr("Bỏ nhóm"),QStringLiteral("ppt.ungroup"));
            }else{
                action(tr("Chèn ảnh…"),QStringLiteral("ppt.image"));
                action(tr("Thêm slide"),QStringLiteral(".uno:InsertPage"));
                action(tr("Nhân bản slide"),QStringLiteral(".uno:DuplicatePage"));
            }
            menu->addSeparator();
            auto* format=menu->addAction(tr("Mở bảng định dạng"));
            connect(format,&QAction::triggered,this,[this]{
                if(auto* button=findChild<QPushButton*>(QStringLiteral("PptFormatPanelHandle")))button->setChecked(true);
            });
            auto* animation=menu->addAction(tr("Mở bảng Animation"));
            connect(animation,&QAction::triggered,this,[this]{showAnimationPane(true);});
            if(selected)action(tr("Thêm Animation…"),QStringLiteral("ppt.animationCopy"));
            action(tr("Xem trước slide"),QStringLiteral("ppt.preview"));
            menu->popup(m_view->viewport()->mapToGlobal(pos));
        });
    }
    if(m_doc->kind()==DocKind::Presentation&&!m_doc->readOnly()){
        // Persistent, optional design surface; no additional engine or preview render.
        auto* panel=new QScrollArea(this);
        panel->setObjectName(QStringLiteral("PptQuickDesign"));
        panel->setFrameShape(QFrame::NoFrame);
        panel->setWidgetResizable(true);
        panel->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* body=new QWidget;
        body->setObjectName(QStringLiteral("PptDesignBody"));
        body->setAttribute(Qt::WA_StyledBackground,true);
        body->setStyleSheet(QStringLiteral(
            "QWidget#PptDesignBody{background:#FBFAF9;}"
            "QToolButton{background:white;border:1px solid #E7DDD8;border-radius:7px;padding:3px;color:#334155;}"
            "QToolButton:hover,QToolButton:focus{background:#FCEDE6;border-color:#C45530;}"
            "QPushButton{background:white;border:1px solid #E7DDD8;border-radius:6px;padding:5px;color:#334155;}"
            "QPushButton:hover{background:#FCEDE6;border-color:#C45530;}"));
        auto* layout=new QVBoxLayout(body);
        layout->setContentsMargins(9,10,9,10);layout->setSpacing(7);
        auto* heading=new QLabel(tr("Thiết kế nhanh"),body);
        heading->setStyleSheet(QStringLiteral("font-size:15px;font-weight:700;color:#A94728;"));
        layout->addWidget(heading);
        auto* subtitle=new QLabel(tr("Bố cục slide"),body);
        subtitle->setStyleSheet(QStringLiteral("font-weight:600;"));
        layout->addWidget(subtitle);
        auto* hint=new QLabel(tr("Chọn bố cục cho slide hiện tại. Hình bên dưới là sơ đồ minh họa, không phải bản xem trước tài liệu."),body);
        hint->setWordWrap(true);layout->addWidget(hint);
        auto* grid=new QGridLayout;grid->setSpacing(5);layout->addLayout(grid);
        struct LayoutChoice {int code;QString label;QList<QRect> boxes;};
        // Native Impress AutoLayout values (include/xmloff/autolayout.hxx).
        const LayoutChoice choices[]{
            {0,tr("Trang bìa"),{QRect(12,18,64,9),QRect(22,32,44,7)}},
            {1,tr("Nội dung"),{QRect(8,7,72,8),QRect(8,20,72,28)}},
            {3,tr("Hai cột"),{QRect(8,7,72,8),QRect(8,20,34,28),QRect(46,20,34,28)}},
            {18,tr("Bốn ô"),{QRect(8,7,72,8),QRect(8,19,34,13),QRect(46,19,34,13),QRect(8,35,34,13),QRect(46,35,34,13)}},
            {19,tr("Chỉ tiêu đề"),{QRect(8,7,72,8)}},
            {20,tr("Slide trống"),{}}
        };
        for(int k=0;k<6;++k){
            const auto& choice=choices[k];
            QPixmap pic(88,55);pic.fill(Qt::transparent);
            QPainter p(&pic);p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor("#D6C8C0"),1));p.setBrush(Qt::white);p.drawRoundedRect(QRectF(1,1,86,53),3,3);
            p.setPen(QPen(QColor("#D39881"),1,Qt::DashLine));p.setBrush(QColor("#FAE8DF"));
            for(const auto& rect:choice.boxes)p.drawRoundedRect(QRectF(rect),2,2);
            p.end();
            auto* button=new QToolButton(body);
            button->setText(choice.label);button->setToolTip(choice.label);button->setAccessibleName(choice.label);
            button->setIcon(QIcon(pic));button->setIconSize(QSize(88,55));
            button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            button->setMinimumSize(100,80);button->setFocusPolicy(Qt::NoFocus);
            grid->addWidget(button,k/2,k%2);
            const int code=choice.code;
            connect(button,&QToolButton::clicked,this,[this,code]{
                if(!m_doc||m_doc->readOnly()||m_pptNotes||m_pptMaster||m_rebuildingParts)return;
                m_doc->waitInputIdle();
                const int part=m_doc->currentPart();
                if(part<0||part>=m_doc->partCount()||!m_slides||m_slides->currentRow()!=part)return;
                const auto hash=m_doc->partHash(part);
                if(hash.empty())return;
                const int count=m_doc->partCount();
                if(QMessageBox::question(this,tr("Đổi bố cục slide"),
                    tr("Các khung nội dung có thể được sắp xếp lại. Áp dụng bố cục này cho slide %1?").arg(part+1),
                    QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
                m_doc->waitInputIdle();
                if(m_pptNotes||m_pptMaster||m_doc->readOnly()||m_rebuildingParts||
                   m_doc->partCount()!=count||m_doc->currentPart()!=part||
                   m_slides->currentRow()!=part||m_doc->partHash(part)!=hash)return;
                runCommand(QStringLiteral(".uno:AssignLayout#{\"WhatLayout\":{\"type\":\"long\",\"value\":\"%1\"}}").arg(code));
            });
        }
        auto* note=new QLabel(tr("Đổi bố cục có thể sắp xếp lại các khung nội dung. Dùng Ctrl+Z để hoàn tác. Trở về chế độ slide thường nếu đang chỉnh ghi chú hoặc master."),body);
        note->setWordWrap(true);layout->addWidget(note);
        auto* paletteHeading=new QLabel(tr("Bảng màu chữ"),body);
        paletteHeading->setStyleSheet(QStringLiteral("font-weight:600;padding-top:5px;"));
        layout->addWidget(paletteHeading);
        auto* paletteHint=new QLabel(tr("Bôi đen chữ cần đổi rồi chọn một màu. Mỗi hàng là một bộ màu gợi ý; không tự đổi nền hoặc toàn bộ slide."),body);
        paletteHint->setWordWrap(true);layout->addWidget(paletteHint);
        struct Palette {QString label;const char* colors[4];};
        const Palette palettes[]{
            {tr("Hiện đại"),{"172554","4F46E5","64748B","FFFFFF"}},
            {tr("Học thuật"),{"134E4A","0F766E","475569","FFFFFF"}},
            {tr("Ấm áp"),{"7C2D12","B45309","334155","FFFFFF"}}
        };
        for(const auto& palette:palettes){
            auto* name=new QLabel(palette.label,body);
            layout->addWidget(name);
            auto* colors=new QHBoxLayout;colors->setSpacing(5);
            for(const char* hex:palette.colors){
                const QColor color(QStringLiteral("#")+QString::fromLatin1(hex));
                auto* swatch=new QToolButton(body);
                swatch->setFixedSize(43,30);swatch->setFocusPolicy(Qt::NoFocus);
                swatch->setCursor(Qt::PointingHandCursor);
                swatch->setToolTip(tr("Đổi màu chữ đã chọn sang %1").arg(color.name().toUpper()));
                swatch->setAccessibleName(swatch->toolTip());
                swatch->setStyleSheet(QStringLiteral(
                    "QToolButton{background:%1;border:1px solid #B9B9B9;border-radius:5px;} "
                    "QToolButton:hover{border:2px solid #C45530;}").arg(color.name()));
                colors->addWidget(swatch);
                const unsigned rgb=color.rgb()&0x00FFFFFFu;
                connect(swatch,&QToolButton::clicked,this,[this,rgb]{
                    if(!m_doc||m_doc->readOnly()||m_pptNotes||m_pptMaster||m_rebuildingParts)return;
                    m_doc->waitInputIdle();
                    const int part=m_doc->currentPart();
                    if(!m_slides||part<0||part>=m_doc->partCount()||m_slides->currentRow()!=part)return;
                    if(m_doc->selectionAs("text/plain;charset=utf-8").empty()){
                        QMessageBox::information(this,tr("Bảng màu chữ"),tr("Hãy bôi đen đoạn chữ trên slide trước khi chọn màu."));
                        if(m_view)m_view->setFocus();
                        return;
                    }
                    const auto command=dung::word::fontColor(rgb);
                    m_doc->command(command.first,command.second);
                    if(m_view)m_view->setFocus();
                });
            }
            colors->addStretch(1);layout->addLayout(colors);
        }
        layout->addStretch(1);
        panel->setWidget(body);
        auto* toggle=rightTab(tr("Thiết kế"),QStringLiteral("PptDesignPanelHandle"),QStringLiteral("template"));
        auto* designClose=new QToolButton(body);designClose->setText(QStringLiteral("×"));
        designClose->setToolTip(tr("Thu gọn bảng thiết kế"));designClose->setAccessibleName(designClose->toolTip());
        auto* designTitleRow=new QHBoxLayout;layout->removeWidget(heading);designTitleRow->addWidget(heading,1);designTitleRow->addWidget(designClose);layout->insertLayout(0,designTitleRow);
        connect(designClose,&QToolButton::clicked,toggle,[toggle]{toggle->setChecked(false);});
        toggle->setAccessibleName(tr("Mở hoặc ẩn bảng thiết kế nhanh"));
        toggle->setToolTip(toggle->accessibleName());
        pptPanes->addWidget(panel);
        panel->hide();
        connect(toggle,&QPushButton::toggled,this,[panel,toggle](bool open){
            panel->setVisible(open);
            toggle->setToolTip(open?QObject::tr("Thu gọn bảng thiết kế"):QObject::tr("Mở bảng thiết kế"));
        });
    }
    if(m_doc->kind()==DocKind::Presentation){
        m_animationPane=new QWidget(this);
        m_animationPane->setObjectName(QStringLiteral("PptAnimationPane"));
        m_animationPane->setMinimumWidth(0);
        m_animationPane->setAttribute(Qt::WA_StyledBackground,true);
        m_animationPane->setStyleSheet(QStringLiteral("QWidget#PptAnimationPane{background:#FBFAF9;border-left:1px solid #E7DDD8;} QListWidget{background:white;border:1px solid #E7DDD8;border-radius:6px;} QListWidget::item{padding:6px;}"));
        auto* layout=new QVBoxLayout(m_animationPane);layout->setContentsMargins(10,10,10,10);layout->setSpacing(8);
        auto* heading=new QLabel(tr("Animation"),m_animationPane);
        heading->setStyleSheet(QStringLiteral("font-size:16px;font-weight:700;color:#A94728;"));
        auto* titleRow=new QHBoxLayout;titleRow->addWidget(heading,1);
        auto* close=new QToolButton(m_animationPane);close->setText(QStringLiteral("×"));close->setToolTip(tr("Đóng bảng Animation"));
        close->setAccessibleName(tr("Đóng bảng Animation"));connect(close,&QToolButton::clicked,this,[this]{showAnimationPane(false);});
        titleRow->addWidget(close);layout->addLayout(titleRow);
        auto* toolbar=new QHBoxLayout;
        auto* preview=new QPushButton(tr("▶ Xem trước"),m_animationPane);
        preview->setToolTip(tr("Phát slide hiện tại bằng trình chiếu thật"));
        connect(preview,&QPushButton::clicked,this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.preview"));});
        toolbar->addWidget(preview,1);
        auto* morphPreview=new QPushButton(tr("Morph"),m_animationPane);
        morphPreview->setToolTip(tr("Xem chuyển cảnh Morph từ slide trước vào slide hiện tại"));
        connect(morphPreview,&QPushButton::clicked,this,[this]{handlePptAction(this,QStringLiteral("ppt.previewMorph"));});
        toolbar->addWidget(morphPreview);layout->addLayout(toolbar);
        if(!m_doc->readOnly()){
            auto* addRow=new QHBoxLayout;
            m_animationAdd=new QPushButton(tr("+ Vào"),m_animationPane);
            m_animationExit=new QPushButton(tr("+ Ra"),m_animationPane);
            m_animationAdd->setObjectName(QStringLiteral("PptAnimationAddEntrance"));
            m_animationExit->setObjectName(QStringLiteral("PptAnimationAddExit"));
            m_animationAdd->setToolTip(tr("Chọn đối tượng và hiệu ứng xuất hiện"));
            m_animationExit->setToolTip(tr("Chọn đối tượng và hiệu ứng biến mất"));
            connect(m_animationAdd,&QPushButton::clicked,this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.animationCopy"));});
            connect(m_animationExit,&QPushButton::clicked,this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.animationExitEffect.1"));});
            addRow->addWidget(m_animationAdd,1);addRow->addWidget(m_animationExit,1);layout->addLayout(addRow);
            auto* extraRow=new QHBoxLayout;
            auto* emphasis=new QPushButton(tr("+ Emphasis"),m_animationPane);
            emphasis->setObjectName(QStringLiteral("PptAnimationAddEmphasis"));
            auto* menu=new QMenu(emphasis);
            menu->addAction(tr("Spin · Xoay"),this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.animationEffect.17"));});
            menu->addAction(tr("Grow/Shrink · Đổi kích thước"),this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.animationEffect.18"));});
            emphasis->setMenu(menu);
            auto* path=new QPushButton(tr("+ Motion Path"),m_animationPane);
            path->setObjectName(QStringLiteral("PptAnimationAddPath"));
            connect(path,&QPushButton::clicked,this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.animationEffect.16"));});
            extraRow->addWidget(emphasis,1);extraRow->addWidget(path,1);layout->addLayout(extraRow);
        }
        m_animationSummary=new QLabel(m_animationPane);m_animationSummary->setWordWrap(true);layout->addWidget(m_animationSummary);
        auto* timelineTitle=new QLabel(tr("Thứ tự phát · Timeline"),m_animationPane);
        timelineTitle->setStyleSheet(QStringLiteral("font-weight:600;"));layout->addWidget(timelineTitle);
        auto* legend=new QLabel(tr("Xanh: vào  ·  Cam: ra\nThời gian tính từ lúc mở slide hoặc mỗi lần nhấp."),m_animationPane);
        legend->setWordWrap(true);layout->addWidget(legend);
        auto* sequenceList=new AnimationReorderList(m_animationPane);
        m_animationList=sequenceList;m_animationList->setObjectName(QStringLiteral("PptAnimationInventory"));
        m_animationList->setWordWrap(true);m_animationList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        layout->addWidget(m_animationList,1);
        if(!m_doc->readOnly()){
            auto* timing=new QWidget(m_animationPane);
            timing->setObjectName(QStringLiteral("PptInlineNativeTiming"));
            auto* timingLayout=new QVBoxLayout(timing);timingLayout->setContentsMargins(0,0,0,0);timingLayout->setSpacing(4);
            auto* timingTitle=new QLabel(tr("Chỉnh thời gian · Giữ bản nháp khi đổi slide"),timing);
            timingTitle->setWordWrap(true);timingLayout->addWidget(timingTitle);
            auto* grid=new QGridLayout;grid->setContentsMargins(0,0,0,0);
            auto* delay=new QDoubleSpinBox(timing);auto* duration=new QDoubleSpinBox(timing);
            delay->setObjectName(QStringLiteral("PptNativeDelay"));duration->setObjectName(QStringLiteral("PptNativeDuration"));
            for(auto* spin:{delay,duration}){
                spin->setDecimals(3);spin->setSingleStep(.05);spin->setSuffix(QStringLiteral(" s"));
                spin->setKeyboardTracking(false);spin->setMinimumWidth(0);
            }
            delay->setRange(0,30);duration->setRange(.1,10);
            delay->setAccessibleName(tr("Bắt đầu sau"));duration->setAccessibleName(tr("Thời lượng"));
            grid->addWidget(new QLabel(tr("Bắt đầu"),timing),0,0);grid->addWidget(delay,0,1);
            grid->addWidget(new QLabel(tr("Thời lượng"),timing),1,0);grid->addWidget(duration,1,1);
            timingLayout->addLayout(grid);
            layout->addWidget(timing);timing->hide();
            auto* draft=new QLabel(m_animationPane);draft->setWordWrap(true);
            layout->addWidget(draft);
            auto* apply=new QPushButton(tr("Áp dụng thời gian"),m_animationPane);
            apply->setObjectName(QStringLiteral("PptNativeTimingApply"));
            auto* reset=new QPushButton(tr("Đặt lại tất cả"),m_animationPane);
            reset->setObjectName(QStringLiteral("PptNativeTimingReset"));
            draft->setObjectName(QStringLiteral("PptNativeTimingDraftSummary"));
            apply->setEnabled(false);reset->setEnabled(false);
            auto* actions=new QHBoxLayout;actions->setContentsMargins(0,0,0,0);
            actions->addWidget(reset);actions->addWidget(apply,1);layout->addLayout(actions);
            auto selected=[this]()->QListWidgetItem*{
                auto* item=m_animationList->currentItem();
                if(!item||!m_animationPane->property("nativeAutomaticTimeline").toBool()||
                   m_pptMaster||m_pptNotes||!m_doc->canSaveImportedPptx()||
                   item->data(Qt::UserRole+1).toInt()!=m_doc->currentPart()||
                   !item->data(Qt::UserRole).toUInt())return nullptr;
                return item;
            };
            // Stage changes per verified row, not per focused spin box.
            // The rows belong to one immutable source/slide inventory.
            auto collect=[this]{
                QList<ppttransition::NativeTimingEdit> edits;
                if(!m_animationPane->property("nativeAutomaticTimeline").toBool()||!m_doc->canSaveImportedPptx())return edits;
                const int part=m_doc->currentPart();
                for(int i=0;i<m_animationList->count();++i){
                    const auto* item=m_animationList->item(i);
                    if(!item->data(Qt::UserRole).toUInt()||item->data(Qt::UserRole+1).toInt()!=part)continue;
                    const int oldDelay=item->data(Qt::UserRole+2).toInt(),oldDuration=item->data(Qt::UserRole+3).toInt();
                    const int newDelay=item->data(Qt::UserRole+5).isValid()?item->data(Qt::UserRole+5).toInt():oldDelay;
                    const int newDuration=item->data(Qt::UserRole+6).isValid()?item->data(Qt::UserRole+6).toInt():oldDuration;
                    if(oldDelay!=newDelay||oldDuration!=newDuration)
                        edits.append({item->data(Qt::UserRole).toUInt(),oldDelay,oldDuration,newDelay,newDuration});
                }
                return edits;
            };
            auto refreshApply=[=]{
                const auto* item=selected();int count=0;
                for(const auto& edits:m_nativeTimingDrafts)count+=int(edits.size());
                const bool changed=count>0;
                apply->setEnabled(changed&&m_doc->canSaveImportedPptx()&&!m_pptMaster&&!m_pptNotes);
                reset->setEnabled(changed);
                QString message=changed?tr("%1 hiệu ứng trên %2 slide chưa áp dụng").arg(count).arg(m_nativeTimingDrafts.size()):QString();
                if(item){
                    if(!message.isEmpty())message+=QStringLiteral(" · ");
                    message+=tr("Kết thúc hiệu ứng chọn: %1 s").arg(delay->value()+duration->value(),0,'f',3);
                }
                draft->setText(message);draft->setVisible(!message.isEmpty());
                apply->setText(changed?tr("Áp dụng (%1)").arg(count):tr("Áp dụng thời gian"));
                if(m_animationPane->property("nativeAutomaticTimeline").toBool())
                    refreshNativeTimelinePreview(m_animationList,m_doc->currentPart());
            };
            auto stage=[=]{
                auto* item=selected();if(!item)return;
                if(hasPendingNativeTextDrafts()){
                    const QSignalBlocker bd(delay),bt(duration);
                    delay->setValue(item->data(Qt::UserRole+2).toInt()/1000.0);
                    duration->setValue(item->data(Qt::UserRole+3).toInt()/1000.0);
                    showPptIntent(3);
                    QMessageBox::information(this,tr("Chữ chưa áp dụng"),tr("Áp dụng hoặc bỏ bản nháp chữ trước khi chỉnh Animation."));
                    return;
                }
                if(m_nativeTimingDrafts.isEmpty()){
                    const auto source=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
                    m_nativeTimingDraftFingerprint=ppttransition::sourceFingerprint(source);
                    if(m_nativeTimingDraftFingerprint.isEmpty()){
                        QMessageBox::warning(this,tr("Chỉnh Animation"),tr("Không xác minh được PPTX gốc."));return;
                    }
                }
                item->setData(Qt::UserRole+5,qRound(delay->value()*1000));
                item->setData(Qt::UserRole+6,qRound(duration->value()*1000));
                const auto edits=collect();const int slide=m_doc->currentPart()+1;
                if(edits.isEmpty())m_nativeTimingDrafts.remove(slide);
                else m_nativeTimingDrafts.insert(slide,edits);
                if(m_nativeTimingDrafts.isEmpty())m_nativeTimingDraftFingerprint.clear();
                refreshApply();
            };
            connect(m_animationList,&QListWidget::currentItemChanged,this,[=](QListWidgetItem*,QListWidgetItem*){
                const auto* item=selected();timing->setVisible(item!=nullptr);
                if(item){
                    const QSignalBlocker bd(delay),bt(duration);
                    delay->setMinimum(item->data(Qt::UserRole+4).toInt()/1000.0);
                    delay->setValue((item->data(Qt::UserRole+5).isValid()?item->data(Qt::UserRole+5):item->data(Qt::UserRole+2)).toInt()/1000.0);
                    duration->setValue((item->data(Qt::UserRole+6).isValid()?item->data(Qt::UserRole+6):item->data(Qt::UserRole+3)).toInt()/1000.0);
                }
                refreshApply();
            });
            connect(reset,&QPushButton::clicked,this,[=]{
                const auto* item=selected();
                m_nativeTimingDrafts.clear();m_nativeTimingDraftFingerprint.clear();
                for(int i=0;i<m_animationList->count();++i){
                    auto* row=m_animationList->item(i);
                    row->setData(Qt::UserRole+5,QVariant());row->setData(Qt::UserRole+6,QVariant());
                }
                if(item){
                    const QSignalBlocker bd(delay),bt(duration);
                    delay->setValue(item->data(Qt::UserRole+2).toInt()/1000.0);
                    duration->setValue(item->data(Qt::UserRole+3).toInt()/1000.0);
                }
                refreshApply();
            });
            connect(delay,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[=](double){stage();});
            connect(duration,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[=](double){stage();});
            connect(apply,&QPushButton::clicked,this,[=]{
                if(property("pptActionBusy").toBool())return;
                auto* item=selected();
                const int part=m_doc->currentPart();
                const auto shape=item?item->data(Qt::UserRole).toUInt():0U;
                if(item){delay->interpretText();duration->interpretText();stage();}
                const auto edits=m_nativeTimingDrafts;
                if(edits.isEmpty())return;
                const QPointer<DocumentTab> safe(this);
                struct Busy {QPointer<DocumentTab> tab;~Busy(){if(tab)tab->setProperty("pptActionBusy",false);}} busy{safe};
                setProperty("pptActionBusy",true);m_doc->waitInputIdle();
                if(!safe)return;
                if(!m_doc->canSaveImportedPptx()){
                    QMessageBox::warning(this,tr("Animation chưa áp dụng"),
                        tr("Bản PPTX đã thay đổi ngoài trình chỉnh Animation. Bản nháp vẫn được giữ; đặt lại bản nháp trước khi lưu hoặc tiếp tục chỉnh sửa."));return;
                }
                if(m_doc->currentPart()!=part)return;
                const auto source=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
                const QFileInfo file(source);
                const auto nativeKey=QByteArray("native:")+source.toUtf8()+':'+QByteArray::number(file.size())+':'+
                    QByteArray::number(file.lastModified().toMSecsSinceEpoch())+':'+QByteArray::number(part);
                if(item&&nativeKey!=m_animationInventoryKey){
                    timing->hide();scheduleAnimationPaneRefresh();return;
                }
                const auto fingerprint=m_nativeTimingDraftFingerprint;
                QTemporaryDir temp;
                if(fingerprint.isEmpty()||!temp.isValid()){
                    QMessageBox::warning(this,tr("Chỉnh Animation"),tr("Không đọc được PPTX hoặc không tạo được bản tạm."));return;
                }
                const auto dest=temp.filePath(QStringLiteral("native-inline-timing.pptx"));
                const auto result=ppttransition::createNativeAutomaticTimingDeckCopy(source,dest,edits,fingerprint);
                if(!result.ok){QMessageBox::warning(this,tr("Chỉnh Animation"),result.error);return;}
                // Only a navigation hint, never an edit target in the new tab.
                m_animationPane->setProperty("restoreNativeShape",shape);
                m_animationPane->setProperty("restoreNativePart",part);
                setProperty("nativeTimingApplying",true);
                emit applyPresentationRequested(dest,part,0);
                if(safe){
                    setProperty("nativeTimingApplying",false);
                    m_animationPane->setProperty("restoreNativeShape",QVariant());m_animationPane->setProperty("restoreNativePart",QVariant());
                }
            });
            // Explicit apply only: selecting another row discards uncommitted
            // values, without writing the engine document or source package.
            auto* inlineSequence=new QWidget(m_animationPane);
            inlineSequence->setObjectName(QStringLiteral("PptInlineSequenceTiming"));
            auto* inlineLayout=new QVBoxLayout(inlineSequence);
            inlineLayout->setContentsMargins(0,0,0,0);inlineLayout->setSpacing(4);
            auto* inlineTitle=new QLabel(tr("Thời gian của hiệu ứng chọn"),inlineSequence);
            inlineTitle->setWordWrap(true);inlineLayout->addWidget(inlineTitle);
            auto* inlineGrid=new QGridLayout;
            auto* inlineDelay=new QDoubleSpinBox(inlineSequence);
            auto* inlineDuration=new QDoubleSpinBox(inlineSequence);
            for(auto* field:{inlineDelay,inlineDuration}){
                field->setDecimals(3);field->setSingleStep(.05);field->setSuffix(QStringLiteral(" s"));
                field->setKeyboardTracking(false);field->setMinimumWidth(0);
            }
            inlineDelay->setRange(0,30);inlineDuration->setRange(.1,10);
            inlineGrid->addWidget(new QLabel(tr("Độ trễ"),inlineSequence),0,0);inlineGrid->addWidget(inlineDelay,0,1);
            inlineGrid->addWidget(new QLabel(tr("Một lượt"),inlineSequence),1,0);inlineGrid->addWidget(inlineDuration,1,1);
            inlineLayout->addLayout(inlineGrid);
            auto* inlineSpin=new QSpinBox(inlineSequence);inlineSpin->setRange(-3600,3600);inlineSpin->setSuffix(QStringLiteral("°"));
            auto* inlineScale=new QSpinBox(inlineSequence);inlineScale->setRange(1,1000);inlineScale->setSuffix(QStringLiteral("%"));
            auto* spinLabel=new QLabel(tr("Góc xoay"),inlineSequence);auto* scaleLabel=new QLabel(tr("Kích thước"),inlineSequence);
            inlineGrid->addWidget(spinLabel,2,0);inlineGrid->addWidget(inlineSpin,2,1);
            inlineGrid->addWidget(scaleLabel,3,0);inlineGrid->addWidget(inlineScale,3,1);
            auto* inlineTrigger=new QComboBox(inlineSequence);inlineTrigger->addItem(tr("Khi nhấp"),int(ppttransition::AnimationTrigger::Click));
            inlineTrigger->addItem(tr("Cùng hiệu ứng trước"),int(ppttransition::AnimationTrigger::WithPrevious));
            inlineTrigger->addItem(tr("Sau hiệu ứng trước"),int(ppttransition::AnimationTrigger::AfterPrevious));
            inlineGrid->addWidget(new QLabel(tr("Bắt đầu"),inlineSequence),4,0);inlineGrid->addWidget(inlineTrigger,4,1);
            auto* pathLabel=new QLabel(tr("Motion Path"),inlineSequence);auto* inlinePath=new QLineEdit(inlineSequence);
            inlinePath->setMaxLength(4096);inlinePath->setMinimumWidth(0);inlinePath->setToolTip(tr("Đường tương đối: M 0 0 L 0.25 0 E. Hỗ trợ đường thẳng L và Bézier C."));
            inlineGrid->addWidget(pathLabel,5,0,1,2);inlineGrid->addWidget(inlinePath,6,0,1,2);
            auto* inlineAdvanced=new QToolButton(inlineSequence);inlineAdvanced->setText(tr("Nâng cao"));
            inlineAdvanced->setCheckable(true);inlineAdvanced->setArrowType(Qt::RightArrow);
            inlineAdvanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);inlineLayout->addWidget(inlineAdvanced);
            auto* advancedBody=new QWidget(inlineSequence);auto* advancedGrid=new QGridLayout(advancedBody);
            advancedGrid->setContentsMargins(0,0,0,0);
            auto* inlineRepeat=new QSpinBox(advancedBody);inlineRepeat->setRange(1,20);inlineRepeat->setSuffix(tr(" lần"));
            auto* inlineStart=new QSpinBox(advancedBody);auto* inlineEnd=new QSpinBox(advancedBody);
            for(auto* field:{inlineStart,inlineEnd}){field->setRange(0,100);field->setSuffix(QStringLiteral("%"));}
            for(auto* field:{inlineSpin,inlineScale,inlineRepeat,inlineStart,inlineEnd})field->setKeyboardTracking(false);
            auto* inlineReverse=new QCheckBox(tr("Tự đảo chiều"),advancedBody);
            auto* inlineHold=new QCheckBox(tr("Giữ trạng thái cuối"),advancedBody);
            advancedGrid->addWidget(new QLabel(tr("Lặp"),advancedBody),0,0);advancedGrid->addWidget(inlineRepeat,0,1);
            advancedGrid->addWidget(new QLabel(tr("Smooth Start"),advancedBody),1,0);advancedGrid->addWidget(inlineStart,1,1);
            advancedGrid->addWidget(new QLabel(tr("Smooth End"),advancedBody),2,0);advancedGrid->addWidget(inlineEnd,2,1);
            advancedGrid->addWidget(inlineReverse,3,0,1,2);advancedGrid->addWidget(inlineHold,4,0,1,2);
            inlineLayout->addWidget(advancedBody);advancedBody->hide();
            connect(inlineAdvanced,&QToolButton::toggled,this,[=](bool open){
                advancedBody->setVisible(open);inlineAdvanced->setArrowType(open?Qt::DownArrow:Qt::RightArrow);
            });
            auto* inlineHint=new QLabel(inlineSequence);inlineHint->setWordWrap(true);inlineLayout->addWidget(inlineHint);
            auto* inlineApply=new QPushButton(tr("Áp dụng"),inlineSequence);
            auto* inlineReset=new QPushButton(tr("Hoàn tác nhập"),inlineSequence);
            auto* orderRow=new QHBoxLayout;
            auto* inlineUp=new QPushButton(tr("↑ Lên"),inlineSequence);auto* inlineDown=new QPushButton(tr("↓ Xuống"),inlineSequence);
            inlineUp->setToolTip(tr("Đưa hiệu ứng lên một dòng, giữ chế độ bắt đầu tại từng vị trí."));
            inlineDown->setToolTip(tr("Đưa hiệu ứng xuống một dòng, giữ chế độ bắt đầu tại từng vị trí."));
            orderRow->addWidget(inlineUp,1);orderRow->addWidget(inlineDown,1);inlineLayout->addLayout(orderRow);
            auto* inlineActions=new QHBoxLayout;inlineActions->addWidget(inlineReset);inlineActions->addWidget(inlineApply,1);
            inlineLayout->addLayout(inlineActions);layout->addWidget(inlineSequence);inlineSequence->hide();
            auto inlineSelected=[this]()->QListWidgetItem*{
                auto* item=m_animationList->currentItem();
                if(!item||m_pptMaster||m_pptNotes||!m_doc->canSaveImportedPptx()||
                   !m_animationPane->property("nativeAuthorableTimeline").toBool()||
                   m_animationPane->property("nativeAutomaticTimeline").toBool()||
                   item->data(Qt::UserRole+9).toInt()!=m_doc->currentPart()||
                   !item->data(Qt::UserRole+8).toUInt()||!item->data(Qt::UserRole+10).isValid())return nullptr;
                return item;
            };
            auto inlineUpdate=[=]{
                const auto* item=inlineSelected();
                if(!item){inlineApply->setEnabled(false);inlineReset->setEnabled(false);inlineUp->setEnabled(false);inlineDown->setEnabled(false);return;}
                const bool timed=item->data(Qt::UserRole+12).toBool();
                const bool emphasis=item->data(Qt::UserRole+15).toBool();
                const bool spin=item->data(Qt::UserRole+16).toInt()!=0,scale=item->data(Qt::UserRole+17).toInt()!=0;
                const bool motion=!item->data(Qt::UserRole+22).toString().isEmpty();
                const bool dirty=inlineTrigger->currentData().toInt()!=item->data(Qt::UserRole+21).toInt()||
                    (motion&&inlinePath->text().trimmed()!=item->data(Qt::UserRole+22).toString())||
                    qRound(inlineDelay->value()*1000)!=item->data(Qt::UserRole+10).toInt()||
                    (timed&&qRound(inlineDuration->value()*1000)!=item->data(Qt::UserRole+11).toInt())||
                    (spin&&inlineSpin->value()!=item->data(Qt::UserRole+16).toInt())||
                    (scale&&inlineScale->value()!=item->data(Qt::UserRole+17).toInt())||
                    (emphasis&&(inlineRepeat->value()!=item->data(Qt::UserRole+13).toInt()||
                        inlineReverse->isChecked()!=item->data(Qt::UserRole+14).toBool()||
                        inlineStart->value()!=item->data(Qt::UserRole+18).toInt()||
                        inlineEnd->value()!=item->data(Qt::UserRole+19).toInt()||
                        inlineHold->isChecked()!=item->data(Qt::UserRole+20).toBool()));
                const int repeats=emphasis?inlineRepeat->value():1;
                const bool reverse=emphasis&&inlineReverse->isChecked();
                inlineHint->setText(tr("Tổng phát: %1 s · Đổi dòng sẽ bỏ phần chưa áp dụng.")
                    .arg(timed?inlineDuration->value()*repeats*(reverse?2:1):.001,0,'f',3));
                const bool valid=(!spin||inlineSpin->value()!=0)&&(!emphasis||inlineStart->value()+inlineEnd->value()<=100)&&(!motion||!inlinePath->text().trimmed().isEmpty());
                if(!valid)inlineHint->setText(tr("Kiểm tra góc xoay, Motion Path và tổng Smooth Start/End (tối đa 100%)."));
                inlineApply->setEnabled(dirty&&valid);inlineReset->setEnabled(dirty);
                const int row=m_animationList->row(item);
                inlineUp->setEnabled(!dirty&&row>0);inlineDown->setEnabled(!dirty&&row+1<m_animationList->count());
                // Recalculate the complete sequence from the cached source
                // metadata, not the zip or the renderer, while editing.
                QList<ppttransition::AnimationOptions> candidate;
                for(int i=0;i<m_animationList->count();++i){
                    const auto* entry=m_animationList->item(i);
                    if(!entry->data(Qt::UserRole+26).isValid())break;
                    ppttransition::AnimationOptions o;
                    o.shapeId=entry->data(Qt::UserRole+8).toUInt();
                    o.delayMs=entry->data(Qt::UserRole+10).toInt();o.durationMs=entry->data(Qt::UserRole+11).toInt();
                    o.repeatCount=entry->data(Qt::UserRole+13).toInt();o.autoReverse=entry->data(Qt::UserRole+14).toBool();
                    o.spinDegrees=entry->data(Qt::UserRole+16).toInt();o.scalePercent=entry->data(Qt::UserRole+17).toInt();
                    o.smoothStart=entry->data(Qt::UserRole+18).toInt();o.smoothEnd=entry->data(Qt::UserRole+19).toInt();
                    o.holdFinal=entry->data(Qt::UserRole+20).toBool();
                    o.trigger=ppttransition::AnimationTrigger(entry->data(Qt::UserRole+21).toInt());o.motionPath=entry->data(Qt::UserRole+22).toString();
                    o.filter=ppttransition::AnimationFilter(entry->data(Qt::UserRole+26).toInt());
                    o.fade=entry->data(Qt::UserRole+27).toBool();o.exit=entry->data(Qt::UserRole+28).toBool();
                    if(i==row){
                        o.delayMs=qRound(inlineDelay->value()*1000);if(timed)o.durationMs=qRound(inlineDuration->value()*1000);
                        if(row>0)o.trigger=ppttransition::AnimationTrigger(inlineTrigger->currentData().toInt());
                        if(motion)o.motionPath=inlinePath->text().trimmed();
                        if(spin)o.spinDegrees=inlineSpin->value();if(scale)o.scalePercent=inlineScale->value();
                        if(emphasis){o.repeatCount=repeats;o.autoReverse=reverse;o.holdFinal=inlineHold->isChecked();o.smoothStart=inlineStart->value();o.smoothEnd=inlineEnd->value();}
                    }
                    candidate.append(o);
                }
                QList<ppttransition::AnimationTiming> plan;
                const auto planned=ppttransition::planAnimation(candidate,&plan);
                const bool previewValid=valid&&candidate.size()==m_animationList->count()&&planned.ok;
                if(valid&&!previewValid){inlineApply->setEnabled(false);inlineHint->setText(planned.ok?tr("Danh sách timing chưa đầy đủ."):planned.error);}
                QHash<int,int> scales;
                if(previewValid)for(const auto& timing:plan)scales[timing.click]=qMax(scales.value(timing.click,1000),timing.endMs);
                for(int i=0;i<m_animationList->count();++i){
                    auto* entry=m_animationList->item(i);
                    auto* graphic=dynamic_cast<AnimationTimelineRow*>(m_animationList->itemWidget(entry));if(!graphic)continue;
                    const int oldStart=entry->data(Qt::UserRole+23).toInt(),oldEnd=entry->data(Qt::UserRole+24).toInt();
                    const int oldScale=entry->data(Qt::UserRole+25).toInt();
                    if(previewValid){
                        const auto& t=plan[i];graphic->setSequenceDraft(t.startMs,t.endMs,scales.value(t.click,1000),dirty&&(i==row||t.startMs!=oldStart||t.endMs!=oldEnd));
                    }else graphic->setSequenceDraft(oldStart,oldEnd,oldScale,false);
                }
            };
            auto inlineLoad=[=]{
                const auto* item=inlineSelected();inlineSequence->setVisible(item!=nullptr);
                if(item){
                    const QSignalBlocker bd(inlineDelay),bt(inlineDuration);
                    inlineDelay->setValue(item->data(Qt::UserRole+10).toInt()/1000.0);
                    inlineDuration->setValue(item->data(Qt::UserRole+11).toInt()/1000.0);
                    inlineDuration->setEnabled(item->data(Qt::UserRole+12).toBool());
                    const QSignalBlocker bs(inlineSpin),bz(inlineScale),br(inlineRepeat),ba(inlineStart),be(inlineEnd),bv(inlineReverse),bh(inlineHold),bc(inlineAdvanced),btr(inlineTrigger),bp(inlinePath);
                    inlineTrigger->setCurrentIndex(inlineTrigger->findData(item->data(Qt::UserRole+21).toInt()));
                    inlineTrigger->setEnabled(m_animationList->row(item)>0);
                    const auto path=item->data(Qt::UserRole+22).toString();inlinePath->setText(path);inlinePath->setVisible(!path.isEmpty());pathLabel->setVisible(!path.isEmpty());
                    const bool emphasis=item->data(Qt::UserRole+15).toBool();
                    const int spin=item->data(Qt::UserRole+16).toInt(),scale=item->data(Qt::UserRole+17).toInt();
                    spinLabel->setVisible(spin!=0);inlineSpin->setVisible(spin!=0);inlineSpin->setValue(spin?spin:360);
                    scaleLabel->setVisible(scale!=0);inlineScale->setVisible(scale!=0);inlineScale->setValue(scale?scale:150);
                    inlineRepeat->setValue(qMax(1,item->data(Qt::UserRole+13).toInt()));inlineReverse->setChecked(item->data(Qt::UserRole+14).toBool());
                    inlineStart->setValue(item->data(Qt::UserRole+18).toInt());inlineEnd->setValue(item->data(Qt::UserRole+19).toInt());inlineHold->setChecked(item->data(Qt::UserRole+20).toBool());
                    const bool open=emphasis&&(inlineRepeat->value()>1||inlineReverse->isChecked()||inlineStart->value()||inlineEnd->value()||!inlineHold->isChecked());
                    inlineAdvanced->setVisible(emphasis);inlineAdvanced->setChecked(open);inlineAdvanced->setArrowType(open?Qt::DownArrow:Qt::RightArrow);advancedBody->setVisible(open);
                }
                inlineUpdate();
            };
            connect(m_animationList,&QListWidget::currentItemChanged,this,[=](QListWidgetItem*,QListWidgetItem* previous){
                if(previous&&previous->data(Qt::UserRole+23).isValid()){
                    if(auto* graphic=dynamic_cast<AnimationTimelineRow*>(m_animationList->itemWidget(previous)))
                        graphic->setSequenceDraft(previous->data(Qt::UserRole+23).toInt(),previous->data(Qt::UserRole+24).toInt(),previous->data(Qt::UserRole+25).toInt(),false);
                }
                inlineLoad();
            });
            connect(inlineReset,&QPushButton::clicked,this,inlineLoad);
            connect(inlineDelay,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[=](double){inlineUpdate();});
            connect(inlineDuration,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[=](double){inlineUpdate();});
            for(auto* field:{inlineSpin,inlineScale,inlineRepeat,inlineStart,inlineEnd})connect(field,&QSpinBox::valueChanged,this,[=](int){inlineUpdate();});
            for(auto* field:{inlineReverse,inlineHold})connect(field,&QCheckBox::toggled,this,[=](bool){inlineUpdate();});
            connect(inlineTrigger,&QComboBox::currentIndexChanged,this,[=](int){inlineUpdate();});
            connect(inlinePath,&QLineEdit::textChanged,this,[=](const QString&){inlineUpdate();});
            auto commitInline=[=](int move){
                if(property("pptActionBusy").toBool())return;
                if(move&&inlineReset->isEnabled()){inlineHint->setText(tr("Áp dụng hoặc hoàn tác thông số trước khi đổi thứ tự."));return;}
                if(hasPendingNativeTextDrafts()||hasPendingNativeTimingDrafts()){
                    inlineHint->setText(tr("Áp dụng hoặc đặt lại bản nháp khác trước."));return;
                }
                const auto* item=inlineSelected();if(!item)return;
                inlineDelay->interpretText();inlineDuration->interpretText();
                const int part=m_doc->currentPart(),row=m_animationList->row(item);
                const unsigned target=item->data(Qt::UserRole+8).toUInt();
                const int oldDelay=item->data(Qt::UserRole+10).toInt(),oldDuration=item->data(Qt::UserRole+11).toInt();
                const int newDelay=qRound(inlineDelay->value()*1000),newDuration=qRound(inlineDuration->value()*1000);
                const bool timed=item->data(Qt::UserRole+12).toBool();
                for(auto* field:{inlineSpin,inlineScale,inlineRepeat,inlineStart,inlineEnd})field->interpretText();
                const int spin=inlineSpin->value(),scale=inlineScale->value(),repeat=inlineRepeat->value(),start=inlineStart->value(),end=inlineEnd->value();
                const bool reverse=inlineReverse->isChecked(),hold=inlineHold->isChecked();
                const int trigger=inlineTrigger->currentData().toInt();const QString motionPath=inlinePath->text().trimmed();
                const auto selectedKey=m_animationInventoryKey;
                const QPointer<DocumentTab> safe(this);
                struct Busy {QPointer<DocumentTab> tab;~Busy(){if(tab)tab->setProperty("pptActionBusy",false);}} busy{safe};
                setProperty("pptActionBusy",true);m_doc->waitInputIdle();
                if(!safe)return;
                if(m_doc->currentPart()!=part||!m_doc->canSaveImportedPptx())return;
                const auto source=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
                const QFileInfo file(source);
                const auto nativeKey=QByteArray("native:")+source.toUtf8()+':'+QByteArray::number(file.size())+':'+
                    QByteArray::number(file.lastModified().toMSecsSinceEpoch())+':'+QByteArray::number(part);
                if(nativeKey!=selectedKey||nativeKey!=m_animationInventoryKey){inlineSequence->hide();scheduleAnimationPaneRefresh();return;}
                const auto fingerprint=ppttransition::sourceFingerprint(source);
                QList<ppttransition::AnimationOptions> options;
                const auto loaded=ppttransition::readAnimationSequence(source,part+1,&options);
                if(fingerprint.isEmpty()||!loaded.ok||row<0||row>=options.size()||options[row].shapeId!=target||
                    options[row].delayMs!=oldDelay||options[row].durationMs!=oldDuration){
                    inlineHint->setText(tr("Timing gốc đã thay đổi; mở lại bảng Animation."));return;
                }
                auto& option=options[row];option.delayMs=newDelay;if(timed)option.durationMs=newDuration;
                if(row>0)option.trigger=ppttransition::AnimationTrigger(trigger);
                if(!option.motionPath.isEmpty()){if(motionPath.isEmpty()){inlineHint->setText(tr("Motion Path không được để trống."));return;}option.motionPath=motionPath;}
                if(ppttransition::emphasisEffect(option)){
                    if(option.spinDegrees){if(!spin){inlineHint->setText(tr("Góc xoay phải khác 0."));return;}option.spinDegrees=spin;}
                    if(option.scalePercent)option.scalePercent=scale;
                    option.repeatCount=repeat;option.autoReverse=reverse;option.holdFinal=hold;
                    option.smoothStart=start;option.smoothEnd=end;
                }
                if(move){const auto moved=ppttransition::moveAnimationSlot(&options,row,move);if(!moved.ok){inlineHint->setText(moved.error);return;}}
                QList<ppttransition::AnimationTiming> plan;
                const auto valid=ppttransition::planAnimation(options,&plan);
                if(!valid.ok){inlineHint->setText(valid.error);return;}
                QTemporaryDir temp;
                if(!temp.isValid()){inlineHint->setText(tr("Không tạo được bản làm việc tạm."));return;}
                const auto dest=temp.filePath(QStringLiteral("inline-sequence.pptx"));
                const auto result=ppttransition::createReplaceAnimationSequenceCopy(source,dest,part+1,options,fingerprint);
                if(!result.ok){inlineHint->setText(result.error);return;}
                emit applyPresentationRequested(dest,part,0);
            };
            connect(inlineApply,&QPushButton::clicked,this,[=]{commitInline(0);});
            connect(inlineUp,&QPushButton::clicked,this,[=]{commitInline(-1);});
            connect(inlineDown,&QPushButton::clicked,this,[=]{commitInline(1);});
            sequenceList->canReorder=[=]{return inlineSelected()!=nullptr&&!inlineReset->isEnabled()&&!property("pptActionBusy").toBool()&&!hasPendingNativeTextDrafts()&&!hasPendingNativeTimingDrafts();};
            sequenceList->reorder=commitInline;
            sequenceList->canResize=[=]{return inlineSelected()!=nullptr&&!inlineReset->isEnabled()&&!property("pptActionBusy").toBool();};
            sequenceList->resizeDuration=[=](int ms){if(inlineSelected())inlineDuration->setValue(ms/1000.0);};
            sequenceList->shiftDelay=[=](int ms){if(inlineSelected())inlineDelay->setValue(ms/1000.0);};
            sequenceList->setToolTip(tr("Kéo dòng để đổi thứ tự. Chọn hiệu ứng rồi kéo thân thanh để chỉnh độ trễ hoặc đầu phải để chỉnh thời lượng. Alt: bước 1 ms. Bấm Áp dụng để lưu."));
            auto* clear=new QPushButton(tr("Xóa Animation…"),m_animationPane);
            connect(clear,&QPushButton::clicked,this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.clearAnimationCopy"));});
            layout->addWidget(clear);
            auto* edit=new QPushButton(tr("Chỉnh Animation…"),m_animationPane);
            edit->setObjectName(QStringLiteral("PptAnimationEdit"));
            edit->setToolTip(tr("Chỉnh từng hiệu ứng đã xác minh, thời lượng, độ trễ và thứ tự."));
            auto editSelected=[this](QListWidgetItem* item){
                if(m_pptMaster||m_pptNotes)return;
                if(item&&m_animationPane->property("nativeAuthorableTimeline").toBool()){
                    const auto target=item->data(Qt::UserRole+8).toUInt();
                    const int part=item->data(Qt::UserRole+9).toInt();
                    const int row=m_animationList->row(item);
                    if(target&&part==m_doc->currentPart()&&row>=0){
                        handlePptAction(this,QStringLiteral("ppt.animationEdit.row.%1.%2.%3").arg(part).arg(row).arg(target));return;
                    }
                }
                if(item&&m_animationPane->property("nativeAutomaticTimeline").toBool()){
                    const auto shape=item->data(Qt::UserRole).toUInt();
                    const auto part=item->data(Qt::UserRole+1).toInt();
                    if(shape){
                        handlePptAction(this,QStringLiteral("ppt.animationEdit.native.%1.%2").arg(part).arg(shape));return;
                    }
                }
                handlePptAction(this,QStringLiteral("ppt.animationEdit"));
            };
            connect(edit,&QPushButton::clicked,this,[this,editSelected]{editSelected(m_animationList->currentItem());});
            layout->addWidget(edit);
            connect(m_animationList,&QListWidget::itemDoubleClicked,this,editSelected);
            auto* replace=new QPushButton(tr("Thay danh sách…"),m_animationPane);
            replace->setToolTip(tr("Thay toàn bộ Animation trên slide này, có xác nhận."));
            connect(replace,&QPushButton::clicked,this,[this]{if(!m_pptMaster&&!m_pptNotes)handlePptAction(this,QStringLiteral("ppt.animationReplace"));});
            layout->addWidget(replace);
        }
        auto* note=new QLabel(tr("Chọn + Vào/+ Ra để thêm; nhấp đúp danh sách để chỉnh hiệu ứng đã xác minh. Timeline hiển thị thời gian tự chạy hoặc theo từng lần nhấp."),m_animationPane);
        note->setWordWrap(true);layout->addWidget(note);
        m_animationToggle=rightTab(tr("Animation"),QStringLiteral("PptAnimationPanelHandle"),QStringLiteral("play"));
        pptPanes->addWidget(m_animationPane);m_animationPane->hide();
        m_animationRefresh=new QTimer(this);m_animationRefresh->setSingleShot(true);m_animationRefresh->setInterval(250);
        connect(m_animationRefresh,&QTimer::timeout,this,&DocumentTab::refreshAnimationPane);
        connect(m_animationToggle,&QPushButton::toggled,this,[this](bool open){
            m_animationPane->setVisible(open);
            if(open)scheduleAnimationPaneRefresh();else m_animationRefresh->stop();
        });
        // Exactly one visible pane, with the selected tab still clickable to collapse.
        const QList<QPushButton*> tabs{pptLibraryToggle,pptFormatToggle,
            findChild<QPushButton*>(QStringLiteral("PptDesignPanelHandle")),m_animationToggle};
        for(auto* tab:tabs)if(tab)connect(tab,&QPushButton::toggled,this,[tabs,tab](bool open){
            if(open)for(auto* other:tabs)if(other&&other!=tab)other->setChecked(false);
        });
        for(auto* tab:tabs)if(tab)connect(tab,&QPushButton::toggled,this,[tabs,pptPaneHost,pptSplit](bool){
            bool any=false;for(auto* b:tabs)if(b&&b->isChecked())any=true;
            const bool wasHidden=pptPaneHost->isHidden();
            shell::revealPanel(pptPaneHost,any,false,[&]{
            pptPaneHost->setVisible(any);
            if(any&&wasHidden){
                const int preferred=pptPaneHost->property("preferredInspectorWidth").toInt();
                const int width=preferred>0?qBound(208,preferred,360):qBound(208,pptSplit->width()/4,260);
                const int available=qMax(208,pptSplit->width()-200-pptSplit->handleWidth());
                const int target=qMin(width,available);
                pptSplit->setSizes({qMax(200,pptSplit->width()-target),target});
            }
            });
        });
        pptRailActions->addStretch(1);
        auto* fit=new QPushButton(pptRail);
        fit->setObjectName(QStringLiteral("PptFitSlide"));
        fit->setText(QStringLiteral("↔"));fit->setFixedSize(32,32);
        fit->setFocusPolicy(Qt::NoFocus);fit->setAccessibleName(tr("Vừa khít slide"));
        fit->setToolTip(tr("Vừa khít slide với vùng làm việc"));
        connect(fit,&QPushButton::clicked,this,[this]{if(m_view&&!m_view->interactionActive())m_view->fitToViewport();});
        pptRailActions->addWidget(fit);
        middle->addWidget(pptRail);
        if(pptLibraryToggle){
            // Keep the contextual assistant discoverable on every editable PPT tab.
            m_pptIntentRefresh=new QTimer(this);
            m_pptIntentRefresh->setSingleShot(true);m_pptIntentRefresh->setInterval(100);
            connect(m_pptIntentRefresh,&QTimer::timeout,this,[this]{
                if(!isVisible()||m_pptMaster||m_pptNotes||m_rebuildingParts||
                   readOnly()||property("pptActionBusy").toBool()||QApplication::activeModalWidget()||
                   !m_view)return;
                if(m_view->interactionActive()||!m_doc->inputIdleFor(100)){
                    m_pptIntentRefresh->start(100);return;
                }
                auto* host=findChild<QWidget*>(QStringLiteral("PptInspector"));
                auto* handle=findChild<QPushButton*>(QStringLiteral("PptLibraryPanelHandle"));
                auto* follow=findChild<QCheckBox*>(QStringLiteral("PptIntentFollowSelection"));
                auto* category=findChild<QComboBox*>(QStringLiteral("PptIntentCategory"));
                auto* search=findChild<QLineEdit*>(QStringLiteral("PptIntentSearch"));
                auto* status=findChild<QLabel*>(QStringLiteral("PptIntentSelectionStatus"));
                auto* geometry=findChild<QLabel*>(QStringLiteral("PptIntentGeometry"));
                auto* resizeBox=findChild<QWidget*>(QStringLiteral("PptIntentResizeBox"));
                auto* rw=findChild<QDoubleSpinBox*>(QStringLiteral("PptIntentWidth"));
                auto* rh=findChild<QDoubleSpinBox*>(QStringLiteral("PptIntentHeight"));
                if(!host||!handle||!follow||!category||!search||!status||!geometry||!resizeBox||!rw||!rh)return;
                // Hidden inspectors need no geometry, feature-loss or layout work.
                // The handle's toggled signal schedules a fresh update on reopen.
                if(host->isHidden()||!handle->isChecked())return;
                // No engine query or focus steal is needed to apply cached context.
                const int group=m_pptIntentGroup;
                QString statusText=group>=0&&group<category->count()?tr("Đang chọn: %1").arg(category->itemText(group)):
                    tr("Chưa xác định đối tượng · công cụ Slide hoặc chọn nhóm thủ công");
                const auto graphic=QString::fromStdString(m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION));
                const auto bounds=(group==4||group==5)?pptintent::graphicBounds(graphic):QRect();
                const int visibleGroup=follow->isChecked()?(group<0?7:group):category->currentIndex();
                const bool showGeometry=(visibleGroup==0||visibleGroup==4||visibleGroup==5)&&search->text().trimmed().isEmpty();
                geometry->setVisible(showGeometry&&bounds.isValid()&&!host->isHidden()&&handle->isChecked());
                if(bounds.isValid()){
                    const double cm=2.54/1440.0;
                    const auto geometryText=tr("Rộng %1 × cao %2 cm\nX %3 · Y %4 cm (vùng chọn)")
                        .arg(bounds.width()*cm,0,'f',2).arg(bounds.height()*cm,0,'f',2)
                        .arg(bounds.x()*cm,0,'f',2).arg(bounds.y()*cm,0,'f',2);
                    if(geometry->text()!=geometryText)geometry->setText(geometryText);
                }else if(!geometry->text().isEmpty())geometry->clear();
                const double cm=2.54/1440.0;
                bool hasMorphRisk=false;
                for(const auto& risk:m_doc->featureLoss())if(risk.id=="pptx-morph")hasMorphRisk=true;
                if(hasMorphRisk&&!m_doc->importSnapshotCurrent()){
                    statusText=tr("Morph: bản chỉnh sửa chưa đồng bộ. Lưu qua engine có thể mất hiệu ứng; bản phục hồi trước vẫn được giữ.");
                }
                if(status->text()!=statusText)status->setText(statusText);
                const bool resizeVisible=(!hasMorphRisk||m_doc->canSaveImportedPptx())&&bounds.isValid()&&bounds.width()*cm>=.1&&bounds.height()*cm>=.1&&
                    bounds.width()*cm<=100&&bounds.height()*cm<=100&&showGeometry&&!host->isHidden()&&handle->isChecked();
                resizeBox->setVisible(resizeVisible);
                if(resizeVisible){
                    const int part=m_doc->currentPart();
                    if(resizeBox->property("graphic").toString()!=graphic||resizeBox->property("part").toInt()!=part){
                        resizeBox->setProperty("part",part);resizeBox->setProperty("graphic",graphic);
                        resizeBox->setProperty("ratio",double(bounds.width())/bounds.height());
                        QSignalBlocker wb(rw),hb(rh);rw->setValue(bounds.width()*cm);rh->setValue(bounds.height()*cm);
                    }
                }else resizeBox->setProperty("graphic",QString());
                // Do not reopen a deliberately collapsed pane or interrupt a
                // manually locked Animation/Transition workflow.
                if(host->isHidden()||!follow->isChecked()||group>=category->count())return;
                // Keep the user's search and explicitly chosen inspector tab intact.
                if(!handle->isChecked()||!search->text().trimmed().isEmpty())return;
                // With no identified selection, show slide tools rather than
                // leaving stale object-specific controls in follow mode.
                const int target=group<0?7:group;
                if(target<category->count()&&category->currentIndex()!=target)category->setCurrentIndex(target);
            });
            connect(pptLibraryToggle,&QPushButton::toggled,this,[this](bool open){if(open&&m_pptIntentRefresh)m_pptIntentRefresh->start();});
            connect(m_view,&TileView::canvasSelectionFinished,this,[this]{
                if(m_pptIntentRefresh)m_pptIntentRefresh->start();
            });
            // Open the actual inspector by default; a deliberate close remains respected.
            pptLibraryToggle->setChecked(true);
        }
    }
    if (m_doc->kind() == DocKind::Spreadsheet && !m_doc->readOnly()) {
        m_excelTools = new QTabWidget(this);
        m_excelTools->setObjectName(QStringLiteral("ExcelTools"));
        m_excelTools->setStyleSheet(QStringLiteral(R"(
QTabWidget#ExcelTools::pane { border:1px solid #DCE5F2; background:#FBFCFF; }
QTabWidget#ExcelTools QTabBar::tab { background:#F4F8FF; color:#4A5A7C; padding:8px 10px; border:1px solid #DCE5F2; }
QTabWidget#ExcelTools QTabBar::tab:selected { background:white; color:#2864BA; border-bottom:2px solid #2864BA; font-weight:700; }
)"));
        auto addTool = [this](QWidget* tool, const QString& title) {
            auto* scroll = new QScrollArea(m_excelTools);
            scroll->setWidgetResizable(true);
            scroll->setWidget(tool);
            m_excelTools->addTab(scroll, title);
        };
        m_formulaAssistant = createFormulaAssistantWidget();
        notifyFormulaSheet(m_formulaAssistant,m_doc->currentPart(),qs(m_doc->partName(m_doc->currentPart())));
        addTool(m_formulaAssistant, tr("ƒx · Tôi muốn"));
        connect(m_view, &TileView::cellSelectionFinished, this, [this] {
            const unsigned generation = ++m_pickGeneration;
            if(!m_formulaAssistant || !m_formulaAssistant->isVisible())return;
            const int part = m_doc->currentPart();
            const auto sheet = m_doc->partName(part);
            QTimer::singleShot(180, this, [this, part, sheet, generation] {
                tryFormulaPick(part,sheet,generation,18);
            });
        });
        m_rangeTools = createDocumentRangeToolsWidget(this,
            [this] { return qs(m_doc->selectionAs("text/plain;charset=utf-8")); },
            [this] { return m_doc&&m_doc->inputIdleFor(250); });
        addTool(m_rangeTools, tr("Vùng dữ liệu"));
        // Preserve indices 0/1 used by existing ribbon actions.
        auto* suggestions=new QWidget(m_excelTools);
        suggestions->setObjectName(QStringLiteral("ExcelContextSuggestions"));
        auto* suggestedLayout=new QVBoxLayout(suggestions);
        suggestedLayout->setContentsMargins(10,10,10,10);suggestedLayout->setSpacing(6);
        auto* suggestedTitle=new QLabel(tr("Gợi ý theo vùng chọn"),suggestions);
        suggestedTitle->setObjectName(QStringLiteral("ExcelContextTitle"));
        suggestedTitle->setWordWrap(true);suggestedLayout->addWidget(suggestedTitle);
        auto* suggestedHint=new QLabel(suggestions);suggestedHint->setWordWrap(true);suggestedLayout->addWidget(suggestedHint);
        auto* cellFormat=new QWidget(suggestions);cellFormat->setObjectName(QStringLiteral("ExcelCellFormat"));
        cellFormat->setStyleSheet(QStringLiteral(
            "QPushButton{background:white;border:1px solid #DCE5F2;border-radius:6px;padding:6px;color:#17294D;}"
            "QPushButton:hover{background:#EAF7F0;border-color:#16804E;}"
            "QPushButton:checked{background:#D5EFE2;border-color:#16804E;}"
            "QPushButton:disabled{background:#F1F4F7;color:#98A4B6;}"));
        auto* cellGrid=new QGridLayout(cellFormat);cellGrid->setContentsMargins(0,0,0,0);cellGrid->setSpacing(5);
        auto* cellHeading=new QLabel(tr("Định dạng ô"),cellFormat);
        cellHeading->setStyleSheet(QStringLiteral("font-weight:700;color:#14633F;"));cellGrid->addWidget(cellHeading,0,0,1,2);
        auto* numberFormat=new QComboBox(cellFormat);numberFormat->setObjectName(QStringLiteral("ExcelInspectorNumberFormat"));
        numberFormat->setAccessibleName(tr("Định dạng số"));numberFormat->setPlaceholderText(tr("Định dạng số"));
        const QStringList numberLabels{tr("Chung"),tr("Dấu phân cách"),tr("Phần trăm"),tr("Ngày")};
        const QStringList numberIds{".uno:NumberFormatStandard",".uno:NumberFormatThousands",".uno:NumberFormatPercent",".uno:NumberFormatDate"};
        for(int i=0;i<numberIds.size();++i)numberFormat->addItem(numberLabels[i],numberIds[i]);
        numberFormat->setCurrentIndex(-1);numberFormat->setFocusPolicy(Qt::NoFocus);cellGrid->addWidget(numberFormat,1,0,1,2);
        const QStringList cellLabels{tr("Đậm"),tr("Nghiêng"),tr("Trái"),tr("Giữa"),tr("Phải"),tr("Xuống dòng"),tr("Màu chữ"),tr("Màu nền")};
        const QStringList cellIds{".uno:Bold",".uno:Italic",".uno:AlignLeft",".uno:AlignHorizontalCenter",".uno:AlignRight",".uno:WrapText","xl:textColor","xl:fillColor"};
        auto validCell=[this,cellFormat]{
            if(readOnly()||!m_view||m_view->interactionActive()||!cellFormat->isVisible()||
               !m_view->cellCursorViewRect().isValid()||m_view->graphicSelectionViewRect().isValid())return false;
            const auto context=property("excelSelectionContext").toString();
            return sidebar::currentSelection(cellFormat->property("selectionRevision").toULongLong(),
                property("excelSelectionRevision").toULongLong(),cellFormat->property("contextPayload").toString(),context)&&
                sidebar::excelSelection(context,m_view->graphicSelectionViewRect(),m_view->cellCursorViewRect(),
                    m_view->cellSelectionViewRect())!=sidebar::ExcelSelection::Chart;
        };
        auto syncNumber=[this,numberFormat,numberIds]{
            QStringList states;for(const auto& id:numberIds)states<<m_states.value(id);
            const QSignalBlocker guard(numberFormat);
            numberFormat->setCurrentIndex(sidebar::confirmedChoice(states));
            numberFormat->setEnabled(std::any_of(states.begin(),states.end(),[](const QString& state){return state!="disabled";}));
            for(int i=0;i<numberIds.size();++i)
                numberFormat->setItemData(i,states[i]=="disabled"?tr("Lệnh hiện không khả dụng"):QString(),Qt::ToolTipRole);
        };
        connect(numberFormat,qOverload<int>(&QComboBox::activated),this,[this,numberFormat,validCell,syncNumber](int index){
            const auto id=numberFormat->itemData(index).toString();syncNumber();
            if(!validCell()||id.isEmpty()||m_states.value(id)=="disabled")return;
            runCommand(id);
        });
        QList<QPushButton*> cellButtons;
        for(int i=0;i<cellIds.size();++i){
            auto* button=new QPushButton(cellLabels[i],cellFormat);button->setFocusPolicy(Qt::NoFocus);button->setCheckable(i<6);
            button->setIcon(dung::ui::icon(dung::ui::iconNameForCommand(cellIds[i]),QColor("#16804E")));
            button->setProperty("formatCommand",cellIds[i]);cellButtons<<button;cellGrid->addWidget(button,2+i/2,i%2);
            connect(button,&QPushButton::clicked,this,[this,button,id=cellIds[i],validCell]{
                if(button->isCheckable())button->setChecked(m_states.value(id)=="true");
                if(!validCell()||m_states.value(id)=="disabled")return;
                if(id.startsWith(QLatin1String(".uno:")))runCommand(id);else excelAction(id);
            });
        }
        suggestedLayout->addWidget(cellFormat);cellFormat->hide();
        auto* suggestedGrid=new QGridLayout;suggestedGrid->setSpacing(5);suggestedLayout->addLayout(suggestedGrid);
        QList<QPushButton*> suggestedButtons;
        for(int i=0;i<4;++i){
            auto* b=new QPushButton(suggestions);b->setFocusPolicy(Qt::NoFocus);
            suggestedGrid->addWidget(b,i/2,i%2);suggestedButtons<<b;
            connect(b,&QPushButton::clicked,this,[this,b]{
                if(readOnly()||!m_view||m_view->interactionActive()||
                   m_view->graphicSelectionViewRect().isValid()||
                   !sidebar::currentSelection(b->property("selectionRevision").toULongLong(),
                       property("excelSelectionRevision").toULongLong(),b->property("contextPayload").toString(),
                       property("excelSelectionContext").toString()))return;
                const auto id=b->property("suggestedCommand").toString();
                if(id==QLatin1String("formula"))showExcelTools(0);
                else if(id==QLatin1String("range"))showExcelTools(1);
                else if(id.startsWith(QLatin1String("xl:")))excelAction(id);
                else if(id.startsWith(QLatin1String(".uno:"))&&m_states.value(id)!=QLatin1String("disabled"))runCommand(id);
            });
        }
        suggestedLayout->addStretch(1);addTool(suggestions,tr("Gợi ý"));
        m_excelTools->setCurrentIndex(2);
        auto* contextRefresh=new QTimer(suggestions);
        contextRefresh->setObjectName(QStringLiteral("ExcelContextRefresh"));
        contextRefresh->setSingleShot(true);contextRefresh->setInterval(120);
        auto refreshContext=[this,suggestions,suggestedTitle,suggestedHint,suggestedButtons,contextRefresh,cellFormat,cellButtons,cellIds,syncNumber,suggestedGrid]{
            if(!suggestions->isVisible()||!m_view)return;
            if(m_view->interactionActive()){contextRefresh->start();return;}
            const auto context=property("excelSelectionContext");
            const auto selected=sidebar::excelSelection(context.toString(),m_view->graphicSelectionViewRect(),
                m_view->cellCursorViewRect(),m_view->cellSelectionViewRect());
            const bool chart=selected==sidebar::ExcelSelection::Chart;
            const bool graphic=selected==sidebar::ExcelSelection::Object;
            cellFormat->setVisible(!chart&&!graphic&&m_view->cellCursorViewRect().isValid());
            cellFormat->setProperty("selectionRevision",property("excelSelectionRevision"));
            cellFormat->setProperty("contextPayload",context);
            if(cellFormat->isVisible()){
                syncNumber();
                for(int i=0;i<cellButtons.size();++i){auto* button=cellButtons[i];const auto state=m_states.value(cellIds[i]);
                    const QSignalBlocker block(button);button->setEnabled(state!="disabled");if(button->isCheckable())button->setChecked(state=="true");}
            }
            // Chart/object contexts must not offer commands which edit cells.
            // Chart property editing has not yet passed native end-to-end tests.
            if(chart||graphic){
                suggestedTitle->setText(chart?tr("Đang chọn biểu đồ"):tr("Đang chọn đối tượng trên sheet"));
                suggestedHint->setText(chart?
                    tr("Nhấp đúp biểu đồ để vào chế độ chỉnh biểu đồ của engine nếu được hỗ trợ. Chọn lại ô để hiện công cụ dữ liệu."):
                    tr("Chọn lại ô hoặc vùng dữ liệu để sử dụng công thức và định dạng ô."));
                for(auto* b:suggestedButtons){b->setProperty("suggestedCommand",QString());b->hide();}
                return;
            }
            // Visual geometry chooses suggestions only, never a write target.
            const bool multiple=selected==sidebar::ExcelSelection::Range;
            suggestedTitle->setText(multiple?tr("Đang chọn vùng dữ liệu"):tr("Đang chọn ô / nhập dữ liệu"));
            suggestedHint->setText(multiple?tr("Tính toán, phân tích và trình bày vùng đang chọn."):
                                            tr("Nhập công thức hoặc định dạng ô hiện tại."));
            const QStringList labels=multiple?QStringList{tr("Phân tích vùng dữ liệu"),tr("Tính toán bằng công thức"),tr("Tạo biểu đồ"),tr("Tạo PivotTable")}:
                                                QStringList{tr("Tạo công thức"),tr("Định dạng phần trăm"),tr("Định dạng ngày"),tr("Xuống dòng trong ô")};
            const QStringList ids=multiple?QStringList{"range","formula","xl:insertChart","xl:createPivot"}:
                                             QStringList{"formula",".uno:NumberFormatPercent",".uno:NumberFormatDate",".uno:WrapText"};
            const bool reflow=suggestions->property("quickLabels").toStringList()!=labels;
            if(reflow)for(auto* b:suggestedButtons)suggestedGrid->removeWidget(b);
            int cursor=0;
            for(int i=0;i<suggestedButtons.size();++i){
                auto* b=suggestedButtons[i];b->setText(labels[i]);b->setToolTip(labels[i]);b->setAccessibleName(labels[i]);
                if(reflow)sidebar::placeInspectorButton(suggestedGrid,b,cursor,300);
                b->setProperty("suggestedCommand",ids[i]);
                b->setProperty("contextPayload",context);
                b->setProperty("selectionRevision",property("excelSelectionRevision"));
                b->show();
                b->setEnabled(m_states.value(ids[i])!=QLatin1String("disabled"));
            }
            if(reflow)suggestions->setProperty("quickLabels",labels);
        };
        connect(contextRefresh,&QTimer::timeout,this,refreshContext);
        connect(this,&DocumentTab::commandStateChanged,suggestions,[suggestions,contextRefresh,numberIds,cellIds](const QString& cmd,const QString&){
            if(suggestions->isVisible()&&(numberIds.contains(cmd)||cellIds.contains(cmd)))contextRefresh->start();
        });
        connect(m_view,&TileView::cellSelectionFinished,this,[contextRefresh]{contextRefresh->start();});
        connect(m_excelTools,&QTabWidget::currentChanged,this,[contextRefresh](int){contextRefresh->start();});
        m_rangeRefresh=new QTimer(this);m_rangeRefresh->setSingleShot(true);m_rangeRefresh->setInterval(75);
        connect(m_rangeRefresh,&QTimer::timeout,this,[this]{
            if(!m_rangeTools||!m_rangeTools->isVisible())return;
            if(m_view->interactionActive()||!m_doc->inputIdleFor(80)){m_rangeRefresh->start();return;}
            notifyDocumentRangeTools(m_rangeTools);
        });
        connect(m_excelTools, &QTabWidget::currentChanged, this, [this](int) { if(m_rangeRefresh)m_rangeRefresh->start(); });
        // Handle is on the document-facing edge of the right panel.
        auto* toggle = panelHandle(panelBar, false, tr("Tôi muốn"), QStringLiteral("ExcelPanelHandle"));
        panelActions->addWidget(toggle);
        middle->addWidget(m_excelTools);
        initCollapsed(m_excelTools);
        connect(toggle, &QPushButton::clicked, this, [this, toggle] {
            slidePanel(m_excelTools, !panelExpanded(m_excelTools), 340, toggle, false, tr("Tôi muốn"));
            if(panelExpanded(m_excelTools)){
                if(auto* timer=m_excelTools->findChild<QTimer*>(QStringLiteral("ExcelContextRefresh")))timer->start();
                if(m_rangeRefresh)m_rangeRefresh->start();
                const int part=m_doc->currentPart();
                const auto sheet=m_doc->partName(part);
                const unsigned generation=++m_pickGeneration;
                QTimer::singleShot(40,this,[this,part,sheet,generation]{tryFormulaPick(part,sheet,generation,18);});
            }else ++m_pickGeneration;
        });
    }
    if (m_doc->kind() == DocKind::Text && !m_doc->readOnly()) {
        auto* assistant = new QScrollArea(this);
        assistant->setWidgetResizable(true);
        assistant->setFixedWidth(282);
        assistant->setFrameShape(QFrame::NoFrame);
        auto* body = new QWidget;
        body->setObjectName(QStringLiteral("WordAssistant"));
        body->setAttribute(Qt::WA_StyledBackground, true);
        body->setStyleSheet(QStringLiteral(R"(
QWidget#WordAssistant { background:#FBFCFF; border-left:1px solid #DCE5F2; }
QWidget#WordAssistant QPushButton { background:white; border:1px solid #DCE5F2; border-radius:8px; padding:8px; text-align:left; color:#17294D; }
QWidget#WordAssistant QPushButton:hover, QWidget#WordAssistant QPushButton:focus { background:#E8F0FF; border-color:#2864BA; }
QWidget#WordAssistant QPushButton:checked { background:#DCE9FF;border-color:#2864BA;color:#12366A; }
QWidget#WordAssistant QPushButton:disabled { color:#98A4B6; background:#F2F5F9; }
QLabel#AssistantGroup { color:#6B7A99; font-size:11px; font-weight:700; padding-top:8px; }
)"));
        auto* av = new QVBoxLayout(body);
        av->setContentsMargins(10, 10, 10, 10);
        av->setSpacing(5);
        auto* title = new QLabel(tr("Định dạng"), body);
        title->setObjectName(QStringLiteral("SectionTitle"));
        av->addWidget(title);
        auto* contextLabel=new QLabel(body);
        contextLabel->setObjectName(QStringLiteral("WordContextTitle"));
        contextLabel->setWordWrap(true);av->addWidget(contextLabel);
        auto* textFormat=new QWidget(body);textFormat->setObjectName(QStringLiteral("WordTextFormat"));
        auto* formatLayout=new QGridLayout(textFormat);formatLayout->setContentsMargins(0,0,0,0);formatLayout->setSpacing(5);
        auto* fontGroup=new QLabel(tr("Phông chữ"),textFormat);fontGroup->setObjectName(QStringLiteral("AssistantGroup"));formatLayout->addWidget(fontGroup,0,0,1,2);
        auto* fontAction=new QComboBox(textFormat);fontAction->setObjectName(QStringLiteral("WordInspectorFont"));
        auto* sizeAction=new QComboBox(textFormat);sizeAction->setObjectName(QStringLiteral("WordInspectorSize"));
        fontAction->setPlaceholderText(tr("Phông chữ"));sizeAction->setPlaceholderText(tr("Cỡ chữ"));
        fontAction->setAccessibleName(tr("Phông chữ"));sizeAction->setAccessibleName(tr("Cỡ chữ"));
        fontAction->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);fontAction->setMinimumContentsLength(8);
        sizeAction->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);sizeAction->setMinimumContentsLength(3);
        for(double pt:dung::word::commonFontSizes())sizeAction->addItem(QString::number(pt));
        sizeAction->setCurrentIndex(-1);
        formatLayout->addWidget(fontAction,1,0);formatLayout->addWidget(sizeAction,1,1);
        const QStringList labelsFormat{tr("Đậm"),tr("Nghiêng"),tr("Gạch chân"),tr("Gạch ngang"),tr("Căn trái"),tr("Căn giữa"),tr("Căn phải"),tr("Căn đều"),tr("Màu chữ"),tr("Tô nền")};
        const QStringList idsFormat{".uno:Bold",".uno:Italic",".uno:Underline",".uno:Strikeout",".uno:LeftPara",".uno:CenterPara",".uno:RightPara",".uno:JustifyPara","word:color","word:back"};
        auto validText=[this,textFormat]{
            return !readOnly()&&m_view&&!m_view->interactionActive()&&textFormat->isVisible()&&
                sidebar::wordSelection(property("wordSelectionContext").toString())==sidebar::WordSelection::Text&&
                textFormat->property("selectionRevision").toULongLong()==property("wordSelectionRevision").toULongLong();
        };
        fontAction->setFocusPolicy(Qt::NoFocus);sizeAction->setFocusPolicy(Qt::NoFocus);
        auto restoreCombo=[this](QComboBox* combo,const QString& cmd){
            const QSignalBlocker blocker(combo);QString value=m_states.value(cmd);
            if(cmd==QLatin1String(".uno:FontHeight")){bool ok=false;const double pt=value.toDouble(&ok);if(ok)value=QString::number(pt);}
            combo->setCurrentIndex(combo->findText(value,Qt::MatchFixedString|Qt::MatchCaseSensitive));
        };
        connect(fontAction,qOverload<int>(&QComboBox::activated),this,[this,validText,fontAction,restoreCombo](int index){
            const auto name=fontAction->itemText(index);
            restoreCombo(fontAction,QStringLiteral(".uno:CharFontName"));
            if(!validText()||m_states.value(".uno:CharFontName")=="disabled"||!m_documentFonts.contains(name))return;
            runCommand(QStringLiteral(".uno:CharFontName#")+QString::fromStdString(dung::word::fontName(name.toUtf8().toStdString()).second));
        });
        connect(sizeAction,qOverload<int>(&QComboBox::activated),this,[this,validText,sizeAction,restoreCombo](int index){
            bool ok=false;const double pt=sizeAction->itemText(index).toDouble(&ok);
            restoreCombo(sizeAction,QStringLiteral(".uno:FontHeight"));
            if(!validText()||m_states.value(".uno:FontHeight")=="disabled"||!ok||pt<1||pt>400)return;
            runCommand(QStringLiteral(".uno:FontHeight#")+QString::fromStdString(dung::word::fontSize(pt).second));
        });
        QList<QPushButton*> formatButtons;
        for(int i=0;i<idsFormat.size();++i){
            if(i==4||i==8){auto* heading=new QLabel(i==4?tr("Đoạn văn"):tr("Màu sắc"),textFormat);heading->setObjectName(QStringLiteral("AssistantGroup"));formatLayout->addWidget(heading,i==4?4:7,0,1,2);}
            auto* button=new QPushButton(labelsFormat[i],textFormat);button->setFocusPolicy(Qt::NoFocus);
            button->setIcon(dung::ui::icon(dung::ui::iconNameForCommand(idsFormat[i]),QColor("#285BA7")));
            button->setProperty("formatCommand",idsFormat[i]);button->setCheckable(i<8);
            formatButtons<<button;
            formatLayout->addWidget(button,i<4?2+i/2:i<8?5+(i-4)/2:8,i%2);
            connect(button,&QPushButton::clicked,this,[this,validText,button,id=idsFormat[i]]{
                if(button->isCheckable())button->setChecked(!button->isChecked());
                if(!validText()||m_states.value(id)==QLatin1String("disabled"))return;
                if(id.startsWith(QLatin1String(".uno:")))runCommand(id);
                else dung::word::handleAction(id,this,this);
            });
        }
        auto* paragraphLabel=new QLabel(tr("Giãn dòng"),textFormat);paragraphLabel->setObjectName(QStringLiteral("AssistantGroup"));
        formatLayout->addWidget(paragraphLabel,9,0);
        auto* lineSpacing=new QComboBox(textFormat);lineSpacing->setObjectName(QStringLiteral("WordInspectorLineSpacing"));
        lineSpacing->setAccessibleName(tr("Giãn dòng"));lineSpacing->setPlaceholderText(tr("Chọn"));
        const QStringList spacingIds{".uno:SpacePara1",".uno:SpacePara15",".uno:SpacePara2"};
        for(int i=0;i<spacingIds.size();++i)lineSpacing->addItem(QStringList{tr("1,0"),tr("1,5"),tr("2,0")}[i],spacingIds[i]);
        lineSpacing->setCurrentIndex(-1);lineSpacing->setFocusPolicy(Qt::NoFocus);formatLayout->addWidget(lineSpacing,9,1);
        auto syncSpacing=[this,lineSpacing,spacingIds]{
            QStringList states;for(const auto& id:spacingIds)states<<m_states.value(id);
            const QSignalBlocker block(lineSpacing);lineSpacing->setCurrentIndex(sidebar::confirmedChoice(states));
            lineSpacing->setEnabled(std::any_of(states.begin(),states.end(),[](const QString& state){return state!="disabled";}));
        };
        connect(lineSpacing,qOverload<int>(&QComboBox::activated),this,[this,lineSpacing,validText,syncSpacing](int index){
            const auto id=lineSpacing->itemData(index).toString();syncSpacing();
            if(validText()&&!id.isEmpty()&&m_states.value(id)!="disabled")runCommand(id);
        });
        av->addWidget(textFormat);textFormat->hide();
        auto* quickHeading=new QLabel(tr("Thao tác nhanh"),body);quickHeading->setObjectName(QStringLiteral("AssistantGroup"));av->addWidget(quickHeading);
        auto* quickGrid=new QGridLayout;quickGrid->setSpacing(5);av->addLayout(quickGrid);
        QList<QPushButton*> quick;
        for(int i=0;i<4;++i){
            auto* b=new QPushButton(body);b->setFocusPolicy(Qt::NoFocus);
            quickGrid->addWidget(b,i/2,i%2);quick<<b;
            connect(b,&QPushButton::clicked,this,[this,b]{
                if(readOnly()||!m_view||m_view->interactionActive()||
                   !sidebar::currentSelection(b->property("selectionRevision").toULongLong(),
                       property("wordSelectionRevision").toULongLong(),b->property("contextPayload").toString(),
                       property("wordSelectionContext").toString()))return;
                const auto id=b->property("suggestedCommand").toString();
                if(id.startsWith(QLatin1String(".uno:"))){
                    if(m_states.value(id)!=QLatin1String("disabled"))runCommand(id);
                }else if(id.startsWith(QLatin1String("word:")))dung::word::handleAction(id,this,this);
            });
        }
        auto* contextRefresh=new QTimer(body);
        contextRefresh->setObjectName(QStringLiteral("WordContextRefresh"));
        contextRefresh->setSingleShot(true);contextRefresh->setInterval(100);
        auto refreshContext=[this,body,quick,contextLabel,contextRefresh,textFormat,fontAction,sizeAction,formatButtons,idsFormat,syncSpacing,quickGrid]{
            if(!body->isVisible())return;
            if(m_view&&m_view->interactionActive()){contextRefresh->start();return;}
            const auto raw=property("wordSelectionContext");
            const auto context=sidebar::wordSelection(raw.toString());
            textFormat->setProperty("selectionRevision",property("wordSelectionRevision"));
            textFormat->setVisible(context==sidebar::WordSelection::Text);
            if(textFormat->isVisible())syncSpacing();
            const auto family=m_states.value(QStringLiteral(".uno:CharFontName"));
            const auto size=m_states.value(QStringLiteral(".uno:FontHeight"));
            {
                const QSignalBlocker fontGuard(fontAction),sizeGuard(sizeAction);
                // Use only the inventory already queried by MainWindow on tab
                // activation. No synchronous engine request on selection changes.
                const auto verified=m_documentFonts;
                const QString reported=family=="enabled"||family=="disabled"?QString():family;
                if(fontAction->property("verifiedFonts").toStringList()!=verified){
                    fontAction->clear();fontAction->addItems(verified);
                    fontAction->setProperty("verifiedFonts",verified);
                }
                // Remove only the previous display-only font. Do not rebuild
                // hundreds of font choices on every caret movement.
                while(fontAction->count()>verified.size()&&fontAction->itemText(fontAction->count()-1)!=reported)
                    fontAction->removeItem(fontAction->count()-1);
                if(!reported.isEmpty()&&!verified.contains(reported)&&fontAction->findText(reported)<0){
                    fontAction->addItem(reported);
                    fontAction->setItemData(fontAction->count()-1,tr("Phông gốc chưa được engine xác minh; chỉ hiển thị"),Qt::ToolTipRole);
                }
                fontAction->setCurrentIndex(fontAction->findText(reported,Qt::MatchFixedString|Qt::MatchCaseSensitive));
                fontAction->setToolTip(reported);fontAction->setEnabled(family!="disabled"&&!verified.isEmpty());
                bool validSize=false;const double pt=size.toDouble(&validSize);
                if(validSize&&pt>=1&&pt<=400){
                    const QString label=QString::number(pt);
                    int index=sizeAction->findText(label);
                    if(index<0){sizeAction->addItem(label);index=sizeAction->count()-1;}
                    sizeAction->setCurrentIndex(index);
                }else sizeAction->setCurrentIndex(-1);
                sizeAction->setEnabled(size!="disabled");
            }
            for(int i=0;i<formatButtons.size();++i){const auto state=m_states.value(idsFormat[i]);auto* button=formatButtons[i];
                const QSignalBlocker block(button);button->setEnabled(state!="disabled");if(button->isCheckable())button->setChecked(state=="true");}
            QStringList labels,ids;
            if(context==sidebar::WordSelection::Image){
                contextLabel->setText(tr("Đang chọn hình ảnh"));
                labels={tr("Đổi kích thước ảnh"),tr("Chữ bao quanh ảnh"),tr("Ảnh cùng dòng chữ"),tr("Chữ trên / dưới ảnh")};
                ids={"word:imageResize","word:imageWrapSquare","word:imageAnchorInline","word:imageWrapTopBottom"};
            }else if(context==sidebar::WordSelection::Table){
                contextLabel->setText(tr("Đang chọn bảng"));
                labels={tr("Thêm hàng bên dưới"),tr("Thêm cột bên phải"),tr("Tách ô"),tr("Đổi rộng cột")};
                ids={".uno:InsertRowsAfter",".uno:InsertColumnsAfter","word:tableSplitCell","word:tableColumnWidth"};
            }else if(context==sidebar::WordSelection::Text){
                contextLabel->setText(tr("Đang soạn văn bản"));
                labels={tr("Tiêu đề 1"),tr("Tiêu đề 2"),tr("Chữ đậm"),tr("Căn đều đoạn")};
                ids={"word:style1","word:style2",".uno:Bold",".uno:JustifyPara"};
            }else{
                contextLabel->setText(tr("Chọn chữ, ảnh hoặc bảng để xem gợi ý phù hợp."));
                labels={tr("Chèn ảnh"),tr("Căn lề hành chính"),tr("Chèn ngày tháng Việt Nam"),tr("Kiểm tra tài liệu")};
                ids={"word:image","word:marginVN","word:vnDate","word:inspect"};
            }
            const bool reflow=body->property("quickLabels").toStringList()!=labels;
            if(reflow)for(auto* b:quick)quickGrid->removeWidget(b);
            int cursor=0;
            for(int i=0;i<quick.size();++i){
                auto* b=quick[i];b->setText(labels[i]);b->setToolTip(labels[i]);b->setAccessibleName(labels[i]);
                if(reflow)sidebar::placeInspectorButton(quickGrid,b,cursor,244);
                b->setProperty("suggestedCommand",ids[i]);
                b->setProperty("contextPayload",raw);
                b->setProperty("selectionRevision",property("wordSelectionRevision"));
                b->setEnabled(m_states.value(ids[i])!=QLatin1String("disabled"));
            }
            if(reflow)body->setProperty("quickLabels",labels);
        };
        connect(contextRefresh,&QTimer::timeout,this,refreshContext);
        connect(this,&DocumentTab::commandStateChanged,body,[body,contextRefresh](const QString& cmd,const QString&){
            if(!body->isVisible())return;
            static const QStringList formatting{".uno:CharFontName",".uno:FontHeight",".uno:Bold",".uno:Italic",".uno:Underline",".uno:Strikeout",".uno:LeftPara",".uno:CenterPara",".uno:RightPara",".uno:JustifyPara"};
            if(formatting.contains(cmd)||cmd==".uno:SpacePara1"||cmd==".uno:SpacePara15"||cmd==".uno:SpacePara2")contextRefresh->start();
        });
        connect(m_view,&TileView::canvasSelectionFinished,this,[contextRefresh]{contextRefresh->start();});
        auto* more=new QPushButton(tr("Tất cả công cụ Word"),body);more->setCheckable(true);av->addWidget(more);
        auto* catalog=new QWidget(body);av->addWidget(catalog);av->addStretch(1);
        catalog->hide();
        connect(more,&QPushButton::toggled,catalog,&QWidget::setVisible);
        av=new QVBoxLayout(catalog);av->setContentsMargins(0,0,0,0);av->setSpacing(5);
        auto group = [&](const QString& name) {
            auto* label = new QLabel(name, body);
            label->setObjectName(QStringLiteral("AssistantGroup"));
            av->addWidget(label);
        };
        auto action = [&](const QString& label, const char* id) {
            auto* button = new QPushButton(label, body);
            av->addWidget(button);
            const QString command = QString::fromLatin1(id);
            connect(button, &QPushButton::clicked, this, [this, command] {
                dung::word::handleAction(command, this, this);
            });
        };
        group(tr("BỐ CỤC DỰNG SẴN"));
        auto* layoutHint=new QLabel(tr("Khung trống, đã căn lề và định dạng. Chọn bố cục để tạo tài liệu mới, không đổi tài liệu đang mở."),body);
        layoutHint->setWordWrap(true);av->addWidget(layoutHint);
        auto* layouts=new QListWidget(body);
        layouts->setObjectName(QStringLiteral("WordLayoutGallery"));
        layouts->setIconSize(QSize(52,73));layouts->setWordWrap(true);
        layouts->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        layouts->setFixedHeight(255);av->addWidget(layouts);
        auto* useLayout=new QPushButton(tr("Dùng bố cục này"),body);
        useLayout->setObjectName(QStringLiteral("WordUseLayout"));useLayout->setEnabled(false);av->addWidget(useLayout);
        auto loadLayouts=[=]{
            layouts->clear();
            const auto lib=tpl::installed(QStringLiteral("word-layouts"));
            if(!lib.valid){layoutHint->setText(tr("Chưa có gói bố cục Word. Kiểm tra bản cài."));return;}
            const auto root=QFileInfo(lib.root).canonicalFilePath();
            if(root.isEmpty())return;
            for(const auto& entry:tpl::entries(lib)){
                const QFileInfo file(QDir(lib.root).filePath(entry.relPath));
                const auto path=file.canonicalFilePath();
                if(!file.isFile()||file.isSymLink()||file.suffix().compare(QLatin1String("docx"),Qt::CaseInsensitive)!=0||
                   !path.startsWith(root+QLatin1Char('/')))continue;
                auto* item=new QListWidgetItem(file.completeBaseName(),layouts);
                item->setData(Qt::UserRole,entry.relPath);
                const QFileInfo preview(path+QStringLiteral(".png"));
                if(preview.isFile()&&!preview.isSymLink()&&preview.canonicalFilePath().startsWith(root+QLatin1Char('/')))
                    item->setIcon(QIcon(preview.absoluteFilePath()));
                item->setSizeHint(QSize(0,82));
                item->setToolTip(tr("Sơ đồ bố cục; nội dung trống, sửa được."));
            }
            layoutHint->setText(tr("Chọn khung trống có sẵn. Lề, cột, kiểu chữ và khoảng cách đã được định hình."));
        };
        auto createLayout=[=]{
            const auto* item=layouts->currentItem();if(!item)return;
            const auto lib=tpl::installed(QStringLiteral("word-layouts"));
            const auto rel=item->data(Qt::UserRole).toString();
            const auto root=QFileInfo(lib.root).canonicalFilePath();
            const QFileInfo file(QDir(lib.root).filePath(rel));
            const auto src=file.canonicalFilePath();
            bool listed=false;
            if(lib.valid)for(const auto& entry:tpl::entries(lib))if(entry.relPath==rel){listed=true;break;}
            if(!listed||root.isEmpty()||!src.startsWith(root+QLatin1Char('/'))||!file.isFile()||file.isSymLink()||
               file.suffix().compare(QLatin1String("docx"),Qt::CaseInsensitive)!=0){
                QMessageBox::warning(this,tr("Bố cục Word"),tr("Bố cục không còn hợp lệ."));loadLayouts();return;
            }
            emit templateCopyRequested(src);
        };
        connect(layouts,&QListWidget::currentItemChanged,this,[=](QListWidgetItem* item,QListWidgetItem*){useLayout->setEnabled(item!=nullptr);});
        connect(useLayout,&QPushButton::clicked,this,createLayout);
        connect(layouts,&QListWidget::itemDoubleClicked,this,createLayout);
        group(tr("TIÊU ĐỀ & TRANG"));
        action(tr("Tiêu đề 1 (đoạn hiện tại)"), "word:style1");
        action(tr("Tiêu đề 2 (đoạn hiện tại)"), "word:style2");
        action(tr("Tiêu đề 3 (đoạn hiện tại)"), "word:style3");
        for (bool header : {true, false}) {
            auto* button = new QPushButton(header ? tr("Bật đầu trang (Header)") : tr("Bật chân trang (Footer)"), body);
            av->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, header] {
                bool ok = false;
                const QString style = QInputDialog::getText(this, tr("Đầu / chân trang"),
                    tr("Kiểu trang cần bật (Page Style). Chỉ bật, không xóa nội dung đang có. Sau đó bấm vào vùng đầu / chân trang để nhập."),
                    QLineEdit::Normal, QStringLiteral("Default Page Style"), &ok).trimmed();
                if (!ok || style.isEmpty()) return;
                m_doc->waitInputIdle();
                const auto args = dung::word::join({dung::word::argString("PageStyle", ss(style)), dung::word::argBool("On", true)});
                m_doc->command(header ? ".uno:InsertPageHeader" : ".uno:InsertPageFooter", args);
                m_view->setFocus();
            });
        }
        group(tr("VĂN BẢN CHUẨN VIỆT"));
        action(tr("Căn lề hành chính Việt Nam"), "word:marginVN");
        action(tr("Quốc hiệu / đầu văn bản"), "word:adminHead");
        action(tr("Nơi nhận / chữ ký"), "word:adminTail");
        action(tr("Khung văn bản hành chính"), "word:adminFull");
        action(tr("Khổ A4 dọc"), "word:a4");
        group(tr("TIỆN ÍCH TIẾNG VIỆT"));
        action(tr("Số tiền thành chữ"), "word:vnMoney");
        action(tr("Chèn ngày tháng Việt Nam"), "word:vnDate");
        action(tr("Chuyển TCVN3 sang Unicode"), "word:vnTcvn3");
        action(tr("Kiểm tra âm tiết"), "word:vnSyllable");
        action(tr("Kiểm tra tài liệu"), "word:inspect");
        av->addStretch(1);
        assistant->setWidget(body);
        auto* toggle = panelHandle(panelBar, false, tr("Tôi muốn"), QStringLiteral("WordPanelHandle"));
        panelActions->addWidget(toggle);
        middle->addWidget(assistant);
        initCollapsed(assistant);
        connect(toggle, &QPushButton::clicked, this, [=] {
            const bool open=!panelExpanded(assistant);
            slidePanel(assistant, open, 282, toggle, false, tr("Tôi muốn"));
            if(open)contextRefresh->start();
        });
        connect(more,&QPushButton::toggled,this,[loadLayouts](bool open){
            if(open)loadLayouts();
        });
    }
    if (m_pdfCompareButton) {
        m_pdfComparison = new QWidget(this);
        m_pdfComparison->setMinimumWidth(230); m_pdfComparison->setMaximumWidth(360);
        auto* layout = new QVBoxLayout(m_pdfComparison);
        layout->setContentsMargins(8,8,8,8);
        auto* heading = new QLabel(tr("PDF gốc · chỉ đọc"),m_pdfComparison);
        heading->setStyleSheet(QStringLiteral("font-weight:700;color:#17294D;"));
        layout->addWidget(heading);
        auto* scroll = new QScrollArea(m_pdfComparison);
        scroll->setWidgetResizable(true);
        m_pdfOriginalImage = new QLabel(scroll);
        m_pdfOriginalImage->setAlignment(Qt::AlignTop|Qt::AlignHCenter);
        m_pdfOriginalImage->setWordWrap(true);
        scroll->setWidget(m_pdfOriginalImage); layout->addWidget(scroll,1);
        m_pdfComparison->hide(); middle->addWidget(m_pdfComparison);
        connect(m_pdfCompareButton,&QPushButton::toggled,this,[this](bool on) {
            m_pdfComparison->setVisible(on);
            if (on) { m_pdfComparedPart=-1; refreshPdfComparison(); }
        });
    }
    v->addLayout(middle, 1);

    // ---- Thanh sheet (Excel) ----
    if (m_doc->kind() == DocKind::Spreadsheet) {
        m_sheets = new QTabBar(this);
        m_sheets->setObjectName(QStringLiteral("SheetTabs"));
        m_sheets->setShape(QTabBar::RoundedSouth);
        m_sheets->setDrawBase(false);
        m_sheets->setExpanding(false);
        m_sheets->setUsesScrollButtons(true);
        m_sheets->setElideMode(Qt::ElideRight);
        auto* sh = new QHBoxLayout;
        sh->setContentsMargins(8, 4, 8, 4);sh->setSpacing(6);
        auto* list=new QPushButton(tr("Danh sách sheet"),this);
        list->setObjectName(QStringLiteral("ExcelSheetList"));
        list->setToolTip(tr("Chuyển nhanh đến sheet trong sổ làm việc"));
        connect(list,&QPushButton::clicked,this,[this,list]{
            QMenu menu(this);
            for(int i=0;i<m_sheets->count();++i){
                if(!m_sheets->isTabVisible(i))continue;
                auto* a=menu.addAction(m_sheets->tabText(i));a->setCheckable(true);a->setChecked(i==m_sheets->currentIndex());
                connect(a,&QAction::triggered,this,[this,i]{if(i<m_sheets->count())m_sheets->setCurrentIndex(i);});
            }
            if(!readOnly()){
                menu.addSeparator();
                auto* show=menu.addAction(tr("Hiện sheet ẩn…"),this,[this]{excelAction(QStringLiteral("xl:sheetShow"));});
                bool hidden=false;for(int i=0;i<m_sheets->count();++i)hidden|=!m_sheets->isTabVisible(i);
                show->setEnabled(hidden);
            }
            menu.exec(list->mapToGlobal(QPoint(0,list->height())));
        });
        sh->addWidget(list);
        sh->addWidget(m_sheets,1);
        auto* add=new QPushButton(tr("+ Sheet"),this);
        add->setObjectName(QStringLiteral("ExcelAddSheet"));add->setEnabled(!readOnly());
        add->setToolTip(tr("Thêm sheet vào sổ làm việc"));add->setAccessibleName(tr("Thêm sheet"));
        add->setStyleSheet(QStringLiteral("QPushButton{background:#E5F3EA;color:#16734B;border:1px solid #B9DCC8;border-radius:6px;padding:5px 12px;font-weight:600;} QPushButton:hover{background:#D4EBDD;} QPushButton:disabled{color:#909A96;background:#F2F4F3;}"));
        connect(add,&QPushButton::clicked,this,[this]{excelAction(QStringLiteral("xl:sheetAdd"));});
        sh->addWidget(add);
        v->addLayout(sh);
        m_sheets->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_sheets, &QTabBar::customContextMenuRequested, this, [this](const QPoint& p) { excelSheetMenu(p); });
        connect(m_sheets, &QTabBar::currentChanged, this, [this](int idx) {
            if (m_rebuildingParts || idx < 0 || idx == m_doc->currentPart()) return;
            ++m_pickGeneration;
            m_doc->setPart(idx);
            notifyFormulaSheet(m_formulaAssistant,m_doc->currentPart(),qs(m_doc->partName(m_doc->currentPart())));
            m_view->resetForPartChange();
            emit statusChanged();
        });
    }
    rebuildParts();
    connect(m_view, &TileView::zoomChanged, this, &DocumentTab::statusChanged);

    // Sự kiện engine đến từ luồng LibreOffice -> chuyển sang luồng giao diện.
    QPointer<DocumentTab> self(this);
    m_doc->setEventSink([self](const dung::EngineEvent& e) {
        const int type = e.type;
        const QString payload = qs(e.payload);
        QMetaObject::invokeMethod(qApp, [self, type, payload] {
            if (self) self->onEngineEvent(type, payload);
        }, Qt::QueuedConnection);
    });
    QTimer::singleShot(0,this,[this]{focusEditor();});

    // Tự lưu bản phục hồi mỗi ~2 phút, chỉ khi có thay đổi. Không bao giờ ghi vào tệp gốc.
    m_autosave = new QTimer(this);
    m_autosave->setInterval(2 * 60 * 1000);
    connect(m_autosave, &QTimer::timeout, this, &DocumentTab::autosaveTick);
    m_autosave->start();
}

void DocumentTab::showExcelTools(int page) {
    if (!m_excelTools || readOnly()) return;
    m_excelTools->setCurrentIndex(page);
    slidePanel(m_excelTools, true, 340, findChild<QPushButton*>(QStringLiteral("ExcelPanelHandle")), false, tr("Tôi muốn"));
    if (page == 1 && m_rangeRefresh) m_rangeRefresh->start();
    if (page == 0) {
        const int part=m_doc->currentPart();
        const auto sheet=m_doc->partName(part);
        const unsigned generation=++m_pickGeneration;
        QTimer::singleShot(40,this,[this,part,sheet,generation]{tryFormulaPick(part,sheet,generation,18);});
    }
}

DocumentTab::~DocumentTab() {
    if (m_doc) m_doc->setEventSink(nullptr);
    dropRecovery();
}

void DocumentTab::adoptRecovered(const recovery::Entry& e) {
    m_adopted = e;
    m_hasAdopted = true;
    m_recOrigin = e.originalPath;
    m_recOriginSet = true;
    m_dirtySinceAutosave = true;  // bản này chưa nằm trong phiên mới: tự lưu ngay ở nhịp tới
    if (m_pdfCompareButton) m_pdfCompareButton->setVisible(m_recOrigin.endsWith(QLatin1String(".pdf"),Qt::CaseInsensitive));
}

void DocumentTab::setCopyOrigin(const QString& originalPath) {
    m_recOrigin = originalPath;
    m_recOriginSet = true;
    m_dirtySinceAutosave = true;  // bản sao chưa lưu ở đâu cả: tự lưu ngay ở nhịp tới
    if (m_pdfCompareButton) m_pdfCompareButton->setVisible(m_recOrigin.endsWith(QLatin1String(".pdf"),Qt::CaseInsensitive));
}

void DocumentTab::refreshPdfComparison() {
    if(!isVisible()||!m_pdfComparison||m_pdfComparison->isHidden()||!m_pdfOriginalImage)return;
    const int part=m_doc->currentPart();
    if(part<0)return;
    const bool sameRequest=part==m_pdfRequestedPart&&m_recOrigin==m_pdfRequestedPath;
    if(!m_pdfComparisonBusy&&part==m_pdfComparedPart&&m_recOrigin==m_pdfComparedPath&&sameRequest)return;
    m_pdfRequestedPart=part;
    m_pdfRequestedPath=m_recOrigin;
    if(m_pdfRequestedPath.isEmpty()) {
        m_pdfComparedPart=-1;
        m_pdfComparedPath.clear();
        m_pdfOriginalImage->setPixmap(QPixmap());
        m_pdfOriginalImage->setText(tr("Không có đường dẫn PDF gốc để đối chiếu."));
        m_pdfOriginalImage->setToolTip(QString());
        return;
    }
    if(!sameRequest||!m_pdfComparisonBusy) {
        // The displayed pixmap is about to be replaced. In A→B→A navigation
        // do not mistake the now-cleared old image for a ready preview of A.
        m_pdfComparedPart=-1;
        m_pdfComparedPath.clear();
        m_pdfOriginalImage->setPixmap(QPixmap());
        m_pdfOriginalImage->setText(tr("Đang đọc trang gốc %1…").arg(part+1));
        m_pdfOriginalImage->setToolTip(QString());
    }
    startPdfComparison();
}

void DocumentTab::startPdfComparison() {
    if(m_pdfComparisonBusy||!isVisible()||!m_pdfComparison||m_pdfComparison->isHidden()||
       m_pdfRequestedPart<0||m_pdfRequestedPath.isEmpty())return;
    const int part=m_pdfRequestedPart;
    const QString path=m_pdfRequestedPath;
    struct Result { QImage image; QString error; };
    auto result=std::make_shared<Result>();
    m_pdfComparisonBusy=true;
    // Independent QPdfDocument is opened in this worker. Never access the
    // LibreOffice document or QWidget from the worker thread.
    auto* worker=QThread::create([result,path,part]{
        result->image=printrender::renderPage(path,part+1,QSize(340,1200),&result->error);
    });
    // App owns the worker, not the tab; closing a document disconnects the
    // result callback while the independent PDF operation can finish safely.
    worker->setParent(qApp);
    connect(worker,&QThread::finished,this,[this,result,path,part]{
        m_pdfComparisonBusy=false;
        if(!isVisible()||!m_pdfComparison||m_pdfComparison->isHidden()||!m_pdfOriginalImage)return;
        if(part!=m_pdfRequestedPart||path!=m_pdfRequestedPath||
           part!=m_doc->currentPart()||path!=m_recOrigin) {
            // A newer page supersedes this result. Never flash the old page.
            refreshPdfComparison();
            return;
        }
        m_pdfComparedPart=part;
        m_pdfComparedPath=path;
        if(result->image.isNull()) {
            m_pdfOriginalImage->setPixmap(QPixmap());
            m_pdfOriginalImage->setText(tr("Không xem được trang gốc %1: %2").arg(part+1).arg(result->error));
        } else {
            m_pdfOriginalImage->setPixmap(QPixmap::fromImage(result->image));
            m_pdfOriginalImage->setToolTip(tr("Trang %1 của PDF gốc; bản sửa hiển thị ở vùng làm việc bên cạnh.").arg(part+1));
        }
    });
    connect(worker,&QThread::finished,worker,&QObject::deleteLater);
    worker->start();
}

void DocumentTab::dropRecovery() {
    if (!m_recId.isEmpty()) recovery::Session::instance().discard(m_recId);
    m_recId.clear();
    if (m_hasAdopted) { recovery::discardEntry(m_adopted); m_hasAdopted = false; }
}

void DocumentTab::setEffectHistoryPaused(bool paused) {
    m_effectHistoryPaused=paused;
    if(m_autosave){if(paused)m_autosave->stop();else m_autosave->start();}
}

void DocumentTab::autosaveTick() {
    if(m_effectHistoryPaused)return;
    auto& rs = recovery::Session::instance();
    if (!rs.active() || !m_doc || m_doc->readOnly() || !m_doc->modified()) {
        m_autosaveDeferrals=0;
        return;
    }
    // Even without an invalidate callback, a dirty document with no recovery
    // snapshot yet must be saved at the next tick.
    if (!m_dirtySinceAutosave && !m_recId.isEmpty()) { m_autosaveDeferrals=0; return; }
    if (!rs.hasRoom()) return;  // thư mục phục hồi đã đầy: bỏ qua, không làm gì khác
    const std::string ext = m_doc->recoveryExt();
    if (ext.empty()) return;
    // Recovery is still mandatory. Prefer a quiet interval, but do not
    // postpone indefinitely if the user is editing continuously.
    if(!m_doc->inputIdleFor(350)&&m_autosaveDeferrals<15) {
        ++m_autosaveDeferrals;
        QTimer::singleShot(2000,this,&DocumentTab::autosaveTick);
        return;
    }
    m_autosaveDeferrals=0;
    if(!m_doc->inputIdleFor(200))m_doc->waitInputIdle();
    if (!m_doc->modified()) return;
    // Keep retry pending until both data and metadata have been committed.
    m_dirtySinceAutosave=true;
    if (m_recId.isEmpty()) m_recId = rs.newDocId();
    const QString e = qs(ext);
    std::string err;
    if (!m_doc->saveRecoveryCopy(toPath(rs.dataPath(m_recId, e)), &err)){
        if(m_doc->kind()==DocKind::Presentation&&!m_doc->importSnapshotCurrent()){
            for(const auto& risk:m_doc->featureLoss())if(risk.id=="pptx-morph"){
                if(auto* status=findChild<QLabel*>(QStringLiteral("PptIntentSelectionStatus")))
                    status->setText(tr("Chưa tự lưu được bản giữ Morph. Bản phục hồi trước không bị thay đổi."));
                break;
            }
        }
        return;
    }
    const QString orig = m_doc->isNew() ? QString() : fromPath(m_doc->originalPath());
    const QString original = recovery::snapshotOrigin(m_savedPath,m_recOriginSet,m_recOrigin,orig);
    const QString name=m_savedPath.isEmpty()?qs(m_doc->displayName()):QFileInfo(m_savedPath).fileName();
    if (rs.commit(m_recId, e, name, original, original.isEmpty())) {
        m_dirtySinceAutosave = false;
        if (m_hasAdopted) { recovery::discardEntry(m_adopted); m_hasAdopted = false; }  // đã có bản mới trong phiên này
    }
}

bool DocumentTab::modifiedForUi() const {return m_pdfReader?m_pdfReader->readerDirty():m_doc->modified();}
void DocumentTab::focusEditor(){if(m_pdfReader)m_pdfReader->focusReader();else if(m_view)m_view->setFocus();}
void DocumentTab::findPdfText(){if(m_pdfReader)m_pdfReader->findReader();}
void DocumentTab::editNativePdf(){if(m_pdfReader)m_pdfReader->editReader();}
QString DocumentTab::activeFilePath() const {
    if (!m_savedPath.isEmpty()) return m_savedPath;
    if (m_pptWorkingCopy || m_doc->isNew()) return {};
    return fromPath(m_doc->originalPath());
}

QString DocumentTab::title() const {
    QString t = m_savedPath.isEmpty() ? qs(m_doc->displayName()) : QFileInfo(m_savedPath).fileName();
    if (m_doc->readOnly()&&!m_pdfReader) t += tr(" (chỉ đọc)");
    if (modifiedForUi()) t += QStringLiteral(" •");
    return t;
}

QString DocumentTab::statusText() const {
    if(m_pdfReader)return tr("PDF · Chỉnh sửa trên trang · %1").arg(m_pdfReader->readerPath());
    QString s = QString::fromUtf8(dung::kindName(m_doc->kind()));
    // The part widgets are already synchronized with the engine on part events.
    // Status painting must not issue two synchronous engine calls on every cell click.
    const int n=m_sheets?m_sheets->count():m_slides?m_slides->count():0;
    const int cur=m_sheets?m_sheets->currentIndex()+1:m_slides?m_slides->currentRow()+1:0;
    switch (m_doc->kind()) {
    case DocKind::Spreadsheet: s += tr("  •  Sheet %1/%2").arg(cur).arg(n); break;
    case DocKind::Presentation: s += (m_pptMaster ? tr("  •  Slide Master %1/%2") : m_pptNotes ? tr("  •  Ghi chú %1/%2") : tr("  •  Trang chiếu %1/%2")).arg(cur).arg(n); break;
    case DocKind::Drawing: s += tr("  •  Trang %1/%2").arg(cur).arg(n); break;
    default: break;
    }
    if (!m_cellAddress.isEmpty()) s += tr("  •  Ô %1").arg(m_cellAddress);
    if (!m_savedPath.isEmpty()) s += tr("  •  Lưu vào: %1").arg(QDir::toNativeSeparators(m_savedPath));
    return s;
}

void DocumentTab::hideEvent(QHideEvent* event) {
    if(m_animationRefresh)m_animationRefresh->stop();
    if(m_pptIntentRefresh)m_pptIntentRefresh->stop();
    if(m_slideRefresh)m_slideRefresh->stop();
    if(m_rangeRefresh)m_rangeRefresh->stop();
    if(auto* timer=findChild<QTimer*>(QStringLiteral("WordContextRefresh")))timer->stop();
    if(auto* timer=findChild<QTimer*>(QStringLiteral("ExcelContextRefresh")))timer->stop();
    QWidget::hideEvent(event);
}

void DocumentTab::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if(auto* timer=findChild<QTimer*>(QStringLiteral("WordContextRefresh")))timer->start();
    if(auto* timer=findChild<QTimer*>(QStringLiteral("ExcelContextRefresh")))timer->start();
    if(m_pptIntentRefresh)m_pptIntentRefresh->start();
    scheduleAnimationPaneRefresh();
    // Let the first slide paint before reading optional inspector metadata.
    // Only the current immutable PPTX is warmed; no engine/export call while hidden.
    if(m_animationPane&&!animationPaneOpen()&&!m_animationPane->property("warmScheduled").toBool()){
        m_animationPane->setProperty("warmScheduled",true);
        QTimer::singleShot(900,this,[this]{
            m_animationPane->setProperty("warmScheduled",false);
            if(!isVisible()||animationPaneOpen()||m_pptMaster||m_pptNotes||m_rebuildingParts||
               property("pptActionBusy").toBool()||QApplication::activeModalWidget()||
               !m_view||m_view->interactionActive()||!m_doc->inputIdleFor(250)||
               !m_doc->importSnapshotCurrent()||!m_slides)return;
            const auto source=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
            const QFileInfo file(source);
            const int part=m_slides->currentRow();
            if(part<0||!file.isFile()||!source.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)||
               file.size()<=0||file.size()>64LL*1024*1024)return;
            const auto key=QByteArray("native:")+source.toUtf8()+':'+QByteArray::number(file.size())+':'+
                QByteArray::number(file.lastModified().toMSecsSinceEpoch())+':'+QByteArray::number(part);
            if(key==m_animationInventoryKey||key==m_animationPane->property("warmNativeKey").toByteArray()||
               key==m_animationPane->property("nativeTimingMiss").toByteArray())return;
            QString error;ft::ZipReader zip;QByteArray xml;
            QElapsedTimer timer;timer.start();
            const auto entries=ppttransition::slideEntries(source,&error);
            if(part>=entries.size()||!zip.open(source,&error))return;
            const auto* entry=zip.find(entries[part]);
            if(!entry||!zip.read(*entry,&xml,&error,4LL*1024*1024)||xml.isEmpty())return;
            // Do not keep both old and new slide XML in the inspector cache.
            m_animationPane->setProperty("warmNativeXml",QByteArray());
            m_animationPane->setProperty("warmNativeKey",key);
            m_animationPane->setProperty("warmNativeXml",xml);
            m_animationPane->setProperty("warmNativeMs",timer.elapsed());
        });
    }
    if(m_rangeRefresh&&m_rangeTools&&m_rangeTools->isVisible())m_rangeRefresh->start();
    if(m_slideRefresh&&!m_pptNotes&&!m_pptMaster&&!m_pendingThumbnails.isEmpty())m_slideRefresh->start(int(qBound(qint64(250),property("pptThumbnailRenderMs").toLongLong()*2,qint64(1200))));
    // Re-evaluate the latest page after the stacked document becomes visible.
    if(m_pdfComparison&&!m_pdfComparison->isHidden())
        QTimer::singleShot(0,this,[this]{refreshPdfComparison();});
}

void DocumentTab::rebuildParts() {
    m_rebuildingParts = true;
    const int n = m_doc->partCount(), cur = m_doc->currentPart();
    if (m_sheets) {
        const QSignalBlocker sheetSignals(m_sheets);
        while (m_sheets->count() > n) m_sheets->removeTab(m_sheets->count() - 1);
        for (int i = 0; i < n; ++i) {
            const QString name = qs(m_doc->partName(i));
            if (i < m_sheets->count()) {
                if(m_sheets->tabText(i)!=name)m_sheets->setTabText(i,name);
            } else m_sheets->addTab(name);
            const auto info=QJsonDocument::fromJson(QByteArray::fromStdString(m_doc->partInfo(i))).object();
            const auto visible=info.value(QStringLiteral("visible"));
            const bool hidden=visible.isBool()?!visible.toBool():visible.isDouble()?visible.toInt()==0:
                visible.isString()&&(visible.toString()==QLatin1String("0")||visible.toString()==QLatin1String("false"));
            m_sheets->setTabVisible(i,!hidden||i==cur);
        }
        m_sheets->setCurrentIndex(cur);
    }
    if (m_slides) {
        if(m_slideRefresh)m_slideRefresh->stop();
        m_pendingThumbnails.clear();
        m_slides->clear();
        for (int i = 0; i < n; ++i) {
            m_slides->addItem(m_doc->kind() == DocKind::Presentation ? (m_pptMaster ? tr("Master %1") : tr("Trang chiếu %1")).arg(i + 1)
                                                                    : tr("Trang %1").arg(i + 1));
            if(m_slideRefresh&&!m_pptNotes&&!m_pptMaster)m_pendingThumbnails.insert(i);
        }
        m_slides->setCurrentRow(cur);
        if(m_pptSlideCount)m_pptSlideCount->setText((m_pptMaster?tr("Master (%1)"):m_pptNotes?tr("Ghi chú (%1)"):tr("Slide (%1)")).arg(n));
        const bool normal=!m_pptMaster&&!m_pptNotes&&!m_doc->readOnly()&&cur>=0&&cur<n;
        if(m_pptAddSlide)m_pptAddSlide->setEnabled(normal);
        if(m_pptDuplicateSlide)m_pptDuplicateSlide->setEnabled(normal);
        if(m_slideRefresh&&isVisible()&&m_slides->isVisible()&&!m_pendingThumbnails.isEmpty())m_slideRefresh->start(int(qBound(qint64(250),property("pptThumbnailRenderMs").toLongLong()*2,qint64(1200))));
    }
    m_rebuildingParts = false;
}

void DocumentTab::tryFormulaPick(int part,const std::string& sheet,unsigned generation,int retries) {
    auto current=[&] {
        return generation==m_pickGeneration && isVisible() && m_doc && m_view &&
            m_formulaAssistant && m_formulaAssistant->isVisible() &&
            m_doc->currentPart()==part && m_doc->partName(part)==sheet;
    };
    if(generation!=m_pickGeneration || !isVisible() || !m_doc || !m_view ||
       !m_formulaAssistant || !m_formulaAssistant->isVisible())return;
    // Never sleep on the GUI thread waiting for selection callbacks.
    if(m_view->interactionActive()||!m_doc->inputIdleFor(100)) {
        if(retries>0) QTimer::singleShot(40,this,[this,part,sheet,generation,retries]{
            tryFormulaPick(part,sheet,generation,retries-1);
        });
        return;
    }
    if(!current())return;
    const auto range=m_view->selectedCellRange(true);
    if(!current())return;
    if(!range.isEmpty())notifyFormulaSelection(m_formulaAssistant,range);
    else if(retries>0) QTimer::singleShot(40,this,[this,part,sheet,generation,retries]{
        tryFormulaPick(part,sheet,generation,retries-1);
    });
}

void DocumentTab::clearAppliedNativeTextDrafts(){
    setProperty("nativeTextPending",false);
    if(auto* box=findChild<QWidget*>(QStringLiteral("PptInlineNativeText"))){
        box->hide();box->setProperty("graphic",QString());
        if(auto* combo=box->findChild<QComboBox*>(QStringLiteral("PptInlineNativeTextRuns")))combo->clear();
    }
}

bool DocumentTab::showNativeTextSelection(bool browseSlide){
    if(m_doc->kind()!=DocKind::Presentation||readOnly()||m_pptMaster||m_pptNotes||
       property("pptActionBusy").toBool())return false;
    if(hasPendingNativeTimingDrafts()){
        showAnimationPane(true);
        QMessageBox::information(this,tr("Animation chưa áp dụng"),tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi sửa chữ."));
        return true;
    }
    auto* box=findChild<QWidget*>(QStringLiteral("PptInlineNativeText"));
    auto* combo=findChild<QComboBox*>(QStringLiteral("PptInlineNativeTextRuns"));
    auto* edit=findChild<QLineEdit*>(QStringLiteral("PptInlineNativeTextValue"));
    if(!box||!combo||!edit)return false;
    if(hasPendingNativeTextDrafts()){
        showPptIntent(3);box->show();edit->setFocus();return true;
    }
    if(!m_doc->canSaveImportedPptx())return false;
    const int part=m_doc->currentPart();
    const auto graphic=QString::fromStdString(m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION));
    const auto bounds=pptintent::graphicBounds(graphic);
    if(!browseSlide&&!bounds.isValid())return false;
    const auto source=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
    // The working copy is immutable while importSnapshotCurrent is true.
    // Inspect the selected object before hashing the entire large PPTX.
    // Image/shape selections do not enter the text draft editor at all.
    QString error;ft::ZipReader zip;QByteArray xml;
    const auto entries=ppttransition::slideEntries(source,&error);
    if(part<0||part>=entries.size()||!zip.open(source,&error))return false;
    const auto* entry=zip.find(entries[part]);
    if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024))return false;
    QList<ppttransition::NativeGeometry> objects;QList<ppttransition::NativeTextRun> runs;
    if(!ppttransition::nativeTextRuns(xml,&runs).ok||runs.isEmpty())return false;
    unsigned id=0;
    QString objectName;
    if(!browseSlide){
        if(!ppttransition::nativeGeometry(xml,&objects).ok)return false;
        const int matched=ppttransition::suggestNativeGeometry(objects,bounds.x(),bounds.y(),bounds.width(),bounds.height(),true);
        if(matched<0)return false;
        id=objects[matched].shapeId;objectName=objects[matched].name;
        bool found=false;for(const auto& run:runs)if(run.shapeId==id)found=true;
        if(!found){
            if(part!=m_doc->currentPart()||!m_doc->canSaveImportedPptx()||
               graphic!=QString::fromStdString(m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION)))return false;
            m_pptIntentGroup=objects[matched].kind==QLatin1String("pic")?4:5;
            showPptIntent(m_pptIntentGroup);
            if(m_pptIntentRefresh)m_pptIntentRefresh->start();
            return true;
        }
    }
    if(part!=m_doc->currentPart()||!m_doc->canSaveImportedPptx()||
       (!browseSlide&&graphic!=QString::fromStdString(m_doc->lastPayload(LOK_CALLBACK_GRAPHIC_SELECTION))))return false;
    const auto fingerprint=ppttransition::sourceFingerprint(source);
    if(fingerprint.isEmpty())return false;
    showPptIntent(3);
    box->setProperty("part",part);box->setProperty("graphic",graphic);box->setProperty("fingerprint",fingerprint);box->setProperty("browseSlide",browseSlide);
    if(auto* title=box->findChild<QLabel*>(QStringLiteral("PptInlineNativeTextTitle")))
        title->setText(tr("Sửa chữ giữ Morph · Slide %1 · %2").arg(part+1).arg(browseSlide?tr("Tất cả đối tượng chữ"):objectName));
    combo->clear();int number=0;
    for(int i=0;i<runs.size();++i){
        const auto& run=runs[i];if(id&&run.shapeId!=id)continue;
        const auto label=browseSlide?tr("%1 (#%2) · %3").arg(run.shapeName).arg(run.shapeId).arg(run.text.left(45)):
            tr("Đoạn %1 · %2").arg(++number).arg(run.text.left(45));
        combo->addItem(label,i);
        const int row=combo->count()-1;
        combo->setItemData(row,run.shapeId,Qt::UserRole+1);
        combo->setItemData(row,run.shapeName,Qt::UserRole+2);
        combo->setItemData(row,run.text,Qt::UserRole+3);
    }
    combo->setCurrentIndex(0);edit->setText(combo->currentData(Qt::UserRole+3).toString());
    box->show();edit->setFocus();edit->selectAll();return true;
}

void DocumentTab::showPptIntent(int group){
    auto* handle=findChild<QPushButton*>(QStringLiteral("PptLibraryPanelHandle"));
    auto* category=findChild<QComboBox*>(QStringLiteral("PptIntentCategory"));
    auto* follow=findChild<QCheckBox*>(QStringLiteral("PptIntentFollowSelection"));
    auto* search=findChild<QLineEdit*>(QStringLiteral("PptIntentSearch"));
    if(!handle||!category||!follow||!search)return;
    search->clear();
    follow->setChecked(group<0);
    category->setCurrentIndex(group>=0&&group<category->count()?group:0);
    handle->setChecked(true);
    if(group<0&&m_pptIntentRefresh)m_pptIntentRefresh->start();
}

void DocumentTab::restorePptWorkspaceFrom(const DocumentTab* previous){
    if(!previous||previous==this||kind()!=DocKind::Presentation||previous->kind()!=DocKind::Presentation)return;
    // Reuse rendered thumbnails only when both immutable packages have
    // identical slide order and every non-slide part is unchanged. A changed
    // image, layout, master, theme or relationship invalidates the entire
    // reuse attempt. Never copy a pending/stale thumbnail.
    if(m_slides&&previous->m_slides&&m_doc->importSnapshotCurrent()&&
       previous->m_doc->importSnapshotCurrent()&&!m_pptNotes&&!m_pptMaster&&
       !previous->m_pptNotes&&!previous->m_pptMaster&&m_slides->count()==previous->m_slides->count()){
        const auto before=qs(dung::toUtf8(previous->m_doc->workingCopy()));
        const auto after=qs(dung::toUtf8(m_doc->workingCopy()));
        QString error;
        const auto order=ppttransition::slideEntries(before,&error);
        if(order.size()==m_slides->count()&&order==ppttransition::slideEntries(after,&error)){
            ft::ZipReader oldZip,newZip;
            if(oldZip.open(before,&error)&&newZip.open(after,&error)&&oldZip.entries().size()==newZip.entries().size()){
                const QSet<QString> slideParts(order.cbegin(),order.cend());
                QSet<QString> changed;
                bool reusable=true;
                for(const auto& old:oldZip.entries()){
                    const auto* now=newZip.find(old.name);
                    if(!now){reusable=false;break;}
                    if(old.crc==now->crc&&old.usize==now->usize&&old.csize==now->csize&&old.method==now->method)continue;
                    if(!slideParts.contains(old.name)){reusable=false;break;}
                    changed.insert(old.name);
                }
                if(reusable){
                    int reused=0;
                    for(int i=0;i<order.size();++i){
                        if(changed.contains(order[i])||previous->m_pendingThumbnails.contains(i))continue;
                        const auto* item=previous->m_slides->item(i);
                        if(!item||item->icon().isNull())continue;
                        m_slides->item(i)->setIcon(item->icon());
                        m_pendingThumbnails.remove(i);++reused;
                    }
                    setProperty("pptReusedThumbnails",reused);
                }
            }
        }
    }
    // Reopening a validated package replaces the document, not the user's
    // workspace. Copy UI preferences only; never reuse old object/selection IDs.
    const QStringList handles{QStringLiteral("PptLibraryPanelHandle"),QStringLiteral("PptFormatPanelHandle"),
        QStringLiteral("PptDesignPanelHandle"),QStringLiteral("PptAnimationPanelHandle")};
    QString active;
    for(const auto& name:handles){
        const auto* button=previous->findChild<QPushButton*>(name);
        if(button&&button->isChecked()){active=name;break;}
    }
    const auto* oldSearch=previous->findChild<QLineEdit*>(QStringLiteral("PptIntentSearch"));
    auto* search=findChild<QLineEdit*>(QStringLiteral("PptIntentSearch"));
    const auto* oldFollow=previous->findChild<QCheckBox*>(QStringLiteral("PptIntentFollowSelection"));
    auto* follow=findChild<QCheckBox*>(QStringLiteral("PptIntentFollowSelection"));
    const auto* oldCategory=previous->findChild<QComboBox*>(QStringLiteral("PptIntentCategory"));
    auto* category=findChild<QComboBox*>(QStringLiteral("PptIntentCategory"));
    if(oldFollow&&follow)follow->setChecked(oldFollow->isChecked());
    if(oldCategory&&category&&oldCategory->currentIndex()>=0&&oldCategory->currentIndex()<category->count())
        category->setCurrentIndex(oldCategory->currentIndex());
    if(oldSearch&&search)search->setText(oldSearch->text());
    for(const auto& name:handles){
        if(auto* button=findChild<QPushButton*>(name))button->setChecked(name==active);
    }
    const auto* oldSplit=previous->findChild<QSplitter*>(QStringLiteral("PptInspectorSplitter"));
    auto* split=findChild<QSplitter*>(QStringLiteral("PptInspectorSplitter"));
    if(oldSplit&&split&&!active.isEmpty()){
        const auto sizes=oldSplit->sizes();
        if(sizes.size()==2&&sizes[1]>0){
            const int width=qBound(208,sizes[1],360);
            if(auto* host=findChild<QWidget*>(QStringLiteral("PptInspector")))host->setProperty("preferredInspectorWidth",width);
            split->setSizes({qMax(200,split->width()-width),width});
        }
    }
    if(m_pptIntentRefresh&&active==QLatin1String("PptLibraryPanelHandle"))m_pptIntentRefresh->start();
    if(active==QLatin1String("PptAnimationPanelHandle")){
        if(m_animationPane&&previous->m_animationPane){
            m_animationPane->setProperty("restoreNativeShape",previous->m_animationPane->property("restoreNativeShape"));
            m_animationPane->setProperty("restoreNativePart",previous->m_animationPane->property("restoreNativePart"));
        }
        scheduleAnimationPaneRefresh();
    }
}

void DocumentTab::clearAppliedNativeTimingDrafts(){
    m_nativeTimingDrafts.clear();m_nativeTimingDraftFingerprint.clear();
    if(m_animationList)m_animationList->clear();
    m_animationInventoryKey.clear();
    scheduleAnimationPaneRefresh();
}

bool DocumentTab::animationPaneOpen() const {return m_animationToggle&&m_animationToggle->isChecked();}
void DocumentTab::showAnimationPane(bool open){
    if(m_animationToggle)m_animationToggle->setChecked(open);
    if(open)scheduleAnimationPaneRefresh();
}
void DocumentTab::scheduleAnimationPaneRefresh(){
    if(m_animationRefresh&&animationPaneOpen()&&isVisible())m_animationRefresh->start();
}
void DocumentTab::refreshAnimationPane(){
    if(!m_animationList||!animationPaneOpen()||!isVisible())return;
    if(m_pptMaster||m_pptNotes){
        m_animationInventoryKey.clear();m_animationPane->setProperty("nativeTimingMiss",QByteArray());m_animationList->clear();m_animationSummary->setText(tr("Trở về chế độ slide thường để xem Animation."));
        if(auto* timing=m_animationPane->findChild<QWidget*>(QStringLiteral("PptInlineNativeTiming")))timing->hide();
        if(auto* sequence=m_animationPane->findChild<QWidget*>(QStringLiteral("PptInlineSequenceTiming")))sequence->hide();
        if(auto* apply=m_animationPane->findChild<QPushButton*>(QStringLiteral("PptNativeTimingApply")))apply->setEnabled(false);
        if(m_animationAdd)m_animationAdd->setEnabled(false);
        if(m_animationExit)m_animationExit->setEnabled(false);
        for(const auto& name:{QStringLiteral("PptAnimationAddEmphasis"),QStringLiteral("PptAnimationAddPath")})
            if(auto* button=m_animationPane->findChild<QPushButton*>(name))button->setEnabled(false);
        return;
    }
    if(QApplication::activeModalWidget()){m_animationRefresh->start(500);return;}
    if(m_view->interactionActive()||!m_doc->inputIdleFor(200)){m_animationRefresh->start();return;}
    const int part=m_doc->currentPart();
    pptpane::Inspection inventory;
    QByteArray info,key;
    bool automatic=false,authorable=false;
    // Imported source is authoritative for verified slide-start entrances.
    // Avoid re-reading the package on every debounced selection callback.
    if(m_doc->importSnapshotCurrent()){
        const auto source=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
        const QFileInfo file(source);
        if(file.isFile()&&source.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)){
            const auto nativeKey=QByteArray("native:")+source.toUtf8()+':'+QByteArray::number(file.size())+':'+
                QByteArray::number(file.lastModified().toMSecsSinceEpoch())+':'+QByteArray::number(part);
            if(nativeKey==m_animationInventoryKey){
                // SET_PART can arrive again for the same slide after a render.
                // Restore a valid selection rather than leaving a cached list
                // with no editable row.
                if(m_animationList->currentRow()<0&&m_animationList->count()>0)
                    m_animationList->setCurrentRow(0);
                return;
            }
            if(m_animationPane->property("nativeTimingMiss").toByteArray()!=nativeKey){
                QString error;QByteArray xml;
                const bool warmHit=m_animationPane->property("warmNativeKey").toByteArray()==nativeKey;
                if(warmHit)xml=m_animationPane->property("warmNativeXml").toByteArray();
                m_animationPane->setProperty("warmCacheHit",warmHit&&!xml.isEmpty());
                if(xml.isEmpty()){
                    ft::ZipReader zip;
                    const auto entries=ppttransition::slideEntries(source,&error);
                    if(part>=0&&part<entries.size()&&zip.open(source,&error)){
                        const auto* entry=zip.find(entries[part]);
                        if(entry&&!zip.read(*entry,&xml,&error,32LL*1024*1024))xml.clear();
                    }
                }
                if(!xml.isEmpty()){
                    inventory=pptpane::inspectAutomaticXml(xml);
                    automatic=inventory.available;
                    if(automatic){
                        QList<ppttransition::AnimationOptions> editable;
                        authorable=ppttransition::readAnimationSequenceXml(xml,&editable).ok;
                    }else{
                        inventory=pptpane::inspectAuthorableXml(xml);
                        authorable=inventory.available;
                    }
                }
                if(inventory.available){key=nativeKey;}
                else m_animationPane->setProperty("nativeTimingMiss",nativeKey);
            }
        }
    }else m_animationPane->setProperty("nativeTimingMiss",QByteArray());
    if(!automatic&&!authorable){
        info=QByteArray::fromStdString(m_doc->presentationInfo());
        const auto slide=ppteffect::slide(info,part);
        inventory=pptpane::inspect(slide);
        key=QByteArray::number(part)+':'+QJsonDocument(slide.value("animations").toObject()).toJson(QJsonDocument::Compact)+(inventory.available?":available":":unknown");
    }
    m_animationPane->setProperty("nativeAutomaticTimeline",automatic);
    m_animationPane->setProperty("nativeAuthorableTimeline",authorable);
    if(auto* apply=m_animationPane->findChild<QPushButton*>(QStringLiteral("PptNativeTimingApply")))
        apply->setEnabled(hasPendingNativeTimingDrafts()&&m_doc->canSaveImportedPptx());
    if(auto* reset=m_animationPane->findChild<QPushButton*>(QStringLiteral("PptNativeTimingReset")))
        reset->setEnabled(hasPendingNativeTimingDrafts());
    const auto unavailable=tr("Chưa hỗ trợ thêm vào cây timing tự chạy gốc. Có thể chỉnh thời lượng và độ trễ.");
    if(m_animationAdd){
        m_animationAdd->setEnabled(!automatic||authorable);
        m_animationAdd->setToolTip(automatic&&!authorable?unavailable:tr("Chọn đối tượng và hiệu ứng xuất hiện"));
    }
    if(m_animationExit){
        m_animationExit->setEnabled(!automatic);
        m_animationExit->setToolTip(automatic?unavailable:tr("Chọn đối tượng và hiệu ứng biến mất"));
    }
    for(const auto& name:{QStringLiteral("PptAnimationAddEmphasis"),QStringLiteral("PptAnimationAddPath")})
        if(auto* button=m_animationPane->findChild<QPushButton*>(name)){
            button->setEnabled(!automatic);button->setToolTip(automatic?unavailable:tr("Thêm Animation cho đối tượng"));
        }
    if(auto* edit=m_animationPane->findChild<QPushButton*>(QStringLiteral("PptAnimationEdit"))){
        edit->setEnabled(true);
        edit->setToolTip(automatic&&!authorable?tr("Đổi thời lượng và độ trễ, giữ timing gốc"):tr("Chỉnh từng hiệu ứng đã xác minh, thời lượng, độ trễ và thứ tự."));
    }
    if(key==m_animationInventoryKey)return;
    m_animationInventoryKey=key;
    m_animationList->clear();
    if(auto* timing=findChild<QWidget*>(QStringLiteral("PptInlineNativeTiming")))timing->hide();
    if(!inventory.available){m_animationSummary->setText(tr("Engine chưa cung cấp danh sách Animation cho slide này."));return;}
    if(inventory.effects.isEmpty()){
        m_animationSummary->setText(ppteffect::hasAnimation(info,part)?tr("Slide %1 · Có timing chưa phân loại").arg(part+1):tr("Slide %1 · Chưa có Animation").arg(part+1));return;
    }
    m_animationSummary->setText(tr("Slide %1 · %2 hiệu ứng%3").arg(part+1).arg(inventory.effects.size()).arg((automatic||authorable)?tr(" · Timing gốc (nhấp đúp để chỉnh)"):inventory.truncated?tr(" (giới hạn hiển thị)"):QString()));
    QHash<int,int> groupScale;
    for(const auto& effect:inventory.effects)if((automatic||effect.clickGroup>0)&&effect.endMs>=0)
        groupScale[effect.clickGroup]=qMax(groupScale.value(effect.clickGroup,1000),effect.endMs);
    int index=0;
    for(const auto& effect:inventory.effects){
        QString label=effect.preset;
        if(label=="native-turn-and-grow")label=tr("Xoay và phóng to");
        else if(label=="native-fade")label=tr("Mờ dần");
        else if(label=="native-wipe")label=tr("Quét");
        else if(label=="native-spin")label=tr("Spin · Xoay");
        else if(label=="native-grow-shrink")label=tr("Grow/Shrink");
        else if(label=="native-motion-path")label=tr("Motion Path");
        else if(label=="native-appear")label=effect.category=="Exit"?tr("Biến mất"):tr("Xuất hiện");
        else if(label=="native-blinds")label=tr("Rèm sọc");
        else if(label=="native-diamond")label=tr("Hình thoi");
        else if(label=="native-dissolve")label=tr("Tan biến");
        else if(label=="native-wheel")label=tr("Bánh xe");
        else if(label=="native-checkerboard")label=tr("Ô bàn cờ");
        else if(label=="native-split")label=tr("Tách đôi");
        else if(label.startsWith("native-fly-"))label=tr("Bay");
        else if(label=="native-zoom")label=tr("Phóng to / thu nhỏ");
        else if(label=="ooo-entrance-appear")label=tr("Xuất hiện");
        else if(label=="ooo-entrance-fade-in")label=tr("Mờ dần");
        else if(label=="ooo-entrance-fly-in")label=tr("Bay vào");
        else if(label=="ooo-entrance-zoom")label=tr("Phóng to");
        else if(label=="ooo-exit-disappear")label=tr("Biến mất");
        else if(label=="ooo-exit-fade-out")label=tr("Mờ dần ra");
        else if(label=="ooo-exit-fly-out")label=tr("Bay ra");
        else if(label=="ooo-exit-zoom")label=tr("Thu nhỏ rồi biến mất");
        else if(label.contains("wipe"))label=tr("Quét");
        else if(label.contains("circle"))label=tr("Vòng tròn");
        QString trigger=effect.trigger;
        if(trigger=="SlideStart")trigger=tr("Tự chạy khi mở slide");
        else if(trigger=="OnClick")trigger=tr("Khi nhấp");
        else if(trigger=="WithPrevious")trigger=tr("Cùng hiệu ứng trước");
        else if(trigger=="AfterPrevious")trigger=tr("Sau hiệu ứng trước");
        QString target=effect.target;
        if(target.isEmpty()&&effect.targetNumber>0)target=tr("Đối tượng Animation %1").arg(effect.targetNumber);
        QString details=trigger;
        if(target.isEmpty())target=tr("Đối tượng chưa xác định");
        if(effect.durationMs>=0){
            const auto duration=effect.durationMs<=1?tr("Tức thời"):tr("%1 giây").arg(effect.durationMs/1000.0,0,'f',2);
            details+=(details.isEmpty()?QString():QStringLiteral(" · "))+duration;
        }
        const auto title=QStringLiteral("%1. %2").arg(++index).arg(label);
        const bool known=effect.startMs>=0&&effect.endMs>=effect.startMs;
        if(known){
            const auto range=tr("%1–%2 s").arg(effect.startMs/1000.0,0,'f',2).arg(effect.endMs/1000.0,0,'f',2);
            details=(automatic||effect.clickGroup==0?tr("Tự chạy · %1").arg(range):tr("Nhấp %1 · %2").arg(effect.clickGroup).arg(range))+QStringLiteral(" · ")+details;
        }
        else details+=QStringLiteral(" · ")+tr("Chưa rõ vị trí thời gian");
        auto* item=new QListWidgetItem(m_animationList);
        if(authorable&&effect.targetNumber>0){
            item->setData(Qt::UserRole+8,uint(effect.targetNumber));item->setData(Qt::UserRole+9,part);
            if(effect.authorDelayMs>=0){
                item->setData(Qt::UserRole+10,effect.authorDelayMs);item->setData(Qt::UserRole+11,effect.authorDurationMs);
                item->setData(Qt::UserRole+12,effect.authorTimed);item->setData(Qt::UserRole+13,effect.authorRepeat);
                item->setData(Qt::UserRole+14,effect.authorReverse);
                item->setData(Qt::UserRole+15,effect.authorEmphasis);item->setData(Qt::UserRole+16,effect.authorSpin);
                item->setData(Qt::UserRole+17,effect.authorScale);item->setData(Qt::UserRole+18,effect.authorSmoothStart);
                item->setData(Qt::UserRole+19,effect.authorSmoothEnd);item->setData(Qt::UserRole+20,effect.authorHold);
                item->setData(Qt::UserRole+21,effect.authorTrigger);item->setData(Qt::UserRole+22,effect.authorPath);
                item->setData(Qt::UserRole+23,effect.startMs);item->setData(Qt::UserRole+24,effect.endMs);item->setData(Qt::UserRole+25,groupScale.value(effect.clickGroup,1000));
                item->setData(Qt::UserRole+26,effect.authorFilter);item->setData(Qt::UserRole+27,effect.authorFade);item->setData(Qt::UserRole+28,effect.authorExit);
            }
        }
        if(automatic&&effect.targetNumber>0){
            item->setData(Qt::UserRole,uint(effect.targetNumber));item->setData(Qt::UserRole+1,part);
            item->setData(Qt::UserRole+2,effect.startMs);item->setData(Qt::UserRole+3,effect.durationMs);
            item->setData(Qt::UserRole+4,effect.baseDelayMs);
            const auto drafts=m_nativeTimingDrafts.value(part+1);
            for(const auto& edit:drafts){
                if(edit.shapeId==uint(effect.targetNumber)&&edit.expectedDelay==effect.startMs&&edit.expectedDuration==effect.durationMs){
                    item->setData(Qt::UserRole+5,edit.delay);item->setData(Qt::UserRole+6,edit.duration);break;
                }
            }
        }
        item->setData(Qt::AccessibleTextRole,title+QStringLiteral(" · ")+target+QStringLiteral(" · ")+details);
        item->setSizeHint(QSize(0,known?80:65));
        item->setToolTip(title+QStringLiteral("\n")+target+QStringLiteral("\n")+details+QStringLiteral("\n")+effect.preset);
        auto* row=new AnimationTimelineRow(title,target,details,effect.startMs,effect.endMs,groupScale.value(effect.clickGroup,1000),
            effect.category.compare(QStringLiteral("Exit"),Qt::CaseInsensitive)==0||effect.preset.startsWith("ooo-exit-"),m_animationList);
        m_animationList->setItemWidget(item,row);
    }
    if(authorable&&!automatic&&m_animationList->count()>0)m_animationList->setCurrentRow(0);
    if(automatic&&m_animationList->count()>0){
        refreshNativeTimelinePreview(m_animationList,part);
        int row=0;
        const auto shape=m_animationPane->property("restoreNativeShape").toUInt();
        if(shape&&m_animationPane->property("restoreNativePart").toInt()==part){
            for(int i=0;i<m_animationList->count();++i)
                if(m_animationList->item(i)->data(Qt::UserRole).toUInt()==shape){row=i;break;}
        }
        m_animationList->setCurrentRow(row);
    }
    m_animationPane->setProperty("restoreNativeShape",QVariant());
    m_animationPane->setProperty("restoreNativePart",QVariant());
}
void DocumentTab::onEngineEvent(int type, const QString& payload) {
    m_view->handleEvent(type, payload);
    if(m_doc->kind()==DocKind::Text&&(type==LOK_CALLBACK_CONTEXT_CHANGED||
       type==LOK_CALLBACK_GRAPHIC_SELECTION||type==LOK_CALLBACK_TEXT_SELECTION||type==LOK_CALLBACK_SET_PART)){
        setProperty("wordSelectionRevision",QVariant::fromValue<qulonglong>(
            property("wordSelectionRevision").toULongLong()+1));
        if(type==LOK_CALLBACK_CONTEXT_CHANGED)setProperty("wordSelectionContext",payload);
        else if(type==LOK_CALLBACK_SET_PART)setProperty("wordSelectionContext",QString());
        if(isVisible())if(auto* timer=findChild<QTimer*>(QStringLiteral("WordContextRefresh")))timer->start();
    }
    if(m_excelTools&&(type==LOK_CALLBACK_CELL_ADDRESS||type==LOK_CALLBACK_CELL_SELECTION_AREA||
                      type==LOK_CALLBACK_GRAPHIC_SELECTION||type==LOK_CALLBACK_CONTEXT_CHANGED||type==LOK_CALLBACK_SET_PART)){
        // Invalidate old recommendations immediately, even when moving to
        // another cell in the same engine context during the refresh debounce.
        setProperty("excelSelectionRevision",QVariant::fromValue<qulonglong>(
            property("excelSelectionRevision").toULongLong()+1));
        if(type==LOK_CALLBACK_CONTEXT_CHANGED)setProperty("excelSelectionContext",payload);
        else if(type==LOK_CALLBACK_SET_PART)setProperty("excelSelectionContext",QString());
        if(auto* timer=m_excelTools->findChild<QTimer*>(QStringLiteral("ExcelContextRefresh")))timer->start();
    }
    if((type==LOK_CALLBACK_GRAPHIC_SELECTION||type==LOK_CALLBACK_SET_PART)&&m_pptIntentRefresh){
        // Invalidate the previous edit target immediately, before the
        // debounced refresh. Even equal geometry can be a different object.
        if(auto* editor=findChild<QWidget*>(QStringLiteral("PptInlineNativeText"))){
            if(!hasPendingNativeTextDrafts()&&((type==LOK_CALLBACK_SET_PART&&editor->property("part").toInt()!=m_doc->currentPart())||
                   (type==LOK_CALLBACK_GRAPHIC_SELECTION&&!editor->property("browseSlide").toBool()&&editor->property("graphic").toString()!=payload))){
                editor->setProperty("graphic",QString());editor->hide();
            }
        }
        if(auto* editor=findChild<QWidget*>(QStringLiteral("PptIntentResizeBox"))){
            editor->setProperty("graphic",QString());
            editor->hide();
        }
        if(isVisible())m_pptIntentRefresh->start();
    }
    if(type==LOK_CALLBACK_CONTEXT_CHANGED&&m_pptIntentRefresh){
        m_pptIntentGroup=pptintent::categoryForContext(payload);
        if(isVisible())m_pptIntentRefresh->start();
    }
    if(type==LOK_CALLBACK_SET_PART&&m_animationList){
        const auto* item=m_animationList->currentItem();
        // Only invalidate a native target when its slide actually changes.
        // Repeated callbacks for the same part must not clear a draft editor.
        if(!item||!m_animationPane->property("nativeAutomaticTimeline").toBool()||
           item->data(Qt::UserRole+1).toInt()!=m_doc->currentPart()){
            if(auto* timing=findChild<QWidget*>(QStringLiteral("PptInlineNativeTiming")))timing->hide();
            m_animationList->setCurrentRow(-1);
        }
    }
    if(type==LOK_CALLBACK_SET_PART||type==LOK_CALLBACK_INVALIDATE_TILES||type==LOK_CALLBACK_DOCUMENT_SIZE_CHANGED)scheduleAnimationPaneRefresh();
    if (m_rangeRefresh && m_rangeTools && m_rangeTools->isVisible() &&
        (type == LOK_CALLBACK_CELL_ADDRESS || type == LOK_CALLBACK_CELL_SELECTION_AREA ||
         type == LOK_CALLBACK_CELL_FORMULA || type == LOK_CALLBACK_SET_PART))
        m_rangeRefresh->start();
    const bool modified = m_doc->modified();
    // Viewport invalidation is not necessarily a document edit. Preserve
    // completed thumbnails for immutable imported PPTX packages, but refresh
    // on the first dirty event even when it arrives after tile invalidation.
    if(m_slideRefresh&&!m_pptNotes&&!m_pptMaster&&
       (type==LOK_CALLBACK_INVALIDATE_TILES||(modified&&!m_lastMod))){
        const int row=m_doc->currentPart();
        auto* item=m_slides->item(row);
        if(item){
            const bool immutable=!m_doc->isNew()&&m_doc->importSnapshotCurrent();
            if(!immutable||item->icon().isNull()){
                m_pendingThumbnails.insert(row);
                if(isVisible()&&m_slides->isVisible()){
                    const qint64 lastRenderMs=property("pptThumbnailRenderMs").toLongLong();
                    m_slideRefresh->start(int(qBound(qint64(250),lastRenderMs*2,qint64(1200))));
                }
            }
        }
    }
    // The first invalidation can arrive before ModifiedStatus=true.
    // A transition to dirty must independently schedule a recovery snapshot.
    if (modified && (type == LOK_CALLBACK_INVALIDATE_TILES || !m_lastMod))
        m_dirtySinceAutosave = true;
    if (modified != m_lastMod) {
        m_lastMod = modified;
        emit titleChanged();
        emit statusChanged();
    }
    switch (type) {
    case LOK_CALLBACK_CELL_ADDRESS: {
        const bool changed=m_cellAddress!=payload;
        m_cellAddress = payload;
        if (m_nameBox && !m_nameBox->hasFocus() && m_nameBox->text()!=payload) m_nameBox->setText(payload);
        if(changed)emit statusChanged();
        break;
    }
    case LOK_CALLBACK_CELL_FORMULA:
        if (m_formula && !m_formula->hasFocus() && m_formula->text()!=payload) m_formula->setText(payload);
        break;
    case LOK_CALLBACK_STATE_CHANGED: {
        QString cmd, value;
        if (payload.startsWith(QLatin1Char('{'))) {
            const QJsonObject o = QJsonDocument::fromJson(payload.toUtf8()).object();
            cmd = o.value(QStringLiteral("commandName")).toString();
            value = o.value(QStringLiteral("state")).toVariant().toString();
        } else {
            const int eq = payload.indexOf(QLatin1Char('='));
            if (eq < 0) break;
            cmd = payload.left(eq);
            value = payload.mid(eq + 1);
        }
        if (cmd.isEmpty()) break;
        if(m_states.contains(cmd)&&m_states.value(cmd)==value)break;
        m_states.insert(cmd, value);
        if (cmd == QLatin1String(".uno:ModifiedStatus")) emit titleChanged();
        emit commandStateChanged(cmd, value);
        break;
    }
    case LOK_CALLBACK_UNO_COMMAND_RESULT: {
        if(!m_sheets)break;
        const auto name=QJsonDocument::fromJson(payload.toUtf8()).object().value(QStringLiteral("commandName")).toString();
        if(name==QLatin1String(".uno:Hide")||name==QLatin1String(".uno:Show")||
           name==QLatin1String(".uno:Undo")||name==QLatin1String(".uno:Redo")||
           name==QLatin1String(".uno:RenameTable")||name==QLatin1String(".uno:Move")){
            rebuildParts();emit statusChanged();
        }
        break;
    }
    case LOK_CALLBACK_DOCUMENT_SIZE_CHANGED:
    case LOK_CALLBACK_SET_PART: {
        // Writer only needs its updated geometry (already handled by TileView).
        if(!m_sheets&&!m_slides)break;
        const int count=m_doc->partCount(),part=m_doc->currentPart();
        const bool changed=(m_sheets&&(m_sheets->count()!=count||m_sheets->currentIndex()!=part))||
            (m_slides&&(m_slides->count()!=count||m_slides->currentRow()!=part));
        if(changed||type==LOK_CALLBACK_SET_PART) {
            ++m_pickGeneration;
            if(m_formulaAssistant&&part>=0&&part<count)
                notifyFormulaSheet(m_formulaAssistant,part,qs(m_doc->partName(part)));
        }
        if(changed) {
            // Preserve the existing page list on native navigation. Structural
            // changes still rebuild the list; refresh images progressively.
            if(type==LOK_CALLBACK_SET_PART&&m_slides&&m_slides->count()==count&&part>=0&&part<count) {
                m_rebuildingParts=true;
                m_slides->setCurrentRow(part);
                m_rebuildingParts=false;
                if(m_slideRefresh&&!m_pptNotes&&!m_pptMaster) {
                    // Pure navigation in an immutable imported deck does not
                    // change the thumbnail contents. Keep already rendered icons.
                    // For an edited deck, same-count reorder can change every
                    // index, so retain the conservative invalidation.
                    if(!m_doc->importSnapshotCurrent())
                        for(int i=0;i<count;++i)m_pendingThumbnails.insert(i);
                    if(isVisible()&&!m_pendingThumbnails.isEmpty())m_slideRefresh->start(250);
                }
            } else if(type==LOK_CALLBACK_SET_PART&&m_sheets&&m_sheets->count()==count&&part>=0&&part<count) {
                // Sheet names/order may still change in a same-count operation.
                // A plain navigation avoids rebuilding only if the current
                // immutable import is still authoritative.
                if(m_doc->importSnapshotCurrent()){
                    const QSignalBlocker guard(m_sheets);
                    m_sheets->setCurrentIndex(part);
                }else rebuildParts();
            } else rebuildParts();
            m_view->resetForPartChange();
        }
        if(m_pdfComparison)refreshPdfComparison();
        if(changed||type==LOK_CALLBACK_SET_PART)emit statusChanged();
        break;
    }
    default:
        break;
    }
}

void DocumentTab::runCommand(const QString& uno) {
    if(m_pdfReader){
        if(uno==QLatin1String(".uno:Undo"))m_pdfReader->undoReader(false);
        else if(uno==QLatin1String(".uno:Redo"))m_pdfReader->undoReader(true);
        return;
    }
    if(m_pptMaster && (uno.startsWith(QLatin1String(".uno:InsertPage"))||uno.startsWith(QLatin1String(".uno:DuplicatePage"))||
       uno.startsWith(QLatin1String(".uno:DeletePage"))||uno.startsWith(QLatin1String(".uno:MovePage"))||
       uno.startsWith(QLatin1String(".uno:HideSlide"))||uno.startsWith(QLatin1String(".uno:ShowSlide")))){
        QMessageBox::information(this,tr("Slide Master"),tr("Trở về Trang chiếu để thay đổi danh sách slide."));return;
    }
    // Native Morph must not be lost by an engine-only duplication.
    if(m_doc->kind()==DocKind::Presentation&&!m_pptNotes&&uno==QLatin1String(".uno:DuplicatePage")){
        for(const auto& risk:m_doc->featureLoss())if(risk.id=="pptx-morph"){
            handlePptAction(this,QStringLiteral("ppt.duplicateNative"));return;
        }
    }
    // Dạng ".uno:Lệnh#{json}" mang đối số UNO (dùng cho ribbon PowerPoint)
    const int hash = uno.indexOf(QLatin1Char('#'));
    if (hash > 0) m_doc->command(ss(uno.left(hash)), ss(uno.mid(hash + 1)));
    else m_doc->command(ss(uno));
    m_view->setFocus();
}

// ---- Clipboard: chuyển giữa clipboard nội bộ của engine và clipboard Windows ----
// Do not issue a destructive Cut when the current selection cannot be
// transferred to the system clipboard using the supported formats.
static bool publishSelection(dung::Document* doc) {
    auto* mime = new QMimeData;
    const std::string html = doc->selectionAs("text/html");
    const std::string text = doc->selectionAs("text/plain;charset=utf-8");
    if (!html.empty()) mime->setHtml(qs(html));
    if (!text.empty()) mime->setText(qs(text));
    if (html.empty() && text.empty()) { delete mime; return false; }
    auto* clipboard = QApplication::clipboard();
    clipboard->setMimeData(mime);
    // The platform owns mime after setMimeData; do not dereference it.
    const auto* actual = clipboard->mimeData();
    return actual && ((!html.empty() && actual->hasHtml() && actual->html() == qs(html)) ||
                      (!text.empty() && actual->hasText() && actual->text() == qs(text)));
}

void DocumentTab::copy() {
    if(m_pdfReader){m_pdfReader->copyReader();return;}
    if (!m_doc) return;
    m_doc->waitInputIdle();
    if (publishSelection(m_doc.get())) m_doc->command(".uno:Copy");
}

void DocumentTab::cut() {
    if (!m_doc || m_doc->readOnly()) return;
    m_doc->waitInputIdle();
    if (!publishSelection(m_doc.get())) {
        QMessageBox::information(this, tr("Chưa cắt nội dung"),
            tr("Không sao chép được vùng chọn vào clipboard. Nội dung gốc được giữ nguyên. Hãy chọn văn bản hoặc ô có dữ liệu rồi thử lại."));
        return;
    }
    m_doc->command(".uno:Cut");
}

void DocumentTab::paste(bool plainText) {
    if (!m_doc || m_doc->readOnly()) return;
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    if (!mime) return;
    // Capture both representations before calling the engine: clipboard
    // ownership may change during the first paste attempt.
    const QString html = !plainText && mime->hasHtml() ? mime->html() : QString();
    const QString text = mime->hasText() ? mime->text() : QString();
    m_doc->waitInputIdle();
    bool ok = false;
    if (!html.isEmpty()) ok = m_doc->paste("text/html", ss(html));
    if (!ok && !text.isEmpty()) ok = m_doc->paste("text/plain;charset=utf-8", ss(text));
    if (!ok && (!html.isEmpty() || !text.isEmpty()))
        QMessageBox::warning(this, tr("Chưa dán được"), tr("Engine chưa xác nhận thao tác dán."));
    if (m_view) m_view->setFocus();
}

void DocumentTab::stepZoom(int direction){
    if(!direction)return;
    if(m_pdfReader){m_pdfReader->zoomReader(direction>0?1:-1);return;}
    if(m_view)setZoom(zoom()+(direction>0?10:-10));
}

void DocumentTab::setZoom(int percent) {
    if(m_pdfReader){m_pdfReader->zoomReader(percent==100?0:percent<100?-1:1);return;}
    m_view->setZoom(percent);
}

void DocumentTab::setPptNotesMode(bool notes) {
    if (m_doc->kind() != DocKind::Presentation || m_pptNotes == notes) return;
    if (notes && m_pptMaster && !setPptMasterMode(false)) return;
    m_doc->waitInputIdle();
    m_doc->setPartMode(notes ? 1 : 0); // LOK_PARTMODE_NOTES / SLIDES, verified in ppt_tests.cpp
    m_doc->waitInputIdle();
    m_pptNotes = notes;
    m_pptIntentGroup=-1;
    if(m_pptIntentRefresh)m_pptIntentRefresh->stop();
    m_view->resetForPartChange();
    rebuildParts();
    m_view->setFocus();
    emit statusChanged();
}
bool DocumentTab::setPptMasterMode(bool master) {
    if(m_doc->kind()!=DocKind::Presentation)return false;
    if(m_pptMaster==master)return true;
    if(master&&m_doc->readOnly())return false;
    if(master&&m_pptNotes)setPptNotesMode(false);
    m_doc->waitInputIdle();
    if(master){
        m_beforeMasterPart=m_doc->currentPart();
        m_normalPartHashes.clear();
        const int count=m_doc->partCount();
        for(int i=0;i<count;++i){
            const auto hash=m_doc->partHash(i);
            if(hash.empty()){m_normalPartHashes.clear();return false;}
            m_normalPartHashes.push_back(hash);
        }
        if(m_normalPartHashes.empty())return false;
        // The desktop SlideMasterPage command routes through the pane framework.
        // MasterPage enters EditMode::MasterPage directly in DrawViewShell.
        m_doc->command(".uno:MasterPage",R"({"MasterPage":{"type":"boolean","value":false}})");
    }else m_doc->command(".uno:CloseMasterView");
    m_doc->waitInputIdle(350,4000);
    const int count=m_doc->partCount();
    bool verified=count>0&&(master||static_cast<size_t>(count)==m_normalPartHashes.size());
    for(int i=0;i<count&&verified;++i){
        const auto hash=m_doc->partHash(i);
        verified=!hash.empty()&&(master?
            std::find(m_normalPartHashes.begin(),m_normalPartHashes.end(),hash)==m_normalPartHashes.end():
            hash==m_normalPartHashes[static_cast<size_t>(i)]);
    }
    if(!verified){
        if(master){
            m_doc->command(".uno:CloseMasterView");
            m_doc->waitInputIdle(350,4000);
        }
        QMessageBox::warning(this,tr("Slide Master"),tr("Engine chưa xác nhận chuyển chế độ. Không tiếp tục chỉnh sửa master."));
        m_view->resetForPartChange();rebuildParts();return false;
    }
    m_pptMaster=master;
    m_pptIntentGroup=-1;
    if(m_pptIntentRefresh)m_pptIntentRefresh->stop();
    if(!master){m_doc->setPart(qBound(0,m_beforeMasterPart,m_doc->partCount()-1));m_doc->waitInputIdle();}
    m_view->resetForPartChange();rebuildParts();m_view->setFocus();emit statusChanged();
    return true;
}
void DocumentTab::stepPart(int delta) {
    if(m_pdfReader){m_pdfReader->stepReader(delta);return;}
    if (!m_slides || m_slides->count() == 0) return;
    const int r = qBound(0, m_slides->currentRow() + delta, m_slides->count() - 1);
    m_slides->setCurrentRow(r);
}
int DocumentTab::zoom() const { return m_view?m_view->zoom():100; }

// ---- Lưu an toàn ----
static bool samePathUi(const QString& a, const QString& b) {
    return savepath::samePathForProtection(a,b);
}

bool DocumentTab::checkSaveConflict(const QString& path) {
    if(tpl::isProtectedPath(path)){
        QMessageBox::warning(this,tr("Bảo vệ mẫu gốc"),tr("Không lưu vào thư mục mẫu. Hãy chọn Lưu thành ở thư mục tài liệu của bạn; mẫu gốc không bị thay đổi."));
        return false;
    }
    if (!m_saveConflictCheck || !m_saveConflictCheck(path)) return true;
    QMessageBox::warning(this,tr("Tệp đang mở"),
        tr("Tệp đích đang được mở ở tab khác. Hãy lưu sang tên khác hoặc đóng tab đó trước. Chưa ghi đè dữ liệu."));
    return false;
}

bool DocumentTab::doSave(const QString& path, bool confirmedReplace) {
    if (!checkSaveConflict(path)) return false;
    dung::SaveOptions opts;
    const bool isPdf = path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive);
    const QString original = m_doc->isNew() ? QString() : fromPath(m_doc->originalPath());

    if (m_doc->kind() == DocKind::Drawing && m_recOriginSet && !m_recOrigin.isEmpty() && samePathUi(path, m_recOrigin)) {
        QMessageBox::warning(this, tr("Bảo vệ PDF gốc"), tr("Chọn tên mới, không ghi đè PDF nguồn của bản sao chỉnh sửa."));
        return false;
    }

    if ((!original.isEmpty() && samePathUi(path,original)) ||
        (m_recOriginSet && !m_recOrigin.isEmpty() && samePathUi(path,m_recOrigin))) {
        if(m_doc->readOnly() || !m_doc->featureLoss().empty()) {
            QMessageBox::warning(this,tr("Bảo vệ tệp gốc"),tr("Tài liệu chỉ đọc hoặc có thành phần chưa bảo toàn. Không được ghi đè tệp nguồn, kể cả khi đã đồng ý mất tính năng."));
            return false;
        }
    }
    if (isPdf) {
        if (QMessageBox::question(this, tr("Xuất PDF"),
                tr("Bản PDF chỉ là bản in: không giữ công thức và không chỉnh sửa lại được như tài liệu gốc.\n"
                   "Tài liệu đang mở không bị thay đổi. Tiếp tục xuất?")) != QMessageBox::Yes)
            return false;
        opts.allowLossyExport = true;
    } else if (m_doc->readOnly()) {
        QString w;
        for (const auto& s : m_doc->warnings()) w += qs(s) + QLatin1Char('\n');
        if (QMessageBox::warning(this, tr("Lưu từ tệp chỉ đọc"),
                w + tr("\nLưu sang định dạng mới có thể không giữ được mọi thành phần của tệp gốc. "
                       "Tệp gốc sẽ KHÔNG bị thay đổi. Tiếp tục?"),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
            return false;
        opts.allowLossyExport = true;
    }
    if(m_doc->kind()==DocKind::Presentation)m_doc->waitInputIdle();
    const bool verbatim=path.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)&&m_doc->canSaveImportedPptx();
    opts.requireVerbatimPptx=verbatim;
    if (!isPdf && !verbatim && !m_doc->featureLoss().empty()) {
        if (!m_featureLossConfirmed) {
            // Nêu CHÍNH XÁC từng thành phần sẽ mất; chưa ghi gì cho tới khi người dùng đồng ý.
            QMessageBox box(QMessageBox::Warning, tr("Bản lưu sẽ mất một số thành phần"),
                tr("Tệp gốc có những thành phần mà Dũng Office KHÔNG giữ được khi lưu:\n\n%1\n"
                   "Tệp gốc sẽ KHÔNG bị thay đổi; chỉ bản sao mới thiếu các thành phần trên.")
                    .arg(qs(dung::describeFeatureLoss(m_doc->featureLoss()))),
                QMessageBox::NoButton, this);
            auto* yes = box.addButton(tr("Vẫn lưu bản sao"), QMessageBox::AcceptRole);
            box.addButton(tr("Không lưu"), QMessageBox::RejectRole);
            box.setDefaultButton(qobject_cast<QPushButton*>(box.buttons().last()));
            box.exec();
            if (box.clickedButton() != yes) return false;
            m_featureLossConfirmed = true;
        }
        opts.allowFeatureLoss = true;
    }
    if (!original.isEmpty() && samePathUi(path, original)) {
        if (QMessageBox::warning(this, tr("Ghi đè tệp gốc?"),
                tr("Bạn đang chọn ghi đè lên chính tệp gốc.\n\nDũng Office sẽ tạo một bản sao lưu của tệp gốc "
                   "trước khi ghi (tên.dung-backup-ngày-giờ). Bạn vẫn muốn ghi đè?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return false;
        opts.allowOverwriteOriginal = true;
    } else if (QFileInfo::exists(path)) {
        opts.allowReplaceExisting = confirmedReplace;
    }

    if (!checkSaveConflict(path)) return false;
    // Effect-bearing working copies must pass a fresh roundtrip after any
    // subsequent edits, not only when initially opened.
    if(m_pptWorkingCopy&&!isPdf&&!verbatim){
        if(!path.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)){
            QMessageBox::warning(this,tr("Bảo toàn hiệu ứng"),tr("Hãy lưu bản Animation dưới định dạng PPTX."));return false;
        }
        m_doc->waitInputIdle();
        const auto metadata=QByteArray::fromStdString(m_doc->presentationInfo());
        QTemporaryDir check;
        std::string saveError;QString openError;
        if(!check.isValid()||!m_doc->saveRecoveryCopy(toPath(check.filePath("validate.pptx")),&saveError,true)){
            QMessageBox::warning(this,tr("Chưa lưu được"),tr("Không xác minh được bản PPTX: %1").arg(qs(saveError)));return false;
        }
        auto reopened=EngineHost::instance().open(check.filePath("validate.pptx"),&openError);
        const bool preserved=reopened&&reopened->featureLoss().empty()&&reopened->partCount()==m_doc->partCount()&&
           ppteffect::equivalent(metadata,QByteArray::fromStdString(reopened->presentationInfo()),m_doc->partCount());
        reopened.reset();
        if(!m_doc->activateView()||!preserved){
            QMessageBox::warning(this,tr("Chưa lưu được"),tr("Engine chưa bảo toàn được hiệu ứng. Tệp đích chưa bị thay đổi."));return false;
        }
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const dung::SaveResult r = m_doc->saveAs(toPath(path), opts);
    QApplication::restoreOverrideCursor();
    if (!r.ok) {
        QMessageBox::warning(this, tr("Chưa lưu được"), qs(r.message));
        return false;
    }
    if (!isPdf) {
        m_savedPath = path;
        m_dirtySinceAutosave = false;
        dropRecovery();  // đã lưu: bản phục hồi không còn cần
    }
    emit titleChanged();
    emit statusChanged();
    emit savedTo(path);
    if (!r.backup.empty())
        QMessageBox::information(this, tr("Đã lưu"),
            tr("Đã lưu. Bản cũ của tệp được giữ lại tại:\n%1").arg(QDir::toNativeSeparators(fromPath(r.backup))));
    return true;
}

bool DocumentTab::save() {
    if(hasPendingNativeTextDrafts()){showPptIntent(3);QMessageBox::information(this,tr("Chữ chưa áp dụng"),tr("Áp dụng hoặc đóng công cụ để bỏ bản nháp chữ trước khi lưu hoặc đóng tài liệu."));return false;}
    if(hasPendingNativeTimingDrafts()){showAnimationPane(true);QMessageBox::information(this,tr("Animation chưa áp dụng"),tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi lưu."));return false;}
    if(m_pdfReader)return m_pdfReader->saveReader();
    if (m_savedPath.isEmpty()) return saveAs();
    return doSave(m_savedPath, true);
}

bool DocumentTab::saveAs() {
    if(hasPendingNativeTextDrafts()){showPptIntent(3);QMessageBox::information(this,tr("Chữ chưa áp dụng"),tr("Áp dụng hoặc đóng công cụ để bỏ bản nháp chữ trước khi lưu hoặc đóng tài liệu."));return false;}
    if(hasPendingNativeTimingDrafts()){showAnimationPane(true);QMessageBox::information(this,tr("Animation chưa áp dụng"),tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi lưu."));return false;}
    if(m_pdfReader)return m_pdfReader->saveReader(true);
    const auto natives = dung::nativeSaveFormats(m_doc->kind());
    if (natives.empty()) {
        QMessageBox::information(this, tr("Lưu thành"),
            tr("Loại tài liệu này chưa hỗ trợ lưu chỉnh sửa. Bạn có thể dùng \"Xuất PDF\" để tạo bản sao."));
        return false;
    }
    QStringList filters;
    QStringList nativeExtensions;
    for (const auto* f : natives) {
        filters << qs(f->label) + QStringLiteral(" (*.") + qs(f->ext) + QLatin1Char(')');
        nativeExtensions << qs(f->ext);
    }
    QString suggested = m_savedPath.isEmpty() ? fromPath(m_doc->suggestSaveAsPath()) : m_savedPath;
    if(m_pptWorkingCopy&&m_savedPath.isEmpty()){
        const QFileInfo origin(m_recOrigin);
        const QString dir=m_recOrigin.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation):origin.absolutePath();
        QString name=qs(m_doc->displayName());
        if(name.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive))name.chop(5);
        suggested=QDir(dir.isEmpty()?QDir::homePath():dir).filePath(name+QStringLiteral(".pptx"));
    }
    if(m_savedPath.isEmpty()&&(tpl::isProtectedPath(fromPath(m_doc->originalPath()))||tpl::isProtectedPath(m_recOrigin))){
        const auto origin=QFileInfo(tpl::isProtectedPath(m_recOrigin)?m_recOrigin:fromPath(m_doc->originalPath()));
        auto dir=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        if(dir.isEmpty())dir=QDir::homePath();
        suggested=QDir(dir).filePath(origin.completeBaseName()+tr(" - bản làm việc")+QLatin1Char('.')+origin.suffix());
    }
    QString selected = filters.first();
    const QString picked = QFileDialog::getSaveFileName(this, tr("Lưu thành"), suggested,
        filters.join(QStringLiteral(";;")), &selected, QFileDialog::DontConfirmOverwrite);
    if (picked.isEmpty()) return false;
    const int i = filters.indexOf(selected);
    const QString path = savepath::resolve(picked, qs(natives[std::max(0, i)]->ext));
    // Save As must keep an editable format; PDF export is a separate action.
    if (!savepath::nativeSuffixAllowed(path,nativeExtensions)) {
        QMessageBox::warning(this,tr("Định dạng lưu không phù hợp"),
            tr("Chọn một định dạng tài liệu chỉnh sửa được: %1. Muốn tạo PDF, dùng Xuất PDF.").arg(nativeExtensions.join(QStringLiteral(", "))));
        return false;
    }
    if (!checkSaveConflict(path)) return false;
    const bool exists = savepath::needsConfirmation(path);
    if (exists && QMessageBox::question(this, tr("Xác nhận thay thế"),
        tr("Tệp đích đã tồn tại:\n%1\nBạn có muốn thay thế tệp này không?").arg(QDir::toNativeSeparators(path)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return false;
    return doSave(path, exists);
}

bool DocumentTab::exportPdf() {
    if(m_pdfReader)return m_pdfReader->saveReader(true);
    QString base = m_savedPath.isEmpty() ? fromPath(m_doc->suggestSaveAsPath("pdf"))
                                         : QFileInfo(m_savedPath).absolutePath() + QLatin1Char('/') +
                                               QFileInfo(m_savedPath).completeBaseName() + QStringLiteral(".pdf");
    if(tpl::isProtectedPath(base)){
        auto dir=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        if(dir.isEmpty())dir=QDir::homePath();
        base=QDir(dir).filePath(QFileInfo(base).completeBaseName()+QStringLiteral(".pdf"));
    }
    const QString picked = QFileDialog::getSaveFileName(this, tr("Xuất PDF"), base,
        tr("PDF (*.pdf)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (picked.isEmpty()) return false;
    const QString path = savepath::resolve(picked, QStringLiteral("pdf"), true);
    if (!checkSaveConflict(path)) return false;
    const bool exists = savepath::needsConfirmation(path);
    if (exists && QMessageBox::question(this, tr("Xác nhận thay thế PDF"),
        tr("Tệp đích đã tồn tại:\n%1\nBạn có muốn thay thế tệp này không?").arg(QDir::toNativeSeparators(path)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return false;
    return doSave(path, exists);
}

bool DocumentTab::printDocument() {
    if(m_pdfReader){
        const auto path=m_pdfReader->readerRevision();
        if(path.isEmpty()){QMessageBox::warning(this,tr("In PDF"),tr("Không xác minh được bản PDF đang mở."));return false;}
        PrintDialog::run(this,path,-1,title());return true;
    }
    // Xem trước và in dùng CÙNG MỘT tệp PDF → không lệch giữa xem trước và bản in.
    QTemporaryDir tmp;
    QString pdfPath;
    const QString original = m_doc->isNew() ? QString() : fromPath(m_doc->originalPath());
    if (m_doc->kind() == DocKind::Drawing && m_doc->readOnly() && original.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive) && QFileInfo::exists(original)) {
        pdfPath = original;  // PDF đang mở: in đúng tệp gốc, không xuất lại
    } else {
        if (!tmp.isValid()) {
            QMessageBox::warning(this, tr("In"), tr("Không tạo được thư mục tạm để chuẩn bị bản in."));
            return false;
        }
        pdfPath = tmp.filePath(QStringLiteral("ban-in.pdf"));
        dung::SaveOptions opts;
        opts.allowLossyExport = true;  // PDF tạm chỉ để in, không thay thế tài liệu
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const dung::SaveResult r = m_doc->saveAs(toPath(pdfPath), opts);
        QApplication::restoreOverrideCursor();
        if (!r.ok) {
            QMessageBox::warning(this, tr("In"), tr("Không chuẩn bị được bản in: %1").arg(qs(r.message)));
            return false;
        }
    }
    // Chỉ so số trang với Word/PowerPoint (Excel: phần là sheet, không tương ứng số trang in).
    const int display = (m_doc->kind() == DocKind::Text || m_doc->kind() == DocKind::Presentation) ? m_doc->partCount() : -1;
    PrintDialog::run(this, pdfPath, display, qs(m_doc->displayName()));
    return true;
}

bool DocumentTab::maybeClose() {
    if(hasPendingNativeTextDrafts()){showPptIntent(3);QMessageBox::information(this,tr("Chữ chưa áp dụng"),tr("Áp dụng hoặc đóng công cụ để bỏ bản nháp chữ trước khi lưu hoặc đóng tài liệu."));return false;}
    if(hasPendingNativeTimingDrafts()){showAnimationPane(true);QMessageBox::information(this,tr("Animation chưa áp dụng"),tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi đóng tài liệu."));return false;}
    if(m_pdfReader)return m_pdfReader->confirmReaderClose();
    if (!m_doc->modified()) return true;
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Đóng tài liệu"));
    box.setText(tr("Lưu thay đổi của \"%1\"?").arg(qs(m_doc->displayName())));
    box.setInformativeText(m_doc->isNew() ? QString()
                                          : tr("Tệp gốc không bị thay đổi. Thay đổi sẽ được lưu vào một tệp mới."));
    QPushButton* saveBtn = box.addButton(m_savedPath.isEmpty() ? tr("Lưu thành…") : tr("Lưu"), QMessageBox::AcceptRole);
    QPushButton* discard = box.addButton(tr("Không lưu"), QMessageBox::DestructiveRole);
    box.addButton(tr("Huỷ"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == saveBtn) {
        if (!save()) return false;
        // Never close while the document still has unsaved changes.
        if (m_doc->modified()) {
            QMessageBox::warning(this,tr("Chưa lưu xong"),tr("Tài liệu vẫn có thay đổi chưa lưu. Giữ thẻ mở để bảo vệ nội dung."));
            return false;
        }
        return true;
    }
    if (box.clickedButton() == discard) { dropRecovery(); return true; }
    return false;
}
