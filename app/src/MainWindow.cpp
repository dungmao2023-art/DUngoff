// SPDX-License-Identifier: MPL-2.0
#define LOK_USE_UNSTABLE_API
#include "MainWindow.h"
#include "design/DesignPage.h"
#include "graphics/ImagePage.h"
#include "data/DataPage.h"
#include "shell/IdleWarmup.h"
#include "shell/PanelMotion.h"
#include <LibreOfficeKit/LibreOfficeKitEnums.h>
#include <functional>
#include "ppt/PptActions.h"

#include "DocumentTab.h"
#include "ppt/PptEffectVerification.h"
#include "SavePathPolicy.h"
#include "EngineHost.h"
#include "recovery/RecoveryDialog.h"
#include "recovery/RecoveryStore.h"
#include "word/WordActions.h"
#include "HomePage.h"
#include "extras/DonateInfo.h"
#include "extras/SidePanel.h"
#include "extras/DriveFolder.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include "templates/TemplateLibrary.h"
#include "templates/TemplatesPage.h"
#include "toolbox/ToolboxPage.h"
#include "toolbox/ToolRegistry.h"
#include "tools/screenshot/ScreenshotWidget.h"
#include "DataAssistWidgets.h"
#include "ExcelBridge.h"
#include "Ribbon.h"
#include "Theme.h"
#include "TileView.h"
#include "shell/QuickPalette.h"
#include "shell/ShellIcons.h"
#include "shell/TopBar.h"
#include "ui/Icons.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QColor>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFile>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QPointer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QFrame>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QStatusBar>
#include <QHash>
#include <QTabBar>
#include <QTemporaryDir>
#include <QProgressBar>
#include <QTemporaryFile>
#include <QComboBox>
#include <QDoubleSpinBox>
#include "ppt/PptTransition.h"
#include "ppt/PptxAutomaticPlayback.h"
#include "tools/filetools/ZipLite.h"
#include <QListWidget>
#include <QRegularExpression>
#include <QUrl>
#include <QDesktopServices>
#include <QClipboard>
#include <QBuffer>
#include <QInputDialog>
#include <QLineEdit>
#include <QKeyEvent>
#include <QPlainTextEdit>
#include <QTextEdit>
#include "pdf/PdfToolsDialog.h"
#include "pdf/PdfTextEdit.h"
#include <QPdfWriter>
#include <QCryptographicHash>
#include <QDebug>
#include <vector>
#include <exception>
#include "tableutil/TableToolsDialog.h"
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QStyle>
#include <QToolButton>
#include <QMenu>
#include <QWidgetAction>
#include <QGridLayout>
#include <QVBoxLayout>
#include <QAbstractButton>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QScreen>
#include <QEvent>
#include <QEventLoop>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QHideEvent>
#include <QShowEvent>
#include <QtMath>

using dung::DocKind;

namespace {
// BUILD-INFO is generated from the exact checkout at packaging time.
QString installedBuildLabel(){
    static const QString label=[]{
        QString version=QApplication::applicationVersion();
        QFile file(QCoreApplication::applicationDirPath()+"/BUILD-INFO.json");
        if(file.open(QIODevice::ReadOnly)&&file.size()<=65536){
            const auto obj=QJsonDocument::fromJson(file.readAll()).object();
            const auto sha=obj.value("checkout_sha").toString();
            if(QRegularExpression("^[0-9a-f]{40}$").match(sha).hasMatch())
                version+=QStringLiteral(" · ")+sha.left(8);
        }
        return QStringLiteral("Dũng Office v")+version;
    }();
    return label;
}
// No document rendering or external dependencies: a small painted button only.
class HoloShortcut final : public QAbstractButton {
public:
    HoloShortcut(const QString& mark, const QString& label, const QColor& color, QWidget* parent)
        : QAbstractButton(parent), m_mark(mark), m_label(label), m_color(color) {
        setText(label); setAccessibleName(label); setToolTip(label);
        setFixedSize(72, 75); setCursor(Qt::PointingHandCursor); setFocusPolicy(Qt::StrongFocus);
        m_timer.setInterval(80);
        connect(&m_timer, &QTimer::timeout, this, [this] { m_phase += 0.065; if (m_phase > 6.2831853) m_phase -= 6.2831853; update(); });
    }
protected:
    void showEvent(QShowEvent* e) override { QAbstractButton::showEvent(e); m_timer.start(); }
    void hideEvent(QHideEvent* e) override { m_timer.stop(); QAbstractButton::hideEvent(e); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        const QRectF card(5,4,62,51);
        p.save();
        p.translate(card.center()); p.rotate(underMouse() ? 0 : 2.0*qSin(m_phase)); p.translate(-card.center());
        QLinearGradient base(card.topLeft(),card.bottomRight());
        base.setColorAt(0,m_color.lighter(145)); base.setColorAt(0.48,m_color); base.setColorAt(1,m_color.darker(140));
        p.setPen(QPen(QColor(255,255,255,190),1.3)); p.setBrush(base); p.drawRoundedRect(card,10,10);
        QPainterPath clip; clip.addRoundedRect(card,10,10); p.setClipPath(clip);
        // A narrow moving iridescent band plus fixed top gloss; animation stays within the card.
        const qreal x=card.left() + (card.width()+50)*(qSin(m_phase)+1)/2-25;
        QLinearGradient sheen(x-18,card.top(),x+22,card.bottom());
        sheen.setColorAt(0,QColor(255,255,255,0)); sheen.setColorAt(0.35,QColor(125,230,255,100));
        sheen.setColorAt(0.55,QColor(255,215,246,150)); sheen.setColorAt(0.8,QColor(255,235,145,65));
        sheen.setColorAt(1,QColor(255,255,255,0));
        p.fillRect(card,sheen);
        QLinearGradient gloss(0,card.top(),0,card.top()+24);
        gloss.setColorAt(0,QColor(255,255,255,105)); gloss.setColorAt(1,QColor(255,255,255,0));
        p.fillRect(QRectF(card.left(),card.top(),card.width(),24),gloss);
        p.setClipping(false);
        QFont f=font(); f.setBold(true); f.setPixelSize(m_mark.size()>1 ? 16 : 29);
        p.setFont(f); p.setPen(Qt::white); p.drawText(card,Qt::AlignCenter,m_mark);
        if (isDown() || hasFocus()) { p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(255,255,255,240),2)); p.drawRoundedRect(card.adjusted(2,2,-2,-2),8,8); }
        p.restore();
        f=font(); f.setBold(true); f.setPixelSize(10); p.setFont(f); p.setPen(QColor(23,41,77));
        p.drawText(QRect(0,55,width(),18),Qt::AlignCenter,m_label);
    }
private:
    QString m_mark,m_label;
    QColor m_color;
    QTimer m_timer;
    qreal m_phase=0;
};
} // namespace

static const char* kOpenFilter =
    "Tất cả tài liệu hỗ trợ (*.xlsx *.xls *.xlsm *.ods *.csv *.docx *.doc *.odt *.rtf *.txt *.pptx *.ppt *.odp *.pdf *.odg *.dungdesign *.png *.jpg *.jpeg *.webp *.bmp *.gif);;"
    "Excel (*.xlsx *.xls *.xlsm *.ods *.csv);;Word (*.docx *.doc *.odt *.rtf *.txt);;"
    "PowerPoint (*.pptx *.ppt *.odp);;PDF / bản vẽ (*.pdf *.odg);;Thiết kế (*.dungdesign);;Ảnh (*.png *.jpg *.jpeg *.webp *.bmp *.gif)";

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(installedBuildLabel());
    setAcceptDrops(true);
    resize(1280, 800);

    auto* central = new QWidget(this);
    central->setObjectName(QStringLiteral("Central"));
    auto* h = new QHBoxLayout(central);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    // Reserve only the icon rail in the layout. The expanded sidebar is a
    // sibling overlay, so hover does not resize the tiled document viewport.
    m_sidebarSlot=new QWidget(central);
    m_sidebarSlot->setFixedWidth(72);
    h->addWidget(m_sidebarSlot);
    auto* sidebar=buildSidebar();sidebar->setParent(central);
    central->installEventFilter(this);sidebar->installEventFilter(this);
    m_sidebarHide=new QTimer(this);m_sidebarHide->setSingleShot(true);m_sidebarHide->setInterval(280);
    connect(m_sidebarHide,&QTimer::timeout,this,[this]{
        if(m_sidebarPinned||m_sideBar->underMouse())return;
        if(QApplication::activePopupWidget()||QApplication::activeModalWidget()||QApplication::mouseButtons()!=Qt::NoButton){m_sidebarHide->start();return;}
        applyCompact(true);
    });

    auto* right = new QWidget(central);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(0);
    m_top = new shell::TopBar(right);
    rv->addWidget(m_top);
    auto* content = new QWidget(right);
    auto* ch = new QHBoxLayout(content);
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(0);
    rv->addWidget(content, 1);
    h->addWidget(right, 1);

    m_stack = new QStackedWidget(content);
    m_home = new HomePage(m_stack);
    m_docArea = new QWidget(m_stack);
    auto* dv = new QVBoxLayout(m_docArea);
    dv->setContentsMargins(0, 0, 0, 0);
    dv->setSpacing(0);
    m_ribbon = new Ribbon(m_docArea);
    m_tabs = new QTabWidget(m_docArea);
    m_tabs->setObjectName(QStringLiteral("DocTabs"));
    m_tabs->tabBar()->setObjectName(QStringLiteral("DocTabBar"));
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->setElideMode(Qt::ElideRight); // tên dài cắt phần cuối, giữ phần đầu
    m_tabs->tabBar()->setUsesScrollButtons(true);
    dv->addWidget(m_ribbon);
    dv->addWidget(m_tabs, 1);
    m_stack->addWidget(m_home);
    m_stack->addWidget(m_docArea);
    m_donate = buildDonatePage();
    m_stack->addWidget(m_donate);
    tpl::seedFromBundled(QCoreApplication::applicationDirPath()); // cài/cập nhật gói mẫu đi kèm bộ cài (nếu mới hơn)
    m_templates = new TemplatesPage(m_stack);
    m_stack->addWidget(m_templates);
    connect(m_templates, &TemplatesPage::openPath, this, &MainWindow::openPath);
    m_toolbox = new ToolboxPage(m_stack);
    m_toolbox->setScreenshotInsertHandler([this](const QImage& image){return insertOfficeImage(image);});
    m_stack->addWidget(m_toolbox);
    m_feedback = buildFeedbackPage();
    m_stack->addWidget(m_feedback);
    // Nối tiện ích dữ liệu (Hộp công cụ) với tab Excel đang mở. Ghi đè ô có dữ liệu phải được xác nhận; engine hoàn tác được (Ctrl+Z).
    dataassist::hooks().openDocument = [this](const QString& path){openPath(path);};
    dataassist::hooks().selectedRangeText = [this]() -> QString {
        DocumentTab* t = current();
        if (!t || t->kind() != dung::DocKind::Spreadsheet) return {};
        return QString::fromStdString(dataassist::bridgeSelectedText(*t->document()));
    };
    dataassist::hooks().insertFormula = [this](const QString& f, QString* res, QString* msg) -> bool {
        DocumentTab* t = current();
        if (!t || t->kind() != dung::DocKind::Spreadsheet) { if (msg) *msg = tr("Chưa có tab Excel nào đang mở — mở một bảng tính rồi chọn ô cần chèn."); return false; }
        const auto o = dataassist::bridgeInsertFormula(*t->document(), f.toStdString(), [this](const std::string& old) {
            return QMessageBox::question(this, tr("Ghi đè ô đang có dữ liệu?"),
                                         tr("Ô đang chọn có nội dung:\n\n%1\n\nChèn công thức sẽ thay thế nội dung này (có thể hoàn tác bằng Ctrl+Z). Tiếp tục?").arg(QString::fromStdString(old).left(200)),
                                         QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
        }, 250);
        if (!o.ok) { if (msg) *msg = QString::fromStdString(o.message); return false; }
        if (res) *res = QString::fromStdString(o.resultText);
        return true;
    };
    dataassist::hooks().selectedCellAddress = [this]() -> QString {
        DocumentTab* t = current();
        if (!t || t->kind() != dung::DocKind::Spreadsheet) return {};
        return QString::fromStdString(dataassist::bridgeCellAddress(t->document()->lastPayload(LOK_CALLBACK_CELL_ADDRESS)));
    };
    dataassist::hooks().insertFormulaAt = [this](const QString& target, const QString& f, QString* res, QString* msg) -> bool {
        DocumentTab* t = current();
        if (!t || t->kind() != dung::DocKind::Spreadsheet || t->readOnly()) {
            if (msg) *msg = tr("Cần mở một bảng tính có thể chỉnh sửa."); return false;
        }
        const auto addr = dataassist::bridgeCellAddress(target.toStdString());
        const auto out = dataassist::bridgeInsertFormulaAt(*t->document(), addr, f.toStdString(), LOK_CALLBACK_CELL_ADDRESS,
            [this, t, addr](const std::string& old) {
                const auto sheet = QString::fromStdString(t->document()->partName(t->document()->currentPart()));
                return QMessageBox::question(this, tr("Xác nhận ô kết quả"),
                    tr("Ghi công thức vào %1 — %2?\nGiá trị hiển thị trước khi ghi: %3\nCó thể thay thế công thức đang có. Hoàn tác bằng Ctrl+Z.")
                        .arg(sheet, QString::fromStdString(addr), QString::fromStdString(old).left(200)),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
            });
        if (!out.ok) { if (msg) *msg = QString::fromStdString(out.message); return false; }
        if (res) *res = QString::fromStdString(out.resultText);
        return true;
    };
    ch->addWidget(m_stack, 1);
    m_side = new SidePanel(m_stack);
    connect(m_side,&SidePanel::remindersDue,this,[this](const QStringList& titles){
        if(titles.isEmpty())return;
        QStringList shown;
        for(int i=0;i<qMin<int>(titles.size(),20);++i)shown<<titles[i].left(300);
        QString message=shown.join(QLatin1Char('\n'));
        if(titles.size()>shown.size())message+=tr("\n… và %1 việc khác.").arg(titles.size()-shown.size());
        auto* notice=new QMessageBox(QMessageBox::Information,tr("Dũng Office · Nhắc lịch"),message,QMessageBox::Ok,this);
        notice->setTextFormat(Qt::PlainText);
        notice->setAttribute(Qt::WA_DeleteOnClose);
        notice->setWindowModality(Qt::NonModal);
        notice->show();
        QApplication::beep();
    });
    m_stack->addWidget(m_side);

    setCentralWidget(central);
    applyCompact(true);
    m_top->setCompact(width()<840);
    sidebar->show(); // QWidget::setParent may hide the reparented overlay.
    positionSidebar();

    // ---- Thanh trạng thái ----
    m_status = new QLabel(this);
    m_roLabel = new QLabel(tr("CHỈ ĐỌC"), this);
    m_roLabel->setStyleSheet(QStringLiteral("color:#7A5B00;background:#FFF3C4;border-radius:4px;font-weight:600;"));
    m_roLabel->hide();
    m_toolLabel = new QLabel(this);
    m_toolLabel->setStyleSheet(QStringLiteral("color:#1F50BB;background:#EAF0FF;border-radius:4px;padding:1px 8px;font-weight:700;"));
    m_toolLabel->hide();
    m_saveLabel = new QLabel(this);
    m_saveLabel->hide();
    m_zoom = new QSlider(Qt::Horizontal, this);
    m_zoom->setRange(25, 400);
    m_zoom->setValue(100);
    m_zoom->setFixedWidth(130);
    m_zoomLabel = new QLabel(QStringLiteral("100%"), this);
    m_zoomLabel->setMinimumWidth(48);
    statusBar()->addWidget(m_toolLabel);
    statusBar()->addWidget(m_status, 1);
    auto* buildLabel=new QLabel(installedBuildLabel(),this);
    buildLabel->setToolTip(tr("Phiên bản và commit của bộ cài đang chạy"));
    statusBar()->addPermanentWidget(buildLabel);
    statusBar()->addPermanentWidget(m_saveLabel);
    statusBar()->addPermanentWidget(m_roLabel);
    auto zoomButton=[this](const QString& id,const QString& label,int delta){
        auto* b=new QToolButton(this);b->setObjectName(QStringLiteral("StatusZoomButton"));b->setFixedSize(26,25);b->setIcon(dung::ui::icon(dung::ui::iconNameForCommand(id),theme::kBlueDark));
        b->setIconSize(QSize(17,17));b->setToolTip(label);b->setAccessibleName(label);b->setFocusPolicy(Qt::NoFocus);
        b->setStyleSheet(QStringLiteral("QToolButton{background:#E8F0FF;border:1px solid #CBD8EC;border-radius:5px;} QToolButton:hover{background:#CEDFFF;}"));
        connect(b,&QToolButton::clicked,this,[this,delta]{if(m_stack->currentWidget()==m_docArea&&current())m_zoom->setValue(qBound(25,m_zoom->value()+delta,400));});
        return b;
    };
    statusBar()->addPermanentWidget(zoomButton(QStringLiteral("zoomOut"),tr("Thu nhỏ tài liệu"),-10));
    statusBar()->addPermanentWidget(m_zoom);
    statusBar()->addPermanentWidget(zoomButton(QStringLiteral("zoomIn"),tr("Phóng to tài liệu"),10));
    statusBar()->addPermanentWidget(m_zoomLabel);
    auto* utility=new QToolButton(this);utility->setObjectName(QStringLiteral("DocumentUtilityFloat"));
    utility->setText(tr("Tiện ích ▦"));utility->setToolTip(tr("Mở FloatMenu tiện ích theo tài liệu (Ctrl+Shift+J)"));utility->setAccessibleName(utility->toolTip());utility->setFocusPolicy(Qt::NoFocus);
    utility->setStyleSheet(QStringLiteral("QToolButton{background:#E8F0FF;border:1px solid #CBD8EC;border-radius:7px;padding:5px 9px;color:#285BA7;font-weight:600;} QToolButton:hover{background:#DCE9FF;}"));
    statusBar()->addPermanentWidget(utility);utility->hide();
    auto* utilityShortcut=new QAction(this);utilityShortcut->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+J")));addAction(utilityShortcut);
    connect(utilityShortcut,&QAction::triggered,utility,[utility]{if(utility->isVisible()&&utility->isEnabled())utility->click();});
    connect(utility,&QToolButton::clicked,this,[this,utility]{
        QPointer<DocumentTab> target=current();if(!target||m_stack->currentWidget()!=m_docArea)return;
        const auto kind=target->kind();
        QList<QPair<QString,QString>> commands;
        if(kind==DocKind::Text)commands={{tr("Tìm & thay thế"),"word:replace"},{tr("Kiểm tra chữ"),"word:vnSyllable"},{tr("Đếm từ"),"word:count"},{tr("Lưu"),"save"}};
        else if(kind==DocKind::Spreadsheet)commands={{tr("Công thức"),"xl:formulaAssistant"},{tr("Vùng dữ liệu"),"xl:rangeTools"},{tr("Xuất PDF"),"exportPdf"},{tr("Lưu"),"save"}};
        else if(kind==DocKind::Presentation)commands={{tr("Trình chiếu"),"ppt.showHere"},{tr("Xuất PDF"),"exportPdf"},{tr("Tìm lệnh"),"palette"},{tr("Lưu"),"save"}};
        else if(kind==DocKind::Drawing)commands={{tr("Tìm chữ"),"pdfTools:search"},{tr("OCR"),"pdfTools:ocr"},{tr("Chỉnh sửa"),"pdfEditCopy"},{tr("Lưu"),"save"}};
        else return;
        QMenu popup(utility);popup.setObjectName(QStringLiteral("WorkspaceUtilityPopup"));
        popup.setStyleSheet(QStringLiteral("QMenu#WorkspaceUtilityPopup{background:#F8FAFF;border:1px solid #CFD9E8;border-radius:12px;padding:6px;}"));
        auto* item=new QWidgetAction(&popup);auto* panel=new QWidget(&popup);auto* grid=new QGridLayout(panel);grid->setContentsMargins(5,5,5,5);grid->setSpacing(6);
        QString chosen;
        for(int i=0;i<commands.size();++i){const auto pair=commands[i];auto* button=new QToolButton(panel);button->setText(pair.first);button->setAccessibleName(pair.first);button->setToolTip(pair.first);button->setProperty("utilityCommand",pair.second);
            button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);button->setIcon(dung::ui::icon(pair.second=="palette"?QStringLiteral("search"):dung::ui::iconNameForCommand(pair.second),theme::kBlueDark));button->setIconSize(QSize(25,25));button->setMinimumSize(108,66);button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
            button->setStyleSheet(QStringLiteral("QToolButton{background:white;border:1px solid #DFE6F1;border-radius:9px;color:#24476E;padding:3px;} QToolButton:hover,QToolButton:focus{background:#E8F0FF;border-color:#2864BA;}"));
            if(target->readOnly()&&!target->hasNativePdfReader()&&(pair.second=="save"||pair.second=="word:replace"||pair.second.startsWith("xl:")))button->setEnabled(false);
            grid->addWidget(button,i/2,i%2);connect(button,&QToolButton::clicked,&popup,[&popup,&chosen,pair]{chosen=pair.second;popup.close();});
        }
        item->setDefaultWidget(panel);popup.addAction(item);popup.ensurePolished();
        const auto pos=utility->mapToGlobal(QPoint(utility->width()-popup.sizeHint().width(),-popup.sizeHint().height()));
        popup.exec(pos);
        if(!chosen.isEmpty()&&target&&current()==target.data()&&m_stack->currentWidget()==m_docArea)onAppAction(chosen);
    });
    connect(m_zoom, &QSlider::valueChanged, this, [this](int z) {
        m_zoomLabel->setText(QStringLiteral("%1%").arg(z));
        if (auto* t = current()) if (t->zoom() != z) t->setZoom(z);
    });

    // ---- Kết nối ----
    connect(m_home, &HomePage::newWorkbook, this, [this] { newDoc(DocKind::Spreadsheet); });
    connect(m_home, &HomePage::newDocument, this, [this] { newDoc(DocKind::Text); });
    connect(m_home, &HomePage::newPresentation, this, [this] { newDoc(DocKind::Presentation); });
    connect(m_home, &HomePage::openPdf, this, [this] { openDialog(QStringLiteral("PDF (*.pdf)")); });
    connect(m_home, &HomePage::openFile, this, [this] { openDialog(); });
    connect(m_home, &HomePage::openWord, this, [this] { openDialog(tr("Word (*.docx *.doc *.odt *.rtf *.txt)")); });
    connect(m_home, &HomePage::openExcel, this, [this] { openDialog(tr("Excel (*.xlsx *.xls *.ods *.csv)")); });
    connect(m_home, &HomePage::openPowerPoint, this, [this] { openDialog(tr("PowerPoint (*.pptx *.ppt *.odp)")); });
    connect(m_home, &HomePage::openPath, this, &MainWindow::openPath);
    connect(m_home, &HomePage::openTemplates, this, &MainWindow::showTemplates);
    connect(m_home, &HomePage::openToolbox, this, &MainWindow::showToolbox);
    connect(m_home, &HomePage::skipPreloadTool, this, [this]{skipOfficePreload(false);});
    connect(m_home, &HomePage::stopPreload, this, [this]{skipOfficePreload(true);});
    connect(m_top, &shell::TopBar::tabClicked, this, &MainWindow::activateKind);
    connect(m_top, &shell::TopBar::searchRequested, this, &MainWindow::showPalette);
    connect(m_top, &shell::TopBar::quickLinkClicked, this, &MainWindow::runCommand);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::onCurrentTabChanged);
    connect(m_ribbon, &Ribbon::unoCommand, this, [this](const QString& c) {
        if (auto* t = current()) {
            if(t->readOnly() && (c.startsWith(QLatin1String(".uno:CharFontName#"))||c.startsWith(QLatin1String(".uno:FontHeight#"))))return;
            t->runCommand(c);
        }
    });
    connect(m_ribbon, &Ribbon::appAction, this, &MainWindow::onAppAction);
    connect(m_ribbon,&Ribbon::animationTabSelected,this,[this]{
        if(auto* t=current();t&&t->kind()==dung::DocKind::Presentation)t->showAnimationPane(true);
    });
    connect(m_ribbon,&Ribbon::transitionTabSelected,this,[this]{
        if(auto* t=current();t&&t->kind()==dung::DocKind::Presentation)t->showPptIntent(2);
    });

    // ---- Phím tắt ứng dụng ----
    auto addShortcut = [this](const QKeySequence& ks, const QString& id) {
        auto* a = new QAction(this);
        a->setShortcut(ks);
        a->setShortcutContext(Qt::WindowShortcut);
        connect(a, &QAction::triggered, this, [this, id] {
            // A window shortcut must not edit the document behind an active
            // search box, formula field, comment or other text input.
            if(id==QLatin1String("copy")||id==QLatin1String("cut")||id==QLatin1String("paste")){
                auto edit=[&](auto* field){
                    if(!field)return false;
                    if(id==QLatin1String("copy"))field->copy();
                    else if(!field->isReadOnly()){
                        if(id==QLatin1String("cut"))field->cut();else field->paste();
                    }
                    return true;
                };
                auto* focus=QApplication::focusWidget();
                if(edit(qobject_cast<QLineEdit*>(focus))||edit(qobject_cast<QPlainTextEdit*>(focus))||edit(qobject_cast<QTextEdit*>(focus)))return;
            }
            onAppAction(id);
        });
        addAction(a);
    };
    auto* navPinAction=new QAction(this);
    navPinAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")));
    navPinAction->setShortcutContext(Qt::WindowShortcut);
    connect(navPinAction,&QAction::triggered,this,[this]{if(m_sidebarPin)m_sidebarPin->toggle();});
    addAction(navPinAction);
    addShortcut(QKeySequence(QStringLiteral("Ctrl+F1")), QStringLiteral("toggleRibbon"));
    addShortcut(QKeySequence(QStringLiteral("Ctrl+K")), QStringLiteral("palette"));
    addShortcut(QKeySequence::Open, QStringLiteral("open"));
    addShortcut(QKeySequence::Save, QStringLiteral("save"));
    addShortcut(QKeySequence::Print, QStringLiteral("print"));
    addShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")), QStringLiteral("saveAs"));
    addShortcut(QKeySequence(QStringLiteral("Ctrl+W")), QStringLiteral("close"));
    addShortcut(QKeySequence(QStringLiteral("Ctrl+N")), QStringLiteral("newWorkbook"));
    addShortcut(QKeySequence::Copy, QStringLiteral("copy"));
    addShortcut(QKeySequence::Cut, QStringLiteral("cut"));
    addShortcut(QKeySequence::Paste, QStringLiteral("paste"));
    addShortcut(QKeySequence(QStringLiteral("Ctrl+=")), QStringLiteral("zoomIn"));
    addShortcut(QKeySequence(QStringLiteral("Ctrl+-")), QStringLiteral("zoomOut"));

    m_home->setRecent(recent());
    m_home->setEngineStatus(tr("Đang khởi động engine tài liệu…"));
    m_top->setReadyText(tr("Đang khởi động…"));
    showHome();
    startCreativeWarmup();

    // Let Home paint and remain usable before any expensive native call.
    if(qEnvironmentVariableIsSet("DUNG_NO_ENGINE"))return;
    connect(&EngineHost::instance(),&EngineHost::started,this,&MainWindow::onEngineReady);
    if(m_creativeWarmup){
        m_home->setPreloadActions({},true);
        m_home->setPreloadStatus(0,tr("Chuẩn bị engine khi rảnh · có thể dừng nạp trước."));
        m_top->setReadyText(tr("Chờ nạp"));
    }else{
        // Preserve dedicated acceptance modes, which explicitly disable idle warmup.
        m_home->setPreloadActions({},false);
        m_home->setPreloadStatus(0,tr("Đang khởi động engine tài liệu…"));
        QTimer::singleShot(50,this,[this]{startEngineForPreload();});
    }
}

