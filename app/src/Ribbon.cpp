// SPDX-License-Identifier: MPL-2.0
#include "Ribbon.h"

#include "Theme.h"
#include "ui/Icons.h"

#include <QFrame>
#include <QComboBox>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QGridLayout>
#include <QSignalBlocker>
#include "word/WordCommands.h"
#include "excel/ExcelCommands.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QFont>
#include <QFontMetrics>
#include <QSizePolicy>
#include <QLayout>
#include <QVBoxLayout>

using dung::DocKind;

Ribbon::Ribbon(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("Ribbon"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 0, 8, 4);
    v->setSpacing(0);
    m_tabs = new QTabBar(this);
    m_tabs->setObjectName(QStringLiteral("RibbonTabs"));
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_pages = new QStackedWidget(this);
    m_pages->setFixedHeight(142);
    auto* tabRow=new QHBoxLayout;
    tabRow->setContentsMargins(0,0,0,0);tabRow->setSpacing(4);
    tabRow->addWidget(m_tabs,1);
    m_collapse=new QToolButton(this);m_collapse->setObjectName(QStringLiteral("RibbonCollapse"));
    m_collapse->setCheckable(true);m_collapse->setAutoRaise(true);m_collapse->setFixedSize(28,26);
    m_collapse->setAccessibleName(tr("Thu gọn hoặc mở thanh công cụ"));
    m_collapse->setArrowType(Qt::UpArrow);m_collapse->setToolTip(tr("Thu gọn thanh công cụ (Ctrl+F1)"));
    auto* allCommands=new QToolButton(this);
    allCommands->setObjectName(QStringLiteral("RibbonAllCommands"));allCommands->setText(tr("Tất cả lệnh ▾"));
    allCommands->setToolTip(tr("Các lệnh của tab hiện tại, kể cả phần nằm ngoài vùng cuộn"));
    allCommands->setAccessibleName(allCommands->toolTip());allCommands->setFocusPolicy(Qt::NoFocus);
    connect(allCommands,&QToolButton::clicked,this,[this,allCommands]{
        auto* page=m_pages->currentWidget();if(!page)return;
        QMenu menu(allCommands);
        QHash<QString,QMenu*> groups;
        QHash<QAction*,QPointer<QToolButton>> targets;
        for(auto* button:page->findChildren<QToolButton*>(QStringLiteral("RibbonButton"))){
            QString group;
            for(auto* p=button->parentWidget();p&&p!=page;p=p->parentWidget()){
                group=p->property("ribbonGroup").toString();if(!group.isEmpty())break;
            }
            if(group.isEmpty())group=tr("Công cụ");
            auto* sub=groups.value(group,nullptr);
            if(!sub){sub=menu.addMenu(group);groups.insert(group,sub);}
            auto* action=sub->addAction(button->icon(),button->accessibleName());
            action->setEnabled(button->isEnabled());action->setCheckable(button->isCheckable());action->setChecked(button->isChecked());
            targets.insert(action,button);
        }
        if(targets.isEmpty())return;
        const auto selected=menu.exec(allCommands->mapToGlobal(QPoint(0,allCommands->height())));
        const auto button=targets.value(selected);
        if(button&&button->isEnabled()&&m_pages->currentWidget()==page)button->click();
    });
    tabRow->addWidget(allCommands);tabRow->addWidget(m_collapse);v->addLayout(tabRow);v->addWidget(m_pages);
    connect(m_collapse,&QToolButton::toggled,this,[this](bool collapsed){
        m_pages->setVisible(!collapsed);
        m_collapse->setArrowType(collapsed?Qt::DownArrow:Qt::UpArrow);
        m_collapse->setToolTip(collapsed?tr("Mở thanh công cụ (Ctrl+F1)"):tr("Thu gọn thanh công cụ (Ctrl+F1)"));
    });
    connect(m_tabs,&QTabBar::tabBarClicked,this,[this](int index){
        if(index<0)return;
        if(m_collapse->isChecked())m_collapse->setChecked(false);
        if(m_lastKind==int(DocKind::Presentation)){
            if(m_tabs->tabText(index)==tr("Animation"))emit animationTabSelected();
            else if(m_tabs->tabText(index)==tr("Transition"))emit transitionTabSelected();
        }
    });
    connect(m_tabs, &QTabBar::currentChanged, m_pages, &QStackedWidget::setCurrentIndex);
}

void Ribbon::toggleCollapsed(){if(m_collapse)m_collapse->toggle();}

