// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QFrame>
namespace dung::creativeui {
inline void style(QWidget* page){
    page->setStyleSheet(QStringLiteral(R"(
QWidget#DungDesignPage,QWidget#DungImagePage,QWidget#DungDataPage { background:#F5F7FB;color:#23334B; }
QFrame#CreativePanel { background:white;border:1px solid #DFE6F0;border-radius:10px; }
QLabel#CreativeSection {color:#64748B;font-weight:700;font-size:12px;padding-top:7px;padding-bottom:3px;}
QPushButton {background:white;color:#263C59;border:1px solid #D8E1EE;border-radius:6px;padding:5px 9px;min-height:23px;}
QPushButton:hover {background:#EAF2FF;border-color:#94B4E8;}
QPushButton:pressed,QPushButton:checked {background:#DCEAFF;border-color:#5785D2;color:#204F97;}
QPushButton:disabled {color:#9AA8B8;background:#F1F4F8;border-color:#E4E9EF;}
QPushButton[creativePrimary="true"] {background:#2864BA;color:white;border-color:#2864BA;font-weight:600;}
QPushButton[creativePrimary="true"]:disabled {background:#DCE5F2;color:#8493A6;border-color:#DCE5F2;}
QLineEdit,QSpinBox,QDoubleSpinBox,QComboBox,QTextEdit {background:white;border:1px solid #DCE4EF;border-radius:5px;padding:4px;color:#263C59;}
QListWidget,QTableView {background:white;border:1px solid #DFE6F0;border-radius:6px;alternate-background-color:#F4F7FC;selection-background-color:#DCEAFF;selection-color:#1E4278;}
QHeaderView::section {background:#EDF2F8;color:#405773;border:0;border-bottom:1px solid #DCE4EF;padding:6px;font-weight:600;}
QScrollArea {border:0;background:transparent;}
QTabWidget::pane {background:white;border:1px solid #DFE6F0;border-radius:6px;}
QTabBar::tab {background:#EEF2F8;color:#50617A;padding:8px 12px;margin-right:2px;border-top-left-radius:5px;border-top-right-radius:5px;}
QTabBar::tab:selected {background:white;color:#2864BA;font-weight:700;}
)"));
}
inline QLabel* section(const QString& label,QWidget* parent){auto* l=new QLabel(label,parent);l->setObjectName("CreativeSection");return l;}
inline void primary(QPushButton* button){button->setProperty("creativePrimary",true);}
inline QFrame* panel(QWidget* parent){auto* f=new QFrame(parent);f->setObjectName("CreativePanel");return f;}
}
