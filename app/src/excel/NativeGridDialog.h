// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeGrid.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QTableView>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <QKeySequence>
namespace dung::excel {
// Temporary read-only integration of the native model. It owns no editor,
// never writes the source and is not a second competing spreadsheet engine.
class NativeGridDialog final:public QDialog {
public:
    explicit NativeGridDialog(QWidget* parent=nullptr):QDialog(parent){
        setWindowTitle(tr("Excel · Xem dữ liệu OOXML"));
        resize(1024,660);
        auto* layout=new QVBoxLayout(this);
        auto* top=new QHBoxLayout;
        m_sheets=new QComboBox(this);m_sheets->setAccessibleName(tr("Sheet"));
        m_address=new QLineEdit(this);m_address->setFixedWidth(110);
        m_address->setPlaceholderText("A1");m_address->setAccessibleName(tr("Địa chỉ ô"));
        auto* go=new QPushButton(tr("Đến ô"),this);
        m_formula=new QLineEdit(this);m_formula->setReadOnly(true);
        m_formula->setAccessibleName(tr("Giá trị hoặc công thức đã lưu"));
        top->addWidget(m_sheets);top->addWidget(m_address);top->addWidget(go);
        top->addWidget(new QLabel("ƒx",this));top->addWidget(m_formula,1);
        layout->addLayout(top);
        m_view=new QTableView(this);m_model=new NativeGridModel(m_view);m_view->setModel(m_model);
        m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_view->setSelectionBehavior(QAbstractItemView::SelectItems);
        m_view->setWordWrap(false);
        m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        m_view->horizontalHeader()->setDefaultSectionSize(112);
        m_view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        m_view->verticalHeader()->setDefaultSectionSize(24);
        m_view->verticalHeader()->setFixedWidth(78);
        layout->addWidget(m_view,1);
        m_status=new QLabel(tr("Chỉ đọc · giá trị công thức lấy từ tệp, chưa tính lại"),this);
        m_status->setWordWrap(true);
        auto* bottom=new QHBoxLayout;bottom->addWidget(m_status,1);
        auto* copy=new QPushButton(tr("Sao chép vùng"),this);
        auto* close=new QPushButton(tr("Đóng"),this);
        bottom->addWidget(copy);bottom->addWidget(close);layout->addLayout(bottom);
        connect(close,&QPushButton::clicked,this,&QDialog::accept);
        connect(m_sheets,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](int index){loadSheet(index);});
        const auto jump=[this]{
            int row=0,col=0;
            if(!parseAddress(m_address->text().trimmed().toUpper(),&row,&col)){
                m_status->setText(tr("Địa chỉ ô không hợp lệ."));return;
            }
            const auto ix=m_model->index(row,col);
            m_view->setCurrentIndex(ix);m_view->scrollTo(ix,QAbstractItemView::PositionAtCenter);
            m_view->setFocus();
        };
        connect(go,&QPushButton::clicked,this,jump);
        connect(m_address,&QLineEdit::returnPressed,this,jump);
        connect(m_view->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex& ix,const QModelIndex&){
            m_address->setText(cellAddress(ix.row(),ix.column()));
            m_formula->setText(m_model->formulaOrValue(ix));
        });
        connect(copy,&QPushButton::clicked,this,[this]{copyRange();});
        auto* shortcut=new QShortcut(QKeySequence::Copy,m_view);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut,&QShortcut::activated,this,[this]{copyRange();});
    }
    bool openWorkbook(const QString& source,const QString& preferredSheet,QString* error){
        if(!m_workbook.open(source,error))return false;
        QSignalBlocker guard(m_sheets);m_sheets->clear();
        int selected=0;
        for(int i=0;i<m_workbook.sheets().size();++i){
            const auto& sheet=m_workbook.sheets()[i];
            if(sheet.hidden)continue;
            if(sheet.name==preferredSheet)selected=m_sheets->count();
            m_sheets->addItem(sheet.name,i);
        }
        if(m_sheets->count()==0)return ooxml::fail(error,"No visible worksheet");
        m_sheets->setCurrentIndex(selected);
        return loadSheet(selected,error);
    }
private:
    bool loadSheet(int index,QString* error=nullptr){
        if(index<0)return false;
        NativeSheetData data;QString why;
        if(!m_workbook.readSheet(m_sheets->itemData(index).toInt(),&data,&why)){
            m_model->setSheet({});m_view->setEnabled(false);m_formula->clear();
            m_status->setText(tr("Không đọc được sheet: %1").arg(why));return ooxml::fail(error,why);
        }
        const auto count=data.cells.size();
        m_model->setSheet(std::move(data));m_view->setEnabled(true);
        m_view->setCurrentIndex(m_model->index(0,0));
        m_status->setText(tr("%1 ô lưu trong bộ nhớ · chỉ đọc · chưa tính lại công thức").arg(count));
        if(error)error->clear();return true;
    }
    void copyRange(){
        const auto ranges=m_view->selectionModel()->selection();
        if(ranges.size()!=1){m_status->setText(tr("Chọn một vùng hình chữ nhật để sao chép."));return;}
        const auto range=ranges.first();
        if(qint64(range.height())*range.width()>100000){
            m_status->setText(tr("Mỗi lượt sao chép tối đa 100.000 ô."));return;
        }
        QString output;
        for(int r=range.top();r<=range.bottom();++r){
            if(r>range.top())output+='\n';
            for(int c=range.left();c<=range.right();++c){
                if(c>range.left())output+='\t';
                auto value=m_model->data(m_model->index(r,c)).toString();
                if(value.contains('\t')||value.contains('\n')||value.contains('\r')||value.contains('"')){
                    value.replace("\"","\"\"");value='"'+value+'"';
                }
                output+=value;
                if(output.size()>8*1024*1024){m_status->setText(tr("Vùng sao chép quá lớn."));return;}
            }
        }
        QApplication::clipboard()->setText(output);
        m_status->setText(tr("Đã sao chép giá trị đã lưu; không thay đổi tài liệu."));
    }
    NativeWorkbook m_workbook;
    NativeGridModel* m_model=nullptr;QTableView* m_view=nullptr;
    QComboBox* m_sheets=nullptr;QLineEdit *m_address=nullptr,*m_formula=nullptr;QLabel* m_status=nullptr;
};
}