QList<Ribbon::Tab> Ribbon::tabsFor(DocKind kind, bool ro) const {
    // Biểu tượng: lấy từ dung::ui::iconNameForCommand(id) (app/src/ui/CommandIcons.cpp); 2 trường glyph cũ không còn dùng.
    const Group file{tr("Tệp"), {
        {QStringLiteral("save"), tr("Lưu"), 0xE74E, QStringLiteral("💾"), false},
        {QStringLiteral("saveAs"), tr("Lưu thành"), 0xE792, QStringLiteral("⇩"), false},
    }};
    const Tab fileTab{tr("Tệp"), {
        {tr("Lưu"), {
            {QStringLiteral("save"), tr("Lưu"), 0xE74E, QStringLiteral("💾"), false},
            {QStringLiteral("saveAs"), tr("Lưu thành"), 0xE792, QStringLiteral("⇩"), false},
            {QStringLiteral("exportPdf"), tr("Xuất PDF"), 0xEA90, QStringLiteral("PDF"), false},
        }},
        {tr("In"), {
            {QStringLiteral("print"), tr("In / Xem trước"), 0xE749, QStringLiteral("🖨"), false},
        }},
        {tr("Tệp"), {
            {QStringLiteral("open"), tr("Mở"), 0xE8E5, QStringLiteral("📂"), false},
            {QStringLiteral("close"), tr("Đóng"), 0xE711, QStringLiteral("✕"), false},
        }},
    }};
    const Group clip{tr("Bộ nhớ tạm"), {
        {QStringLiteral("paste"), tr("Dán"), 0xE77F, QStringLiteral("📋"), false},
        {QStringLiteral("cut"), tr("Cắt"), 0xE8C6, QStringLiteral("✂"), false},
        {QStringLiteral("copy"), tr("Sao chép"), 0xE8C8, QStringLiteral("⧉"), false},
        {QStringLiteral(".uno:SelectAll"), tr("Chọn tất cả"), 0xE8B3, QStringLiteral("☐"), false},
        {QStringLiteral(".uno:FormatPaintbrush"), tr("Chép định dạng"), 0xE790, QStringLiteral("🖌"), false},
    }};
    const Group undo{tr("Hoàn tác"), {
        {QStringLiteral(".uno:Undo"), tr("Hoàn tác"), 0xE7A7, QStringLiteral("↶"), false},
        {QStringLiteral(".uno:Redo"), tr("Làm lại"), 0xE7A6, QStringLiteral("↷"), false},
    }};
    const Group font{tr("Phông chữ"), {
        {QStringLiteral(".uno:Bold"), tr("Đậm"), 0xE8DD, QStringLiteral("B"), true},
        {QStringLiteral(".uno:Italic"), tr("Nghiêng"), 0xE8DB, QStringLiteral("I"), true},
        {QStringLiteral(".uno:Underline"), tr("Gạch chân"), 0xE8DC, QStringLiteral("U"), true},
    }};
    const Group view{tr("Thu phóng"), {
        {QStringLiteral("zoomOut"), tr("Thu nhỏ"), 0xE71F, QStringLiteral("−"), false},
        {QStringLiteral("zoom100"), tr("100%"), 0xE71E, QStringLiteral("1:1"), false},
        {QStringLiteral("zoomIn"), tr("Phóng to"), 0xE8A3, QStringLiteral("+"), false},
    }};

    if (kind == DocKind::Drawing && !ro) {
        return {fileTab,
            {tr("Chỉnh sửa bản sao"), {file, clip, undo, font, view,
                {tr("Nội dung"), {
                    {QStringLiteral(".uno:Text"), tr("Hộp chữ"), 0xE8D2, QStringLiteral("T"), false},
                    {QStringLiteral(".uno:BasicShapes.rectangle"), tr("Hình chữ nhật"), 0xE7C3, QStringLiteral("□"), false},
                }},
                {tr("Trang"), {
                    {QStringLiteral("pdfPrev"), tr("Trang trước"), 0xE70E, QStringLiteral("▲"), false},
                    {QStringLiteral("pdfNext"), tr("Trang sau"), 0xE70D, QStringLiteral("▼"), false},
                }},
            }},
            {tr("In / xuất"), {{tr("Bản PDF"), {
                {QStringLiteral("print"), tr("Xem trước / in"), 0xE749, QStringLiteral("🖨"), false},
                {QStringLiteral("exportPdf"), tr("Xuất PDF mới"), 0xEA90, QStringLiteral("PDF"), false},
            }}}},
        };
    }
    if (kind == DocKind::Drawing) {
        // PDF: xem + công cụ PDF (mã ở app/src/pdf/). ID "pdfTools:*" xử lý trong MainWindow.
        return {fileTab,
            {tr("Trang đầu"), {file, view}},
            {tr("Công cụ PDF"), {
                {tr("Chỉnh sửa"), {
                    {QStringLiteral("pdfEditCopy"), tr("Chỉnh sửa PDF"), 0xE8D2, QStringLiteral("T"), false},
                }},
                {tr("Trang"), {
                    {QStringLiteral("pdfPrev"), tr("Trang trước"), 0xE70E, QStringLiteral("▲"), false},
                    {QStringLiteral("pdfNext"), tr("Trang sau"), 0xE70D, QStringLiteral("▼"), false},
                }},
                {tr("Thao tác"), {
                    {QStringLiteral("pdfTools:merge"), tr("Gộp"), 0xE8B9, QStringLiteral("⊞"), false},
                    {QStringLiteral("pdfTools:split"), tr("Tách"), 0xE8C6, QStringLiteral("✂"), false},
                    {QStringLiteral("pdfTools:reorder"), tr("Sắp xếp trang"), 0xE8C8, QStringLiteral("↕"), false},
                    {QStringLiteral("pdfTools:rotate"), tr("Xoay"), 0xE7AD, QStringLiteral("⟳"), false},
                    {QStringLiteral("pdfTools:compress"), tr("Nén"), 0xE8B7, QStringLiteral("⇲"), false},
                }},
                {tr("Trang"), {
                    {QStringLiteral("pdfTools:number"), tr("Đánh số trang"), 0xE8EF, QStringLiteral("#"), false},
                    {QStringLiteral("pdfTools:stamp"), tr("Chèn chữ/ảnh · đóng dấu"), 0xE7C3, QStringLiteral("◉"), false},
                    {QStringLiteral("pdfTools:ocr"), tr("OCR → văn bản"), 0xE8D2, QStringLiteral("Aa"), false},
                    {QStringLiteral("pdfTools:images"), tr("Ảnh → PDF"), 0xE8B9, QStringLiteral("▣"), false},
                    {QStringLiteral("pdfTools:blank"), tr("Trang trắng"), 0xE74D, QStringLiteral("□"), false},
                }},
                {tr("Tệp"), {
                    {QStringLiteral("pdfTools:info"), tr("Thông tin"), 0xE946, QStringLiteral("ⓘ"), false},
                    {QStringLiteral("pdfTools:search"), tr("Tìm chữ"), 0xE721, QStringLiteral("⌕"), false},
                }},
            }},
        };
    }

    if (ro) {
        // Chế độ chỉ đọc: chỉ còn các thao tác không sửa nội dung.
        return {fileTab, {tr("Trang đầu"), {file, {tr("Bộ nhớ tạm"), {{QStringLiteral("copy"), tr("Sao chép"), 0xE8C8, QStringLiteral("⧉"), false}}}, view}}};
    }

    switch (kind) {
    case DocKind::Spreadsheet: {
        const auto B = [](const char* id, const QString& label, char16_t g, const char* fb, bool chk) {
            return Btn{QString::fromUtf8(id), label, g, QString::fromUtf8(fb), chk};
        };
        QList<Tab> tabs{fileTab,
            {tr("Trang đầu"), {file, undo, clip, font,
                {tr("Phông & màu"), {
                    B("xl:fontName", tr("Phông"), 0xE8D2, "Aa", false),
                    B("xl:fontSize", tr("Cỡ chữ"), 0xE8E8, "pt", false),
                    B(".uno:Strikeout", tr("Gạch ngang"), 0xE8DD, "S̶", true),
                    B("xl:textColor", tr("Màu chữ"), 0xE8D3, "A", false),
                    B("xl:fillColor", tr("Màu nền"), 0xE790, "▧", false),
                }},
                {tr("Căn lề"), {
                    B(".uno:AlignLeft", tr("Trái"), 0xE8E4, "⇤", true),
                    B(".uno:AlignHorizontalCenter", tr("Giữa"), 0xE8E3, "↔", true),
                    B(".uno:AlignRight", tr("Phải"), 0xE8E2, "⇥", true),
                    B(".uno:AlignTop", tr("Trên"), 0xE74A, "⤒", true),
                    B(".uno:AlignVCenter", tr("Giữa dọc"), 0xE8E3, "↕", true),
                    B(".uno:AlignBottom", tr("Dưới"), 0xE74B, "⤓", true),
                    B(".uno:ToggleMergeCells", tr("Gộp ô"), 0xE8B9, "⊞", true),
                    B(".uno:WrapText", tr("Xuống dòng"), 0xE751, "↩", true),
                }},
                {tr("Số"), {
                    B(".uno:NumberFormatStandard", tr("Chung"), 0xE8EF, "123", false),
                    B(".uno:NumberFormatThousands", tr("Dấu phân cách"), 0xE8C7, "1,0", true),
                    B(".uno:NumberFormatPercent", tr("Phần trăm"), 0xE94C, "%", true),
                    B(".uno:NumberFormatDate", tr("Ngày"), 0xE787, "📅", true),
                    B(".uno:NumberFormatIncDecimals", tr("Thêm số lẻ"), 0xE948, ".0+", false),
                    B(".uno:NumberFormatDecDecimals", tr("Bớt số lẻ"), 0xE949, ".0−", false),
                }},
            }},
            {tr("Chèn"), {
                {tr("Hàng & cột"), {
                    B(".uno:InsertRowsBefore", tr("Chèn hàng"), 0xE710, "+≡", false),
                    B(".uno:InsertColumnsBefore", tr("Chèn cột"), 0xE710, "+‖", false),
                    B("xl:deleteRow", tr("Xoá hàng…"), 0xE74D, "−≡", false),
                    B("xl:deleteColumn", tr("Xoá cột…"), 0xE74D, "−‖", false),
                    B("xl:colWidth", tr("Rộng cột"), 0xE746, "↔|", false),
                    B("xl:rowHeight", tr("Cao hàng"), 0xE745, "↕|", false),
                    B(".uno:SetOptimalColumnWidth", tr("Vừa cột"), 0xE746, "⇔", false),
                }},
                {tr("Sheet"), {
                    B("xl:sheetAdd", tr("Thêm sheet"), 0xE710, "+▭", false),
                    B("xl:sheetRename", tr("Đổi tên"), 0xE8AC, "Ab", false),
                    B("xl:sheetDup", tr("Nhân đôi"), 0xE8C8, "⧉", false),
                    B("xl:sheetMoveLeft", tr("Dời sheet sang trái"), 0xE72B, "←", false),
                    B("xl:sheetMoveRight", tr("Dời sheet sang phải"), 0xE72A, "→", false),
                    B("xl:sheetDelete", tr("Xoá sheet"), 0xE74D, "−▭", false),
                }},
            }},
            {tr("Biểu đồ"), {
                {tr("Chèn vào sheet"), {
                    B("xl:insertChart", tr("Biểu đồ cột"), 0xE9D2, "▥", false),
                }},
            }},
            {tr("Công thức"), {
                {tr("Trợ lý"), {
                    B("xl:formulaAssistant", tr("Tôi muốn"), 0xE8EF, "ƒx", false),
                    B("xl:rangeTools", tr("Công cụ vùng"), 0xE8B9, "▦", false),
                    B("xl:vnMoney", tr("Số → chữ"), 0xE8EF, "đ", false),
                    B(".uno:AutoSum", tr("Tổng tự động"), 0xE8EF, "Σ", false),
                }},
            }},
            {tr("Dữ liệu"), {
                {tr("Điền"), {
                    B("xl:fillDown", tr("Điền xuống"), 0xE74B, "↓", false),
                    B("xl:fillRight", tr("Điền sang phải"), 0xE72A, "→", false),
                    B("xl:fillUp", tr("Điền lên"), 0xE74A, "↑", false),
                    B("xl:fillLeft", tr("Điền sang trái"), 0xE72B, "←", false),
                    B("xl:fillSeries", tr("Điền dãy số"), 0xE8EF, "1…", false),
                }},
                {tr("Sắp xếp & lọc"), {
                    B("xl:sortAscending", tr("Tăng dần"), 0xE8CB, "A↓", false),
                    B("xl:sortDescending", tr("Giảm dần"), 0xE8CB, "Z↓", false),
                    B(".uno:DataFilterAutoFilter", tr("Bộ lọc"), 0xE71C, "⏷", true),
                }},
                {tr("Xác thực & bảo vệ"), {
                    B("xl:createDropdown", tr("Dropdown"), 0xE70D, "▼", false),
                    B("xl:protectSheet", tr("Bảo vệ sheet"), 0xE72E, "🔒", false),
                }},
                {tr("PivotTable"), {
                    B("xl:createPivot", tr("Tạo PivotTable"), 0xE8B9, "▦", false),
                    B("xl:refreshPivot", tr("Cập nhật Pivot"), 0xE72C, "↻", false),
                }},
                {tr("Tiện ích bảng"), {
                    B("tableTools:dedup", tr("Dòng trùng"), 0xE8B9, "⧉", false),
                    B("tableTools:clean", tr("Làm sạch ngày/tiền"), 0xE8EF, "✧", false),
                    B("tableTools:compare", tr("So sánh CSV"), 0xE8AB, "⇄", false),
                }},
                {tr("Tìm kiếm"), {
                    B("xl:find", tr("Tìm"), 0xE721, "🔍", false),
                    B("xl:replace", tr("Thay thế"), 0xE8AC, "⇄", false),
                }},
            }},
            {tr("Xem"), {view, {tr("Cố định ô"), {
                B(".uno:FreezePanes", tr("Cố định ô"), 0xE840, "❄", true),
                B(".uno:FreezePanesRow", tr("Hàng đầu"), 0xE840, "❄≡", false),
                B(".uno:FreezePanesColumn", tr("Cột đầu"), 0xE840, "❄‖", false),
            }}}},
        };
        // Reuse the existing commands exactly once, but place them where an Excel
        // user expects them. Keeping unique IDs preserves engine state routing.
        auto& home=tabs[1].groups;
        home[3].buttons.append(home[4].buttons);
        home.removeAt(4);
        const Group cells{tr("Ô"),tabs[2].groups[0].buttons};
        const Group sheets=tabs[2].groups[1];
        const Group charts=tabs[3].groups[0];
        auto& data=tabs[5].groups;
        const Group fill=data[0],sort=data[1],rules=data[2],pivot=data[3],utilities=data[4],find=data[5];
        Group editing{tr("Chỉnh sửa"),{tabs[4].groups[0].buttons.last()}};
        editing.buttons.append(fill.buttons);editing.buttons.append(sort.buttons);editing.buttons.append(find.buttons);
        tabs[4].groups[0].buttons.removeLast(); // AutoSum lives in Home
        Group validation{tr("Xác thực dữ liệu"),{rules.buttons.first()}};
        Group protection{tr("Bảo vệ"),{rules.buttons.last()}};
        const Group fileTools=home[0],undoTools=home[1],clipboard=home[2],fontTools=home[3],alignment=home[4],number=home[5];
        home={clipboard,fontTools,alignment,number,cells,editing,undoTools,fileTools};
        tabs[2].groups={Group{tr("Hình ảnh"),{B("xl:image",tr("Chèn ảnh…"),0xEB9F,"▣",false)}},charts,Group{tr("PivotTable"),{pivot.buttons.first()}},sheets};
        data={validation,Group{tr("PivotTable"),{pivot.buttons.last()}},utilities};
        tabs[3]=Tab{tr("Xem lại"),{protection}};
        // Insert, Formulas, Data, Review, View
        tabs.move(3,5);
        return tabs;
    }
    case DocKind::Text:
    {
        QList<Tab> r{fileTab};
        r += wordTabs(file, undo, clip, view);
        return r;
    }
    case DocKind::Presentation:
        return {fileTab,
            {tr("Trang đầu"), {
                {tr("Tiện ích"), {{QStringLiteral("ppt.intent"), tr("Tôi muốn"), 0xE8A1, QStringLiteral("≡"), false}}},
                {tr("Trang chiếu"), {
                    {QStringLiteral(".uno:InsertPage"), tr("Slide mới"), 0xE710, QStringLiteral("+"), false},
                    {QStringLiteral(".uno:DuplicatePage"), tr("Nhân bản"), 0xE8C8, QStringLiteral("⧉"), false},
                    {QStringLiteral("ppt.deleteSlide"), tr("Xóa slide…"), 0xE74D, QStringLiteral("−"), false},
                }},
                font, file, undo, clip,
                {tr("Sắp xếp slide"), {
                    {QStringLiteral(".uno:MovePageUp"), tr("Dời lên"), 0xE74A, QStringLiteral("↑"), false},
                    {QStringLiteral(".uno:MovePageDown"), tr("Dời xuống"), 0xE74B, QStringLiteral("↓"), false},
                    {QStringLiteral(".uno:HideSlide"), tr("Ẩn trang"), 0xED1A, QStringLiteral("⊘"), false},
                    {QStringLiteral(".uno:ShowSlide"), tr("Hiện trang"), 0xE7B3, QStringLiteral("◉"), false},
                }},
                {tr("Bố cục"), {
                    {QStringLiteral(".uno:AssignLayout#{\"WhatLayout\":{\"type\":\"long\",\"value\":\"0\"}}"), tr("Tiêu đề"), 0xE8A1, QStringLiteral("T"), false},
                    {QStringLiteral(".uno:AssignLayout#{\"WhatLayout\":{\"type\":\"long\",\"value\":\"20\"}}"), tr("Trống"), 0xE7C3, QStringLiteral("□"), false},
                }},
                {tr("Cỡ chữ"), {
                    {QStringLiteral(".uno:FontHeight#{\"FontHeight.Height\":{\"type\":\"float\",\"value\":\"18\"}}"), tr("Cỡ 18"), 0xE8E9, QStringLiteral("18"), false},
                    {QStringLiteral(".uno:FontHeight#{\"FontHeight.Height\":{\"type\":\"float\",\"value\":\"24\"}}"), tr("Cỡ 24"), 0xE8E9, QStringLiteral("24"), false},
                    {QStringLiteral(".uno:FontHeight#{\"FontHeight.Height\":{\"type\":\"float\",\"value\":\"32\"}}"), tr("Cỡ 32"), 0xE8E9, QStringLiteral("32"), false},
                    {QStringLiteral(".uno:FontHeight#{\"FontHeight.Height\":{\"type\":\"float\",\"value\":\"44\"}}"), tr("Cỡ 44"), 0xE8E9, QStringLiteral("44"), false},
                }},
                {tr("Màu chữ"), {
                    {QStringLiteral(".uno:Color#{\"Color\":{\"type\":\"long\",\"value\":\"0\"}}"), tr("Đen"), 0xE790, QStringLiteral("A"), false},
                    {QStringLiteral(".uno:Color#{\"Color\":{\"type\":\"long\",\"value\":\"16711680\"}}"), tr("Đỏ"), 0xE790, QStringLiteral("A"), false},
                    {QStringLiteral(".uno:Color#{\"Color\":{\"type\":\"long\",\"value\":\"2051007\"}}"), tr("Xanh"), 0xE790, QStringLiteral("A"), false},
                }},
                {tr("Đoạn văn"), {
                    {QStringLiteral(".uno:LeftPara"), tr("Trái"), 0xE8E4, QStringLiteral("⇤"), true},
                    {QStringLiteral(".uno:CenterPara"), tr("Giữa"), 0xE8E3, QStringLiteral("≡"), true},
                    {QStringLiteral(".uno:RightPara"), tr("Phải"), 0xE8E2, QStringLiteral("⇥"), true},
                    {QStringLiteral(".uno:DefaultBullet"), tr("Gạch đầu dòng"), 0xE8FD, QStringLiteral("•"), true},
                    {QStringLiteral(".uno:DefaultNumbering"), tr("Đánh số"), 0xE9D5, QStringLiteral("1."), true},
                }},
            }},
            {tr("Chèn"), {{tr("Đối tượng"), {
                    {QStringLiteral("ppt.textbox"), tr("Hộp văn bản"), 0xE8D2, QStringLiteral("T"), false},
                    {QStringLiteral("ppt.shapes"), tr("Hình khối"), 0xE739, QStringLiteral("▭"), false},
                    {QStringLiteral("ppt.diagramCopy"), tr("Sơ đồ nhanh"), 0xE8A1, QStringLiteral("▣"), false},
                    {QStringLiteral("ppt.image"), tr("Chèn ảnh…"), 0xEB9F, QStringLiteral("🖼"), false},
                    {QStringLiteral("ppt.layerUp"), tr("Đưa lớp lên"), 0xE74A, QStringLiteral("↑"), false},
                    {QStringLiteral("ppt.layerDown"), tr("Đưa lớp xuống"), 0xE74B, QStringLiteral("↓"), false},
                    {QStringLiteral("ppt.group"), tr("Nhóm đối tượng"), 0xE8B9, QStringLiteral("▣"), false},
                    {QStringLiteral("ppt.ungroup"), tr("Bỏ nhóm"), 0xE8B9, QStringLiteral("▢"), false},
                    {QStringLiteral("ppt.alignObjects"), tr("Căn đối tượng…"), 0xE8E4, QStringLiteral("≡"), false},
                    {QStringLiteral("ppt.resizeObject"), tr("Đổi kích thước…"), 0xE8A7, QStringLiteral("↔"), false},
                    {QStringLiteral("ppt.rotateObject"), tr("Xoay…"), 0xE7AD, QStringLiteral("↻"), false},
                    {QStringLiteral(".uno:InsertTable#{\"Columns\":{\"type\":\"long\",\"value\":\"3\"},\"Rows\":{\"type\":\"long\",\"value\":\"2\"}}"), tr("Bảng 3×2"), 0xE80A, QStringLiteral("▦"), false},
                }}}},
            {tr("Trình chiếu"), {{tr("Trình chiếu"), {
                    {QStringLiteral("ppt.show"), tr("Từ đầu"), 0xE768, QStringLiteral("▶"), false},
                    {QStringLiteral("ppt.showHere"), tr("Từ slide này"), 0xE768, QStringLiteral("▷"), false},
                    {QStringLiteral("ppt.preview"), tr("Xem trước slide"), 0xE768, QStringLiteral("▷"), false},
                    {QStringLiteral("ppt.showTimed"), tr("Tự chuyển slide"), 0xE768, QStringLiteral("▶"), false},
                    {QStringLiteral("ppt.showSignature"), tr("Độc quyền"), 0xE768, QStringLiteral("▶"), false},

                }}}},
            {tr("Animation"), {{tr("Hiệu ứng vào / ra"), {
                {QStringLiteral("ppt.animationAppear"), tr("Xuất hiện"), 0xE7B8, QStringLiteral("▷"), false},
                {QStringLiteral("ppt.animationFade"), tr("Mờ dần"), 0xE7B8, QStringLiteral("▷"), false},
                {QStringLiteral("ppt.animationFly"), tr("Bay vào"), 0xE7B8, QStringLiteral("▷"), false},
                {QStringLiteral("ppt.animationZoom"), tr("Phóng to"), 0xE7B8, QStringLiteral("▷"), false},
            }}, {tr("Animation nâng cao"), {
                {QStringLiteral("ppt.animationPane"), tr("Bảng Animation"), 0xE8FD, QStringLiteral("≡"), false},
                {QStringLiteral("ppt.animationCopy"), tr("Thêm Animation"), 0xE7B8, QStringLiteral("▷"), false},
                {QStringLiteral("ppt.clearAnimationCopy"), tr("Xóa Animation"), 0xE74D, QStringLiteral("×"), false},
                {QStringLiteral("ppt.revertEffect"), tr("Quay lại hiệu ứng"), 0xE7A7, QStringLiteral("↶"), false},
            }}}},
            {tr("Transition"), {{tr("Hiệu ứng chuyển slide"), {
                {QStringLiteral("ppt.transitionFade"), tr("Mờ dần"), 0xE7B8, QStringLiteral("▷"), false},
                {QStringLiteral("ppt.transitionPush"), tr("Đẩy"), 0xE7B8, QStringLiteral("▷"), false},
                {QStringLiteral("ppt.transitionWipe"), tr("Quét"), 0xE7B8, QStringLiteral("▷"), false},
                {QStringLiteral("ppt.transitionDissolve"), tr("Hòa tan"), 0xE7B8, QStringLiteral("▷"), false},
            }}, {tr("Tùy chỉnh"), {
                {QStringLiteral("ppt.transitionPane"), tr("Tất cả Transition"), 0xE8A1, QStringLiteral("≡"), false},
                {QStringLiteral("ppt.transitionNote"), tr("Tốc độ / tự chuyển"), 0xE7B8, QStringLiteral("▷"), false},
            }}}},
            {tr("Thiết kế"), {{tr("Bố cục"), {
                {QStringLiteral(".uno:AssignLayout#{\"WhatLayout\":{\"type\":\"long\",\"value\":\"0\"}}"), tr("Tiêu đề"), 0xE8A1, QStringLiteral("T"), false},
                {QStringLiteral(".uno:AssignLayout#{\"WhatLayout\":{\"type\":\"long\",\"value\":\"20\"}}"), tr("Trống"), 0xE7C3, QStringLiteral("□"), false},
            }}, {tr("Slide Master"), {
                {QStringLiteral("ppt.masterView"), tr("Mở Slide Master"), 0xE8A1, QStringLiteral("▧"), false},
                {QStringLiteral("ppt.masterClose"), tr("Đóng Master"), 0xE711, QStringLiteral("×"), false},
                {QStringLiteral("ppt.masterBackground"), tr("Đổi nền master (bản sao)"), 0xE8A1, QStringLiteral("▧"), false},
            }}, {tr("Thuộc tính chữ"), {
                {QStringLiteral("ppt.fontSize"), tr("Cỡ tùy chỉnh"), 0xE8E9, QStringLiteral("Aa"), false},
                {QStringLiteral("ppt.textColor"), tr("Màu tùy chỉnh"), 0xE790, QStringLiteral("A"), false},
            }}}},
            {tr("Xem"), {view, {tr("Chế độ xem"), {
                {QStringLiteral("ppt.normal"), tr("Trang chiếu"), 0xE7C3, QStringLiteral("□"), false},
                {QStringLiteral("ppt.notes"), tr("Ghi chú diễn giả"), 0xE8D2, QStringLiteral("T"), false},
                {QStringLiteral("ppt.goto"), tr("Đến trang"), 0xE7C3, QStringLiteral("#"), false},
            }}}},
            {tr("In"), {{tr("In & xuất"), {
                {QStringLiteral("print"), tr("In / Xem trước"), 0xE749, QStringLiteral("🖨"), false},
                {QStringLiteral("exportPdf"), tr("Xuất PDF"), 0xEA90, QStringLiteral("PDF"), false},
            }}}},
        };
    default: // PDF / bản vẽ
        return {fileTab, {tr("Trang đầu"), {file, view}}};
    }
}