bool MainWindow::startEngineForPreload(){
    if(m_preloadStopped)return false;
    auto& host=EngineHost::instance();
    if(host.isReady()){onEngineReady();return true;}
    m_home->setPreloadStatus(0,tr("Đang khởi động engine tài liệu…"));
    QApplication::setOverrideCursor(Qt::BusyCursor);
    const bool ok=host.start();
    QApplication::restoreOverrideCursor();
    if(ok)onEngineReady();
    else{
        m_home->setEngineStatus(tr("Lỗi engine: ")+host.lastError());
        m_top->setReadyText(tr("Engine lỗi"));
        m_home->setPreloadActions({},false);
        m_home->setPreloadStatus(0,tr("Không khởi động được engine. Có thể thử mở tài liệu lại."));
    }
    return ok;
}

void MainWindow::onEngineReady(){
    if(m_engineReadyNotified)return;
    m_engineReadyNotified=true;
    m_home->setEngineStatus(EngineHost::instance().versionText()+tr(" — sẵn sàng"));
    m_top->setReadyText(tr("Sẵn sàng"));
    if(m_preloadStopped){
        m_home->setPreloadActions({},false);
        m_home->setPreloadStatus(1+m_officeWarmStep,tr("Đã dừng nạp trước · công cụ sẽ nạp khi mở."));
    }else if(!m_creativeWarmup){
        m_home->setPreloadActions({},false);
        m_home->setPreloadStatus(1,tr("Engine sẵn sàng · chế độ không nạp trước."));
    }else showNextOfficePreload();
    // Do not block Home or the user-initiated open action with a recovery dialog.
    QTimer::singleShot(0,this,[this]{offerRecovery();});
}

void MainWindow::offerRecovery() {
    recovery::pruneOld();
    const QList<recovery::Entry> orphans = recovery::findOrphans();
    if (orphans.isEmpty()) return;
    RecoveryDialog dlg(orphans, this);
    if (dlg.exec() != QDialog::Accepted) return;  // "Để sau": giữ nguyên, hỏi lại lần sau
    for (const auto& e : dlg.toDiscard()) recovery::discardEntry(e);
    for (const auto& e : dlg.toOpen()) {
        QString err;
        auto doc = EngineHost::instance().open(e.dataPath, &err);
        if (!doc) {
            QMessageBox::warning(this, tr("Không khôi phục được"),
                tr("Không mở được bản phục hồi của \"%1\".\nBản này vẫn được giữ lại.\n\n%2").arg(e.displayName, err));
            continue;
        }
        doc->setRecoveredOrigin(toPath(e.originalPath), ss(e.displayName));
        doc->markModified();
        auto* tab = new DocumentTab(std::move(doc));
        tab->adoptRecovered(e);
        addTab(tab);
    }
}

QWidget* MainWindow::buildSidebar() {
    auto* side = m_sideBar = new QWidget(this);
    side->setObjectName(QStringLiteral("Sidebar"));
    side->setAttribute(Qt::WA_StyledBackground, true);
    side->setFixedWidth(241);
    auto* v = new QVBoxLayout(side);
    v->setContentsMargins(12, 16, 12, 12);
    v->setSpacing(0);

    // ---- Logo ----
    auto* head = new QWidget(side);
    auto* hl = new QHBoxLayout(head);
    hl->setContentsMargins(6, 0, 0, 0);
    hl->setSpacing(10);
    auto* logo = new QLabel(head);
    logo->setPixmap(shell::badge(QStringLiteral("D"), theme::kBlue, Qt::white, 42, devicePixelRatioF()));
    logo->setFixedSize(42, 42);
    hl->addWidget(logo);
    auto* names = new QWidget(head);
    auto* nl = new QVBoxLayout(names);
    nl->setContentsMargins(0, 0, 0, 0);
    nl->setSpacing(0);
    auto* brand = new QLabel(tr("Dũng<span style='color:#2864BA;font-weight:400'>Office</span>"), names);
    brand->setObjectName(QStringLiteral("SideBrand"));
    brand->setTextFormat(Qt::RichText);
    auto* sub = new QLabel(tr("FREE · VIỆT NAM"), names);
    sub->setObjectName(QStringLiteral("SideSub"));
    nl->addWidget(brand);
    nl->addWidget(sub);
    hl->addWidget(names, 1);
    m_navFullOnly << names;
    v->addWidget(head);
    v->addSpacing(4);
    m_sidebarPin=new QPushButton(side);
    m_sidebarPin->setObjectName(QStringLiteral("SidebarPin"));
    m_sidebarPin->setCheckable(true);m_sidebarPin->setFixedHeight(28);
    m_sidebarPin->setIcon(shell::icon(shell::symbol(QStringLiteral("docs"),theme::kBlue,QColor("#E8F0FF"),22,devicePixelRatioF())));
    m_sidebarPin->setIconSize(QSize(20,20));
    m_sidebarPin->setAccessibleName(tr("Ghim hoặc tự thu gọn menu trái"));
    m_sidebarPin->setToolTip(tr("Ghim menu trái (Ctrl+Shift+M)"));
    connect(m_sidebarPin,&QPushButton::toggled,this,[this](bool on){
        m_sidebarPinned=on;
        if(m_sidebarHide)m_sidebarHide->stop();
        m_sidebarSlot->setFixedWidth(on?241:72);
        applyCompact(!on&&!m_sideBar->underMouse());
        m_sidebarPin->setToolTip(on?tr("Bỏ ghim menu trái (Ctrl+Shift+M)"):tr("Ghim menu trái (Ctrl+Shift+M)"));
        m_sidebarPin->setText(m_compact?QString():on?tr("Bỏ ghim menu"):tr("Ghim menu"));
        positionSidebar();
    });
    v->addWidget(m_sidebarPin);v->addSpacing(6);

    // ---- Danh sách mục (cuộn được khi cửa sổ thấp) ----
    auto* scroll = new QScrollArea(side);
    scroll->setObjectName(QStringLiteral("SideScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body = new QWidget;
    body->setObjectName(QStringLiteral("SideScrollBody"));
    scroll->setWidget(body);
    auto* bv = new QVBoxLayout(body);
    bv->setContentsMargins(0, 0, 0, 0);
    bv->setSpacing(2);
    v->addWidget(scroll, 1);

    auto* group = new QButtonGroup(side);
    auto section = [&](const QString& text) {
        auto* l = new QLabel(text, body);
        l->setObjectName(QStringLiteral("SideSection"));
        bv->addWidget(l);
        m_navFullOnly << l;
    };
    // Mọi biểu tượng của thanh bên đi qua shell::badge / shell::symbol (ShellIcons.h).
    auto make = [&](const QString& text, const QPixmap& pm, bool checkable) {
        auto* b = new QPushButton(text, body);
        b->setObjectName(QStringLiteral("NavItem"));
        b->setIcon(shell::icon(pm));
        b->setIconSize(QSize(28, 28));
        b->setCheckable(checkable);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::TabFocus);
        b->setProperty("fullText", text);
        b->setAccessibleName(text);
        b->setToolTip(text);
        if (checkable) group->addButton(b);
        bv->addWidget(b);
        m_navButtons << b;
        return b;
    };
    const qreal dpr = devicePixelRatioF();
    const QColor soft(0xE8, 0xF0, 0xFF);
    auto sym = [&](const char* n) { return shell::symbol(QLatin1String(n), theme::kBlue, soft, 30, dpr); };
    auto app = [&](const QString& l, const QColor& c) { return shell::badge(l, c, Qt::white, 30, dpr); };

    section(tr("KHÔNG GIAN LÀM VIỆC"));
    auto* home = make(tr("Trang chủ"), sym("home"), true);
    auto* docs = make(tr("Tài liệu đang mở"), sym("docs"), true);
    auto* word = make(tr("Soạn thảo Word"), app(QStringLiteral("W"), theme::kWord), false);
    auto* excel = make(tr("Bảng tính Excel"), app(QStringLiteral("X"), theme::kExcel), false);
    auto* ppt = make(tr("PowerPoint"), app(QStringLiteral("P"), theme::kPowerPoint), false);
    auto* pdf = make(tr("Công cụ PDF"), app(QStringLiteral("PDF"), theme::kPdf), false);
    section(tr("THIẾT KẾ & SÁNG TẠO"));
    auto* design=make(tr("Basic Design"),app(QStringLiteral("D"),QColor("#7656B4")),true);
    auto* diagram=make(tr("Basic Diagram"),app(QStringLiteral("↔"),QColor("#267B69")),true);
    side->setProperty("designBtn",QVariant::fromValue<QObject*>(design));
    side->setProperty("diagramBtn",QVariant::fromValue<QObject*>(diagram));
    connect(design,&QPushButton::clicked,this,[this]{showDesign(false);});
    connect(diagram,&QPushButton::clicked,this,[this]{showDesign(true);});
    auto* image=make(tr("Basic Image"),app(QStringLiteral("I"),QColor("#25856E")),true);
    side->setProperty("imageBtn",QVariant::fromValue<QObject*>(image));
    connect(image,&QPushButton::clicked,this,&MainWindow::showImage);
    auto* data=make(tr("Basic Data"),app(QStringLiteral("D"),QColor("#287C92")),true);
    side->setProperty("dataBtn",QVariant::fromValue<QObject*>(data));
    connect(data,&QPushButton::clicked,this,&MainWindow::showData);
    section(tr("TẬP TIN & CÔNG CỤ"));
    auto* tmpl = make(tr("Kho mẫu"), sym("templates"), true);
    auto* tools = make(tr("Công cụ"), sym("tools"), true);
    section(tr("QUẢN TRỊ CÔNG VIỆC"));
    auto* notes=make(tr("Ghi chú"),app(QStringLiteral("N"),QColor("#9C6F2E")),true);
    auto* calendar=make(tr("Quản lý công việc"),app(QStringLiteral("▦"),QColor("#2864BA")),true);
    auto* contacts=make(tr("Liên hệ"),app(QStringLiteral("LH"),QColor("#267B69")),true);
    const QList<QPushButton*> workButtons{notes,calendar,contacts};
    for(int i=0;i<workButtons.size();++i){
        side->setProperty(qPrintable(QStringLiteral("workBtn%1").arg(i)),QVariant::fromValue<QObject*>(workButtons[i]));
        connect(workButtons[i],&QPushButton::clicked,this,[this,i]{showWork(i);});
    }
    auto* drive=make(tr("Google Drive"),app(QStringLiteral("G"),QColor("#267B69")),false);
    connect(drive,&QPushButton::clicked,this,&MainWindow::showDrive);
    drive->setToolTip(tr("Chọn thư mục đồng bộ Google Drive trên máy"));
    auto* open = make(tr("Mở tệp"), sym("open"), false);
    auto* about = make(tr("Giới thiệu"), sym("about"), false);
    auto* donateBtn=make(tr("Ủng hộ tự nguyện"),shell::badge(QStringLiteral("♥"),QColor("#267B69"),Qt::white,30,dpr),true);
    connect(donateBtn,&QPushButton::clicked,this,&MainWindow::showDonate);
    side->setProperty("donateBtn",QVariant::fromValue<QObject*>(donateBtn));
    bv->addStretch(1);

    // Keep feedback prominent even when the navigation list scrolls.
    auto* feedback = make(tr("Góp ý & cải tiến"), shell::badge(QStringLiteral("♥"), theme::kBlue, Qt::white, 30, dpr), true);
    bv->removeWidget(feedback);
    v->addSpacing(8);
    v->addWidget(feedback);
    feedback->setObjectName(QStringLiteral("FeedbackNav"));
    feedback->setMinimumHeight(56);
    feedback->setAccessibleName(tr("Góp ý cho Dũng Office"));
    feedback->setStyleSheet(QStringLiteral(R"(
QPushButton#FeedbackNav { background:#2864BA; color:white; border:1px solid #2864BA; border-radius:9px; font-weight:700; font-size:15px; padding:6px; }
QPushButton#FeedbackNav:hover { background:#2259A9; }
QPushButton#FeedbackNav:checked { background:#174581; border:2px solid #92B5F3; }
QPushButton#FeedbackNav:focus { border:2px solid #B9D0FF; }
)"));
    connect(feedback, &QPushButton::clicked, this, &MainWindow::showFeedback);
    side->setProperty("feedbackBtn", QVariant::fromValue<QObject*>(feedback));

    // ---- Thẻ riêng tư ----
    auto* card = new QFrame(side);
    card->setObjectName(QStringLiteral("PrivacyCard"));
    auto* cv = new QVBoxLayout(card);
    cv->setContentsMargins(12, 10, 12, 10);
    auto* ct = new QLabel(tr("<b>Ngoại tuyến · Riêng tư</b><br>Tài liệu lưu trên máy. Đồng bộ ngoài chỉ khi bạn chủ động chọn thư mục và sao chép."), card);
    ct->setWordWrap(true);
    ct->setTextFormat(Qt::RichText);
    cv->addWidget(ct);
    v->addSpacing(8);
    v->addWidget(card);
    m_navFullOnly << card;

    home->setChecked(true);
    word->setToolTip(tr("Tạo tài liệu Word mới"));
    excel->setToolTip(tr("Tạo sổ làm việc Excel mới"));
    ppt->setToolTip(tr("Tạo bản trình chiếu mới"));
    pdf->setToolTip(tr("Mở tệp PDF để xem và dùng công cụ PDF"));
    connect(home, &QPushButton::clicked, this, &MainWindow::showHome);
    connect(docs, &QPushButton::clicked, this, &MainWindow::showDocuments);
    connect(tmpl, &QPushButton::clicked, this, &MainWindow::showTemplates);
    connect(tools, &QPushButton::clicked, this, &MainWindow::showToolbox);
    connect(word, &QPushButton::clicked, this, [this] { newDoc(DocKind::Text); });
    connect(excel, &QPushButton::clicked, this, [this] { newDoc(DocKind::Spreadsheet); });
    connect(ppt, &QPushButton::clicked, this, [this] { newDoc(DocKind::Presentation); });
    connect(pdf, &QPushButton::clicked, this, [this] { openDialog(QStringLiteral("PDF (*.pdf)")); });
    connect(open, &QPushButton::clicked, this, [this] { openDialog(); });
    connect(about, &QPushButton::clicked, this, &MainWindow::showAbout);
    side->setProperty("homeBtn", QVariant::fromValue<QObject*>(home));
    side->setProperty("docsBtn", QVariant::fromValue<QObject*>(docs));
    side->setProperty("tmplBtn", QVariant::fromValue<QObject*>(tmpl));
    side->setProperty("toolBtn", QVariant::fromValue<QObject*>(tools));
    setProperty("sidebar", QVariant::fromValue<QObject*>(side));
    return side;
}

void MainWindow::applyCompact(bool compact) {
    if(!m_sideBar)return;
    if (compact == m_compact) {positionSidebar();return;}
    m_compact = compact;
    const int target=compact?72:241;
    if(auto* old=m_sideBar->findChild<QVariantAnimation*>(QStringLiteral("SidebarWidthMotion"),Qt::FindDirectChildrenOnly)){
        old->stop();delete old;
    }
    if(shell::panelMotionEnabled(m_sideBar)&&m_sideBar->width()!=target){
        auto* motion=new QVariantAnimation(m_sideBar);
        motion->setObjectName(QStringLiteral("SidebarWidthMotion"));
        motion->setDuration(220);motion->setEasingCurve(QEasingCurve::OutCubic);
        motion->setStartValue(m_sideBar->width());motion->setEndValue(target);
        connect(motion,&QVariantAnimation::valueChanged,this,[this](const QVariant& v){
            m_sideBar->setFixedWidth(v.toInt());positionSidebar();
        });
        connect(motion,&QVariantAnimation::finished,motion,&QObject::deleteLater);
        motion->start();
    }else m_sideBar->setFixedWidth(target);
    m_sideBar->setProperty("compact", compact);
    if(auto* layout=m_sideBar->layout())layout->setContentsMargins(compact?6:12,compact?10:16,compact?6:12,12);
    for (QWidget* w : m_navFullOnly) w->setVisible(!compact);
    for (QPushButton* b : m_navButtons) {
        b->setText(compact ? QString() : b->property("fullText").toString());
        b->setIconSize(QSize(30, 30));
    }
    if(m_sidebarPin)m_sidebarPin->setText(compact?QString():m_sidebarPinned?tr("Bỏ ghim menu"):tr("Ghim menu"));
    m_sideBar->style()->unpolish(m_sideBar);
    m_sideBar->style()->polish(m_sideBar);
    positionSidebar();
}

void MainWindow::positionSidebar(){
    if(!m_sideBar||!m_sidebarSlot||!centralWidget())return;
    m_sideBar->setGeometry(0,0,m_sideBar->width(),centralWidget()->height());
    m_sideBar->raise();
}

bool MainWindow::eventFilter(QObject* watched,QEvent* event){
    if(watched==centralWidget()&&event->type()==QEvent::Resize)positionSidebar();
    if(watched==m_sideBar&&m_sidebarHide&&!m_sidebarPinned&&!property("sidebarCaptureActive").toBool()){
        if(event->type()==QEvent::Enter){
            m_sidebarHide->stop();
            if(QApplication::mouseButtons()==Qt::NoButton&&!QApplication::activePopupWidget()&&!QApplication::activeModalWidget())applyCompact(false);
        }else if(event->type()==QEvent::Leave){m_sidebarHide->start();}
    }
    return QMainWindow::eventFilter(watched,event);
}

MainWindow::~MainWindow() {
    if(m_creativeWarmup)m_creativeWarmup->stop();
    delete m_floatMenu;
}

void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() != QEvent::WindowStateChange) return;
    const auto* change=static_cast<QWindowStateChangeEvent*>(e);
    if (isMinimized()) {
        if (!(change->oldState() & Qt::WindowMinimized)) {
            m_floatSuppressed=false;
            m_restoreMaximized=change->oldState().testFlag(Qt::WindowMaximized);
            QTimer::singleShot(0,this,[this] {
                if (isMinimized() && !m_floatSuppressed) showFloatMenu();
            });
        }
    } else if (m_floatMenu) {
        m_floatMenu->hide();
    }
}

void MainWindow::showFloatMenu() {
    if (m_floatSuppressed || !isMinimized()) return;
    if (!m_floatMenu) {
        // Independent tool window: remains visible when the main window is minimized.
        // Qt::Tool avoids a second ordinary taskbar entry; owner deletes it on shutdown.
        m_floatMenu = new QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        m_floatMenu->setWindowTitle(tr("Dũng Office · Mở nhanh"));
        m_floatMenu->setObjectName(QStringLiteral("DesktopFloatMenu"));
        m_floatMenu->setAttribute(Qt::WA_ShowWithoutActivating);
        m_floatMenu->setAttribute(Qt::WA_QuitOnClose,false);
        m_floatMenu->setStyleSheet(QStringLiteral("QWidget#DesktopFloatMenu{background:#F4F8FF;border:1px solid #DCE5F2;border-radius:12px;}"));
        auto* v=new QVBoxLayout(m_floatMenu);
        v->setContentsMargins(5,5,5,6); v->setSpacing(2);
        auto* close=new QPushButton(QStringLiteral("×"),m_floatMenu);
        close->setObjectName(QStringLiteral("FloatMenuHide"));
        close->setFixedSize(23,23); close->setCursor(Qt::PointingHandCursor);
        close->setToolTip(tr("Ẩn menu nổi, giữ Dũng Office trong taskbar"));
        close->setAccessibleName(close->toolTip());
        close->setStyleSheet(QStringLiteral("QPushButton{background:#E8F0FF;color:#40577D;border:1px solid #DCE5F2;border-radius:7px;font-weight:700;} QPushButton:hover{background:#FBE6E6;color:#B94449;}"));
        v->addWidget(close,0,Qt::AlignRight);
        connect(close,&QPushButton::clicked,this,[this]{m_floatSuppressed=true;m_floatMenu->hide();});
        auto add=[&](const QString& mark,const QString& title,const QColor& color,DocKind kind) {
            auto* shortcut=new HoloShortcut(mark,title,color,m_floatMenu);
            shortcut->setObjectName(QStringLiteral("FloatShortcut-")+mark);
            v->addWidget(shortcut,0,Qt::AlignHCenter);
            connect(shortcut,&QAbstractButton::clicked,this,[this,kind]{restoreFromFloat(kind);});
        };
        add(QStringLiteral("W"),tr("Word"),theme::kWord,DocKind::Text);
        add(QStringLiteral("X"),tr("Excel"),theme::kExcel,DocKind::Spreadsheet);
        add(QStringLiteral("P"),tr("PowerPoint"),theme::kPowerPoint,DocKind::Presentation);
        add(QStringLiteral("PDF"),tr("PDF"),theme::kPdf,DocKind::Drawing);
        m_floatMenu->adjustSize();
    }
    QScreen* target=screen();
    if (!target) target=QApplication::primaryScreen();
    if (!target) return;
    const QRect avail=target->availableGeometry();
    m_floatMenu->adjustSize();
    m_floatMenu->move(qMax(avail.left(),avail.right()-m_floatMenu->width()-15),
                      qMax(avail.top(),avail.bottom()-m_floatMenu->height()-15));
    m_floatMenu->show(); m_floatMenu->raise();
}

