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
    auto* brand=new QLabel(tr("Dũng Office"),row1);brand->setObjectName(QStringLiteral("WorkspaceBrand"));h->addWidget(brand);
    m_version=new QLabel(QStringLiteral("v")+QApplication::applicationVersion(),row1);m_version->setObjectName(QStringLiteral("WorkspaceVersion"));h->addWidget(m_version);
    m_free=new QLabel(tr("Miễn phí"),row1);m_free->setObjectName(QStringLiteral("WorkspaceFree"));h->addWidget(m_free);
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
    auto* search = m_search = new QPushButton(tr("Tìm kiếm (Ctrl+K)"),row1);
    search->setObjectName(QStringLiteral("WorkspaceSearch"));
    search->setIcon(icon(symbol(QStringLiteral("search"), theme::kBlue, QColor(0, 0, 0, 0), 20, devicePixelRatioF())));
    search->setIconSize(QSize(20, 20));
    search->setFixedSize(214,32);
    search->setAccessibleName(tr("Tìm chức năng"));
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
    const bool editing=kind==QLatin1String("word")||kind==QLatin1String("excel")||kind==QLatin1String("ppt")||kind==QLatin1String("pdf");
    for (int i = 0; i < 5; ++i) {
        // Navigation is in the left rail while editing; avoid duplicate tabs above the ribbon.
        m_tabs[i]->setVisible(!editing);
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
    m_version->setVisible(!compact);m_free->setVisible(!compact);
    m_search->setText(compact?QString():tr("Tìm kiếm (Ctrl+K)"));
    m_search->setFixedSize(compact?36:214,32);
    m_ready->hide();
}

} // namespace shell