QWidget* Ribbon::buildPage(const Tab& t) {
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setObjectName(QStringLiteral("RibbonScroll"));
    scroll->setWidgetResizable(false); // preserve natural group widths; overflow scrolls
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea{background:transparent;} QScrollArea > QWidget > QWidget{background:transparent;}"));
    scroll->horizontalScrollBar()->setFixedHeight(11);
    scroll->horizontalScrollBar()->setSingleStep(36);
    auto* page = new QWidget;
    auto* h = new QHBoxLayout(page);
    h->setContentsMargins(6, 5, 6, 3);
    h->setSizeConstraint(QLayout::SetFixedSize);
    h->setSpacing(6);
    auto groups=t.groups;
    const bool presentation=m_lastKind==int(DocKind::Presentation);
    const bool office=!m_lastReadOnly&&(m_lastKind==int(DocKind::Text)||m_lastKind==int(DocKind::Spreadsheet));
    const bool home=t.title==tr("Trang đầu");
    for (int gi = 0; gi < groups.size(); ++gi) {
        const Group& g = groups[gi];
        auto* gw = new QWidget(page);
        gw->setProperty("ribbonGroup",g.title);
        gw->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);
        auto* gv = new QVBoxLayout(gw);
        gv->setContentsMargins(0, 0, 0, 0);
        gv->setSpacing(3);
        const bool fontGroup=g.title==tr("Phông chữ")&&!m_lastReadOnly &&
            (m_lastKind==int(DocKind::Text)||m_lastKind==int(DocKind::Spreadsheet)||m_lastKind==int(DocKind::Presentation));
        if(fontGroup) {
            auto* controls=new QHBoxLayout;
            controls->setSpacing(3);
            auto* family=new QComboBox(gw);family->setObjectName(QStringLiteral("RibbonFontFamily"));
            // Some platform backends (notably Windows offscreen) cannot
            // enumerate fonts. Keep the application default selectable without
            // inventing a list of installed fonts.
            QStringList families=QFontDatabase::families();
            if(families.isEmpty()) {
                const QString defaultFamily=QGuiApplication::font().family().trimmed();
                families.append(defaultFamily.isEmpty()?QStringLiteral("sans-serif"):defaultFamily);
            }
            family->addItems(families);
            family->setPlaceholderText(tr("Chọn phông"));
            family->setCurrentIndex(-1);family->setFixedWidth(158);
            family->setToolTip(tr("Phông chữ"));family->setAccessibleName(tr("Phông chữ"));
            auto* points=new QComboBox(gw);points->setObjectName(QStringLiteral("RibbonFontSize"));
            points->setPlaceholderText(tr("Cỡ"));points->setFixedWidth(65);
            for(double pt:dung::word::commonFontSizes())points->addItem(QString::number(pt));
            points->setCurrentIndex(-1);points->setToolTip(tr("Cỡ chữ (pt)"));points->setAccessibleName(tr("Cỡ chữ"));
            m_fontBox=family;m_sizeBox=points;
            const bool excel=m_lastKind==int(DocKind::Spreadsheet);
            connect(family,qOverload<int>(&QComboBox::activated),this,[this,family,excel](int index){
                if(family!=m_fontBox.data()||!family->isEnabled()||index<0||
                   index>=family->count()||family->itemText(index).isEmpty())return;
                if(family->itemData(index,Qt::UserRole+1).toBool()||
                   (m_fontInventoryVerified&&!m_documentFonts.contains(family->itemText(index)))){
                    // Display a missing font from the document, never request it
                    // as a new choice. Restore the last engine-reported value.
                    QSignalBlocker block(family);
                    family->setCurrentIndex(m_lastReportedFont.isEmpty()?-1:
                        family->findText(m_lastReportedFont,Qt::MatchFixedString|Qt::MatchCaseSensitive));
                    return;
                }
                const auto name=family->itemText(index).toUtf8().toStdString();
                const auto json=excel?dung::excel::fontName(name):dung::word::fontName(name).second;
                emit unoCommand(QStringLiteral(".uno:CharFontName#")+QString::fromStdString(json));
            });
            connect(points,qOverload<int>(&QComboBox::activated),this,[this,points,excel](int index){
                if(points!=m_sizeBox.data()||!points->isEnabled()||index<0||index>=points->count())return;
                bool ok=false;const double pt=points->itemText(index).toDouble(&ok);
                if(!ok||pt<1||pt>400)return;
                const auto json=excel?dung::excel::fontHeight(qRound(pt)):dung::word::fontSize(pt).second;
                emit unoCommand(QStringLiteral(".uno:FontHeight#")+QString::fromStdString(json));
            });
            controls->addWidget(family);controls->addWidget(points);controls->addStretch(1);
            gv->addLayout(controls);
        }
        auto* row = new QGridLayout;
        row->setContentsMargins(0,0,0,0);row->setSpacing(2);
        int buttonIndex=0;
        const bool clipboard=office&&home&&g.title==tr("Bộ nhớ tạm");
        const bool styles=office&&home&&g.title==tr("Kiểu");
        const bool number=office&&home&&g.title==tr("Số");
        const bool labeled=(presentation && !fontGroup &&
            (!home || g.title==tr("Trang chiếu") || g.title==tr("Sắp xếp slide") || g.title==tr("Bố cục"))) ||
            (office&&!fontGroup&&!styles&&!number&&(!home||clipboard)) || m_lastKind==int(DocKind::Drawing);
        const int rows=fontGroup?((office||presentation)?2:1):(clipboard?3:(styles?1:(labeled||g.buttons.size()>3?2:1)));
        for (const Btn& b : g.buttons) {
            if(fontGroup && b.id==QLatin1String("word:font"))continue;
            if(m_lastKind==int(DocKind::Spreadsheet)&&b.id==QLatin1String("xl:fontName"))continue;
            auto* tb = new QToolButton(gw);
            tb->setObjectName(QStringLiteral("RibbonButton"));
            const bool bigPaste=clipboard&&b.id==QLatin1String("paste");
            const bool numberMenu=number&&b.id==QLatin1String(".uno:NumberFormatStandard");
            tb->setToolButtonStyle(bigPaste?Qt::ToolButtonTextUnderIcon:styles?Qt::ToolButtonTextOnly:(labeled||numberMenu)?Qt::ToolButtonTextBesideIcon:Qt::ToolButtonIconOnly);
            tb->setCheckable(b.checkable);
            tb->setAutoRaise(true);
            tb->setFocusPolicy(Qt::NoFocus); // không lấy focus khỏi tài liệu
            QColor iconColor=theme::kBlueDark;
            if(office){
                iconColor=QColor("#364152");
                if(b.id==QLatin1String("paste")||b.id==QLatin1String(".uno:FormatPaintbrush"))iconColor=QColor("#A66B23");
                else if(b.id==QLatin1String("word:color")||b.id==QLatin1String("xl:textColor"))iconColor=QColor("#B63C36");
                else if(b.id==QLatin1String("word:back")||b.id==QLatin1String("xl:fillColor"))iconColor=QColor("#A77712");
                else if(b.id==QLatin1String("xl:insertChart")||b.id==QLatin1String("xl:createPivot")||b.id==QLatin1String(".uno:DataFilterAutoFilter"))iconColor=QColor("#23754B");
            }
            const int iconSide=bigPaste?32:office?20:22;
            QIcon buttonIcon;
            const auto iconName=dung::ui::iconNameForCommand(b.id);
            for(int dpr:{1,2,3}){
                buttonIcon.addPixmap(dung::ui::pixmap(iconName,iconColor,iconSide,dpr),QIcon::Normal);
                buttonIcon.addPixmap(dung::ui::pixmap(iconName,dung::ui::disabledIconColor(),iconSide,dpr),QIcon::Disabled);
            }
            tb->setIcon(buttonIcon);tb->setIconSize(QSize(iconSide,iconSide));
            tb->setText(b.label);
            tb->setToolTip(b.label);
            tb->setAccessibleName(b.label);
            tb->setProperty("commandId",b.id);
            if(bigPaste){
                auto* menu=new QMenu(tb);
                auto* normal=menu->addAction(tr("Dán giữ định dạng"));
                auto* plain=menu->addAction(tr("Chỉ dán văn bản"));
                connect(normal,&QAction::triggered,this,[this]{emit appAction(QStringLiteral("paste"));});
                connect(plain,&QAction::triggered,this,[this]{emit appAction(QStringLiteral("pasteText"));});
                // Do not use Qt's native split-menu strip: on Windows it can paint a black full-height bar.
                tb->setFixedSize(82,88);
                auto* drop=new QToolButton(tb);
                drop->setObjectName(QStringLiteral("PasteOptions"));
                drop->setText(QStringLiteral("▾"));
                drop->setAccessibleName(tr("Tùy chọn dán"));
                drop->setToolTip(drop->accessibleName());
                drop->setFocusPolicy(Qt::NoFocus);
                drop->setCursor(Qt::PointingHandCursor);
                drop->setStyleSheet(QStringLiteral("QToolButton#PasteOptions{background:transparent;border:0;color:#52647C;padding:0;} QToolButton#PasteOptions:hover{background:#E8F0FF;border-radius:4px;}"));
                drop->setGeometry(61,66,20,20);
                connect(drop,&QToolButton::clicked,this,[drop,menu]{menu->popup(drop->mapToGlobal(QPoint(0,drop->height())));});
            }else if(styles){
                tb->setText(QStringLiteral("AaBbCc\n")+b.label);
                QFont f=tb->font();f.setBold(b.id!=QLatin1String("word:style0"));tb->setFont(f);
                tb->setStyleSheet(QStringLiteral("QToolButton#RibbonButton{background:#FFFFFF;border:1px solid #D9E1EB;border-radius:3px;color:#263D58;padding:4px;} QToolButton#RibbonButton:hover{background:#E8F0FF;border-color:#2864BA;}"));
                tb->ensurePolished();tb->setFixedSize(qMax(112,tb->fontMetrics().horizontalAdvance(b.label)+24),80);
            }else if(numberMenu){
                tb->setText(tr("Định dạng số"));
                tb->setToolTip(tr("Chọn định dạng số cho ô hoặc vùng đang chọn"));
                tb->setAccessibleName(tr("Định dạng số"));
                auto* menu=new QMenu(tb);
                menu->setObjectName(QStringLiteral("RibbonNumberFormatMenu"));
                for(const auto& format:g.buttons){
                    if(format.id.contains(QLatin1String("Decimals")))continue;
                    auto* action=menu->addAction(dung::ui::icon(dung::ui::iconNameForCommand(format.id),iconColor),format.label);
                    action->setProperty("ribbonNumberCommand",format.id);
                    action->setCheckable(format.checkable);
                    connect(action,&QAction::triggered,this,[this,id=format.id,action]{
                        // Like the ribbon buttons, display the engine's confirmed state.
                        if(action->isCheckable())action->setChecked(!action->isChecked());
                        if(!action->isEnabled())return;
                        for(const auto& b:m_buttons.values(id))if(b&&b->isEnabled()){emit unoCommand(id);break;}
                    });
                }
                // No native MenuButtonPopup: Windows can paint a full-height
                // black strip. Both the label and the custom arrow open the
                // same menu; selecting "Chung" remains an explicit action.
                tb->ensurePolished();tb->setFixedSize(qMax(160,tb->fontMetrics().horizontalAdvance(tb->text())+72),30);
                auto* drop=new QToolButton(tb);
                drop->setObjectName(QStringLiteral("NumberFormatOptions"));
                drop->setText(QStringLiteral("▾"));drop->setAccessibleName(tr("Mở danh sách định dạng số"));
                drop->setToolTip(drop->accessibleName());drop->setFocusPolicy(Qt::NoFocus);
                drop->setCursor(Qt::PointingHandCursor);
                drop->setStyleSheet(QStringLiteral("QToolButton#NumberFormatOptions{background:transparent;border:0;color:#52647C;padding:0;} QToolButton#NumberFormatOptions:hover{background:#E8F0FF;border-radius:4px;}"));
                drop->setGeometry(tb->width()-25,3,22,24);
                auto openNumberMenu=[tb,menu]{if(tb->isEnabled())menu->popup(tb->mapToGlobal(QPoint(0,tb->height())));};
                connect(drop,&QToolButton::clicked,this,openNumberMenu);
                connect(tb,&QToolButton::clicked,this,openNumberMenu);
            }else if(labeled){
                tb->ensurePolished();
                tb->setFixedSize(qMax(tb->sizeHint().width()+12,tb->fontMetrics().horizontalAdvance(b.label)+iconSide+24),29);
            }else {tb->ensurePolished();tb->setFixedSize(34,30);}
            const QString id = b.id;
            if(!numberMenu)connect(tb, &QToolButton::clicked, this, [this, id, tb] {
                if (id.startsWith(QLatin1String(".uno:"))) {
                    if (tb->isCheckable()) tb->setChecked(!tb->isChecked()); // trạng thái thật do engine báo lại
                    emit unoCommand(id);
                } else {
                    emit appAction(id);
                }
            });
            m_buttons.insert(id, tb);
            if(bigPaste)row->addWidget(tb,0,0,3,1);
            else if(clipboard)row->addWidget(tb,(buttonIndex-1)%3,1+(buttonIndex-1)/3);
            else if(numberMenu)row->addWidget(tb,0,0,1,5);
            else if(number)row->addWidget(tb,1,buttonIndex-1);
            else if((office||presentation)&&fontGroup){const int cols=(g.buttons.size()+1)/2;row->addWidget(tb,buttonIndex/cols,buttonIndex%cols);}
            else row->addWidget(tb,buttonIndex%rows,buttonIndex/rows);
            ++buttonIndex;
        }
        gv->addLayout(row);gv->addStretch(1);
        auto* lbl = new QLabel(g.title, gw);
        lbl->setObjectName(QStringLiteral("GroupLabel"));
        lbl->setAlignment(Qt::AlignHCenter);
        gv->addWidget(lbl);
        gv->activate();gw->setMinimumWidth(qMax(gv->sizeHint().width(),lbl->sizeHint().width()+8));
        h->addWidget(gw);
        if (gi + 1 < groups.size()) {
            auto* sep = new QFrame(page);
            sep->setObjectName(QStringLiteral("GroupSep"));
            sep->setFrameShape(QFrame::VLine);
            h->addWidget(sep);
        }
    }
    h->activate();page->adjustSize();
    scroll->setWidget(page);
    return scroll;
}

