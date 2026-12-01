// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeGrid.h"
#include "NativeCellSave.h"
#include <QInputDialog>
#include <QFileDialog>
#include <QMessageBox>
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
// Staged scalar editing in the same sparse model; only verified new XLSX
// copies are published. Dependent workbooks still use the full editor.
class NativeGridDialog final:public QDialog {
public:
    explicit NativeGridDialog(QWidget* parent=nullptr):QDialog(parent){
        setWindowTitle(tr("Excel · Lưới OOXML"));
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
        m_view->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed|QAbstractItemView::AnyKeyPressed);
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
        auto* edit=new QPushButton(tr("Sửa ô"),this);
        m_undo=new QPushButton(tr("Hoàn tác"),this);
        m_redo=new QPushButton(tr("Làm lại"),this);
        m_save=new QPushButton(tr("Lưu bản sao"),this);
        bottom->addWidget(copy);bottom->addWidget(edit);bottom->addWidget(m_undo);
        bottom->addWidget(m_redo);bottom->addWidget(m_save);bottom->addWidget(close);layout->addLayout(bottom);
        connect(edit,&QPushButton::clicked,this,[this]{m_view->edit(m_view->currentIndex());});
        m_model->editRequested=[this](const QModelIndex& index,const QString& value){return stageEdit(index,value);};
        connect(m_undo,&QPushButton::clicked,this,[this]{undoEdit(false);});
        connect(m_redo,&QPushButton::clicked,this,[this]{undoEdit(true);});
        connect(m_save,&QPushButton::clicked,this,[this]{saveCopy();});
        refreshEdits();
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
        const auto hash=ooxml::fingerprint(source);
        if(hash.size()!=32||!m_workbook.open(source,error)||ooxml::fingerprint(source)!=hash)return ooxml::fail(error,"Workbook unavailable or changed");
        m_source=source;m_sourceHash=hash;m_pending.clear();m_redoEdits.clear();refreshEdits();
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
    void done(int result)override{
        if(!m_pending.isEmpty()&&QMessageBox::question(this,tr("Chỉnh sửa chưa lưu"),
            tr("Bỏ các thay đổi chưa lưu?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        QDialog::done(result);
    }
private:
    struct Edit {int row,column;std::optional<NativeCell> before;NativeCell after;};
    void refreshEdits(){
        m_undo->setEnabled(!m_pending.isEmpty());m_redo->setEnabled(!m_redoEdits.isEmpty());
        m_save->setEnabled(!m_pending.isEmpty());
        m_sheets->setEnabled(m_pending.isEmpty());
    }
    bool stageEdit(const QModelIndex& index,const QString& value){
        if(!index.isValid()||!m_workbook.sourcePresent()||m_editXml.isEmpty()){
            m_status->setText(tr("Sheet này chỉ đọc trong lưới native."));return false;
        }
        const auto* cell=m_model->storedCell(index);
        if(cell&&(!cell->formula.isEmpty()||!(cell->type.isEmpty()||cell->type=="n"||cell->type=="inlineStr"))){
            m_status->setText(tr("Ô này cần trình chỉnh sửa đầy đủ."));return false;
        }
        if(cell&&cell->value==value)return true;
        if(m_pending.size()>=64){m_status->setText(tr("Tối đa 64 thao tác mỗi lượt lưu."));return false;}
        QString type,error;QByteArray verified;
        if(!scalarInput(value,&type,&error)||
           !patchScalarCell(m_editXml,index.row(),index.column(),value,&verified,&error)){
            m_status->setText(tr("Không thể sửa ô này: %1").arg(error));return false;
        }
        const std::optional<NativeCell> before=cell?std::optional<NativeCell>(*cell):std::nullopt;
        NativeCell after;after.type=type;after.value=value;after.style=cell?cell->style:0;
        if(!m_model->restoreCell(index,after))return false;
        m_pending.append({index.row(),index.column(),before,after});m_redoEdits.clear();
        m_formula->setText(m_model->formulaOrValue(index));refreshEdits();
        m_status->setText(tr("%1 thao tác chờ lưu · chưa thay đổi tệp nguồn").arg(m_pending.size()));
        return true;
    }
    void undoEdit(bool redo){
        auto& from=redo?m_redoEdits:m_pending;auto& to=redo?m_pending:m_redoEdits;
        if(from.isEmpty())return;
        const auto edit=from.last();const auto ix=m_model->index(edit.row,edit.column);
        if(!m_model->restoreCell(ix,redo?std::optional<NativeCell>(edit.after):edit.before))return;
        from.removeLast();to.append(edit);m_view->setCurrentIndex(ix);
        m_formula->setText(m_model->formulaOrValue(ix));refreshEdits();
        m_status->setText(tr("%1 thao tác đang chờ lưu").arg(m_pending.size()));
    }
    void saveCopy(){
        if(m_pending.isEmpty())return;
        const auto name=m_sheets->currentText();
        const auto sourceInfo=QFileInfo(m_source);
        const auto dest=QFileDialog::getSaveFileName(this,tr("Lưu bản XLSX mới"),
            sourceInfo.absolutePath()+"/"+sourceInfo.completeBaseName()+"-native.xlsx",tr("Excel (*.xlsx)"));
        if(dest.isEmpty())return;
        QVector<PlainCellChange> changes;
        for(const auto& edit:m_pending)changes.append({edit.row,edit.column,edit.after.value});
        QString error;
        if(!savePlainCellCopy(m_source,m_sourceHash,m_sheets->currentData().toInt(),changes,dest,&error)){
            QMessageBox::warning(this,tr("Không lưu được XLSX"),error);return;
        }
        m_pending.clear();m_redoEdits.clear();
        if(!openWorkbook(dest,name,&error)){
            QMessageBox::warning(this,tr("Đã lưu bản sao"),tr("Đã lưu %1 nhưng chưa mở lại được: %2").arg(dest,error));
            QDialog::done(QDialog::Accepted);return;
        }
        m_status->setText(tr("Đã lưu bản sao đã kiểm tra: %1").arg(dest));
    }
    bool loadSheet(int index,QString* error=nullptr){
        if(index<0)return false;
        NativeSheetData data;QString why;
        if(!m_workbook.readSheet(m_sheets->itemData(index).toInt(),&data,&why)){
            m_model->setSheet({});m_view->setEnabled(false);m_formula->clear();
            m_status->setText(tr("Không đọc được sheet: %1").arg(why));return ooxml::fail(error,why);
        }
        m_redoEdits.clear();refreshEdits();
        m_editXml.clear();
        ft::ZipReader zip;QString ignored;
        QByteArray candidate;
        if(zip.open(m_source,&ignored)&&ooxml::readPart(zip,m_workbook.sheets().at(m_sheets->itemData(index).toInt()).part,&candidate,&ignored,4LL*1024*1024)&&
           plainWorksheetForSave(candidate,&ignored))m_editXml=std::move(candidate);
        const auto count=data.cells.size();
        m_model->setSheet(std::move(data));m_view->setEnabled(true);
        m_view->setCurrentIndex(m_model->index(0,0));
        m_status->setText(m_editXml.isEmpty()?tr("%1 ô · chỉ đọc · dùng trình chỉnh sửa đầy đủ cho sheet này").arg(count):tr("%1 ô · nhấp đúp để sửa · lưu bản sao").arg(count));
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
    QString m_source;QByteArray m_sourceHash,m_editXml;
    QVector<Edit> m_pending,m_redoEdits;
    QPushButton *m_undo=nullptr,*m_redo=nullptr,*m_save=nullptr;
    NativeWorkbook m_workbook;
    NativeGridModel* m_model=nullptr;QTableView* m_view=nullptr;
    QComboBox* m_sheets=nullptr;QLineEdit *m_address=nullptr,*m_formula=nullptr;QLabel* m_status=nullptr;
};
}