void MainWindow::restoreFromFloat(DocKind kind) {
    if (m_floatMenu) m_floatMenu->hide();
    if (m_restoreMaximized) showMaximized(); else showNormal();
    raise(); activateWindow();
    // Reuse an existing document of the requested type, with all edits intact.
    auto* active=current();
    if (active && active->kind()==kind) { showDocuments(); return; }
    for (int i=0;i<m_tabs->count();++i) {
        auto* t=qobject_cast<DocumentTab*>(m_tabs->widget(i));
        if (t && t->kind()==kind) { selectDocumentTab(i); showDocuments(); return; }
    }
    if (kind==DocKind::Drawing) openDialog(QStringLiteral("PDF (*.pdf)"));
    else newDoc(kind);
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    if(m_top)m_top->setCompact(width()<840);
    positionSidebar();
}

void MainWindow::showPalette() {
    if (!m_palette) {
        m_palette = new shell::QuickPalette(this);
        connect(m_palette, &shell::QuickPalette::triggered, this, &MainWindow::runCommand);
    }
    QList<shell::PaletteEntry> e;
    auto add = [&](const char* id, const QString& t, const QString& hint = QString()) { e.append({QString::fromLatin1(id), t, hint}); };
    add("home", tr("Trang chủ"));
    add("docs", tr("Tài liệu đang mở"));
    add("newDoc", tr("Tài liệu Word mới"));
    add("newXlsx", tr("Sổ làm việc Excel mới"), QStringLiteral("Ctrl+N"));
    add("newPpt", tr("Bản trình chiếu mới"));
    add("openPdf", tr("Mở tệp PDF"));
#ifdef Q_OS_WIN
    add("openPptNative", tr("Trình chiếu PPTX trực tiếp (OOXML, chỉ xem)"));
#endif
    add("open", tr("Mở tệp…"), QStringLiteral("Ctrl+O"));
    add("save", tr("Lưu"), QStringLiteral("Ctrl+S"));
    add("saveAs", tr("Lưu thành bản sao…"), QStringLiteral("Ctrl+Shift+S"));
    add("exportPdf", tr("Xuất PDF"));
    add("print", tr("In / Xem trước"), QStringLiteral("Ctrl+P"));
    add("close", tr("Đóng tài liệu"), QStringLiteral("Ctrl+W"));
    add("templates", tr("Kho mẫu"));
    add("tools", tr("Công cụ"));
    add("design",tr("Basic Design · Thiết kế đồ họa"));add("diagram",tr("Basic Diagram · Sơ đồ"));
    add("image",tr("Basic Image · Chỉnh sửa ảnh"));add("data",tr("Basic Data · Phân tích dữ liệu"));
    add("donate",tr("Ủng hộ tự nguyện · VietQR"));
    add("work",tr("Ghi chú"));add("calendar",tr("Quản lý công việc"));add("contacts",tr("Danh bạ liên hệ"));
    add("drive",tr("Google Drive · thư mục đồng bộ"));
    add("zoomIn", tr("Phóng to"), QStringLiteral("Ctrl+="));
    add("zoomOut", tr("Thu nhỏ"), QStringLiteral("Ctrl+-"));
    add("about", tr("Giới thiệu Dũng Office"));
    add("feedback", tr("Góp ý & cải tiến Dũng Office"));
    m_palette->setEntries(e);
    m_palette->popup();
}

void MainWindow::runCommand(const QString& id) {
    auto sideBtn = [this](const char* prop) -> QPushButton* {
        return qobject_cast<QPushButton*>(m_sideBar->property(prop).value<QObject*>());
    };
    if (id == QLatin1String("home")) showHome();
    else if (id == QLatin1String("docs")) showDocuments();
    else if (id == QLatin1String("templates")) showTemplates();
    else if (id == QLatin1String("tools")) showToolbox();
    else if(id==QLatin1String("design"))showDesign(false);
    else if(id==QLatin1String("diagram"))showDesign(true);
    else if(id==QLatin1String("image"))showImage();
    else if(id==QLatin1String("data"))showData();
    else if (id == QLatin1String("donate")) showDonate();
    else if (id == QLatin1String("work")) showWork(0);
    else if (id == QLatin1String("calendar")) showWork(1);
    else if (id == QLatin1String("contacts")) showWork(2);
    else if (id == QLatin1String("drive")) showDrive();
    else if (id == QLatin1String("newDoc")) newDoc(DocKind::Text);
    else if (id == QLatin1String("newXlsx")) newDoc(DocKind::Spreadsheet);
    else if (id == QLatin1String("newPpt")) newDoc(DocKind::Presentation);
    else if (id == QLatin1String("openPdf")) openDialog(QStringLiteral("PDF (*.pdf)"));
#ifdef Q_OS_WIN
    else if (id == QLatin1String("openPptNative")) {
        const auto path=QFileDialog::getOpenFileName(this,tr("Trình chiếu PPTX trực tiếp"),QString(),QStringLiteral("PowerPoint (*.pptx)"));
        if(!path.isEmpty())openNativePptxReadOnly(this,path);
    }
#endif
    else if (id == QLatin1String("about")) showAbout();
    else if (id == QLatin1String("feedback")) showFeedback();
    else onAppAction(id);
}

void MainWindow::activateKind(const QString& kind) {
    if (kind == QLatin1String("home")) { showHome(); return; }
    DocKind want = DocKind::Text;
    if (kind == QLatin1String("excel")) want = DocKind::Spreadsheet;
    else if (kind == QLatin1String("ppt")) want = DocKind::Presentation;
    else if (kind == QLatin1String("pdf")) want = DocKind::Drawing;
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* t = qobject_cast<DocumentTab*>(m_tabs->widget(i));
        if (t && t->document()->kind() == want) {
            selectDocumentTab(i);
            showDocuments();
            return;
        }
    }
    // Chưa có tài liệu loại này: về Trang chủ và nói rõ, KHÔNG tự tạo tài liệu.
    showHome();
    statusBar()->showMessage(tr("Chưa mở tài liệu %1 nào — chọn một thẻ ở Trang chủ để tạo hoặc mở.").arg(
        kind == QLatin1String("word") ? QStringLiteral("Word") : kind == QLatin1String("excel") ? QStringLiteral("Excel")
        : kind == QLatin1String("ppt") ? QStringLiteral("PowerPoint") : QStringLiteral("PDF")), 6000);
}

DocumentTab* MainWindow::current() const { return qobject_cast<DocumentTab*>(m_tabs->currentWidget()); }

void MainWindow::showHome() {
    m_home->setRecent(recent());
    m_stack->setCurrentWidget(m_home);
    if (auto* side = qobject_cast<QWidget*>(property("sidebar").value<QObject*>()))
        if (auto* b = qobject_cast<QPushButton*>(side->property("homeBtn").value<QObject*>())) b->setChecked(true);
    refreshStatus();
}

void MainWindow::showTemplates() {
    m_templates->reload();
    m_stack->setCurrentWidget(m_templates);
    if (auto* side = qobject_cast<QWidget*>(property("sidebar").value<QObject*>()))
        if (auto* b = qobject_cast<QPushButton*>(side->property("tmplBtn").value<QObject*>())) b->setChecked(true);
    refreshStatus();
}

QWidget* MainWindow::ensureCreativePage(int index){
    QWidget* page=nullptr;bool created=false;QElapsedTimer elapsed;elapsed.start();
    if(index==0||index==1){
        auto*& design=index==1?m_diagram:m_design;
        if(!design){design=new dung::design::DesignPage(m_stack);m_stack->addWidget(design);
            design->setOfficeImageTarget([this](const QImage& image){insertCreativeImage(image);});
            if(index==1)design->newDocument(true);created=true;}
        page=design;
    }else if(index==2){
        if(!m_image){m_image=new dung::graphics::ImagePage(m_stack);m_image->setOfficeImageTarget([this](const QImage& image){insertCreativeImage(image);});m_stack->addWidget(m_image);created=true;}
        page=m_image;
    }else if(index==3){
        if(!m_data){
            m_data=new dung::data::DataPage(m_stack);
            m_data->setOfficeImageTarget([this](const QImage& image){insertCreativeImage(image);});
            m_data->setOfficeTableTarget([this](const QString& html){
                if(html.isEmpty()||html.size()>8*1024*1024)return;
                if(QMessageBox::question(this,tr("Bảng tổng hợp → Excel"),tr("Tạo bảng tính mới từ dữ liệu đang lọc? Không ghi đè tài liệu đang mở."))!=QMessageBox::Yes)return;
                const int before=m_tabs->count();
                newDoc(DocKind::Spreadsheet);
                auto* tab=current();
                if(m_tabs->count()!=before+1||!tab||tab->kind()!=DocKind::Spreadsheet||tab->readOnly())return;
                const QByteArray bytes=html.toUtf8();
                if(!tab->document()->paste("text/html",std::string(bytes.constData(),size_t(bytes.size()))))
                    QMessageBox::warning(this,tr("Bảng tổng hợp → Excel"),tr("Engine chưa xác nhận nhập bảng. Dữ liệu nguồn vẫn được giữ; hãy dùng xuất CSV nếu cần."));
                tab->focusEditor();refreshStatus();
            });
            m_data->setExcelSelection([this]{
                auto* tab=current();
                if(!tab||tab->kind()!=dung::DocKind::Spreadsheet)return QString();
                return QString::fromStdString(dataassist::bridgeSelectedText(*tab->document()));
            });
            m_stack->addWidget(m_data);created=true;
        }
        page=m_data;
    }
    if(created&&page){
        page->ensurePolished();
        if(page->layout())page->layout()->activate();
        page->setProperty("creationMs",elapsed.elapsed());
    }
    return page;
}
void MainWindow::insertCreativeImage(const QImage& image){
    const auto result=insertOfficeImage(image);
    if(!result.isEmpty()&&result!=tr("Đã hủy thao tác."))QMessageBox::warning(this,tr("Chèn sang Office"),result);
}
QString MainWindow::insertOfficeImage(const QImage& image){
    if(image.isNull()||qint64(image.width())*image.height()>16000000)
        return tr("Ảnh không hợp lệ hoặc quá lớn.");
    QList<QPointer<DocumentTab>> targets;QStringList labels;
    for(int i=0;i<m_tabs->count();++i){
        auto* tab=qobject_cast<DocumentTab*>(m_tabs->widget(i));
        if(!tab||tab->readOnly()||tab->hasNativePdfReader()||tab->kind()==DocKind::Drawing||
           tab->pptMasterMode()||tab->pptNotesMode()||tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts())continue;
        targets.append(QPointer<DocumentTab>(tab));labels.append(tr("%1 · %2").arg(i+1).arg(tab->title()));
    }
    if(targets.isEmpty())return tr("Mở một tài liệu Word, Excel hoặc PowerPoint có thể chỉnh sửa trước. Với PowerPoint, hãy chọn slide thường và áp dụng các chỉnh sửa đang chờ.");
    bool confirmed=false;
    const auto label=QInputDialog::getItem(this,tr("Chèn sang Office"),tr("Chèn ảnh vào vị trí hiện tại của tài liệu:"),labels,0,false,&confirmed);
    if(!confirmed)return tr("Đã hủy thao tác.");
    const int index=labels.indexOf(label);
    if(index<0||!targets[index])return tr("Tài liệu đích không còn mở.");
    auto* tab=targets[index].data();
    if(tab->readOnly()||tab->pptMasterMode()||tab->pptNotesMode()||tab->hasPendingNativeTextDrafts()||tab->hasPendingNativeTimingDrafts())
        return tr("Tài liệu đích không còn ở trạng thái chỉnh sửa.");
    QByteArray png;QBuffer buffer(&png);
    if(!buffer.open(QIODevice::WriteOnly)||!image.save(&buffer,"PNG")||png.size()>64LL*1024*1024)
        return tr("Không mã hóa được ảnh PNG.");
    // The Windows engine accepted PNG paste in CI but no matching image
    // was found in the saved DOCX. Use the same file-based graphic command
    // as the existing Word/Calc/Impress image buttons, not a second paste.
    // Keep the auto-removing temporary file alive for the document lifetime:
    // the asynchronous UNO command may read it after dispatch returns.
    auto* staged=new QTemporaryFile(QDir::temp().filePath(QStringLiteral("DungOffice-image-XXXXXX.png")),tab);
    if(!staged->open()||staged->write(png)!=png.size()||!staged->flush()){
        delete staged;return tr("Không tạo được ảnh tạm để chèn.");
    }
    const auto uri=QUrl::fromLocalFile(staged->fileName()).toString(QUrl::FullyEncoded);
    staged->close();
    selectDocumentTab(m_tabs->indexOf(tab));showDocuments();
    tab->focusEditor();
    auto* doc=tab->document();
    doc->waitInputIdle(); // existing shared image insertion path
    doc->clearEvents();
    bool accepted=false;
    doc->command(".uno:InsertGraphic",dung::Document::stringArg("FileName",ss(uri)),true);
    const bool reported=doc->waitFor(LOK_CALLBACK_UNO_COMMAND_RESULT,[&](const std::string& payload){
        const auto result=QJsonDocument::fromJson(QByteArray::fromStdString(payload)).object();
        if(result.value("commandName").toString()!=QLatin1String(".uno:InsertGraphic"))return false;
        accepted=result.value("success").toBool(false);
        return true;
    },1500);
    refreshStatus();
    if(!reported||!accepted)
        return tr("Chưa xác nhận kết quả chèn ảnh. Hãy kiểm tra tài liệu đang mở; không tự thử lại để tránh chèn trùng.");
    return {};
}
void MainWindow::noteOfficeToolUsed(DocKind kind){
    // PDF opening alone may not initialize the separate PDFium editor;
    // leave its explicit warmup eligible.
    switch(kind){
    case DocKind::Text:m_officeUsedMask|=1u<<0;break;
    case DocKind::Spreadsheet:m_officeUsedMask|=1u<<1;break;
    case DocKind::Presentation:m_officeUsedMask|=1u<<2;break;
    default:break;
    }
}

void MainWindow::showNextOfficePreload(){
    if(m_preloadStopped)return;
    const char* names[]={"Word","Excel","PowerPoint","PDF"};
    while(m_officeWarmStep<4&&(m_officeUsedMask&(1u<<m_officeWarmStep)))++m_officeWarmStep;
    if(m_officeWarmStep>=4){
        m_home->setPreloadActions({},false);
        if(m_officeWarmFailures||m_officeWarmSkipped)
            m_home->setPreloadStatus(5,tr("Đã kết thúc chuẩn bị · bỏ qua %1, chưa nạp được %2. Các công cụ sẽ nạp khi mở.").arg(m_officeWarmSkipped).arg(m_officeWarmFailures));
        else m_home->setPreloadStatus(5,tr("Đã chuẩn bị Word, Excel, PowerPoint và PDF."));
        return;
    }
    const auto next=QString::fromLatin1(names[m_officeWarmStep]);
    m_home->setPreloadActions(next,true);
    m_home->setPreloadStatus(1+m_officeWarmStep,m_tabs->count()!=0
        ?tr("Tạm hoãn nạp trước %1 vì đang có tài liệu mở.").arg(next)
        :tr("Tiếp theo: %1 · có thể bỏ qua và nạp khi mở.").arg(next));
}

void MainWindow::skipOfficePreload(bool all){
    if(m_preloadStopped||m_officeWarmStep>=4)return;
    if(all){
        m_preloadStopped=true;
        if(m_creativeWarmup)m_creativeWarmup->stop();
        m_home->setPreloadActions({},false);
        const bool ready=EngineHost::instance().isReady();
        if(!ready){
            m_top->setReadyText(tr("Nạp khi mở"));
            m_home->setEngineStatus(tr("Engine sẽ khởi động khi mở tài liệu."));
        }
        m_home->setPreloadStatus((ready?1:0)+m_officeWarmStep,
            tr("Đã dừng nạp trước · công cụ sẽ nạp khi mở."));
        return;
    }
    if(!EngineHost::instance().isReady())return;
    ++m_officeWarmSkipped;
    ++m_officeWarmStep;
    showNextOfficePreload();
}

bool MainWindow::warmNextOfficeTool(){
    auto& host=EngineHost::instance();
    if(m_preloadStopped||!host.isReady()||m_officeWarmStep>=4)return false;
    showNextOfficePreload();
    if(m_officeWarmStep>=4||m_tabs->count()!=0)return false;
    const char* names[]={"Word","Excel","PowerPoint","PDF"};
    const int step=m_officeWarmStep;
    // PDF's native reader is independent from LOK. Do not repeatedly import
    // synthetic PDFs through Draw merely to warm an optional tool.
    if(step==3&&!pdfedit::available()){
        ++m_officeWarmSkipped;++m_officeWarmStep;
        showNextOfficePreload();
        return true;
    }
    // Native calls are synchronous and must not be aborted by destroying LOK.
    // Only queued phases can be skipped; stop cancels remaining optional phases.
    m_home->setPreloadActions({},true);
    m_home->setPreloadStatus(1+step,tr("Đang chuẩn bị %1…").arg(QString::fromLatin1(names[step])));
    bool ok=false;
    try{
        ok=warmOfficeTool(step);
    }catch(const std::exception&){
        qWarning()<<"OFFICE_WARMUP_FAILED step="<<step;
    }catch(...){
        qWarning()<<"OFFICE_WARMUP_FAILED step="<<step;
    }
    if(!ok)++m_officeWarmFailures;
    ++m_officeWarmStep;
    showNextOfficePreload();
    return true;
}

bool MainWindow::warmOfficeTool(int step){
    auto& host=EngineHost::instance();
    if(step<0||step>=4||!host.isReady()||m_tabs->count()!=0)return false;
    const char* names[]={"Word","Excel","PowerPoint","PDF"};
    QElapsedTimer elapsed;elapsed.start();
    QString error;
    bool ok=false;
    if(step<3){
        const DocKind kinds[]={DocKind::Text,DocKind::Spreadsheet,DocKind::Presentation};
        auto scratch=host.createNew(kinds[step],&error);
        if(scratch&&scratch->kind()==kinds[step]){
            std::vector<unsigned char> tile(128*128*4);
            scratch->setClientView(128,128,1920,1920,0,0,1920,1920);
            scratch->paintTile(tile.data(),128,128,0,0,1920,1920);
            ok=true;
        }
    }else{
        QTemporaryDir temp;
        if(temp.isValid()){
            const auto path=temp.filePath(QStringLiteral("warmup.pdf"));
            bool written=false;
            {
                QPdfWriter writer(path);
                writer.setResolution(72);
                QPainter painter(&writer);
                if(painter.isActive()){
                    painter.drawText(40,60,QStringLiteral("DungOffice"));
                    written=painter.end();
                }
            }
            if(written){
                // Only exercise PDFium here. Importing a PDF twice through
                // the shared LOK Draw instance caused an application abort
                // on Linux CI. Leave any fallback PDF import to explicit open.
                if(pdfedit::available()){
                    QFile source(path);
                    pdfedit::PreviewSource preview;
                    if(source.open(QIODevice::ReadOnly)){
                        const auto digest=QCryptographicHash::hash(source.readAll(),QCryptographicHash::Sha256);
                        source.close();
                        const bool loaded=preview.load(path,digest,&error);
                        const auto rendered=loaded?preview.render({},1,QSize(128,128)):pdfedit::TextPreview{};
                        if(loaded&&!rendered.error.isEmpty())error=rendered.error;
                        ok=loaded&&rendered.error.isEmpty()&&!rendered.image.isNull();
                    }
                }else error=tr("Không có PDFium; PDF sẽ nạp khi người dùng mở.");
            }
        }
    }
    qInfo().noquote()<<"OFFICE_WARMUP"<<names[step]<<"ms="<<elapsed.elapsed()<<"ok="<<ok;
    if(!ok&&!error.isEmpty())qWarning().noquote()<<"OFFICE_WARMUP_ERROR"<<names[step]<<error;
    return ok;
}