void Ribbon::setKind(DocKind kind, bool readOnly) {
    if (m_lastKind == (int)kind && m_lastReadOnly == readOnly) return;
    m_lastKind = (int)kind;
    m_lastReadOnly = readOnly;
    {   // màu nhấn theo ứng dụng: QSS chọn theo thuộc tính "kind"
        const char* k = kind == DocKind::Spreadsheet ? "excel" : kind == DocKind::Presentation ? "ppt"
                      : kind == DocKind::Drawing ? "pdf" : "word";
        setProperty("kind", QString::fromLatin1(k));
        style()->unpolish(this);
        style()->polish(this);
    }
    while (m_tabs->count()) m_tabs->removeTab(0);
    while (m_pages->count()) {
        QWidget* w = m_pages->widget(0);
        m_pages->removeWidget(w);
        w->deleteLater();
    }
    m_buttons.clear();m_fontBox=nullptr;m_sizeBox=nullptr;
    m_documentFonts.clear();m_fontInventoryVerified=false;m_lastReportedFont.clear();
    for (const Tab& t : tabsFor(kind, readOnly)) {
        m_tabs->addTab(t.title);
        m_pages->addWidget(buildPage(t));
    }
    // Lần đầu mở tab "Trang đầu" (chỉ số 1, sau tab "Tệp")
    m_tabs->setCurrentIndex(qMin(1, m_tabs->count()-1));
}

