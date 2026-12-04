// SPDX-License-Identifier: MPL-2.0
#include "TopBar.h"

#include "ShellIcons.h"
#include "../Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <QApplication>

namespace shell {

static const char* kKinds[5] = {"home", "word", "excel", "ppt", "pdf"};

TopBar::TopBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("TopBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // ---- Hàng 1: thẻ ứng dụng ----
    auto* row1 = new QWidget(this);
    row1->setObjectName(QStringLiteral("TopRow"));
    row1->setAttribute(Qt::WA_StyledBackground, true);
    row1->setFixedHeight(48);
    auto* h = new QHBoxLayout(row1);
    h->setContentsMargins(10, 0, 10, 0);
    h->setSpacing(3);
    auto* open=new QPushButton(tr("Mở tệp"),row1);
    open->setObjectName(QStringLiteral("GlobalOpenFile"));
    open->setIcon(icon(symbol(QStringLiteral("open"),theme::kBlue,QColor(0,0,0,0),19,devicePixelRatioF())));
    open->setToolTip(tr("Mở tệp Word, Excel, PowerPoint hoặc PDF (Ctrl+O)"));
    open->setAccessibleName(open->toolTip());open->setCursor(Qt::PointingHandCursor);
    open->setStyleSheet(QStringLiteral("QPushButton#GlobalOpenFile{background:white;color:#235AA7;border:1px solid #C8D8EE;border-radius:7px;padding:5px 10px;font-weight:600;} QPushButton#GlobalOpenFile:hover{background:#E6F0FF;}"));
    connect(open,&QPushButton::clicked,this,[this]{emit quickLinkClicked(QStringLiteral("open"));});
    h->addWidget(open);
    h->addStretch(1);
    const QString names[5] = {tr("Trang chủ"), QStringLiteral("Word"), QStringLiteral("Excel"),
                              QStringLiteral("PowerPoint"), QStringLiteral("PDF")};
    for (int i = 0; i < 5; ++i) {
        auto* b = m_tabs[i] = new QPushButton(names[i], row1);
        b->setObjectName(QStringLiteral("TopTab"));
        b->setProperty("kind", QString::fromLatin1(kKinds[i]));
        b->setProperty("active", false);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedHeight(48);
        const QString k = QString::fromLatin1(kKinds[i]);
        connect(b, &QPushButton::clicked, this, [this, k] { emit tabClicked(k); });
        h->addWidget(b);
    }
    h->addStretch(1);
    auto* search = new QPushButton(row1);
    search->setObjectName(QStringLiteral("RoundBtn"));
    search->setIcon(icon(symbol(QStringLiteral("search"), theme::kBlue, QColor(0, 0, 0, 0), 20, devicePixelRatioF())));
    search->setIconSize(QSize(20, 20));
    search->setFixedSize(36, 36);
    search->setToolTip(tr("Tìm lệnh nhanh (Ctrl+K)"));
    search->setCursor(Qt::PointingHandCursor);
    search->setFocusPolicy(Qt::NoFocus);
    connect(search, &QPushButton::clicked, this, &TopBar::searchRequested);
    h->addWidget(search);
    h->addSpacing(8);
    m_save = new QLabel(tr("● Lưu trên máy bạn"), row1);
    m_save->setObjectName(QStringLiteral("TopSave"));
    h->addWidget(m_save);
    m_ready = new QLabel(tr("Sẵn sàng"), row1);
    m_ready->setObjectName(QStringLiteral("TopReady"));
    m_ready->hide();
    // The native Windows title bar owns minimize/maximize/close.
    v->addWidget(row1);
}

void TopBar::setActive(const QString& kind) {
    for (int i = 0; i < 5; ++i) {
        const bool on = kind == QLatin1String(kKinds[i]);
        const auto previous=m_tabs[i]->property("active");
        if(previous.isValid()&&previous.toBool()==on)continue;
        m_tabs[i]->setProperty("active", on);
        m_tabs[i]->style()->unpolish(m_tabs[i]);
        m_tabs[i]->style()->polish(m_tabs[i]);
    }
}

void TopBar::setSaveText(const QString& html) { if(m_save->text()!=html)m_save->setText(html); }
void TopBar::setReadyText(const QString& text) { if(m_ready->text()!=text)m_ready->setText(text); }

void TopBar::setCompact(bool compact) {
    m_save->setVisible(!compact);
    m_ready->hide();
}

} // namespace shell