int MainWindow::checkOfficeWarmup(const QString& dir){
    if(!QDir().mkpath(dir))return 1;
    const QDir reportDir(dir);
    const auto protocolPath=reportDir.filePath(QStringLiteral("office-warmup.log"));
    // Never retain a stale successful report after an interrupted probe.
    if(QFileInfo::exists(protocolPath)&&!QFile::remove(protocolPath))return 1;
    QFile file(reportDir.filePath(QStringLiteral("office-warmup-detail.log")));
    if(!file.open(QIODevice::WriteOnly|QIODevice::Text))return 1;
    QTextStream log(&file);
    QString protocol;
    QTextStream health(&protocol);
    health<<"APP_VERSION "<<QCoreApplication::applicationVersion()<<'\n';
    log<<"APP_VERSION "<<QCoreApplication::applicationVersion()<<'\n';log.flush();
    // Before any engine initialization, stopping from the real Home button
    // must prevent the scheduled native startup. The first explicit document
    // creation must still be able to start the engine normally.
    int scheduledSteps=0;
    m_creativeWarmup=new shell::IdleWarmup(this,[]{return true;},[&scheduledSteps]{
        ++scheduledSteps;
        return true;
    },10,10);
    m_home->setPreloadActions({},true);
    m_home->setPreloadStatus(0,tr("Chuẩn bị engine khi rảnh."));
    auto* initialStop=m_home->findChild<QPushButton*>(QStringLiteral("OfficePreloadStop"));
    if(initialStop)initialStop->click();
    // Pump only in QA, long enough for the scheduled idle timer to fire
    // if cancellation failed. No production nested event loops.
    QEventLoop stopProbe;
    QTimer::singleShot(100,&stopProbe,&QEventLoop::quit);
    stopProbe.exec();
    const bool coldStopped=initialStop&&m_preloadStopped&&m_creativeWarmup->finished()&&scheduledSteps==0&&!startEngineForPreload()&&!EngineHost::instance().isReady();
    delete m_creativeWarmup;
    m_creativeWarmup=nullptr;
    log<<(coldStopped?"PASS ":"FAIL ")<<"stop before engine startup\n";log.flush();
    if(!coldStopped)return 1;
    QElapsedTimer elapsed;elapsed.start();
    newDoc(DocKind::Text);
    const auto coldFirstOpenMs=elapsed.elapsed();
    log<<"COLD_FIRST_OPEN_MS "<<coldFirstOpenMs<<'\n';log.flush();
    health<<"ENGINE_START_MS "<<coldFirstOpenMs<<'\n';
    const bool coldOpened=EngineHost::instance().isReady()&&current()&&current()->kind()==DocKind::Text;
    log<<(coldOpened?"PASS ":"FAIL ")<<"first document starts deferred engine\n";log.flush();
    if(!coldOpened||!closeTab(m_tabs->currentIndex()))return 1;
    m_preloadStopped=false;
    m_officeUsedMask=0;
    if(!EngineHost::instance().start()){
        log<<"FAIL engine startup: "<<EngineHost::instance().lastError()<<'\n';log.flush();return 1;
    }
    log<<"ENGINE_READY "<<EngineHost::instance().isReady()<<'\n';log.flush();
    const auto initial=m_stack->currentWidget();
    const int live=dung::liveDocumentCount();
    int failures=0;
    bool allFourMeasured=true;
    // Assert the real Home widgets report stages, not elapsed time.
    auto* progress=m_home->findChild<QProgressBar*>(QStringLiteral("OfficePreloadProgress"));
    auto* phase=m_home->findChild<QLabel*>(QStringLiteral("OfficePreloadLabel"));
    m_home->setPreloadStatus(0,tr("Đang khởi động engine tài liệu…"));
    const bool initialProgress=progress&&phase&&progress->minimum()==0&&progress->maximum()==5&&progress->value()==0&&!phase->text().isEmpty();
    log<<(initialProgress?"PASS ":"FAIL ")<<"startup progress initial state\n";log.flush();
    if(!initialProgress)++failures;
    const char* names[]={"Word","Excel","PowerPoint","PDF"};
    for(int step=0;step<4;++step){
        m_home->setPreloadStatus(1+step,tr("Đang chuẩn bị %1…").arg(QString::fromLatin1(names[step])));
        const bool phaseCorrect=progress&&phase&&progress->value()==1+step&&phase->text().contains(QString::fromLatin1(names[step]));
        if(!phaseCorrect)++failures;
        log<<(phaseCorrect?"PASS ":"FAIL ")<<names[step]<<" progress phase\n";log.flush();
        if(step==3&&!pdfedit::available()){
            allFourMeasured=false;
            // Exercise the real scheduling path; explicitly report a skipped
            // optional native warmup, never count it as a successful render.
            m_officeWarmStep=3;m_officeWarmSkipped=0;m_officeUsedMask=0;
            const bool deferred=warmNextOfficeTool()&&m_officeWarmStep==4&&m_officeWarmSkipped==1;
            log<<(deferred?"PASS ":"FAIL ")<<"PDF preload deferred without PDFium\n";log.flush();
            if(!deferred)++failures;
            continue;
        }
        elapsed.restart();const bool first=warmOfficeTool(step);const auto cold=elapsed.elapsed();
        log<<(first?"PASS ":"FAIL ")<<names[step]<<" first native warmup returned\n";log.flush();
        elapsed.restart();const bool second=warmOfficeTool(step);const auto warm=elapsed.elapsed();
        const bool unchanged=m_tabs->count()==0&&m_stack->currentWidget()==initial&&dung::liveDocumentCount()==live;
        const bool ok=first&&second&&unchanged;
        log<<(ok?"PASS ":"FAIL ")<<names[step]<<" first_ms="<<cold<<" repeat_ms="<<warm
           <<" no_hidden_documents="<<unchanged<<'\n';log.flush();
        if(ok)health<<"PASS "<<names[step]<<" first_ms="<<cold<<" repeat_ms="<<warm
                    <<" no_hidden_documents=1\n";
        else ++failures;
    }
    m_home->setPreloadStatus(5,tr("Đã kết thúc kiểm tra chuẩn bị."));
    const bool complete=progress&&progress->value()==5;
    log<<(complete?"PASS ":"FAIL ")<<"startup progress completed state\n";log.flush();
    if(!complete)++failures;
    // Click the actual controls. Skipping one phase must not mark it used;
    // stopping all must cancel future idle work, without disabling Office.
    m_officeWarmStep=0;
    m_officeWarmFailures=0;
    m_officeWarmSkipped=0;
    m_officeUsedMask=0;
    m_preloadStopped=false;
    showNextOfficePreload();
    auto* skip=m_home->findChild<QPushButton*>(QStringLiteral("OfficePreloadSkipTool"));
    auto* stop=m_home->findChild<QPushButton*>(QStringLiteral("OfficePreloadStop"));
    if(skip)skip->click();
    const bool skipped=skip&&m_officeWarmStep==1&&m_officeWarmSkipped==1&&m_officeUsedMask==0&&progress&&progress->value()==2;
    log<<(skipped?"PASS ":"FAIL ")<<"skip individual optional tool\n";log.flush();
    if(!skipped)++failures;
    if(stop)stop->click();
    const bool stopped=stop&&m_preloadStopped&&!warmNextOfficeTool()&&m_officeWarmStep==1&&(!m_creativeWarmup||m_creativeWarmup->finished())&&progress&&progress->value()==2;
    log<<(stopped?"PASS ":"FAIL ")<<"stop optional preload without false completion\n";log.flush();
    if(!stopped)++failures;
    newDoc(DocKind::Text);
    const bool opened=current()&&current()->kind()==DocKind::Text&&m_tabs->count()==1;
    log<<(opened?"PASS ":"FAIL ")<<"open skipped Word through actual document action\n";log.flush();
    if(!opened)++failures;
    if(opened&&!closeTab(m_tabs->currentIndex()))++failures;
    // Every remaining core tool must retain its normal open/create route.
    for(const auto kind:{DocKind::Spreadsheet,DocKind::Presentation}){
        newDoc(kind);
        const bool ready=current()&&current()->kind()==kind&&m_tabs->count()==1;
        log<<(ready?"PASS ":"FAIL ")<<dung::kindName(kind)<<" opens after stop\n";log.flush();
        if(!ready||!closeTab(m_tabs->currentIndex())){++failures;break;}
    }
    if(m_tabs->count()==0){
        QTemporaryDir pdfDir;
        const auto path=pdfDir.filePath(QStringLiteral("lazy-open.pdf"));
        bool written=false;
        if(pdfDir.isValid()){
            QPdfWriter writer(path);
            writer.setResolution(72);
            QPainter painter(&writer);
            if(painter.isActive()){
                painter.drawText(40,60,QStringLiteral("DungOffice PDF after skip"));
                written=painter.end();
            }
        }
        if(written)openPath(path);
        const bool pdfOpened=written&&current()&&current()->kind()==DocKind::Drawing&&m_tabs->count()==1;
        log<<(pdfOpened?"PASS ":"FAIL ")<<"PDF opens after stop\n";log.flush();
        if(!pdfOpened||!closeTab(m_tabs->currentIndex()))++failures;
    }else ++failures;
    // Protocol 1 must stay readable by old and new recovery supervisors.
    // Only publish after every real tool measurement and action succeeds.
    if(!failures&&allFourMeasured){
        health.flush();
        QSaveFile result(protocolPath);result.setDirectWriteFallback(false);
        const auto bytes=protocol.toUtf8();
        if(!result.open(QIODevice::WriteOnly)||result.write(bytes)!=bytes.size()||!result.commit()){
            log<<"FAIL publish recovery health report\n";log.flush();++failures;
        }else{log<<"PASS strict recovery health report published\n";log.flush();}
    }
    return failures?1:0;
}

void MainWindow::startCreativeWarmup(){
    if(m_creativeWarmup||qEnvironmentVariableIsSet("DUNG_DISABLE_WARMUP")||qEnvironmentVariableIsSet("DUNG_NO_ENGINE")||qEnvironmentVariableIsSet("DUNG_PPT_UI_ACCEPT_DIR"))return;
    m_creativeWarmup=new shell::IdleWarmup(this,[this]{
        return isVisible()&&!isMinimized()&&isActiveWindow()&&m_stack->currentWidget()==m_home&&
            QApplication::mouseButtons()==Qt::NoButton&&!QApplication::activeModalWidget()&&
            !QApplication::activePopupWidget()&&!QApplication::overrideCursor();
    },[this]{
        // Follow with the already-existing creative workspace preload.
        // Each idle tick performs at most one initialization. Skip document
        // warmup while a user tab exists, without touching its native view.
        if(m_preloadStopped)return true;
        if(m_tabs->count()!=0)return false;
        // Engine initialization is its own idle slice. A failed startup is
        // not retried forever; normal open/create still has its own retry path.
        if(!EngineHost::instance().isReady())return !startEngineForPreload();
        if(warmNextOfficeTool())return false;
        // Defer Basic workspaces until all four core phases have finished.
        if(m_officeWarmStep<4)return false;
        if(!m_design)ensureCreativePage(0);
        else if(!m_diagram)ensureCreativePage(1);
        else if(!m_image)ensureCreativePage(2);
        else if(!m_data)ensureCreativePage(3);
        return m_design&&m_diagram&&m_image&&m_data&&m_officeWarmStep>=4;
    });
}
void MainWindow::showDesign(bool diagram){
    auto* page=ensureCreativePage(diagram?1:0);
    m_stack->setCurrentWidget(page);
    if(auto* side=qobject_cast<QWidget*>(property("sidebar").value<QObject*>()))
        if(auto* button=qobject_cast<QPushButton*>(side->property(diagram?"diagramBtn":"designBtn").value<QObject*>()))
            button->setChecked(true);
    refreshStatus();
}
void MainWindow::showImage(){
    m_stack->setCurrentWidget(ensureCreativePage(2));
    if(auto* side=qobject_cast<QWidget*>(property("sidebar").value<QObject*>()))
        if(auto* button=qobject_cast<QPushButton*>(side->property("imageBtn").value<QObject*>()))
            button->setChecked(true);
    refreshStatus();
}
void MainWindow::showData(){
    m_stack->setCurrentWidget(ensureCreativePage(3));
    if(auto* side=qobject_cast<QWidget*>(property("sidebar").value<QObject*>()))
        if(auto* button=qobject_cast<QPushButton*>(side->property("dataBtn").value<QObject*>()))
            button->setChecked(true);
    refreshStatus();
}
void MainWindow::showToolbox() {
    m_toolbox->reload();
    m_stack->setCurrentWidget(m_toolbox);
    if (auto* side = qobject_cast<QWidget*>(property("sidebar").value<QObject*>()))
        if (auto* b = qobject_cast<QPushButton*>(side->property("toolBtn").value<QObject*>())) b->setChecked(true);
    refreshStatus();
}

void MainWindow::showDrive() {
    QDialog dlg(this);dlg.setWindowTitle(tr("Google Drive — Office"));dlg.resize(690,530);
    auto* v=new QVBoxLayout(&dlg);
    auto* title=new QLabel(tr("Google Drive · Tải lên / Tải xuống"),&dlg);
    title->setStyleSheet(QStringLiteral("font-size:21px;font-weight:700;color:#17294D;"));v->addWidget(title);
    auto* info=new QLabel(tr("Chọn thư mục My Drive đã đồng bộ bằng Google Drive cho máy tính. Dũng Office tạo Office/Word, Excel, PPT, PDF và Kanban. Google Drive thực hiện truyền dữ liệu lên hoặc xuống đám mây; ứng dụng không xác nhận trạng thái đám mây."),&dlg);
    info->setWordWrap(true);v->addWidget(info);
    auto* help=new QLabel(tr("<a href='https://support.google.com/drive/answer/10838124'>Cài Drive Desktop</a> · <a href='https://drive.google.com/drive/quota'>Kiểm tra dung lượng Drive</a> · <a href='https://accounts.google.com/'>Kiểm tra đăng nhập</a> · <a href='https://drive.google.com/'>Mở Drive trên web</a>"),&dlg);help->setOpenExternalLinks(true);help->setWordWrap(true);v->addWidget(help);
    auto* cloudHint=new QLabel(tr("Nếu mất mạng, hết dung lượng Google Drive hoặc hết phiên đăng nhập, hãy kiểm tra biểu tượng Google Drive ở khay hệ thống. Dũng Office chưa nhận được mã lỗi từ máy chủ Google; sao chép thành công không đồng nghĩa tải lên đám mây thành công."),&dlg);cloudHint->setWordWrap(true);cloudHint->setStyleSheet(QStringLiteral("color:#735416;background:#FFF5E2;padding:9px;border-radius:6px;"));v->addWidget(cloudHint);
    auto* folder=new QLabel(&dlg);folder->setTextFormat(Qt::PlainText);folder->setWordWrap(true);v->addWidget(folder);
    auto* row=new QHBoxLayout;auto* choose=new QPushButton(tr("Chọn My Drive"),&dlg);
    auto* openFolder=new QPushButton(tr("Mở Office"),&dlg);auto* check=new QPushButton(tr("Kiểm tra lại"),&dlg);auto* clear=new QPushButton(tr("Ngắt kết nối"),&dlg);
    row->addWidget(choose);row->addWidget(openFolder);row->addWidget(check);row->addWidget(clear);v->addLayout(row);
    auto* type=new QComboBox(&dlg);type->addItems(drivefolder::categories());v->addWidget(type);
    auto* transfer=new QHBoxLayout;auto* upload=new QPushButton(tr("↑ Tải lên"),&dlg);auto* download=new QPushButton(tr("↓ Tải xuống"),&dlg);
    transfer->addWidget(upload);transfer->addWidget(download);v->addLayout(transfer);
    auto* currentFile=new QPushButton(tr("Tải lên tài liệu đang mở (đã lưu)"),&dlg);v->addWidget(currentFile);
    auto* status=new QLabel(&dlg);status->setTextFormat(Qt::PlainText);status->setWordWrap(true);v->addWidget(status);
    v->addStretch();
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Close,&dlg);v->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    QString root=QSettings().value(QStringLiteral("drive/localSyncFolder")).toString(),office;
    auto refresh=[&]{
        office=drivefolder::office(root);const bool ready=!office.isEmpty();
        folder->setText(ready?tr("Thư mục truy cập được: %1\nTrạng thái đám mây: chưa xác minh").arg(QDir::toNativeSeparators(office)):(root.isEmpty()?tr("Chưa liên kết. Hãy đăng nhập Drive Desktop và chọn My Drive."):tr("Không truy cập hoặc không tạo được Office. Kiểm tra Drive Desktop, đăng nhập, mạng, dung lượng và quyền ghi.")));
        clear->setEnabled(!root.isEmpty());openFolder->setEnabled(ready);
        upload->setEnabled(ready);download->setEnabled(ready);currentFile->setEnabled(ready&&current());
    };
    connect(check,&QPushButton::clicked,&dlg,[&]{refresh();if(office.isEmpty())status->setText(folder->text());else {const auto problem=drivefolder::storageError(office,1);status->setText(problem.isEmpty()?tr("Thư mục Office truy cập được. Kiểm tra Drive Desktop để xác nhận tài khoản, dung lượng đám mây và đồng bộ."):problem);}});
    auto target=[&](const QString& category){const auto verified=drivefolder::office(root);return verified.isEmpty()?QString():drivefolder::child(verified,category);};
    connect(choose,&QPushButton::clicked,&dlg,[&]{
        const auto picked=QFileDialog::getExistingDirectory(&dlg,tr("Chọn thư mục My Drive đang đồng bộ"),root);
        if(picked.isEmpty())return;
        const auto created=drivefolder::office(picked);
        if(created.isEmpty()){status->setText(tr("Không thể tạo đủ thư mục Office. Kiểm tra quyền ghi, dung lượng, Drive Desktop và kết nối."));return;}
        root=QDir::cleanPath(picked);QSettings().setValue(QStringLiteral("drive/localSyncFolder"),root);refresh();
        status->setText(tr("Đã tạo cấu trúc Office. Chưa tải tệp nào."));
    });
    connect(clear,&QPushButton::clicked,&dlg,[&]{root.clear();QSettings().remove(QStringLiteral("drive/localSyncFolder"));refresh();status->setText(tr("Đã ngắt liên kết thư mục. Không xóa dữ liệu."));});
    connect(openFolder,&QPushButton::clicked,&dlg,[&]{if(!office.isEmpty())QDesktopServices::openUrl(QUrl::fromLocalFile(office));});
    auto uploadFile=[&](const QString& source){
        const auto cat=drivefolder::category(source);
        if(cat.isEmpty()){status->setText(tr("Loại tài liệu chưa được hỗ trợ."));return;}
        const auto dir=target(cat);if(dir.isEmpty()){status->setText(tr("Thư mục Drive không sẵn sàng."));return;}
        if(QMessageBox::question(&dlg,tr("Tải lên"),tr("Sao chép %1 vào Office/%2? Google Drive có thể tải lên tài khoản đang đăng nhập.").arg(QFileInfo(source).fileName(),cat),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        QString error;const auto dest=drivefolder::copyFile(source,target(cat),&error);
        status->setText(dest.isEmpty()?error+tr(" Không ghi đè tệp cũ."):tr("Đã đưa bản sao vào %1. Kiểm tra trạng thái đồng bộ trên Google Drive.").arg(QDir::toNativeSeparators(dest)));
    };
    connect(currentFile,&QPushButton::clicked,&dlg,[&]{
        QPointer<DocumentTab> tab=current();if(!tab)return;
        tab->document()->waitInputIdle();
        if(!tab||tab->document()->modified()||tab->activeFilePath().isEmpty()){status->setText(tr("Hãy lưu tài liệu trước khi tải lên."));return;}
        uploadFile(tab->activeFilePath());
    });
    connect(upload,&QPushButton::clicked,&dlg,[&]{
        const auto cat=type->currentText();
        if(cat!=QStringLiteral("Kanban")){
            const auto source=QFileDialog::getOpenFileName(&dlg,tr("Chọn tài liệu đã lưu"));
            if(source.isEmpty())return;
            if(drivefolder::category(source)!=cat){status->setText(tr("Tệp không thuộc loại đang chọn."));return;}
            uploadFile(source);return;
        }
        const auto snapshot=m_side->exportWorkProject();
        if(snapshot.isEmpty()){status->setText(tr("Hãy chọn dự án tại Quản lý công việc trước."));return;}
        if(QMessageBox::question(&dlg,tr("Tải lên Kanban"),tr("Tạo bản sao dự án, công việc và thông tin liên hệ thành viên trên Google Drive?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        const auto dir=target(cat);const auto dest=drivefolder::availablePath(dir,QStringLiteral("Kanban-")+QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"))+QStringLiteral(".json"));
        // Exclusive create: never replace an existing remote snapshot.
        QFile f(dest);const auto bytes=QJsonDocument(snapshot).toJson(QJsonDocument::Indented);
        const auto problem=drivefolder::storageError(dir,bytes.size());if(!problem.isEmpty()){status->setText(problem);return;}
        bool ok=!dest.isEmpty()&&f.open(QIODevice::WriteOnly|QIODevice::NewOnly);QString error;
        if(ok){ok=f.write(bytes)==bytes.size()&&f.flush();if(!ok)error=drivefolder::fileError(f.error(),f.errorString());f.close();if(!ok)QFile::remove(dest);}else error=drivefolder::fileError(f.error(),f.errorString());
        status->setText(ok?tr("Đã lưu bản sao Kanban vào Office/Kanban. Chưa xác nhận đồng bộ đám mây."):error);
    });
    connect(download,&QPushButton::clicked,&dlg,[&]{
        const auto cat=type->currentText();const auto dir=target(cat);
        if(dir.isEmpty()){status->setText(tr("Thư mục Drive không sẵn sàng."));return;}
        const auto source=QFileDialog::getOpenFileName(&dlg,tr("Chọn tệp tải xuống từ Office/%1").arg(cat),dir);
        if(source.isEmpty())return;
        if(!drivefolder::inFolder(source,dir)){status->setText(tr("Hãy chọn tệp bên trong đúng thư mục Office."));return;}
        if(cat==QStringLiteral("Kanban")){
            QFile f(source);if(QFileInfo(source).suffix().toLower()!=QStringLiteral("json")||!f.open(QIODevice::ReadOnly)||f.size()>32*1024*1024){status->setText(tr("Tệp Kanban không đọc được hoặc quá lớn."));return;}
            QJsonParseError err;const auto doc=QJsonDocument::fromJson(f.readAll(),&err);
            if(err.error!=QJsonParseError::NoError||!doc.isObject()){status->setText(tr("Tệp Kanban không hợp lệ."));return;}
            if(QMessageBox::question(&dlg,tr("Nhập Kanban"),tr("Nhập thành dự án mới trên máy? Dự án cũ sẽ không bị ghi đè."),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            if(m_side->importWorkProject(doc.object())){status->setText(tr("Đã nhập thành dự án mới."));showWork(1);}else status->setText(tr("Không nhập được dự án. Dữ liệu cũ được giữ nguyên."));
            return;
        }
        if(drivefolder::category(source)!=cat){status->setText(tr("Tệp không thuộc loại đang chọn."));return;}
        const auto local=QFileDialog::getExistingDirectory(&dlg,tr("Chọn thư mục lưu trên máy"));
        if(local.isEmpty())return;
        QString error;const auto dest=drivefolder::copyFile(source,local,&error);
        status->setText(dest.isEmpty()?error:tr("Đã lưu vào %1").arg(QDir::toNativeSeparators(dest)));
    });
    refresh();dlg.exec();
}

void MainWindow::showWork(int index) {
    m_side->showPage(index);
    m_stack->setCurrentWidget(m_side);
    if(auto* b=qobject_cast<QPushButton*>(m_sideBar->property(qPrintable(QStringLiteral("workBtn%1").arg(index))).value<QObject*>()))b->setChecked(true);
    refreshStatus();
}

void MainWindow::showDonate() {
    m_stack->setCurrentWidget(m_donate);
    if(auto* b=qobject_cast<QPushButton*>(m_sideBar->property("donateBtn").value<QObject*>()))b->setChecked(true);
    refreshStatus();
}

QWidget* MainWindow::buildDonatePage() {
    auto* scroll=new QScrollArea(m_stack);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    auto* body=new QWidget;scroll->setWidget(body);auto* v=new QVBoxLayout(body);
    v->setContentsMargins(24,20,24,20);v->setSpacing(12);
    auto* heading=new QLabel(tr("Ủng hộ Dũng Office"),body);
    heading->setStyleSheet(QStringLiteral("font-size:26px;font-weight:700;color:#17294D;"));heading->setWordWrap(true);v->addWidget(heading);
    auto* intro=new QLabel(tr("Dũng Office sử dụng và update miễn phí trọn đời. Bạn có thể ủng hộ cho mình thông qua số tài khoản bên dưới. Ngoài ra có thể truy cập <a style='color:#1763C6;text-decoration:underline' href='https://sviet.id.vn'>sviet.id.vn</a> để chơi dự án game 2D về sử Việt của mình, hoặc truy cập <a style='color:#1763C6;text-decoration:underline' href='https://trend.id.vn'>trend.id.vn</a> để có lịch trình các sự kiện hay của 1 số nghệ sĩ nổi bật."),body);
    intro->setObjectName(QStringLiteral("DonationIntro"));intro->setTextFormat(Qt::RichText);intro->setTextInteractionFlags(Qt::TextBrowserInteraction);intro->setOpenExternalLinks(true);intro->setWordWrap(true);v->addWidget(intro);
    auto* card=new QFrame(body);card->setStyleSheet(QStringLiteral("QFrame{background:white;border:1px solid #DCE5F2;border-radius:10px;} QLabel{border:0;}"));
    auto* cv=new QVBoxLayout(card);cv->setContentsMargins(18,14,18,18);
    auto* qrTitle=new QLabel(tr("VietQR · Chuyển khoản tự nguyện"),card);qrTitle->setAlignment(Qt::AlignCenter);qrTitle->setStyleSheet(QStringLiteral("font-size:17px;font-weight:700;color:#267B69;"));cv->addWidget(qrTitle);
    auto* qr=new QLabel(card);qr->setObjectName(QStringLiteral("DonationVietQR"));qr->setPixmap(donate::qrPixmap());qr->setAlignment(Qt::AlignCenter);qr->setAccessibleName(tr("VietQR Techcombank"));cv->addWidget(qr,0,Qt::AlignHCenter);
    auto* bank=new QLabel(tr("Ngân hàng: <b>TECHCOMBANK</b><br>Chủ tài khoản: <b>Trần Văn Dũng</b><br>Số tài khoản: <b>%1</b>").arg(donate::account()),card);
    bank->setTextFormat(Qt::RichText);bank->setAlignment(Qt::AlignCenter);bank->setTextInteractionFlags(Qt::TextSelectableByMouse);bank->setStyleSheet(QStringLiteral("font-size:15px;color:#17294D;"));cv->addWidget(bank);
    auto* copy=new QPushButton(tr("Sao chép số tài khoản"),card);cv->addWidget(copy,0,Qt::AlignHCenter);
    auto* status=new QLabel(card);status->setAlignment(Qt::AlignCenter);cv->addWidget(status);
    connect(copy,&QPushButton::clicked,card,[status]{QApplication::clipboard()->setText(donate::account());status->setText(QObject::tr("Đã sao chép số tài khoản."));});
    v->addWidget(card);v->addStretch(1);return scroll;
}

QWidget* MainWindow::buildFeedbackPage() {
    auto* page = new QScrollArea(m_stack);
    page->setWidgetResizable(true);
    page->setFrameShape(QFrame::NoFrame);
    page->setObjectName(QStringLiteral("FeedbackPage"));
    auto* body = new QWidget;
    page->setWidget(body);
    auto* root = new QVBoxLayout(body);
    root->setContentsMargins(24, 22, 24, 24);
    root->setSpacing(16);
    page->setStyleSheet(QStringLiteral(R"(
QScrollArea#FeedbackPage { background:#F4F8FF; }
QFrame#FeedbackHero { background:#E8F0FF; border:1px solid #DCE5F2; border-radius:12px; }
QFrame#FeedbackForm { background:white; border:1px solid #DCE5F2; border-radius:12px; }
QFrame#FeedbackForm QLineEdit, QFrame#FeedbackForm QComboBox, QFrame#FeedbackForm QPlainTextEdit {
    background:#FBFCFF; border:1px solid #DCE5F2; border-radius:6px; padding:9px; color:#17294D; font-size:14px;
}
QFrame#FeedbackForm QLineEdit:focus, QFrame#FeedbackForm QComboBox:focus, QFrame#FeedbackForm QPlainTextEdit:focus { border-color:#2864BA; }
QPushButton#FeedbackSend { background:#2864BA; color:white; border:1px solid #2864BA; border-radius:8px; font-size:15px; font-weight:700; padding:12px; }
QPushButton#FeedbackSend:hover { background:#2259A9; }
QPushButton#FeedbackSend:disabled { background:#DCE5F2; color:#697994; border-color:#DCE5F2; }
)"));
    auto* hero = new QFrame(body);
    hero->setObjectName(QStringLiteral("FeedbackHero"));
    auto* hl = new QVBoxLayout(hero);
    hl->setContentsMargins(20,18,20,18);
    auto* heading = new QLabel(tr("Cùng tôi cải tiến Dũng Office"), hero);
    heading->setWordWrap(true);
    heading->setStyleSheet(QStringLiteral("font-size:24px;font-weight:700;color:#17294D;"));
    hl->addWidget(heading);
    auto* promise = new QLabel(tr("Tôi cam kết Dũng Office miễn phí và cập nhật trọn đời dành cho bạn."), hero);
    promise->setWordWrap(true);
    promise->setStyleSheet(QStringLiteral("font-size:16px;font-weight:700;color:#2864BA;"));
    hl->addWidget(promise);
    auto* intro = new QLabel(tr("Mỗi góp ý của bạn giúp tôi hiểu những khó khăn khi làm việc và cải tiến phần mềm tốt hơn. Hãy chia sẻ điều bạn muốn thay đổi, tính năng cần thêm hoặc lỗi đang gặp."), hero);
    intro->setWordWrap(true); hl->addWidget(intro);
    root->addWidget(hero);

    auto* form = new QFrame(body);
    form->setObjectName(QStringLiteral("FeedbackForm"));
    auto* fl = new QVBoxLayout(form);
    fl->setContentsMargins(20,18,20,18); fl->setSpacing(9);
    auto* title = new QLabel(tr("Gửi góp ý của bạn"), form);
    title->setStyleSheet(QStringLiteral("font-size:18px;font-weight:700;color:#17294D;")); title->setWordWrap(true); fl->addWidget(title);
    auto* category = new QComboBox(form);
    category->addItems({tr("Góp ý chung"),tr("Báo lỗi"),tr("Đề xuất tính năng"),tr("Word"),tr("Excel"),tr("PowerPoint"),tr("PDF"),tr("MISA / KiotViet"),tr("Giao diện và trải nghiệm")});
    category->setAccessibleName(tr("Chủ đề góp ý"));
    fl->addWidget(new QLabel(tr("Chủ đề"),form)); fl->addWidget(category);
    auto* contact = new QLineEdit(form);
    contact->setMaxLength(200);
    contact->setPlaceholderText(tr("Email của bạn nếu muốn nhận phản hồi (không bắt buộc)"));
    contact->setAccessibleName(tr("Email liên hệ không bắt buộc"));
    fl->addWidget(contact);
    auto* input = new QPlainTextEdit(form);
    input->setPlaceholderText(tr("Bạn muốn Dũng Office cải tiến điều gì? Nếu gặp lỗi, hãy mô tả thao tác và kết quả mong muốn…"));
    input->setMinimumHeight(190);
    input->setAccessibleName(tr("Nội dung góp ý"));
    fl->addWidget(new QLabel(tr("Nội dung góp ý"),form)); fl->addWidget(input,1);
    auto* privacy = new QLabel(tr("Chỉ nội dung bạn nhập, chủ đề và phiên bản ứng dụng được đưa vào thư. Không gửi tài liệu, nhật ký hoặc dữ liệu máy tính. Vui lòng không nhập mật khẩu hay thông tin nhạy cảm."),form);
    privacy->setWordWrap(true); fl->addWidget(privacy);
    auto* status = new QLabel(form); status->setWordWrap(true); status->setTextFormat(Qt::PlainText);
    fl->addWidget(status);
    auto* send = new QPushButton(tr("Soạn email góp ý"),form);
    send->setObjectName(QStringLiteral("FeedbackSend")); send->setMinimumHeight(46);
    fl->addWidget(send);
    auto* copy = new QPushButton(tr("Sao chép nội dung góp ý"),form); fl->addWidget(copy);
    root->addWidget(form,1);

    // Public project contact is deliberately configured by the publisher, never inferred from Git authors.
    QFile cfg(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("feedback-email.txt")));
    QString recipient;
    if (cfg.open(QIODevice::ReadOnly) && cfg.size() <= 254) recipient = QString::fromUtf8(cfg.readAll()).trimmed();
    const QRegularExpression address(QStringLiteral("^[A-Za-z0-9._+%-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,63}$"));
    if (!address.match(recipient).hasMatch()) recipient.clear();
    status->setText(recipient.isEmpty() ? tr("Chưa cấu hình email nhận góp ý. Bạn vẫn có thể sao chép nội dung.") :
        tr("Người nhận: %1. Ứng dụng email sẽ mở để bạn kiểm tra và tự bấm Gửi.").arg(recipient));
    auto compose = [=] {
        QString text = tr("Chủ đề: %1\nPhiên bản Dũng Office: %2\n").arg(category->currentText(),QStringLiteral(DUNG_VERSION));
        if (!contact->text().trimmed().isEmpty()) text += tr("Email liên hệ: %1\n").arg(contact->text().trimmed());
        return text + QStringLiteral("\n") + input->toPlainText().trimmed();
    };
    auto update = [=] {
        const bool valid = !input->toPlainText().trimmed().isEmpty();
        send->setEnabled(valid && !recipient.isEmpty());
        copy->setEnabled(valid);
    };
    connect(input,&QPlainTextEdit::textChanged,page,update);
    connect(copy,&QPushButton::clicked,page,[=] {
        QApplication::clipboard()->setText(compose());
        status->setText(tr("Đã sao chép nội dung góp ý. Bạn có thể dán vào email."));
    });
    connect(send,&QPushButton::clicked,page,[=] {
        if (recipient.isEmpty() || input->toPlainText().trimmed().isEmpty()) return;
        const QByteArray subject = QUrl::toPercentEncoding(tr("Góp ý Dũng Office · %1").arg(category->currentText()));
        const QByteArray prefix = QByteArray("mailto:") + recipient.toUtf8() + "?subject=" + subject;
        const QByteArray full = prefix + "&body=" + QUrl::toPercentEncoding(compose());
        if (full.size() > 7000) {
            status->setText(tr("Nội dung dài; hãy bấm Sao chép rồi dán vào thư mới gửi đến %1.").arg(recipient));
            return;
        }
        if (QDesktopServices::openUrl(QUrl::fromEncoded(full))) {
            status->setText(tr("Đã yêu cầu mở ứng dụng email. Kiểm tra và tự bấm Gửi; Dũng Office chưa xác nhận thư đã được gửi."));
        } else status->setText(tr("Không mở được ứng dụng email. Hãy sao chép nội dung và gửi thủ công đến %1.").arg(recipient));
    });
    update();
    return page;
}

void MainWindow::showFeedback() {
    m_stack->setCurrentWidget(m_feedback);
    if (auto* b = qobject_cast<QPushButton*>(m_sideBar->property("feedbackBtn").value<QObject*>())) b->setChecked(true);
    refreshStatus();
}

void MainWindow::showDocuments() {
    if (m_tabs->count() == 0) { showHome(); return; }
    m_stack->setCurrentWidget(m_docArea);
    if (auto* side = qobject_cast<QWidget*>(property("sidebar").value<QObject*>()))
        if (auto* b = qobject_cast<QPushButton*>(side->property("docsBtn").value<QObject*>())) b->setChecked(true);
    if (auto* t = current()) t->focusEditor();
    refreshStatus();
}

void MainWindow::openDialog(const QString& filter) {
    QSettings s;
    const QString dir = s.value(QStringLiteral("lastDir"), QDir::homePath()).toString();
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Mở tệp"), dir,
                                                            filter.isEmpty() ? tr(kOpenFilter) : filter);
    if (!files.isEmpty()) s.setValue(QStringLiteral("lastDir"), QFileInfo(files.first()).absolutePath());
    openFiles(files);
}

void MainWindow::openFiles(const QStringList& paths) {
    for (const QString& p : paths) openPath(p);
}

void MainWindow::openPath(const QString& path) {
    if (path.isEmpty()) return;
    if(QStringList{"png","jpg","jpeg","webp","bmp","gif"}.contains(QFileInfo(path).suffix().toLower())){
        showImage();m_image->openFile(path);return;
    }
    if(path.endsWith(QLatin1String(".dungdesign"),Qt::CaseInsensitive)){
        dung::design::Document doc;
        if(!dung::design::load(path,&doc)){
            QMessageBox::warning(this,tr("Mở thiết kế"),tr("Tệp thiết kế không hợp lệ hoặc vượt giới hạn."));return;
        }
        const bool diagram=doc.diagram;
        showDesign(diagram);
        auto* page=diagram?m_diagram:m_design;
        if(page)page->openDocument(std::move(doc),path);
        return;
    }
    // Đã mở rồi -> chuyển tới thẻ đó
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* t = qobject_cast<DocumentTab*>(m_tabs->widget(i));
        if (t && savepath::sameExistingPath(t->activeFilePath(),path)) {
            selectDocumentTab(i);
            showDocuments();
            return;
        }
    }
    QElapsedTimer openElapsed;openElapsed.start();
    statusBar()->showMessage(tr("Đang mở tài liệu…"));
    statusBar()->repaint();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString err;
    auto doc = EngineHost::instance().open(path, &err);
    const auto engineMs=openElapsed.elapsed();
    QApplication::restoreOverrideCursor();
    statusBar()->clearMessage();
    if (!doc) {
#ifdef Q_OS_WIN
        if(canOpenNativePptxReadOnly(path)){
            const auto answer=QMessageBox::question(this,tr("Mở PowerPoint bằng OOXML"),
                tr("Engine chỉnh sửa chưa mở được tệp:\n%1\n\nBạn có muốn mở bản gốc bằng bộ phát OOXML để trình chiếu (chỉ xem, không chỉnh sửa hay lưu đè)?").arg(err),
                QMessageBox::Yes|QMessageBox::No,QMessageBox::Yes);
            if(answer==QMessageBox::Yes)openNativePptxReadOnly(this,path);
            return;
        }
#endif
        QMessageBox::warning(this, tr("Không mở được tệp"), err);
        return;
    }
    const auto kind=doc->kind();
    const bool templateSource=tpl::isProtectedPath(path);
    if(!templateSource)addRecent(path);
    auto* tab=new DocumentTab(std::move(doc));
    if(templateSource)tab->setCopyOrigin(path);
    addTab(tab);
    noteOfficeToolUsed(kind);
    qInfo().noquote()<<"OFFICE_OPEN"<<dung::kindName(kind)<<"engine_ms="<<engineMs
        <<"total_ms="<<openElapsed.elapsed(); // never log document names or contents
}