void Ribbon::setDocumentFonts(const QStringList& names) {
    m_documentFonts=names;
    m_documentFonts.removeDuplicates();
    m_fontInventoryVerified=!m_documentFonts.isEmpty();
    if(!m_fontBox)return;
    QSignalBlocker blocker(m_fontBox.data());
    m_lastReportedFont.clear();
    m_fontBox->clear();
    if(m_fontInventoryVerified){
        m_fontBox->addItems(m_documentFonts);
        m_fontBox->setToolTip(tr("Phông chữ mà engine tài liệu nhận diện"));
    }else{
        auto fallback=QFontDatabase::families();
        if(fallback.isEmpty()){
            const QString family=QGuiApplication::font().family().trimmed();
            fallback.append(family.isEmpty()?QStringLiteral("sans-serif"):family);
        }
        m_fontBox->addItems(fallback);
        m_fontBox->setToolTip(tr("Danh sách font hệ thống; engine chưa xác minh danh sách"));
    }
    m_fontBox->setCurrentIndex(-1);
}

void Ribbon::setCommandState(const QString& cmd, const QString& value) {
    QComboBox* selector=cmd==QLatin1String(".uno:CharFontName")?m_fontBox.data():
        cmd==QLatin1String(".uno:FontHeight")?m_sizeBox.data():nullptr;
    if(selector) {
        QSignalBlocker blocker(selector);
        if(value==QLatin1String("disabled")) selector->setEnabled(false);
        else {
            selector->setEnabled(true);
            if(value!=QLatin1String("enabled")) {
                QString text=value.trimmed();
                if(selector==m_fontBox.data()){
                    m_lastReportedFont=text;
                    // Keep only the currently reported display-only font.
                    // A missing name from another caret must not become a
                    // selectable font, even when only Qt fallback is available.
                    for(int i=selector->count()-1;i>=0;--i)
                        if(selector->itemData(i,Qt::UserRole+1).toBool()&&selector->itemText(i)!=text)
                            selector->removeItem(i);
                }
                bool addMissing=false;
                if(selector==m_sizeBox.data()) {
                    bool ok=false;const double pt=text.toDouble(&ok);
                    if(ok&&pt>=1&&pt<=400){text=QString::number(pt);addMissing=true;}
                } else addMissing=!text.isEmpty();
                // Most caret movements repeat the current font/size. Skip the
                // linear model search only if the actual selected item matches.
                // Never cache engine acknowledgements instead of widget state.
                const bool same=selector->currentIndex()>=0&&selector->currentText()==text;
                if(!same) {
                    int index=selector->findText(text,Qt::MatchFixedString|Qt::MatchCaseSensitive);
                    if(index<0&&addMissing) {
                        selector->addItem(text);
                        index=selector->count()-1;
                        if(selector==m_fontBox.data()){
                            selector->setItemData(index,true,Qt::UserRole+1);
                            selector->setItemData(index,m_fontInventoryVerified
                                ?tr("Phông trong tài liệu nhưng không có trong danh sách engine")
                                :tr("Phông gốc trong tài liệu; chưa xác minh khả năng sử dụng"),Qt::ToolTipRole);
                        }
                    }
                    if(selector->currentIndex()!=index)selector->setCurrentIndex(index);
                }
            }
        }
    }
    // Number-format dropdown entries mirror the same engine state as their buttons.
    for(const auto& owner:m_buttons.values(QStringLiteral(".uno:NumberFormatStandard"))){
        if(!owner)continue;
        auto* menu=owner->findChild<QMenu*>(QStringLiteral("RibbonNumberFormatMenu"),Qt::FindDirectChildrenOnly);
        if(!menu)continue;
        for(auto* action:menu->actions()){
            if(action->property("ribbonNumberCommand").toString()!=cmd)continue;
            if(value==QLatin1String("disabled"))action->setEnabled(false);
            else if(value==QLatin1String("enabled"))action->setEnabled(true);
            else if(action->isCheckable()){
                action->setEnabled(true);
                action->setChecked(value==QLatin1String("true"));
            }
        }
    }
    for(const auto& button:m_buttons.values(cmd)){
        if(!button)continue;
        QToolButton* b=button.data();
        if (value == QLatin1String("disabled")) b->setEnabled(false);
        else if (value == QLatin1String("enabled")) b->setEnabled(true);
        else if (b->isCheckable()) { b->setEnabled(true); b->setChecked(value == QLatin1String("true")); }
    }
}