void MainWindow::newDoc(DocKind kind) {
    QElapsedTimer openElapsed;openElapsed.start();
    statusBar()->showMessage(tr("Đang tạo tài liệu…"));
    statusBar()->repaint();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString err;
    auto doc = EngineHost::instance().createNew(kind, &err);
    const auto engineMs=openElapsed.elapsed();
    QApplication::restoreOverrideCursor();
    statusBar()->clearMessage();
    if (!doc) {
        QMessageBox::warning(this, tr("Không tạo được tài liệu"), err);
        return;
    }
    addTab(new DocumentTab(std::move(doc)));
    noteOfficeToolUsed(kind);
    qInfo().noquote()<<"OFFICE_NEW"<<dung::kindName(kind)<<"engine_ms="<<engineMs
        <<"total_ms="<<openElapsed.elapsed();
}

namespace {
// Thứ tự nhóm tab: Word, Excel, PowerPoint, PDF, khác. Tab mới chèn vào cuối nhóm cùng loại.
int kindRank(dung::DocKind k) {
    switch (k) {
    case DocKind::Text: return 0;
    case DocKind::Spreadsheet: return 1;
    case DocKind::Presentation: return 2;
    case DocKind::Drawing: return 3;
    default: return 4;
    }
}
// All documents remain alive; only the current app's tabs are visible.
void filterDocumentTabs(QTabWidget* tabs,int index) {
    if(index<0||index>=tabs->count())return;
    const QVariant group=tabs->widget(index)->property("documentKind");
    QSignalBlocker block(tabs);
    tabs->setTabVisible(index,true);
    tabs->setCurrentIndex(index);
    for(int i=0;i<tabs->count();++i)
        tabs->setTabVisible(i,tabs->widget(i)->property("documentKind")==group);
}
QColor kindColor(dung::DocKind k) {
    switch (k) {
    case DocKind::Text: return theme::kWord;
    case DocKind::Spreadsheet: return theme::kExcel;
    case DocKind::Presentation: return theme::kPowerPoint;
    case DocKind::Drawing: return theme::kPdf;
    default: return QColor(0x44, 0x44, 0x44);
    }
}
}  // namespace

void MainWindow::addTab(DocumentTab* tab,int position) {
    tab->setSaveConflictCheck([this,tab](const QString& path) {
        QStringList others;
        for(int i=0;i<m_tabs->count();++i) {
            auto* other=qobject_cast<DocumentTab*>(m_tabs->widget(i));
            if(other && other!=tab) others.append(other->activeFilePath());
        }
        return savepath::conflictsWithOpenPaths(path,others);
    });
    const int rank = kindRank(tab->document()->kind());
    int pos = 0;
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* t = qobject_cast<DocumentTab*>(m_tabs->widget(i));
        if (t && kindRank(t->document()->kind()) <= rank) pos = i + 1;
    }
    const int idx=insertDocumentTab(tab,position<0?pos:position);
    connect(tab, &DocumentTab::titleChanged, this, [this, tab] {
        const int i = m_tabs->indexOf(tab);
        if (i >= 0) {
            m_tabs->setTabText(i, tab->title());
            m_tabs->setTabToolTip(i, tab->activeFilePath().isEmpty() ? tab->title()
                                    : QDir::toNativeSeparators(tab->activeFilePath()));
        }
    });
    connect(tab, &DocumentTab::statusChanged, this, [this, tab] { if (tab == current()) refreshStatus(); });
    connect(tab, &DocumentTab::commandStateChanged, this, [this, tab](const QString& c, const QString& v) {
        if (tab == current()) m_ribbon->setCommandState(c, v);
    });
    connect(tab, &DocumentTab::savedTo, this, &MainWindow::addRecent);
    connect(tab,&DocumentTab::savedTo,this,[this,tab](const QString& path){
        if(path.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive))discardEffectHistory(tab);
    });
    connect(tab, &DocumentTab::templateCopyRequested, this, &MainWindow::openPath);
    connect(tab, &DocumentTab::openSavedPresentationRequested, this, &MainWindow::openPath, Qt::QueuedConnection);
    connect(tab,&DocumentTab::applyPresentationRequested,this,[this,tab](const QString& path,int part,int expectation){
        if(tab!=current()||tab->kind()!=DocKind::Presentation||tab->readOnly())return;
        if(tab->hasPendingNativeTextDrafts()&&!tab->property("nativeTextApplying").toBool()){
            tab->showPptIntent(3);
            QMessageBox::information(this,tr("Chữ chưa áp dụng"),tr("Áp dụng hoặc bỏ bản nháp chữ trước khi thay bản làm việc."));
            return;
        }
        if(tab->hasPendingNativeTimingDrafts()&&!tab->property("nativeTimingApplying").toBool()){
            tab->showAnimationPane(true);
            QMessageBox::information(this,tr("Animation chưa áp dụng"),tr("Áp dụng hoặc đặt lại bản nháp Animation trước khi thay bản làm việc."));
            return;
        }
        QString error;
        auto candidate=EngineHost::instance().open(path,&error);
        auto fail=[&](const QString& reason){
            candidate.reset();
            tab->document()->activateView();
            QMessageBox::warning(this,tr("Chưa áp dụng hiệu ứng"),reason+tr("\nBản đang soạn vẫn giữ nguyên."));
        };
        bool onlyMorphRisk=candidate&&!candidate->featureLoss().empty();
        if(candidate)for(const auto& risk:candidate->featureLoss())if(risk.id!="pptx-morph")onlyMorphRisk=false;
        if(!candidate||candidate->readOnly()||(!candidate->featureLoss().empty()&&!onlyMorphRisk)||
           candidate->partCount()!=tab->document()->partCount()+(expectation==2?1:0)||!candidate->canSaveImportedPptx()){
            fail(error.isEmpty()?tr("Engine không mở hoặc không bảo toàn được bản làm việc."):error);return;
        }
        candidate->waitInputIdle();
        const auto info=QByteArray::fromStdString(candidate->presentationInfo());
        if(ppteffect::slide(info,part).isEmpty()||
           (expectation==1&&!ppteffect::hasAnimation(info,part))||
           (expectation<0&&ppteffect::hasAnimation(info,part))){
            fail(tr("Engine không xác nhận được Animation hoặc slide."));return;
        }
        // Native package edits verify unchanged ZIP members before publishing.
        // Their actual save path is a verbatim copy, not engine export.
        // Validate the imported working bytes instead of exporting and
        // opening a second engine document on every picture/shape edit.
        // Other animation/transition actions retain the existing roundtrip.
        const bool nativePackageEdit=expectation==2||expectation==3;
        if(nativePackageEdit){
            const auto expected=ppttransition::sourceFingerprint(path);
            const auto imported=QString::fromStdString(dung::toUtf8(candidate->workingCopy()));
            if(expected.isEmpty()||ppttransition::sourceFingerprint(imported)!=expected){
                fail(tr("Bản PPTX nạp vào không trùng bản đã kiểm tra."));return;
            }
        }
        if(!onlyMorphRisk&&!nativePackageEdit){
        QTemporaryDir check;
        std::string saveError;
        if(!check.isValid()||!candidate->saveRecoveryCopy(toPath(check.filePath("roundtrip.pptx")),&saveError,true)){
            fail(tr("Không xác minh được bản lưu: %1").arg(qs(saveError)));return;
        }
        auto reopened=EngineHost::instance().open(check.filePath("roundtrip.pptx"),&error);
        if(!reopened||reopened->partCount()!=candidate->partCount()||
           !ppteffect::equivalent(info,QByteArray::fromStdString(reopened->presentationInfo()),candidate->partCount())){
            reopened.reset();
            fail(tr("Hiệu ứng chưa được engine bảo toàn khi lưu và mở lại."));return;
        }
        reopened.reset();
        }
        if(!candidate->activateView()){
            fail(tr("Không khôi phục được khung nhìn PowerPoint."));return;
        }
        const QString original=tab->pptWorkingOrigin();
        QString name=tab->title();if(name.endsWith(QStringLiteral(" •")))name.chop(2);
        if(name.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive))name.chop(5);
        if(!name.endsWith(tr(" - hiệu ứng")))name+=tr(" - hiệu ứng");
        if(!candidate->setPatchedPresentationOrigin(toPath(original),ss(name))){
            fail(tr("Bản PPTX đã thay đổi trong lúc kiểm tra. Chưa áp dụng."));return;
        }
        candidate->setPart(qBound(0,part,candidate->partCount()-1));
        auto* working=new DocumentTab(std::move(candidate));
        working->setPptWorkingCopy(original);
        working->setZoom(tab->zoom());
        const int index=m_tabs->indexOf(tab);
        if(index<0){delete working;tab->document()->activateView();return;}
        // The signal is synchronous; keep the old sender alive until the
        // action has returned. Only one previous working version is retained.
        discardEffectHistory(tab);
        working->document()->activateView();
        tab->setEffectHistoryPaused(true);
        m_groupChanging=true;
        m_tabs->removeTab(index);
        tab->hide();
        m_groupChanging=false;
        m_effectPrevious.insert(working,tab);
        addTab(working,index);
        working->restorePptWorkspaceFrom(tab);
        if(tab->property("nativeTimingApplying").toBool())tab->clearAppliedNativeTimingDrafts();
        if(tab->property("nativeTextApplying").toBool())tab->clearAppliedNativeTextDrafts();
        statusBar()->showMessage(tr("Đã áp dụng trên tab hiện tại. Quay lại hiệu ứng trước trong ribbon Animation; Ctrl+S để lưu."),8000);
    });
    // Bản sao có lề mới (Word, Windows): mở trong thẻ mới, thẻ cũ giữ nguyên.
    connect(tab, &DocumentTab::openCopyRequested, this, [this](const QString& path, const QString& original, const QString& name) {
        QString err;
        auto doc = EngineHost::instance().open(path, &err);
        if (!doc) {
            QMessageBox::warning(this, tr("Lề trang"),
                tr("Không mở được bản sao có lề mới.\n%1\n\nTài liệu hiện tại và tệp gốc không bị đổi.").arg(err));
            return;
        }
        doc->setRecoveredOrigin(toPath(original), ss(name));
        doc->markModified();
        auto* nt = new DocumentTab(std::move(doc));
        nt->setCopyOrigin(original);
        addTab(nt);
    });
    if(tab->view())connect(tab->view(), &TileView::zoomChanged, this, [this, tab](int z) {
        if (tab == current()) { QSignalBlocker b(m_zoom); m_zoom->setValue(z); m_zoomLabel->setText(QStringLiteral("%1%").arg(z)); }
    });
    selectDocumentTab(idx);
    showDocuments();
    onCurrentTabChanged();
}

int MainWindow::insertDocumentTab(DocumentTab* tab,int position){
    tab->setProperty("documentKind",int(tab->kind()));
    const bool changing=m_groupChanging;
    m_groupChanging=true;
    const int idx=m_tabs->insertTab(position,tab,tab->title());
    m_groupChanging=changing;
    m_tabs->tabBar()->setTabTextColor(idx,kindColor(tab->document()->kind()));
    m_tabs->setTabToolTip(idx,tab->activeFilePath().isEmpty()?tab->title():QDir::toNativeSeparators(tab->activeFilePath()));
    return idx;
}

void MainWindow::discardEffectHistory(DocumentTab* tab){
    if(auto* previous=m_effectPrevious.take(tab)){
        delete previous;
        tab->document()->activateView();
    }
}