void Ribbon::resetStates(const QHash<QString, QString>& states) {
    m_lastReportedFont.clear();
    for(auto* box:{m_fontBox.data(),m_sizeBox.data()})if(box){QSignalBlocker block(box);box->setCurrentIndex(-1);box->setEnabled(true);}
    for (auto it = m_buttons.begin(); it != m_buttons.end(); ++it){
        if(!it.value())continue;
        it.value()->setEnabled(true);
        if(it.value()->isCheckable())it.value()->setChecked(false);
    }
    for(const auto& owner:m_buttons.values(QStringLiteral(".uno:NumberFormatStandard"))){
        if(!owner)continue;
        auto* menu=owner->findChild<QMenu*>(QStringLiteral("RibbonNumberFormatMenu"),Qt::FindDirectChildrenOnly);
        if(!menu)continue;
        for(auto* action:menu->actions()){
            if(!action->property("ribbonNumberCommand").isValid())continue;
            action->setEnabled(true);
            if(action->isCheckable())action->setChecked(false);
        }
    }
    for (auto it = states.begin(); it != states.end(); ++it) setCommandState(it.key(), it.value());
}

QStringList Ribbon::commandIds() const {
    QStringList ids;
    for (DocKind k : {DocKind::Text, DocKind::Spreadsheet, DocKind::Presentation, DocKind::Drawing})
        for (bool ro : {false, true})
            for (const Tab& t : tabsFor(k, ro))
                for (const Group& g : t.groups)
                    for (const Btn& b : g.buttons)
                        if (!ids.contains(b.id)) ids << b.id;
    return ids;
}