void MainWindow::revertPresentationEffect(DocumentTab* tab){
    if(!tab||tab->kind()!=DocKind::Presentation)return;
    auto* previous=m_effectPrevious.value(tab,nullptr);
    if(!previous){statusBar()->showMessage(tr("Không có bản hiệu ứng trước để quay lại."),4000);return;}
    if(QMessageBox::question(this,tr("Quay lại hiệu ứng trước"),
       tr("Khôi phục phiên bản trước lần áp dụng hiệu ứng gần nhất? Các chỉnh sửa sau lần áp dụng đó sẽ bị bỏ. Tệp đã lưu không thay đổi."),
       QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
    const int index=m_tabs->indexOf(tab);
    if(index<0||!previous->document()->activateView())return;
    m_effectPrevious.remove(tab);
    m_groupChanging=true;
    m_tabs->removeTab(index);
    tab->hide();
    delete tab;
    previous->document()->activateView();
    previous->setEffectHistoryPaused(false);
    const int restored=insertDocumentTab(previous,index);
    m_groupChanging=false;
    selectDocumentTab(restored);
    showDocuments();
    statusBar()->showMessage(tr("Đã quay lại phiên bản trước hiệu ứng."),5000);
}

bool MainWindow::closeTab(int index) {
    auto* t = qobject_cast<DocumentTab*>(m_tabs->widget(index));
    if (!t) return true;
    if (!t->maybeClose()) return false;
    const auto group=t->kind();
    discardEffectHistory(t);
    m_groupChanging=true;
    m_tabs->removeTab(index);
    delete t;
    m_groupChanging=false;
    if(m_tabs->count()==0){showHome();return true;}
    int next=-1;
    if(auto* active=current();active&&active->kind()==group)next=m_tabs->currentIndex();
    for(int i=0;next<0&&i<m_tabs->count();++i)
        if(auto* other=qobject_cast<DocumentTab*>(m_tabs->widget(i));other&&other->kind()==group)next=i;
    selectDocumentTab(next>=0?next:0);
    return true;
}

void MainWindow::selectDocumentTab(int index) {
    if (index < 0 || index >= m_tabs->count()) return;
    m_groupChanging = true;
    filterDocumentTabs(m_tabs,index);
    m_groupChanging = false;
    onCurrentTabChanged();
}
void MainWindow::onCurrentTabChanged() {
    if (m_groupChanging) return;
    auto* t = current();
    if (!t) { refreshStatus(); return; }
    filterDocumentTabs(m_tabs,m_tabs->currentIndex());
    if(!t->hasNativePdfReader())t->document()->activateView();
    m_ribbon->setKind(t->kind(), t->readOnly());
    m_ribbon->setDocumentFonts(t->documentFontFamilies());
    m_ribbon->resetStates(t->states());
    QSignalBlocker b(m_zoom);
    m_zoom->setValue(t->zoom());
    m_zoomLabel->setText(QStringLiteral("%1%").arg(t->zoom()));
    refreshStatus();
}

void MainWindow::refreshStatus() {
    auto* t = current();
    const bool docs = m_stack->currentWidget() == m_docArea && t;
    {
        QString k = QStringLiteral("home");
        if (docs) {
            switch (t->document()->kind()) {
            case DocKind::Text: k = QStringLiteral("word"); break;
            case DocKind::Spreadsheet: k = QStringLiteral("excel"); break;
            case DocKind::Presentation: k = QStringLiteral("ppt"); break;
            case DocKind::Drawing: k = QStringLiteral("pdf"); break;
            default: k.clear(); break;
            }
        } else if (m_stack->currentWidget() != m_home) k.clear();
        m_top->setActive(k);
    }
    const QString status=docs ? t->statusText() : (m_stack->currentWidget() == m_donate ? tr("Ủng hộ tự nguyện") : m_stack->currentWidget() == m_templates ? tr("Thư viện mẫu") : m_stack->currentWidget() == m_toolbox ? tr("Công cụ") : m_stack->currentWidget() == m_feedback ? tr("Góp ý") : m_stack->currentWidget()==m_design ? tr("Basic Design") : m_stack->currentWidget()==m_diagram ? tr("Basic Diagram") : m_stack->currentWidget()==m_image ? tr("Basic Image") : m_stack->currentWidget()==m_data ? tr("Basic Data") : tr("Trang chủ"));
    if(m_status->text()!=status)m_status->setText(status);
    m_toolLabel->setVisible(docs);
    m_saveLabel->setVisible(docs);
    if(auto* utility=findChild<QToolButton*>(QStringLiteral("DocumentUtilityFloat")))utility->setVisible(docs);
    if (docs) {
        m_toolLabel->setText(QString::fromUtf8(dung::kindName(t->document()->kind())));
        QString saveText=t->readOnly()&&!t->hasNativePdfReader()?tr("Chỉ đọc"):
            t->modifiedForUi()?tr("<span style='color:#AF791D'>● Chưa lưu</span>"):
            tr("<span style='color:#21866E'>✓ Đã lưu</span>");
        const auto& fl=t->document()->featureLoss();
        if(!t->hasNativePdfReader()&&!fl.empty())saveText+=tr(" · <span style='color:#AF791D'>⚠ Lưu sẽ mất %1 loại thành phần</span>").arg(fl.size());
        const QString tip=t->hasNativePdfReader()||fl.empty()?QString():QString::fromStdString(dung::describeFeatureLoss(fl));
        if(m_saveLabel->textFormat()!=Qt::RichText)m_saveLabel->setTextFormat(Qt::RichText);
        if(m_saveLabel->text()!=saveText)m_saveLabel->setText(saveText);
        if(m_saveLabel->toolTip()!=tip)m_saveLabel->setToolTip(tip);
    }
    if (docs) m_top->setSaveText(t->readOnly()&&!t->hasNativePdfReader() ? tr("● Chỉ đọc") : t->modifiedForUi() ? tr("● Chưa lưu") : tr("● Đã lưu"));
    else m_top->setSaveText(tr("● Lưu trên máy bạn"));
    m_roLabel->setVisible(docs && t->readOnly()&&!t->hasNativePdfReader());
    m_zoom->setVisible(docs&&!t->hasNativePdfReader());
    m_zoomLabel->setVisible(docs&&!t->hasNativePdfReader());
    for(auto* button:findChildren<QToolButton*>(QStringLiteral("StatusZoomButton")))button->setVisible(docs&&!t->hasNativePdfReader());
    QString title = installedBuildLabel();
    if (docs) title = t->title() + QStringLiteral(" — ") + title;
    if(windowTitle()!=title)setWindowTitle(title);
}

void MainWindow::onAppAction(const QString& id) {
    auto* active=m_stack->currentWidget();
    auto* design=active==m_design?m_design:active==m_diagram?m_diagram:nullptr;
    if(design){
        if(id==QLatin1String("save")||id==QLatin1String("saveAs")){design->saveFile(id==QLatin1String("saveAs"));return;}
        if(id==QLatin1String("newWorkbook")){design->newDocument(design->isDiagram());return;}
        if(id==QLatin1String("exportPdf")){design->exportPdf();return;}
    }
    auto* t = current();
    const bool docVisible = t && m_stack->currentWidget() == m_docArea;
    if (id == QLatin1String("toggleRibbon")) {if(docVisible)m_ribbon->toggleCollapsed();}
    else if (id == QLatin1String("palette")) showPalette();
    else if (id == QLatin1String("open")) openDialog();
    else if (id == QLatin1String("newWorkbook")) newDoc(DocKind::Spreadsheet);
    else if (id == QLatin1String("pdfEditCopy")) {
        if(docVisible&&t->hasNativePdfReader()){t->editNativePdf();return;}
        if (!docVisible || t->kind() != DocKind::Drawing || !t->readOnly()) return;
        const QString original = fromPath(t->document()->originalPath());
        if (!original.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive)) return;
        if (QMessageBox::warning(this, tr("Tạo bản sao PDF chỉnh sửa"),
            tr("Nhập PDF thành bản vẽ ODG có thể sửa chữ/hình mà engine nhận diện. "
               "Font, bố cục, biểu mẫu, chữ ký, liên kết và các lớp có thể thay đổi hoặc mất. "
               "Ảnh quét vẫn là ảnh (không tự OCR). PDF gốc không bị sửa. "
               "Sau khi sửa, lưu ODG hoặc xuất PDF tên mới và xem trước để đối chiếu."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        QTemporaryDir tmp;
        if (!tmp.isValid()) { QMessageBox::warning(this, tr("PDF"), tr("Không tạo được thư mục tạm.")); return; }
        const QString path = tmp.filePath(QStringLiteral("editable.odg"));
        const int count = t->document()->partCount();
        const int sourcePage = t->document()->currentPart();
        std::string err;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool saved = t->document()->saveRecoveryCopy(toPath(path), &err);
        QString openError;
        auto copy = saved ? EngineHost::instance().open(path, &openError) : std::unique_ptr<dung::Document>();
        QApplication::restoreOverrideCursor();
        if (!copy || copy->kind() != DocKind::Drawing || copy->readOnly() || count < 1 || copy->partCount() != count) {
            QMessageBox::warning(this, tr("PDF"), tr("Không tạo được bản sao chỉnh sửa có cùng số trang. %1").arg(saved ? openError : qs(err)));
            return;
        }
        copy->setPart(qBound(0,sourcePage,count-1));
        copy->setRecoveredOrigin(toPath(original), QFileInfo(original).completeBaseName().append(tr(" - chỉnh sửa.odg")).toStdString());
        auto* tab = new DocumentTab(std::move(copy));
        tab->setCopyOrigin(original);
        addTab(tab);
    }
    else if (id.startsWith(QLatin1String("pdfTools:"))) {
        // Công cụ PDF (app/src/pdf/): dùng tệp PDF đang mở nếu có, nếu không thì người dùng tự chọn tệp.
        static const QHash<QString, PdfToolsDialog::Tab> tabs{
            {QStringLiteral("merge"), PdfToolsDialog::Merge}, {QStringLiteral("split"), PdfToolsDialog::Split},
            {QStringLiteral("rotate"), PdfToolsDialog::Rotate}, {QStringLiteral("compress"), PdfToolsDialog::Compress},
            {QStringLiteral("info"), PdfToolsDialog::Info},
            {QStringLiteral("number"), PdfToolsDialog::Number}, {QStringLiteral("stamp"), PdfToolsDialog::Stamp},
            {QStringLiteral("images"), PdfToolsDialog::Images}, {QStringLiteral("blank"), PdfToolsDialog::Blank},
            {QStringLiteral("reorder"), PdfToolsDialog::Reorder}, {QStringLiteral("ocr"), PdfToolsDialog::Ocr}, {QStringLiteral("search"), PdfToolsDialog::Search}};
        QString path;
        if(docVisible&&t->hasNativePdfReader()){
            if(id==QLatin1String("pdfTools:search")){t->findPdfText();return;}
            if(t->modifiedForUi()){
                QMessageBox::information(this,tr("PDF đang chỉnh sửa"),tr("Hãy lưu PDF trong tab trước khi dùng công cụ xử lý cả tệp."));return;
            }
            path=t->activeFilePath();
        }else if (docVisible && t->kind() == DocKind::Drawing && !t->document()->isNew()) {
            const QString p = fromPath(t->document()->originalPath());
            if (p.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive)) path = p;
        }
        PdfToolsDialog::run(this, tabs.value(id.mid(9), PdfToolsDialog::Merge), path);
    }
    else if (id.startsWith(QLatin1String("tableTools:"))) {
        // Tiện ích bảng (app/src/tableutil/): làm việc trên CSV, luôn ra bản sao. Dùng tệp CSV đang mở nếu có.
        const QString k = id.mid(11);
        const auto tab = k == QLatin1String("clean") ? TableToolsDialog::Clean : k == QLatin1String("compare") ? TableToolsDialog::Compare : TableToolsDialog::Dedup;
        QString path;
        if (docVisible && t->document() && !t->document()->isNew()) {
            const QString p = QString::fromStdU16String(t->document()->originalPath().u16string());
            if (p.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive)) path = p;
        }
        TableToolsDialog::run(this, tab, path);
    }
    else if (!docVisible) return;
    else if (id == QLatin1String("ppt.revertEffect")) revertPresentationEffect(t);
    else if (handlePptAction(t, id)) {}
    else if (id == QLatin1String("pdfPrev")) t->stepPart(-1);
    else if (id == QLatin1String("pdfNext")) t->stepPart(1);
    else if (id == QLatin1String("xl:formulaAssistant")) t->showExcelTools(0);
    else if (id == QLatin1String("xl:rangeTools")) t->showExcelTools(1);
    else if (id.startsWith(QLatin1String("xl:"))) t->excelAction(id); // khối Excel: app/src/excel/
    else if (id == QLatin1String("save")) t->save();
    else if (id == QLatin1String("saveAs")) t->saveAs();
    else if (id == QLatin1String("exportPdf")) t->exportPdf();
    else if (id == QLatin1String("print")) t->printDocument();
    else if (id == QLatin1String("close")) closeTab(m_tabs->currentIndex());
    else if (id == QLatin1String("copy")) t->copy();
    else if (id == QLatin1String("cut")) t->cut();
    else if (id == QLatin1String("paste")) t->paste();
    else if (id == QLatin1String("pasteText")) t->paste(true);
    else if (id == QLatin1String("zoomIn")) t->stepZoom(1);
    else if (id == QLatin1String("zoomOut")) t->stepZoom(-1);
    else if (id == QLatin1String("zoom100")) t->setZoom(100);
    else if (dung::word::handleAction(id, t, this)) {}
}

QStringList MainWindow::recent() const { return QSettings().value(QStringLiteral("recent")).toStringList(); }

void MainWindow::addRecent(const QString& path) {
    QStringList r = recent();
    r.removeAll(path);
    r.prepend(path);
    while (r.size() > 15) r.removeLast();
    QSettings().setValue(QStringLiteral("recent"), r);
}

void MainWindow::showAbout() {
    QMessageBox::about(this, tr("Giới thiệu Dũng Office"),
        tr("<h3>Dũng Office %1</h3>"
           "<p>Bộ ứng dụng văn phòng miễn phí, ngoại tuyến, không cần tài khoản. Cập nhật miễn phí trọn đời.</p>"
           "<p><b>Nguyên tắc dữ liệu:</b> tệp gốc không bao giờ bị ghi đè mặc định; mọi thay đổi được lưu "
           "vào tệp mới (Lưu thành). Định dạng chưa bảo toàn được sẽ mở ở chế độ chỉ đọc.</p>"
           "<p>Xử lý tài liệu dựa trên các module của LibreOffice (MPL-2.0) qua LibreOfficeKit.<br>%2<br>"
           "Runtime: %3</p>"
           "<p>Dũng Office không liên kết với The Document Foundation. LibreOffice là nhãn hiệu của "
           "The Document Foundation.</p>")
            .arg(QStringLiteral(DUNG_VERSION), EngineHost::instance().versionText().toHtmlEscaped(),
                 QDir::toNativeSeparators(EngineHost::instance().runtimeDir()).toHtmlEscaped()));
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if(m_image&&!m_image->confirmDiscard()){e->ignore();showImage();return;}
    for(auto* page:{m_design,m_diagram})if(page&&!page->confirmDiscard()){
        e->ignore();m_stack->setCurrentWidget(page);refreshStatus();return;
    }
    if (!m_side->flush()) {
        e->ignore();
        showWork(0);
        QMessageBox::warning(this,tr("Dũng Office"),tr("Chưa thể đóng ứng dụng: dữ liệu công việc chưa lưu được. Kiểm tra thư mục dữ liệu và thử Lưu ngay."));
        return;
    }
    while (m_tabs->count() > 0) {
        selectDocumentTab(0);
        showDocuments();
        if (!closeTab(0)) { e->ignore(); return; }
    }
    if (m_floatMenu) m_floatMenu->hide();
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile()) files << u.toLocalFile();
    openFiles(files);
}


// ---------------------------------------------------------------- chụp giao diện (kiểm thử)
#include "shell/ShellIcons.h"
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QPixmap>
#include <QTextStream>

int MainWindow::checkFloatLifecycle(const QString& dir) {
    if (!QDir().mkpath(dir)) return 1;
    QFile logFile(QDir(dir).filePath(QStringLiteral("floatmenu-check.log")));
    if (!logFile.open(QIODevice::WriteOnly|QIODevice::Text)) return 1;
    QTextStream log(&logFile);
    int failures=0;
    auto check=[&](bool ok,const QString& description) {
        log << (ok ? "PASS " : "FAIL ") << description << '\n'; log.flush();
        if(!ok)++failures;
    };
    auto waitFor=[&](const std::function<bool()>& pred) {
        QElapsedTimer elapsed; elapsed.start();
        while(!pred() && elapsed.elapsed()<2000) {
            QEventLoop loop; QTimer::singleShot(20,&loop,&QEventLoop::quit); loop.exec();
        }
        return pred();
    };
    auto visible=[&]{return m_floatMenu && m_floatMenu->isVisible();};
    showNormal();
    QApplication::processEvents();
    showMinimized();
    check(waitFor([&]{return isMinimized()&&visible();}),QStringLiteral("Minimize displays independent tool window"));
    if(m_floatMenu) {
        check(m_floatMenu->isWindow() && m_floatMenu->windowFlags().testFlag(Qt::Tool) &&
              m_floatMenu->windowFlags().testFlag(Qt::WindowStaysOnTopHint) &&
              !m_floatMenu->testAttribute(Qt::WA_QuitOnClose),QStringLiteral("Window flags and quit policy"));
        const QStringList marks{QStringLiteral("W"),QStringLiteral("X"),QStringLiteral("P"),QStringLiteral("PDF")};
        int priorBottom=-1;
        for(const auto& mark:marks) {
            auto* button=m_floatMenu->findChild<QAbstractButton*>(QStringLiteral("FloatShortcut-")+mark);
            check(button && button->isVisible() && button->geometry().top()>priorBottom &&
                  !button->accessibleName().isEmpty(),QStringLiteral("Vertical shortcut ")+mark);
            if(button)priorBottom=button->geometry().bottom();
        }
        auto* screen=m_floatMenu->screen();
        check(screen && screen->availableGeometry().contains(m_floatMenu->geometry()),QStringLiteral("Menu within available screen"));
        check(m_floatMenu->grab().save(QDir(dir).filePath(QStringLiteral("floatmenu.png"))),QStringLiteral("Capture rendered FloatMenu"));
        auto* hide=m_floatMenu->findChild<QPushButton*>(QStringLiteral("FloatMenuHide"));
        check(hide!=nullptr,QStringLiteral("Hide button exists"));
        if(hide)hide->click();
        check(waitFor([&]{return isMinimized()&&!visible()&&m_floatSuppressed;}),QStringLiteral("Hide keeps application minimized"));
        showFloatMenu();
        check(!visible(),QStringLiteral("Suppressed menu does not reopen"));
    }
    showNormal();
    check(waitFor([&]{return !isMinimized()&&!visible();}),QStringLiteral("Taskbar restore hides FloatMenu"));
    showMinimized();
    check(waitFor([&]{return isMinimized()&&visible()&&!m_floatSuppressed;}),QStringLiteral("Next minimize reopens menu"));
    showNormal();
    check(waitFor([&]{return !isMinimized()&&!visible();}),QStringLiteral("Second restore hides menu"));
    showMaximized();
    QApplication::processEvents();
    showMinimized();
    check(waitFor([&]{return isMinimized()&&visible()&&m_restoreMaximized;}),QStringLiteral("Remember maximized state"));
    showNormal();
    if(m_floatMenu)m_floatMenu->hide();
    log << "Failures: " << failures << '\n';
    return failures;
}

int MainWindow::capturePptWorkspace(const QString& file,const QString& dir) {
    if(!QDir().mkpath(dir))return 5;
    QFile out(dir+QStringLiteral("/ppt-workspace-check.log"));
    if(!out.open(QIODevice::WriteOnly|QIODevice::Text))return 5;
    QTextStream log(&out);
    int failures=0;
    auto check=[&](bool ok,const QString& label){log<<(ok?"PASS ":"FAIL ")<<label<<"\n";log.flush();if(!ok)++failures;};
    auto pump=[](int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();};
    QString error;
    auto doc=EngineHost::instance().open(file,&error);
    if(!doc){check(false,QStringLiteral("open PPTX: ")+error);return 5;}
    resize(1366,768);show();
    addTab(new DocumentTab(std::move(doc)));
    pump(800);
    auto* tab=current();
    if(!tab||tab->kind()!=dung::DocKind::Presentation){check(false,QStringLiteral("active presentation"));return 5;}
    // Exercise the actual navigator with an immutable import. A slide's
    // rendered icon must survive navigation, not be rebuilt on every visit.
    if(!tab->document()->isNew()&&tab->document()->importSnapshotCurrent()&&tab->document()->partCount()>1){
        auto* navigator=tab->findChild<QWidget*>(QStringLiteral("PptSlideNavigator"));
        auto* slides=navigator?navigator->findChild<QListWidget*>():nullptr;
        if(slides){
            const int first=tab->document()->currentPart();
            auto* item=slides->item(first);
            for(int attempt=0;item&&item->icon().isNull()&&attempt<32;++attempt)pump(250);
            if(item&&!item->icon().isNull()){
                const auto key=item->icon().cacheKey();
                const int next=first==0?1:0;
                slides->setCurrentRow(next);pump(500);
                slides->setCurrentRow(first);pump(1800);
                auto* returned=slides->item(first);
                check(tab->document()->currentPart()==first&&returned&&returned->icon().cacheKey()==key,
                      QStringLiteral("immutable PPTX thumbnail survives round-trip navigation"));
            }else check(false,QStringLiteral("initial PPTX thumbnail available"));
        }else check(false,QStringLiteral("slide navigator available"));
    }
    auto* host=tab->findChild<QWidget*>(QStringLiteral("PptInspector"));
    auto* library=tab->findChild<QWidget*>(QStringLiteral("PptSlideLibrary"));
    auto* category=tab->findChild<QComboBox*>(QStringLiteral("PptIntentCategory"));
    auto* follow=tab->findChild<QCheckBox*>(QStringLiteral("PptIntentFollowSelection"));
    auto* more=tab->findChild<QPushButton*>(QStringLiteral("PptIntentMoreTasks"));
    auto* ribbonTabs=m_ribbon->findChild<QTabBar*>(QStringLiteral("RibbonTabs"));
    auto* pane=tab->findChild<QWidget*>(QStringLiteral("PptAnimationPane"));
    auto* inventory=tab->findChild<QListWidget*>(QStringLiteral("PptAnimationInventory"));
    if(!host||!library||!category||!follow||!more||!ribbonTabs||!pane||!inventory){check(false,QStringLiteral("PPT UI widgets"));return 5;}
    auto shot=[&](const QString& name){check(grab().save(dir+QLatin1Char('/')+name+QStringLiteral(".png")),name+QStringLiteral(" screenshot"));};
    if(qEnvironmentVariableIsSet("DUNG_PPT_NATIVE_UI_TEST")){
        const auto fingerprint=ppttransition::sourceFingerprint(file);
        tab->showAnimationPane(true);
        auto* delay=pane->findChild<QDoubleSpinBox*>(QStringLiteral("PptNativeDelay"));
        auto* duration=pane->findChild<QDoubleSpinBox*>(QStringLiteral("PptNativeDuration"));
        auto* apply=pane->findChild<QPushButton*>(QStringLiteral("PptNativeTimingApply"));
        if(!delay||!duration||!apply||fingerprint.size()!=32){
            check(false,QStringLiteral("native sidebar controls and source fingerprint"));return 5;
        }
        auto selectSlide=[&](int part){
            tab->document()->setPart(part);
            tab->showAnimationPane(false);tab->showAnimationPane(true);
            for(int i=0;i<30;++i){
                pump(150);
                auto* item=inventory->currentItem();
                if(pane->property("nativeAutomaticTimeline").toBool()&&item&&
                   item->data(Qt::UserRole).toUInt()&&item->data(Qt::UserRole+1).toInt()==part&&duration->isVisible())return true;
            }
            return false;
        };
        // Synthetic fixture and reference deck both have native effects on slides 2 and 3.
        if(!selectSlide(1)){check(false,QStringLiteral("slide 2 native timeline"));return 5;}
        const auto shape1=inventory->currentItem()->data(Qt::UserRole).toUInt();
        const int value1=qRound(duration->value()*1000)+100;
        duration->setValue(value1/1000.0);
        check(apply->isEnabled()&&tab->hasPendingNativeTimingDrafts(),QStringLiteral("stage first slide"));
        auto verifyTimelineDraft=[&](int expected){
            auto* row=inventory->itemWidget(inventory->currentItem());
            return row&&row->property("nativePreviewDraft").toBool()&&
                row->property("nativePreviewDuration").toInt()==expected&&
                row->property("nativePreviewScale").toInt()>=
                    row->property("nativePreviewStart").toInt()+expected;
        };
        check(verifyTimelineDraft(value1),QStringLiteral("timeline previews staged duration"));
        if(!selectSlide(2)){check(false,QStringLiteral("slide 3 native timeline"));return 5;}
        const auto shape2=inventory->currentItem()->data(Qt::UserRole).toUInt();
        const int value2=qRound(duration->value()*1000)+200;
        duration->setValue(value2/1000.0);
        if(!selectSlide(1)){check(false,QStringLiteral("return to slide 2"));return 5;}
        check(qRound(duration->value()*1000)==value1&&apply->isEnabled(),QStringLiteral("draft survives slide navigation"));
        check(verifyTimelineDraft(value1),QStringLiteral("timeline preview survives slide navigation"));
        shot(QStringLiteral("ppt-native-timing-drafts"));
        if(failures)return 5;
        QPointer<DocumentTab> previous(tab);
        apply->click();pump(600);
        auto* updated=current();
        if(!updated||updated==previous.data()||updated->hasPendingNativeTimingDrafts()||
           !updated->document()->canSaveImportedPptx()){
            check(false,QStringLiteral("apply replaces verified working tab"));return 5;
        }
        check(updated->document()->currentPart()==1&&updated->animationPaneOpen(),QStringLiteral("keep slide and sidebar"));
        auto source=QString::fromStdString(dung::toUtf8(updated->document()->workingCopy()));
        QString why;ft::ZipReader zip;
        const auto entries=ppttransition::slideEntries(source,&why);
        if(entries.size()!=11||!zip.open(source,&why)){check(false,QStringLiteral("read patched package"));return 5;}
        for(int part:{1,2}){
            QByteArray xml;QVector<slideshow::PptxEntrance> effects;
            const auto* entry=zip.find(entries[part]);
            bool found=false;
            if(entry&&zip.read(*entry,&xml,&why,32LL*1024*1024)&&slideshow::pptxAutomaticEntrances(xml,&effects)){
                for(const auto& effect:effects)if(effect.shapeId==(part==1?shape1:shape2)&&
                    effect.plan.durationMs==(part==1?value1:value2))found=true;
            }
            check(found,QStringLiteral("native timing actually updated slide %1").arg(part+1));
        }
        shot(QStringLiteral("ppt-native-timing-applied"));
        if(failures)return 5;
        // Browse actual slide text runs through the same user-facing action.
        // This avoids fabricated selection rectangles and also works when
        // artwork overlaps or text is hard to click.
        int textPart=-1;
        QByteArray textXml;
        QList<ppttransition::NativeTextRun> expectedRuns;
        for(int part=0;part<entries.size();++part){
            QByteArray xml;QList<ppttransition::NativeTextRun> runs;
            const auto* entry=zip.find(entries[part]);
            if(!entry||!zip.read(*entry,&xml,&why,32LL*1024*1024)||
               !ppttransition::nativeTextRuns(xml,&runs).ok||runs.size()<2)continue;
            int count=0;
            for(const auto& run:runs)
                if(run.text.size()<65535&&!run.text.contains(QLatin1Char('\n'))&&!run.text.contains(QLatin1Char('\r')))++count;
            if(count>=2){textPart=part;textXml=xml;expectedRuns=runs;break;}
        }
        if(textPart<0){check(false,QStringLiteral("two editable native text runs"));return 5;}
        updated->document()->setPart(textPart);pump(350);
        auto visibleAction=[&](const QString& id)->QToolButton*{
            for(auto* button:updated->findChildren<QToolButton*>(QStringLiteral("PptLibraryCard")))
                if(button->isVisible()&&button->property("intentId").toString()==id)return button;
            return nullptr;
        };
        updated->showPptIntent(4);pump(100);
        check(visibleAction(QStringLiteral("ppt.nativeGeometryEdit"))&&visibleAction(QStringLiteral("ppt.alignObjects"))&&
              visibleAction(QStringLiteral("ppt.layerUp"))&&visibleAction(QStringLiteral("ppt.layerDown")),
              QStringLiteral("native image context exposes four safe geometry and layer actions"));
        shot(QStringLiteral("ppt-native-image-context"));
        updated->showPptIntent(2);pump(100);
        check(visibleAction(QStringLiteral("ppt.previewMorph"))&&visibleAction(QStringLiteral("ppt.transitionEffect.11")),
              QStringLiteral("native transition context exposes direct Morph preview"));
        updated->showPptIntent(3);pump(100);
        auto* textAction=visibleAction(QStringLiteral("ppt.nativeTextEdit"));
        check(textAction&&visibleAction(QStringLiteral("ppt.nativeTextBatchEdit")),
              QStringLiteral("native text context exposes inline edit and batch replace"));
        if(failures||updated->document()->currentPart()!=textPart||!textAction)return 5;
        textAction->click();
        pump(200);
        auto* textBox=updated->findChild<QWidget*>(QStringLiteral("PptInlineNativeText"));
        auto* textRuns=updated->findChild<QComboBox*>(QStringLiteral("PptInlineNativeTextRuns"));
        auto* textEdit=updated->findChild<QLineEdit*>(QStringLiteral("PptInlineNativeTextValue"));
        auto* textApply=updated->findChild<QPushButton*>(QStringLiteral("PptInlineNativeTextApply"));
        if(!textBox||!textBox->isVisible()||!textRuns||!textEdit||!textApply||textRuns->count()<2){
            check(false,QStringLiteral("visible native text browser controls"));return 5;
        }
        QList<ppttransition::NativeTextEdit> textEdits;
        QList<int> rows;
        for(int row=0;row<textRuns->count()&&rows.size()<2;++row){
            const int index=textRuns->itemData(row,Qt::UserRole).toInt();
            if(index<0||index>=expectedRuns.size())continue;
            const auto original=expectedRuns[index].text;
            if(original.size()>=65535||original.contains(QLatin1Char('\n'))||original.contains(QLatin1Char('\r')))continue;
            textRuns->setCurrentIndex(row);textEdit->setFocus();textEdit->end(false);
            const auto suffix=rows.isEmpty()?QStringLiteral("X"):QStringLiteral("Y");
            QKeyEvent press(QEvent::KeyPress,rows.isEmpty()?Qt::Key_X:Qt::Key_Y,Qt::NoModifier,suffix);
            QApplication::sendEvent(textEdit,&press);
            if(textEdit->text()!=original+suffix){
                check(false,QStringLiteral("edit actual text field"));return 5;
            }
            rows.append(row);textEdits.append({index,expectedRuns[index],original+suffix});
        }
        if(rows.size()!=2){check(false,QStringLiteral("stage two text runs"));return 5;}
        textRuns->setCurrentIndex(rows.first());
        check(textApply->isEnabled()&&updated->hasPendingNativeTextDrafts()&&
              textEdit->text()==textEdits.first().replacement,QStringLiteral("retain two text drafts across row changes"));
        if(failures)return 5;
        QByteArray expectedXml;
        if(!ppttransition::patchNativeTextBatch(textXml,textEdits,&expectedXml).ok)return 5;
        shot(QStringLiteral("ppt-native-text-drafts"));
        QPointer<DocumentTab> beforeText(updated);
        textApply->click();pump(600);
        updated=current();
        if(!updated||updated==beforeText.data()||updated->hasPendingNativeTextDrafts()||
           !updated->document()->canSaveImportedPptx()){
            check(false,QStringLiteral("apply actual text draft batch"));return 5;
        }
        source=QString::fromStdString(dung::toUtf8(updated->document()->workingCopy()));
        ft::ZipReader textZip;QByteArray actualXml;
        const auto textEntries=ppttransition::slideEntries(source,&why);
        bool textOk=textEntries==entries&&textZip.open(source,&why);
        if(textOk){
            const auto* entry=textZip.find(textEntries[textPart]);
            textOk=entry&&textZip.read(*entry,&actualXml,&why,32LL*1024*1024)&&actualXml==expectedXml;
            for(int part=0;textOk&&part<entries.size();++part){
                if(part==textPart)continue;
                QByteArray oldXml,newXml;
                const auto* old=zip.find(entries[part]);const auto* now=textZip.find(textEntries[part]);
                textOk=old&&now&&zip.read(*old,&oldXml,&why,32LL*1024*1024)&&
                    textZip.read(*now,&newXml,&why,32LL*1024*1024)&&oldXml==newXml;
            }
        }
        check(textOk,QStringLiteral("text edits exact; unrelated slides and native timing preserved"));
        shot(QStringLiteral("ppt-native-text-applied"));
        // Exercise the actual working document's save path. Use a disposable
        // output, never the user's original or existing report file.
        QTemporaryDir savedDir;
        if(!savedDir.isValid()){check(false,QStringLiteral("temporary save directory"));return 5;}
        const auto saved=savedDir.filePath(QStringLiteral("ui-edited.pptx"));
        const auto patchedHash=ppttransition::sourceFingerprint(source);
        dung::SaveOptions options;options.requireVerbatimPptx=true;
        const auto result=updated->document()->saveAs(toPath(saved),options);
        const bool savedOk=result.ok&&patchedHash.size()==32&&
            ppttransition::sourceFingerprint(saved)==patchedHash&&!updated->document()->modified();
        check(savedOk,QStringLiteral("save actual UI-edited PPTX without export loss"));
        if(savedOk){
            QString reopenError;
            auto reopened=EngineHost::instance().open(saved,&reopenError);
            const bool reopenOk=reopened&&reopened->partCount()==11&&reopened->canSaveImportedPptx()&&
                ppttransition::sourceFingerprint(QString::fromStdString(dung::toUtf8(reopened->workingCopy())))==patchedHash;
            check(reopenOk,QStringLiteral("reopen exact UI-edited PPTX"));
            reopened.reset();
            updated->document()->activateView();
        }
        check(ppttransition::sourceFingerprint(file)==fingerprint,QStringLiteral("original file unchanged"));
        return failures?5:0;
    }
    check(host->isVisible()&&library->isVisible()&&follow->isChecked(),QStringLiteral("assistant visible by default"));
    shot(QStringLiteral("ppt-assistant-default"));
    follow->setChecked(false);
    auto visibleCards=[&](){int n=0;for(auto* button:library->findChildren<QToolButton*>(QStringLiteral("PptLibraryCard")))if(button->isVisible())++n;return n;};
    for(int group:{3,4,5,7,9}){
        category->setCurrentIndex(group);pump(80);
        check(visibleCards()==4&&more->isVisible(),QStringLiteral("four contextual suggestions group %1").arg(group));
        more->click();pump(80);check(visibleCards()>4,QStringLiteral("expanded catalog group %1").arg(group));
        more->click();pump(80);check(visibleCards()==4,QStringLiteral("collapsed catalog group %1").arg(group));
        shot(QStringLiteral("ppt-context-%1").arg(group));
    }
    // A global search should not repeat the same action merely because it
    // is listed under both Image and Shape. Clearing restores the prior group.
    auto* intentSearch=tab->findChild<QLineEdit*>(QStringLiteral("PptIntentSearch"));
    check(intentSearch!=nullptr,QStringLiteral("contextual search available"));
    if(intentSearch){
        category->setCurrentIndex(4);pump(80);
        intentSearch->setText(QStringLiteral("resize"));pump(80);
        if(more->isVisible()&&!more->isChecked()){more->click();pump(80);}
        QStringList ids;
        bool unique=true;
        for(auto* card:library->findChildren<QToolButton*>(QStringLiteral("PptLibraryCard"))){
            if(!card->isVisible())continue;
            const auto id=card->property("intentId").toString();
            if(ids.contains(id))unique=false;
            ids.append(id);
        }
        check(unique&&ids.contains(QStringLiteral("ppt.resizeObject")),
              QStringLiteral("global inspector search deduplicates shared resize command"));
        intentSearch->clear();pump(80);
        check(category->currentIndex()==4&&visibleCards()==4,
              QStringLiteral("clearing inspector search restores compact object group"));
    }
    auto clickRibbon=[&](const QString& name){
        for(int i=0;i<ribbonTabs->count();++i)if(ribbonTabs->tabText(i)==name){
            ribbonTabs->setCurrentIndex(i);
            return QMetaObject::invokeMethod(ribbonTabs,"tabBarClicked",Qt::DirectConnection,Q_ARG(int,i));
        }return false;
    };
    check(clickRibbon(tr("Animation")),QStringLiteral("Animation ribbon tab"));
    for(int i=0;i<20&&inventory->count()==0;++i)pump(250);
    check(host->isVisible()&&pane->isVisible()&&!library->isVisible(),QStringLiteral("visible Animation dock"));
    check(inventory->count()>0,QStringLiteral("real animation timeline inventory"));
    shot(QStringLiteral("ppt-animation-timeline"));
    check(clickRibbon(tr("Transition")),QStringLiteral("Transition ribbon tab"));pump(150);
    check(library->isVisible()&&!pane->isVisible()&&category->currentIndex()==2,QStringLiteral("Transition assistant visible"));
    shot(QStringLiteral("ppt-transition"));
    return failures?5:0;
}

int MainWindow::captureCreativeWorkspace(const QString& dir){
    if(!QDir().mkpath(dir))return 1;
    QFile report(QDir(dir).filePath("creative-integration.log"));
    if(!report.open(QIODevice::WriteOnly|QIODevice::Text))return 1;
    QTextStream log(&report);int errors=0;
    auto check=[&](bool ok,const QString& msg){log<<(ok?"PASS ":"FAIL ")<<msg<<'\n';log.flush();if(!ok)++errors;};
    resize(1366,768);show();showHome();QApplication::processEvents();
    auto* initial=m_stack->currentWidget();
    for(int i=0;i<4;++i){
        auto* page=ensureCreativePage(i);
        check(page&&page==ensureCreativePage(i)&&m_stack->currentWidget()==initial,
              QStringLiteral("Warmup creates and reuses page %1 without changing current view").arg(i));
        if(page)log<<"creationMs "<<i<<" "<<page->property("creationMs").toLongLong()<<'\n';
    }
    check(m_design&&m_diagram&&m_image&&m_data,"All four workspaces are available");
    if(errors)return 1;
    check(m_design->useTemplate("banner")&&m_diagram->useTemplate("flow"),"Populate independent editable templates");
    dung::data::Table sample;QString reason;
    if(dung::data::parseCsv(QStringLiteral("Kênh,Doanh thu\nOnline,120\nCửa hàng,80\nOnline,100"),',',&sample,&reason))
        m_data->setTable(std::move(sample),QStringLiteral("QA sample"));
    QImage photo(400,240,QImage::Format_RGB32);photo.fill(QColor("#287C92"));
    const auto photoFile=QDir(dir).filePath("fixture.png");
    check(photo.save(photoFile)&&m_image->openFile(photoFile),"Image workspace opens synthetic source");
    const QStringList names{"design","diagram","image","data"};
    QWidget* pages[]={m_design,m_diagram,m_image,m_data};
    for(int i=0;i<4;++i){
        QElapsedTimer elapsed;elapsed.start();runCommand(names[i]);QApplication::processEvents();
        log<<"switchMs "<<names[i]<<" "<<elapsed.elapsed()<<'\n';
        check(m_stack->currentWidget()==pages[i]&&pages[i]->isVisible(),"Navigate "+names[i]);
        check(grab().save(QDir(dir).filePath(names[i]+".png")),"Capture "+names[i]);
    }
    runCommand("design");QApplication::processEvents();
    check(m_stack->currentWidget()==m_design&&m_design->isVisible()&&!m_diagram->isVisible(),"Switch back retains original Design page");
    check(m_design->findChild<QGraphicsView*>()->scene()->items().size()==dung::design::makeTemplate("banner").nodes.size()+1,
          "Original Design content retained");
    check(m_data->summary().ok&&m_data->summary().sum==300,"Data state retained across navigation");
    for(auto* page:{m_design,m_diagram}){auto* send=page->findChild<QPushButton*>("DesignSendOffice");check(send&&send->isEnabled()&&!page->renderForOffice().isNull(),"Design-to-Office image route ready");}
    auto* photoSend=m_image->findChild<QPushButton*>("ImageSendOffice");check(photoSend&&photoSend->isEnabled()&&m_image->renderForOffice().size()==photo.size(),"Image-to-Office route ready");
    auto* dataSend=m_data->findChild<QPushButton*>("DataSendOffice");check(dataSend&&dataSend->isEnabled()&&!m_data->renderForOffice().isNull(),"Dashboard-to-Office route ready");
    return errors?1:0;
}

int MainWindow::captureFocusedWorkspace(const QStringList& fixtures,const QString& dir){
    if(fixtures.size()!=4||!QDir().mkpath(dir))return 7;
    QFile report(QDir(dir).filePath(QStringLiteral("focused-workspace.log")));
    if(!report.open(QIODevice::WriteOnly|QIODevice::Text))return 7;
    QTextStream log(&report);
    int failures=0;
    auto check=[&](bool ok,const QString& label){
        log<<(ok?"PASS ":"FAIL ")<<label<<'\n';log.flush();if(!ok)++failures;
    };
    auto pump=[](int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();};
    auto digest=[](const QString& path){
        QFile file(path);QCryptographicHash hash(QCryptographicHash::Sha256);
        return file.open(QIODevice::ReadOnly)&&hash.addData(&file)?hash.result():QByteArray{};
    };
    const QList<DocKind> kinds{DocKind::Text,DocKind::Spreadsheet,DocKind::Presentation,DocKind::Drawing};
    const QStringList names{"word","excel","ppt","pdf"};
    const QStringList handles{"WordPanelHandle","ExcelPanelHandle","PptFormatPanelHandle","PdfContextToggle"};
    const QStringList panels{"WordAssistant","ExcelContextSuggestions","PptFormatPanel","PdfContextSidebar"};
    const QList<QStringList> expected{
        {"word:replace","word:vnSyllable","word:count","save"},
        {"xl:formulaAssistant","xl:rangeTools","exportPdf","save"},
        {"ppt.showHere","exportPdf","palette","save"},
        {"pdfTools:search","pdfTools:ocr","pdfEditCopy","save"}
    };
    if(!EngineHost::instance().start()){check(false,QStringLiteral("engine startup"));return 7;}
    resize(1366,768);show();pump(250);
    auto* globalOpen=findChild<QPushButton*>(QStringLiteral("GlobalOpenFile"));
    check(globalOpen&&globalOpen->isVisible(),QStringLiteral("Global Open visible without document menu"));
    showDonate();pump(80);
    auto* donation=findChild<QLabel*>(QStringLiteral("DonationIntro"));
    check(donation&&donation->openExternalLinks()&&donation->text().contains("https://sviet.id.vn")&&donation->text().contains("https://trend.id.vn"),QStringLiteral("Donation external links"));
    showTemplates();pump(80);
    auto* libraryPicker=m_templates->findChild<QComboBox*>(QStringLiteral("TemplateLibraryPicker"));
    check(libraryPicker&&libraryPicker->count()==2&&libraryPicker->findData(QStringLiteral("mau-nhap-misa-amis"))<0,QStringLiteral("MISA hidden; general and KiotViet library available"));
    const auto bundledKiotViet=QDir(QCoreApplication::applicationDirPath()).filePath("templates/mau-nhap-kiotviet");
    if(QFileInfo(bundledKiotViet).isDir()){
        const auto lib=tpl::installed(QStringLiteral("mau-nhap-kiotviet"));
        const auto entries=tpl::entries(lib);
        bool allVerified=entries.size()==10;
        for(const auto& item:entries)allVerified=allVerified&&!tpl::listedTemplatePath(lib,item.relPath).isEmpty();
        check(allVerified,QStringLiteral("Ten bundled KiotViet templates seeded and verified"));
        auto* connection=createTemplateExportWidget(this);
        auto* catalog=connection->findChild<QListWidget*>(QStringLiteral("KiotVietTemplateCatalog"));
        check(catalog&&catalog->count()==10,QStringLiteral("KiotViet connection catalog has ten files"));
        delete connection;
    }
    showHome();pump(80);
    for(int i=0;i<3;++i){auto* open=findChild<QPushButton*>(QStringLiteral("HomeOpenFile%1").arg(i));check(open&&open->isVisible(),QStringLiteral("Home file-open button %1").arg(i));}
    // Every registered built-in must be reachable through its real card, not just a mock factory.
    showToolbox();pump(100);
    const auto registered=toolbox::tools();
    const bool wasPinned=toolbox::isPinned(QStringLiteral("dong_ho"));
    toolbox::setPinned(QStringLiteral("dong_ho"),true);
    m_toolbox->reload();pump(150);
    int timerCards=0;
    for(auto* card:m_toolbox->findChildren<QWidget*>(QStringLiteral("ToolCard")))
        if(card->property("toolId").toString()==QLatin1String("dong_ho"))++timerCards;
    check(timerCards==1,QStringLiteral("Pinned tool appears exactly once"));
    toolbox::setPinned(QStringLiteral("dong_ho"),wasPinned);
    m_toolbox->reload();pump(150);
    auto* toolboxSearch=m_toolbox->findChild<QLineEdit*>(QStringLiteral("ToolboxSearch"));
    if(toolboxSearch){
        toolboxSearch->setText(QStringLiteral("chup man hinh"));pump(100);
        check(m_toolbox->property("toolboxResultCount").toInt()>=1,QStringLiteral("Toolbox accent-insensitive search"));
        toolboxSearch->setText(QStringLiteral("zzzz_not_a_tool_zzzz"));pump(100);
        check(m_toolbox->property("toolboxResultCount").toInt()==0,QStringLiteral("Toolbox no-match state"));
        toolboxSearch->clear();pump(100);
    }else check(false,QStringLiteral("Toolbox search control"));
    const auto originalSize=size();
    resize(1100,700);pump(250);
    const int narrowColumns=m_toolbox->property("toolboxColumns").toInt();
    resize(1500,800);pump(250);
    const int wideColumns=m_toolbox->property("toolboxColumns").toInt();
    check(narrowColumns>=1&&wideColumns>=narrowColumns&&wideColumns<=4,QStringLiteral("Responsive toolbox columns"));
    resize(originalSize);pump(250);
    const QStringList requiredTools{"dong_ho","dien_ten_hang_loat","chup_man_hinh","tim_trong_thu_muc",
        "doi_ten_hang_loat","tim_file_trung","so_sanh_thu_muc","dung_luong_thu_muc","lam_sach_link",
        "sap_xep_tep","duong_dan_tep","quet_lien_ket","fx_toi_muon","cong_cu_vung","xuat_theo_mau","kho_luat","chuyen_doi_tep"};
    auto openToolCard=[&](const QString& id){
        for(auto* card:m_toolbox->findChildren<QWidget*>(QStringLiteral("ToolCard"))){
            if(card->property("toolId").toString()!=id||!card->isVisible())continue;
            QKeyEvent key(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(card,&key);pump(60);
            return m_toolbox->property("activeToolId").toString()==id;
        }
        return false;
    };
    for(const auto& id:requiredTools)check(toolbox::find(id),QStringLiteral("Registered auxiliary tool ")+id);
    for(const auto& info:registered){
        check(openToolCard(info.id),QStringLiteral("Open actual toolbox card ")+info.id);
        if(info.id==QLatin1String("dien_ten_hang_loat")){
            auto* paste=m_toolbox->findChild<QPlainTextEdit*>(QStringLiteral("MailMergePaste"));
            auto* load=m_toolbox->findChild<QPushButton*>(QStringLiteral("MailMergeLoad"));
            auto* run=m_toolbox->findChild<QPushButton*>(QStringLiteral("MailMergeRun"));
            auto* preview=m_toolbox->findChild<QTableWidget*>(QStringLiteral("MailMergeDataPreview"));
            check(paste&&load&&run&&preview&&!run->isEnabled(),QStringLiteral("Mail merge export disabled before input"));
            if(paste&&load&&run&&preview){
                paste->setPlainText(QStringLiteral("Nguyen Van A\nTran Van B"));load->click();
                check(preview->rowCount()==2,QStringLiteral("Mail merge loads real pasted rows"));
                paste->setPlainText(QStringLiteral("Le Van C"));
                check(preview->rowCount()==0&&!run->isEnabled(),QStringLiteral("Changed mail merge source invalidates old records"));
                load->click();check(preview->rowCount()==1,QStringLiteral("Mail merge reload reads replacement source"));
            }
        }
        if(info.id==QLatin1String("chup_man_hinh")){
            auto* insert=m_toolbox->findChild<QPushButton*>(QStringLiteral("insertBtn"));
            check(insert&&insert->isVisible()&&!insert->isEnabled(),QStringLiteral("Screenshot insertion visible but disabled before capture"));
        }
        auto* back=m_toolbox->findChild<QPushButton*>(QStringLiteral("ToolboxBack"));
        if(back&&back->isVisible())back->click();
        pump(40);
        check(m_toolbox->property("activeToolId").toString().isEmpty(),QStringLiteral("Return safely from ")+info.id);
    }
    // Exercise the actual countdown and stopwatch UI, including navigation.
    if(openToolCard(QStringLiteral("dong_ho"))){
        auto* input=m_toolbox->findChild<QLineEdit*>(QStringLiteral("OfficeTimerInput"));
        auto* count=m_toolbox->findChild<QPushButton*>(QStringLiteral("OfficeTimerCountdown"));
        auto* toggle=m_toolbox->findChild<QPushButton*>(QStringLiteral("OfficeTimerToggle"));
        auto* reset=m_toolbox->findChild<QPushButton*>(QStringLiteral("OfficeTimerReset"));
        auto* display=m_toolbox->findChild<QLabel*>(QStringLiteral("OfficeTimerDisplay"));
        auto* status=m_toolbox->findChild<QLabel*>(QStringLiteral("OfficeTimerStatus"));
        auto* back=m_toolbox->findChild<QPushButton*>(QStringLiteral("ToolboxBack"));
        check(input&&count&&toggle&&reset&&display&&status&&back,QStringLiteral("Timer real controls available"));
        if(input&&count&&toggle&&reset&&display&&status&&back){
            auto* preset=m_toolbox->findChild<QPushButton*>(QStringLiteral("OfficeTimerPreset25"));
            check(preset!=nullptr,QStringLiteral("Timer quick preset available"));
            if(preset){preset->click();check(input->text()==QLatin1String("25"),QStringLiteral("Timer preset fills duration without starting"));}
            input->setText(QStringLiteral("0:00"));count->click();
            check(display->text()==QLatin1String("00:00:00.0")&&toggle->isEnabled(),QStringLiteral("Reject zero-duration countdown"));
            input->setText(QStringLiteral("0:01"));count->click();
            check(!toggle->isEnabled(),QStringLiteral("Countdown disables conflicting stopwatch"));
            back->click();showHome();pump(1250);showToolbox();pump(60);
            const bool reopened=openToolCard(QStringLiteral("dong_ho"));
            check(reopened&&m_toolbox->findChild<QLabel*>(QStringLiteral("OfficeTimerDisplay"))==display&&display->text()==QLatin1String("00:00:00.0")&&toggle->isEnabled()&&status->text().contains(tr("Hết giờ")),QStringLiteral("Countdown finishes once while away from toolbox"));
            auto* timerProgress=m_toolbox->findChild<QProgressBar*>(QStringLiteral("OfficeTimerProgress"));
            check(timerProgress&&timerProgress->isVisible()&&timerProgress->value()==0,QStringLiteral("Completed countdown shows empty progress"));
            toggle->click();pump(150);
            check(timerProgress&&!timerProgress->isVisible(),QStringLiteral("Stopwatch hides old countdown progress without reset"));
            reset->click();toggle->click();pump(350);toggle->click();
            const auto paused=display->text();pump(250);
            check(paused!=QLatin1String("00:00:00.0")&&display->text()==paused,QStringLiteral("Stopwatch pauses without elapsed drift"));
            toggle->click();pump(250);toggle->click();
            check(display->text()!=paused,QStringLiteral("Stopwatch resumes from previous elapsed time"));
            reset->click();
            check(display->text()==QLatin1String("00:00:00.0")&&toggle->isEnabled()&&!status->text().contains(tr("Hết giờ")),QStringLiteral("Timer reset clears completion state"));
        }
        if(back&&back->isVisible())back->click();
    }else check(false,QStringLiteral("Open timer for functional test"));
    showHome();pump(80);
    for(int i=0;i<fixtures.size();++i){
        const auto before=digest(fixtures[i]);
        if(before.size()!=32){check(false,names[i]+" fixture fingerprint");continue;}
        QString error;auto doc=EngineHost::instance().open(fixtures[i],&error);
        if(!doc||doc->kind()!=kinds[i]){check(false,names[i]+" open real fixture: "+error);continue;}
        addTab(new DocumentTab(std::move(doc)));pump(600);
        auto* tab=current();
        if(!tab||tab->kind()!=kinds[i]){check(false,names[i]+" current document");continue;}
        if(i==3)check(tab->hasNativePdfReader(),names[i]+" native embedded reader");
        if(i==1){
            auto* addSheet=tab->findChild<QPushButton*>(QStringLiteral("ExcelAddSheet"));
            auto* sheetList=tab->findChild<QPushButton*>(QStringLiteral("ExcelSheetList"));
            check(addSheet&&addSheet->isVisible()&&addSheet->isEnabled()&&sheetList&&sheetList->isVisible(),QStringLiteral("Excel add-sheet and sheet navigation always visible"));
        }
        auto* handle=tab->findChild<QPushButton*>(handles[i]);
        auto* panel=tab->findChild<QWidget*>(panels[i]);
        auto* utility=findChild<QToolButton*>(QStringLiteral("DocumentUtilityFloat"));
        if(!handle||!panel||!utility){check(false,names[i]+" required UI components");continue;}
        if(!panel->isVisible())handle->click();
        pump(450);
        check(panel->isVisible(),names[i]+" right panel opens");
        // Select text/cells through the existing engine command, without
        // mutating the fixture. PPT/PDF retain their genuine initial contexts.
        if(i<2){tab->runCommand(QStringLiteral(".uno:SelectAll"));pump(350);}
        for(const QSize size:{QSize(1366,768),QSize(1100,700)}){
            resize(size);pump(300);
            const QString prefix=names[i]+QStringLiteral("-%1x%2").arg(size.width()).arg(size.height());
            check(grab().save(QDir(dir).filePath(prefix+QStringLiteral("-editor.png"))),prefix+" real editor screenshot");
            check(panel->isVisible()&&panel->width()>0,prefix+" contextual inspector visible");
            check(utility->isVisible()&&utility->isEnabled(),prefix+" utility trigger visible");
            // A real QMenu::exec nested loop: inspect the actual popup and
            // dismiss it without issuing any mutation or save dialog.
            bool captured=false,correct=false;
            QTimer dismiss;dismiss.setSingleShot(true);
            connect(&dismiss,&QTimer::timeout,this,[&]{
                auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if(!popup||popup->objectName()!=QLatin1String("WorkspaceUtilityPopup"))return;
                QStringList commands;
                for(auto* button:popup->findChildren<QToolButton*>()){
                    const auto id=button->property("utilityCommand").toString();
                    if(!id.isEmpty()&&button->isVisible()&&!button->icon().isNull())commands<<id;
                }
                correct=commands.size()==expected[i].size();
                for(const auto& id:expected[i])correct=correct&&commands.contains(id);
                captured=popup->grab().save(QDir(dir).filePath(prefix+QStringLiteral("-floatmenu.png")));
                popup->close();
            });
            // Never leave a test blocked in a nested menu on an unexpected
            // popup/platform failure.
            QTimer watchdog;watchdog.setSingleShot(true);
            connect(&watchdog,&QTimer::timeout,this,[]{
                if(auto* popup=QApplication::activePopupWidget())popup->close();
            });
            dismiss.start(200);watchdog.start(1500);
            if(utility->isVisible()&&utility->isEnabled())utility->click();
            dismiss.stop();watchdog.stop();pump(100);
            check(captured&&correct,prefix+" real four-action utility popup screenshot");
            check(current()==tab&&!QApplication::activePopupWidget(),prefix+" popup dismissal preserves document");
        }
        // Exercise a real non-mutating command, not just popup decoration.
        // Excel's formula assistant and PDF's native find panel have
        // deterministic visible postconditions and need no modal dialogs.
        if(i==1||i==3){
            const QString command=i==1?QStringLiteral("xl:formulaAssistant"):QStringLiteral("pdfTools:search");
            bool clicked=false;
            QTimer invoke;invoke.setSingleShot(true);
            connect(&invoke,&QTimer::timeout,this,[&]{
                auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if(!popup||popup->objectName()!=QLatin1String("WorkspaceUtilityPopup"))return;
                for(auto* button:popup->findChildren<QToolButton*>()){
                    if(button->property("utilityCommand").toString()==command&&button->isVisible()&&button->isEnabled()){
                        clicked=true;button->click();return;
                    }
                }
                popup->close();
            });
            QTimer watchdog;watchdog.setSingleShot(true);
            connect(&watchdog,&QTimer::timeout,this,[]{if(auto* popup=QApplication::activePopupWidget())popup->close();});
            invoke.start(200);watchdog.start(1500);utility->click();invoke.stop();watchdog.stop();pump(450);
            bool routed=false;
            if(i==1){
                auto* tools=tab->findChild<QTabWidget*>(QStringLiteral("ExcelTools"));
                routed=tools&&tools->isVisible()&&tools->currentIndex()==0;
                if(routed){tools->setCurrentIndex(2);pump(250);}
            }else{
                auto* find=tab->findChild<QWidget*>(QStringLiteral("pdfSearchPanel"));
                routed=find&&find->isVisible();
                auto* toggle=tab->findChild<QPushButton*>(QStringLiteral("pdfSearchToggle"));
                if(routed&&toggle&&toggle->isChecked()){toggle->click();pump(150);}
            }
            check(clicked&&routed&&current()==tab&&!QApplication::activePopupWidget(),names[i]+" utility command opens actual tool");
        }
        handle->click();pump(450);
        check(!panel->isVisible(),names[i]+" right panel closes");
        handle->click();pump(450);
        check(panel->isVisible(),names[i]+" right panel reopens");
        if(i<3){
            // Keep the original fixtures unchanged; use the normal insertion point.
            if(i==0){tab->runCommand(QStringLiteral(".uno:GoToEndOfDoc"));pump(100);}
            showToolbox();pump(80);
            const bool routed=openToolCard(QStringLiteral("chup_man_hinh"));
            auto* insert=m_toolbox->findChild<QPushButton*>(QStringLiteral("insertBtn"));
            // Use the actual screenshot widget and its installed handler.
            auto* canvas=m_toolbox->findChild<QWidget*>(QStringLiteral("canvas"));
            auto* widget=canvas?canvas->parentWidget():nullptr;
            // The canvas can be wrapped by a scroll area; walk to the owning tool.
            while(widget&&widget!=m_toolbox&&!widget->findChild<QPushButton*>(QStringLiteral("insertBtn")))widget=widget->parentWidget();
            if(insert){
                widget=insert->parentWidget();
                while(widget&&widget!=m_toolbox&&!widget->findChild<QWidget*>(QStringLiteral("canvas")))widget=widget->parentWidget();
            }
            QImage image(137+i,83+i,QImage::Format_RGB32);image.fill(QColor("#287C92"));
            for(int y=10;y<30;++y)for(int x=10;x<40;++x)image.setPixelColor(x,y,QColor("#D49A31"));
            if(widget&&widget!=m_toolbox)screenshotWidgetLoadImage(widget,image);
            check(routed&&insert&&insert->isEnabled(),QStringLiteral("Screenshot image ready for Office insertion"));
            if(routed&&insert&&insert->isEnabled()){
                QTimer choose;choose.setSingleShot(true);
                const auto targetPrefix=QString::number(m_tabs->indexOf(tab)+1)+QStringLiteral(" · ");
                connect(&choose,&QTimer::timeout,this,[targetPrefix]{
                    if(auto* dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget())){
                        if(auto* picker=dialog->findChild<QComboBox*>()){
                            for(int j=0;j<picker->count();++j)
                                if(picker->itemText(j).startsWith(targetPrefix)){picker->setCurrentIndex(j);dialog->accept();return;}
                        }
                        dialog->reject();
                    }
                });
                QTimer cancel;cancel.setSingleShot(true);
                connect(&cancel,&QTimer::timeout,this,[]{if(auto* dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget()))dialog->reject();});
                choose.start(100);cancel.start(2000);insert->click();choose.stop();cancel.stop();pump(350);
                check(current()==tab&&m_stack->currentWidget()==m_docArea,names[i]+QStringLiteral(" screenshot returns to chosen document"));
                const QStringList extensions{"docx","xlsx","pptx"};
                const QStringList mediaFolders{"word/media/","xl/media/","ppt/media/"};
                const auto path=QDir(dir).filePath(QStringLiteral("screenshot-in-")+names[i]+QLatin1Char('.')+extensions[i]);
                std::string saveError;
                // Export a real engine package without changing the document's
                // saved path or overwriting the test fixture.
                const bool saved=tab->document()->saveRecoveryCopy(toPath(path),&saveError,true);
                check(saved,names[i]+QStringLiteral(" screenshot document export: ")+QString::fromStdString(saveError));
                ft::ZipReader zip;QString error;bool imageFound=false;int mediaCount=0;
                if(saved&&zip.open(path,&error))for(const auto& part:zip.entries()){
                    if(!part.name.startsWith(mediaFolders[i]))continue;
                    ++mediaCount;
                    QByteArray bytes;if(!zip.read(part,&bytes,&error,16LL*1024*1024))continue;
                    const auto decoded=QImage::fromData(bytes);
                    log<<names[i]<<" media "<<part.name<<" "<<decoded.width()<<"x"<<decoded.height()<<'\n';
                    if(decoded.size()==image.size()&&decoded.pixelColor(0,0)==image.pixelColor(0,0)&&decoded.pixelColor(20,20)==image.pixelColor(20,20))imageFound=true;
                }
                check(saved&&imageFound,names[i]+QStringLiteral(" saved package contains screenshot pixels; media count %1; %2").arg(mediaCount).arg(error));
            }
            showToolbox();auto* back=m_toolbox->findChild<QPushButton*>(QStringLiteral("ToolboxBack"));
            if(back&&back->isVisible())back->click();showDocuments();pump(80);
        }
        check(digest(fixtures[i])==before,names[i]+" fixture unchanged");
    }
    // Verify switching back to earlier tabs keeps the original document
    // grouping and restores the actual Ribbon/utility context.
    for(int i=m_tabs->count()-1;i>=0;--i){
        auto* tab=qobject_cast<DocumentTab*>(m_tabs->widget(i));
        if(!tab)continue;
        selectDocumentTab(i);pump(200);
        check(current()==tab&&m_stack->currentWidget()==m_docArea,
              QStringLiteral("Switch back to ")+QString::fromUtf8(dung::kindName(tab->kind())));
    }
    log<<"Failures: "<<failures<<'\n';log.flush();
    return failures?7:0;
}

int MainWindow::captureShots(const QString& dir) {
    QDir().mkpath(dir);
    QFile logf(dir + QStringLiteral("/ui-check.log"));
    logf.open(QIODevice::WriteOnly | QIODevice::Text);
    QTextStream log(&logf);
    int problems = 0;
    setProperty("sidebarCaptureActive",true);
    auto settleSidebar=[this]{
        QElapsedTimer elapsed;elapsed.start();
        while(m_sideBar->findChild<QVariantAnimation*>(QStringLiteral("SidebarWidthMotion"),Qt::FindDirectChildrenOnly)&&elapsed.elapsed()<650){
            QEventLoop frame;QTimer::singleShot(16,&frame,&QEventLoop::quit);frame.exec();
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
        QApplication::processEvents();
    };

    // Kiểm tra: (1) hai widget lá cùng cha chồng lên nhau, (2) nhãn/nút bị cắt chữ.
    auto check = [&](QWidget* root, const QString& where) {
        const auto all = root->findChildren<QWidget*>();
        for (QWidget* w : all) {
            if (!w->isVisibleTo(root) || w->width() <= 0) continue;
            const bool leaf = qobject_cast<QLabel*>(w) || qobject_cast<QPushButton*>(w);
            if (!leaf) continue;
            QString text;
            if (auto* l = qobject_cast<QLabel*>(w)) text = l->text(); else text = static_cast<QPushButton*>(w)->text();
            if (text.isEmpty() || text.contains(QLatin1Char('<'))) continue;
            if (auto* l = qobject_cast<QLabel*>(w); l && l->wordWrap()) continue;
            const int need = w->fontMetrics().horizontalAdvance(text);
            if (need > w->width() + 2 && !qobject_cast<QPushButton*>(w)) {
                log << "CAT-CHU [" << where << "] " << w->objectName() << " '" << text << "' cần " << need << "px, có " << w->width() << "px\n";
                ++problems;
            }
        }
        // chồng lấn giữa các anh em lá (cùng cha)
        for (QWidget* par : root->findChildren<QWidget*>()) {
            QList<QWidget*> kids;
            for (QObject* o : par->children()) {
                auto* c = qobject_cast<QWidget*>(o);
                if (c && c->isVisibleTo(root) && !c->isWindow() && (qobject_cast<QLabel*>(c) || qobject_cast<QPushButton*>(c))) kids << c;
            }
            for (int i = 0; i < kids.size(); ++i)
                for (int j = i + 1; j < kids.size(); ++j) {
                    // Bố cục QLayout không để chồng; chỉ báo khi giao nhau thực sự > 2px mỗi chiều.
                    const QRect inter = kids[i]->geometry().intersected(kids[j]->geometry());
                    if (inter.width() > 2 && inter.height() > 2) {
                        log << "CHONG [" << where << "] " << kids[i]->objectName() << " x " << kids[j]->objectName() << "\n";
                        ++problems;
                    }
                }
        }
    };

    struct Page { const char* name; std::function<void()> show; };
    const Page pages[] = {
        {"home", [this] { showHome(); }},
        {"templates", [this] { showTemplates(); }},
        {"toolbox", [this] { showToolbox(); }},
        {"donate", [this] { showDonate(); }},
        {"feedback", [this] { showFeedback(); }},
        {"notes",[this]{showWork(0);}},
        {"calendar",[this]{showWork(1);}},
        {"contacts",[this]{showWork(2);}},
    };
    const QSize sizes[] = {{1366, 768}, {1920, 1080}, {1100, 700}, {800, 600}};
    for (const QSize& sz : sizes) {
        resize(sz);
        show();
        // The hover overlay must never change the central workspace geometry.
        m_sidebarHide->stop();
        if(m_sidebarPin->isChecked())m_sidebarPin->setChecked(false);
        applyCompact(true);
        settleSidebar();
        const QRect before=m_stack->geometry();
        applyCompact(false);
        const bool motionExpected=shell::panelMotionEnabled(m_sideBar);
        if(motionExpected){
            QEventLoop frame;QTimer::singleShot(65,&frame,&QEventLoop::quit);frame.exec();
            const int intermediate=m_sideBar->width();
            if(intermediate<=72||intermediate>=241||m_stack->geometry()!=before){
                log<<"SIDEBAR-OVERLAY animation failure "<<sz.width()<<"x"<<sz.height()<<" width="<<intermediate<<"\n";
                ++problems;
            }
            // Reverse before completion; the last requested state must win.
            applyCompact(true);
            applyCompact(false);
        }
        settleSidebar();
        if(m_stack->geometry()!=before||m_sidebarSlot->width()!=72||m_sideBar->width()!=241||!m_sideBar->isVisible()){
            log << "SIDEBAR-OVERLAY geometry or visibility failure " << sz.width() << "x" << sz.height() << "\n";
            ++problems;
        } else {
            log << "SIDEBAR-OVERLAY PASS " << sz.width() << "x" << sz.height() << "\n";
        }
        if (!grab().save(dir + QStringLiteral("/ui-sidebar-expanded-%1x%2.png").arg(sz.width()).arg(sz.height()))) {
            log << "SIDEBAR-OVERLAY screenshot save failure " << sz.width() << "x" << sz.height() << "\n";
            ++problems;
        }
        applyCompact(true);
        settleSidebar();
        if(m_sideBar->width()!=72||m_stack->geometry()!=before){
            log<<"SIDEBAR-OVERLAY collapse failure "<<sz.width()<<"x"<<sz.height()<<"\n";++problems;
        }
        for (const Page& pg : pages) {
            pg.show();
            QApplication::processEvents();
            QApplication::processEvents();
            const QString tag = QStringLiteral("%1-%2x%3").arg(QLatin1String(pg.name)).arg(sz.width()).arg(sz.height());
            grab().save(dir + QStringLiteral("/ui-") + tag + QStringLiteral(".png"));
            check(this, tag);
        }
        // Palette Ctrl+K
        if (sz.width() == 1366) {
            showHome();
            showPalette();
            QApplication::processEvents();
            m_palette->grab().save(dir + QStringLiteral("/ui-palette.png"));
            m_palette->hide();
        }
    }

    setProperty("sidebarCaptureActive",false);
    // Ribbon ở 4 loại tài liệu (không cần engine): dựng riêng một Ribbon.
    for (auto k : {DocKind::Text, DocKind::Spreadsheet, DocKind::Presentation, DocKind::Drawing}) {
        QWidget host;
        host.setObjectName(QStringLiteral("Central"));
        auto* hv = new QVBoxLayout(&host);
        hv->setContentsMargins(0, 0, 0, 0);
        auto* rb = new Ribbon(&host);
        hv->addWidget(rb);
        hv->addStretch(1);
        rb->setKind(k, false);
        host.resize(1366, 200);
        host.show();
        QApplication::processEvents();
        const QString nm = k == DocKind::Text ? QStringLiteral("word") : k == DocKind::Spreadsheet ? QStringLiteral("excel")
                          : k == DocKind::Presentation ? QStringLiteral("ppt") : QStringLiteral("pdf");
        host.grab().save(dir + QStringLiteral("/ui-ribbon-") + nm + QStringLiteral(".png"));
    }
    // Verify that switching app groups does not close or mix documents.
    {
        QTabWidget tabs;
        for(int group:{0,1,0,2,3}){
            auto* page=new QWidget;page->setProperty("documentKind",group);tabs.addTab(page,QString::number(group));
        }
        filterDocumentTabs(&tabs,0);
        bool ok=tabs.count()==5&&tabs.currentIndex()==0&&tabs.isTabVisible(0)&&tabs.isTabVisible(2)&&!tabs.isTabVisible(1)&&!tabs.isTabVisible(3)&&!tabs.isTabVisible(4);
        filterDocumentTabs(&tabs,3);
        ok=ok&&tabs.currentIndex()==3&&tabs.isTabVisible(3)&&!tabs.isTabVisible(0)&&!tabs.isTabVisible(2);
        filterDocumentTabs(&tabs,2);
        ok=ok&&tabs.currentIndex()==2&&tabs.isTabVisible(0)&&tabs.isTabVisible(2)&&!tabs.isTabVisible(3)&&tabs.count()==5;
        log<<(ok?"BASIC_UI_PASS ":"BASIC_UI_FAIL ")<<"document tabs grouped by active application\n";
        if(!ok)++problems;
    }
    // Exercise the progressive formula workflow without touching a real workbook.
    {
        QWidget host;
        auto* layout=new QVBoxLayout(&host);
        auto* assistant=createFormulaAssistantWidget(&host);
        layout->addWidget(assistant);
        host.resize(380,760);host.show();QApplication::processEvents();
        auto* selector=assistant->findChild<QComboBox*>(QStringLiteral("FormulaFunction"));
        auto* output=assistant->findChild<QWidget*>(QStringLiteral("FormulaOutput"));
        auto* result=assistant->findChild<QLineEdit*>(QStringLiteral("FormulaResult"));
        auto verify=[&](bool ok,const QString& description){
            log << (ok?"BASIC_UI_PASS ":"BASIC_UI_FAIL ") << description << "\n";
            if(!ok)++problems;
        };
        auto choose=[&](const QString& function){
            if(!selector)return false;
            for(int i=0;i<selector->count();++i)if(selector->itemText(i).startsWith(function+QStringLiteral(" — "))){
                selector->setCurrentIndex(i);QApplication::processEvents();return true;
            }
            return false;
        };
        auto field=[&](int n){return assistant->findChild<QLineEdit*>(QStringLiteral("FormulaArgument%1").arg(n));};
        verify(selector&&output&&result&&output->isHidden(),"assistant initial output hidden");
        notifyFormulaSelection(assistant,QStringLiteral("A1:A8"));
        if(choose(QStringLiteral("SUM"))&&field(0)&&result&&output){
            verify(field(0)->isVisibleTo(assistant)&&!field(1),"SUM one required field");
            verify(field(0)->text()==QLatin1String("A1:A8")&&result->text()==QLatin1String("=SUM(A1:A8)")&&!output->isHidden(),"SUM selection before function creates formula");
            host.grab().save(dir+QStringLiteral("/ui-formula-sum.png"));
        }else verify(false,"SUM widgets missing");
        if(choose(QStringLiteral("VLOOKUP"))&&field(0)&&field(1)&&field(2)&&field(3)&&result){
            verify(field(1)->isHidden()||!field(1)->isVisibleTo(assistant),"VLOOKUP second field initially hidden");
            notifyFormulaSelection(assistant,QStringLiteral("A2"));
            notifyFormulaSelection(assistant,QStringLiteral("F2:H100"));
            field(2)->setText(QStringLiteral("2"));field(3)->setText(QStringLiteral("FALSE"));
            verify(result->text()==QLatin1String("=VLOOKUP(A2,F2:H100,2,FALSE)"),"VLOOKUP progressive four arguments");
            host.grab().save(dir+QStringLiteral("/ui-formula-vlookup.png"));
        }else verify(false,"VLOOKUP widgets missing");
        if(choose(QStringLiteral("TODAY"))&&result&&output)
            verify(!field(0)&&result->text()==QLatin1String("=TODAY()")&&!output->isHidden(),"TODAY no parameters");
        else verify(false,"TODAY widgets missing");
    }
    // Real embedded range widget with a controllable input-idle gate.
    {
        bool idle=false;
        int reads=0;
        QWidget host;
        auto* layout=new QVBoxLayout(&host);
        auto* range=createDocumentRangeToolsWidget(&host,[&]{++reads;return QStringLiteral("1\t2\n3\t4");},[&]{return idle;});
        layout->addWidget(range);
        host.resize(380,600);host.show();QApplication::processEvents();
        auto* live=range->findChild<QCheckBox*>(QStringLiteral("RangeLiveRefresh"));
        auto verify=[&](bool ok,const QString& description){
            log << (ok?"BASIC_UI_PASS ":"BASIC_UI_FAIL ") << description << "\n";
            if(!ok)++problems;
        };
        auto wait=[](int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();};
        verify(live!=nullptr,"live range checkbox exists");
        if(live){
            live->setChecked(true);
            wait(500);
            verify(reads==0,"busy input defers live range read");
            idle=true;wait(500);
            verify(reads==1,"idle resumes one live range read");
            notifyDocumentRangeTools(range);
            host.hide();wait(500);
            verify(reads==1,"hidden range does not read");
            host.show();wait(500);
            verify(reads==2,"show resumes one live range read");
            live->setChecked(false);notifyDocumentRangeTools(range);wait(300);
            verify(reads==2,"disabled live range does not read");
        }
    }
    log << "TONG: " << problems << " van de\n";
    return problems;
}
