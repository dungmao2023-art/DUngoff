// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeGrid.h"
#include "NativeGridBatch.h"
#include "NativeGridDelegate.h"
#include "NativeCellSave.h"
#include <QInputDialog>
#include <QListWidget>
#include <QDialogButtonBox>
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
        m_view->setItemDelegate(new NativeGridDelegate(m_model,m_view));
        m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_view->horizontalHeader()->setMinimumSectionSize(8);
        m_view->horizontalHeader()->setDefaultSectionSize(112);
        m_view->verticalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_view->verticalHeader()->setMinimumSectionSize(8);
        m_view->verticalHeader()->setDefaultSectionSize(24);
        m_view->verticalHeader()->setFixedWidth(78);
        layout->addWidget(m_view,1);
        m_status=new QLabel(tr("Chỉ đọc · giá trị công thức lấy từ tệp, chưa tính lại"),this);
        m_status->setWordWrap(true);
        auto resized=[this](bool horizontal,int section,int oldSize,int newSize){
            if(m_applyingGeometry||!m_view->isEnabled()||oldSize==newSize)return;
            auto* header=horizontal?m_view->horizontalHeader():m_view->verticalHeader();
            (horizontal?m_customColumns:m_customRows).insert(section);
            if(m_editXml.isEmpty()){
                m_status->setText(tr("Sheet chỉ đọc: thay đổi kích thước chỉ để xem."));return;
            }
            if(newSize<=0||header->isSectionHidden(section))return;
            auto& values=horizontal?m_geometry.columns:m_geometry.rows;
            const double units=horizontal?qBound(0.1,(newSize-5)/7.0,255.0):qBound(1.0,newSize*72.0/96.0,409.0);
            if(!values.contains(section)&&m_geometry.rows.size()+m_geometry.columns.size()>=nativeGeometryLimit){
                m_applyingGeometry=true;header->resizeSection(section,oldSize);m_applyingGeometry=false;
                m_status->setText(tr("Đã tới giới hạn thay đổi kích thước. Hãy lưu bản sao."));return;
            }
            values.insert(section,units);refreshEdits();
            m_status->setText(tr("Kích thước hàng/cột đang chờ lưu vào bản XLSX mới."));
        };
        connect(m_view->horizontalHeader(),&QHeaderView::sectionResized,this,[resized](int section,int oldSize,int newSize){resized(true,section,oldSize,newSize);});
        connect(m_view->verticalHeader(),&QHeaderView::sectionResized,this,[resized](int section,int oldSize,int newSize){resized(false,section,oldSize,newSize);});
        auto* bottom=new QHBoxLayout;bottom->addWidget(m_status,1);
        auto* copy=new QPushButton(tr("Sao chép vùng"),this);
        auto* close=new QPushButton(tr("Đóng"),this);
        auto* edit=new QPushButton(tr("Sửa ô"),this);
        auto* paste=new QPushButton(tr("Dán"),this);
        auto* copyStyle=new QPushButton(tr("Lấy định dạng"),this);
        auto* pasteStyle=new QPushButton(tr("Áp định dạng"),this);
        copyStyle->setToolTip(tr("Lấy font, màu, viền, căn lề và định dạng số của ô hiện tại."));
        pasteStyle->setToolTip(tr("Áp định dạng đã lấy vào các ô có sẵn trong vùng chọn; không đổi dữ liệu."));
        auto* styleGallery=new QPushButton(tr("Định dạng ô…"),this);
        top->addWidget(styleGallery);top->addWidget(copyStyle);top->addWidget(pasteStyle);
        connect(styleGallery,&QPushButton::clicked,this,[this]{chooseStyle();});
        connect(copyStyle,&QPushButton::clicked,this,[this]{captureStyle();});
        connect(pasteStyle,&QPushButton::clicked,this,[this]{applyCapturedStyle();});
        auto* fillDown=new QPushButton(tr("Điền xuống"),this);
        auto* fillRight=new QPushButton(tr("Điền phải"),this);
        auto* seriesDown=new QPushButton(tr("Chuỗi ↓"),this);
        auto* seriesRight=new QPushButton(tr("Chuỗi →"),this);
        seriesDown->setToolTip(tr("Chọn vùng có hai ô đầu mỗi cột làm mẫu, rồi kéo dài chuỗi số, ngày ISO hoặc mã."));
        seriesRight->setToolTip(tr("Chọn vùng có hai ô đầu mỗi hàng làm mẫu, rồi kéo dài chuỗi."));
        m_undo=new QPushButton(tr("Hoàn tác"),this);
        m_redo=new QPushButton(tr("Làm lại"),this);
        m_save=new QPushButton(tr("Lưu bản sao"),this);
        bottom->addWidget(copy);bottom->addWidget(paste);bottom->addWidget(fillDown);bottom->addWidget(fillRight);
        bottom->addWidget(seriesDown);bottom->addWidget(seriesRight);
        bottom->addWidget(edit);bottom->addWidget(m_undo);
        bottom->addWidget(m_redo);bottom->addWidget(m_save);bottom->addWidget(close);layout->addLayout(bottom);
        connect(edit,&QPushButton::clicked,this,[this]{m_view->edit(m_view->currentIndex());});
        // Editable flags are enabled only after a verified editable sheet loads.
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
        connect(paste,&QPushButton::clicked,this,[this]{pasteRange();});
        connect(fillDown,&QPushButton::clicked,this,[this]{fillRange(false);});
        connect(fillRight,&QPushButton::clicked,this,[this]{fillRange(true);});
        connect(seriesDown,&QPushButton::clicked,this,[this]{fillSeries(false);});
        connect(seriesRight,&QPushButton::clicked,this,[this]{fillSeries(true);});
        auto key=[this](const QKeySequence& sequence,auto action){
            auto* shortcut=new QShortcut(sequence,m_view);
            shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut,&QShortcut::activated,this,action);
        };
        key(QKeySequence::Paste,[this]{pasteRange();});
        key(QKeySequence::Undo,[this]{undoEdit(false);});
        key(QKeySequence::Redo,[this]{undoEdit(true);});
        key(QKeySequence(QStringLiteral("Ctrl+D")),[this]{fillRange(false);});
        key(QKeySequence(QStringLiteral("Ctrl+R")),[this]{fillRange(true);});
        auto* shortcut=new QShortcut(QKeySequence::Copy,m_view);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut,&QShortcut::activated,this,[this]{copyRange();});
    }
    void setEditingAllowed(bool allowed){m_editingAllowed=allowed;}
    void setPreferredSavePath(const QString& path){m_preferredSavePath=path;}
    QString savedCopyPath()const{return m_savedCopyPath;}
    bool openWorkbook(const QString& source,const QString& preferredSheet,QString* error){
        const auto hash=ooxml::fingerprint(source);
        if(hash.size()!=32||!m_workbook.open(source,error)||ooxml::fingerprint(source)!=hash)return ooxml::fail(error,"Workbook unavailable or changed");
        m_source=source;m_sourceHash=hash;m_geometry={};m_capturedStyle=-1;m_pending.clear();m_redoEdits.clear();refreshEdits();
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
        if((!m_pending.isEmpty()||!m_geometry.empty())&&QMessageBox::question(this,tr("Chỉnh sửa chưa lưu"),
            tr("Bỏ các thay đổi chưa lưu?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        QDialog::done(result);
    }
private:
    struct Edit {int row,column;std::optional<NativeCell> before;NativeCell after;bool valueChanged=true;};
    using EditBatch=QVector<Edit>;
    int pendingCount()const{int n=0;for(const auto& batch:m_pending)n+=int(batch.size());return n;}
    void refreshEdits(){
        m_undo->setEnabled(!m_pending.isEmpty());m_redo->setEnabled(!m_redoEdits.isEmpty());
        m_save->setEnabled(!m_pending.isEmpty()||!m_geometry.empty());
        m_sheets->setEnabled(m_pending.isEmpty()&&m_geometry.empty());
    }
    bool stageEdit(const QModelIndex& index,const QString& value){
        if(!index.isValid())return false;
        return stageBatch({{index.row(),index.column(),value}});
    }
    bool stageBatch(const QVector<PlainCellChange>& changes){
        if(!m_workbook.sourcePresent()||m_editXml.isEmpty()||!m_view->isEnabled()){
            m_status->setText(tr("Sheet này chỉ đọc trong lưới native."));return false;
        }
        EditBatch edits;QVector<PlainCellChange> effective;
        for(const auto& change:changes){
            const auto ix=m_model->index(change.row,change.column);
            if(!ix.isValid())return false;
            const auto* cell=m_model->storedCell(ix);
            if(cell&&(!cell->formula.isEmpty()||!(cell->type.isEmpty()||cell->type=="n"||cell->type=="inlineStr"))){
                m_status->setText(tr("Ô %1 cần trình chỉnh sửa đầy đủ; chưa thay đổi vùng nào.").arg(cellAddress(change.row,change.column)));return false;
            }
            if(cell&&cell->value==change.replacement)continue;
            QString type,error;
            if(!scalarInput(change.replacement,&type,&error)){m_status->setText(error);return false;}
            NativeCell after;after.type=type;after.value=change.replacement;after.style=cell?cell->style:0;
            edits.append({change.row,change.column,cell?std::optional<NativeCell>(*cell):std::nullopt,after});
            effective.append(change);
        }
        if(edits.isEmpty())return true;
        if(pendingCount()+edits.size()>nativeEditLimit){
            m_status->setText(tr("Đã tới giới hạn xử lý của phiên. Hãy lưu bản sao trước."));return false;
        }
        QByteArray verified;QString error;
        if(!verifyGridBatch(m_editXml,effective,&verified,&error)){
            m_status->setText(tr("Không áp dụng vùng: %1").arg(error));return false;
        }
        // Publish only after the entire batch passed validation.
        QVector<NativeGridModel::CellUpdate> updates;updates.reserve(edits.size());
        for(const auto& edit:edits)updates.append({edit.row,edit.column,edit.after});
        if(!m_model->restoreCells(updates)){m_status->setText(tr("Không áp dụng được vùng thay đổi."));return false;}
        m_pending.append(std::move(edits));m_redoEdits.clear();
        m_formula->setText(m_model->formulaOrValue(m_view->currentIndex()));refreshEdits();
        m_status->setText(tr("%1 ô thay đổi chờ lưu · tệp nguồn không đổi").arg(pendingCount()));
        return true;
    }
    void pasteRange(){
        const auto ix=m_view->currentIndex();if(!ix.isValid())return;
        QVector<PlainCellChange> changes;QString error;
        if(!parseGridTsv(QApplication::clipboard()->text(),ix.row(),ix.column(),&changes,&error)){
            m_status->setText(tr("Không dán được: %1").arg(error));return;
        }
        stageBatch(changes);
    }
    void fillRange(bool right){
        const auto ranges=m_view->selectionModel()->selection();
        if(ranges.size()!=1){m_status->setText(tr("Chọn một vùng liền nhau để điền."));return;}
        const auto range=ranges.first();
        if(qint64(range.height())*range.width()>nativeEditLimit){m_status->setText(tr("Vùng điền tối đa %1 ô.").arg(nativeEditLimit));return;}
        QVector<PlainCellChange> changes;
        for(int r=range.top();r<=range.bottom();++r)for(int c=range.left();c<=range.right();++c){
            if(right?c==range.left():r==range.top())continue;
            const auto* cell=m_model->storedCell(m_model->index(right?r:range.top(),right?range.left():c));
            if(!cell||!cell->formula.isEmpty()||!(cell->type.isEmpty()||cell->type=="n"||cell->type=="inlineStr")){
                m_status->setText(tr("Ô nguồn trống hoặc chứa công thức/kiểu chưa hỗ trợ; chưa điền."));return;
            }
            changes.append({r,c,cell->value});
        }
        if(!changes.isEmpty())stageBatch(changes);
    }
    void fillSeries(bool right){
        const auto ranges=m_view->selectionModel()->selection();
        if(ranges.size()!=1){m_status->setText(tr("Chọn một vùng liền nhau có hai ô mẫu."));return;}
        const auto range=ranges.first();
        const int length=right?range.width():range.height(),lanes=right?range.height():range.width();
        if(length<3||qint64(length-2)*lanes>nativeEditLimit){
            m_status->setText(tr("Mỗi chuỗi cần hai ô mẫu và ít nhất một ô đích; tối đa %1 ô đích.").arg(nativeEditLimit));return;
        }
        QVector<PlainCellChange> changes;
        for(int lane=0;lane<lanes;++lane){
            const int row=range.top()+(right?lane:0),col=range.left()+(right?0:lane);
            const auto* a=m_model->storedCell(m_model->index(row,col));
            const auto* b=m_model->storedCell(m_model->index(row+(right?0:1),col+(right?1:0)));
            if(!a||!b||!a->formula.isEmpty()||!b->formula.isEmpty()||
               a->type=="e"||b->type=="e"||a->type=="b"||b->type=="b"){
                m_status->setText(tr("Hai ô mẫu phải có số, ngày hoặc mã hợp lệ; chưa thay đổi dữ liệu."));return;
            }
            QStringList values;QString error;
            if(!extendGridSeries(a->value,b->value,length-2,&values,&error)){
                m_status->setText(tr("Không tạo được chuỗi: %1").arg(error));return;
            }
            for(int i=0;i<values.size();++i)
                changes.append({row+(right?0:i+2),col+(right?i+2:0),values[i]});
        }
        stageBatch(changes);
    }
    void chooseStyle(){
        if(m_editXml.isEmpty()||m_model->styleCount()<=0||!m_view->isEnabled()){
            m_status->setText(tr("Workbook chưa có định dạng native có thể áp dụng."));return;
        }
        QDialog dialog(this);dialog.setWindowTitle(tr("Định dạng ô từ workbook"));dialog.resize(640,500);
        auto* layout=new QVBoxLayout(&dialog);
        auto* search=new QLineEdit(&dialog);search->setPlaceholderText(tr("Tìm mã style, font, màu hoặc định dạng số…"));
        auto* list=new QListWidget(&dialog);
        auto* hint=new QLabel(&dialog);hint->setWordWrap(true);
        auto* sample=new QLabel(&dialog);sample->setMinimumHeight(72);sample->setMargin(8);
        sample->setWordWrap(true);sample->setFrameShape(QFrame::StyledPanel);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
        buttons->button(QDialogButtonBox::Ok)->setText(tr("Áp dụng vùng chọn"));
        layout->addWidget(search);layout->addWidget(list,1);layout->addWidget(hint);layout->addWidget(sample);layout->addWidget(buttons);
        const auto ix=m_view->currentIndex();
        const auto* current=m_model->storedCell(ix);
        const int initial=current?current->style:0;
        auto preview=[&]{
            auto* item=list->currentItem();
            buttons->button(QDialogButtonBox::Ok)->setEnabled(item!=nullptr);
            if(!item){sample->clear();return;}
            const int style=item->data(Qt::UserRole).toInt();
            sample->setTextFormat(Qt::PlainText);
            sample->setText(m_model->stylePreview(ix,style,Qt::DisplayRole).toString());
            const auto f=m_model->stylePreview(ix,style,Qt::FontRole);
            sample->setFont(f.isValid()?f.value<QFont>():dialog.font());
            QPalette p=dialog.palette();
            const auto fg=m_model->stylePreview(ix,style,Qt::ForegroundRole);
            const auto bg=m_model->stylePreview(ix,style,Qt::BackgroundRole);
            if(fg.isValid())p.setBrush(QPalette::WindowText,fg.value<QBrush>());
            if(bg.isValid())p.setBrush(QPalette::Window,bg.value<QBrush>());
            sample->setAutoFillBackground(true);sample->setPalette(p);
            const auto align=m_model->stylePreview(ix,style,Qt::TextAlignmentRole);
            sample->setAlignment(align.isValid()?Qt::Alignment(align.toInt()):Qt::AlignCenter);
        };
        auto populate=[&]{
            QSignalBlocker blocked(list);list->clear();
            const auto filter=search->text().trimmed();
            int matched=0,selected=-1;
            for(int style=0;style<m_model->styleCount();++style){
                const auto description=m_model->styleDescription(style);
                if(!filter.isEmpty()&&!description.contains(filter,Qt::CaseInsensitive))continue;
                ++matched;if(list->count()>=256)continue;
                auto* item=new QListWidgetItem(description,list);item->setData(Qt::UserRole,style);
                if(style==initial)selected=list->count()-1;
            }
            hint->setText(tr("%1 định dạng phù hợp · hiển thị tối đa 256 · xem trước theo giá trị ô đang chọn").arg(matched));
            if(list->count())list->setCurrentRow(selected>=0?selected:0);
            preview();
        };
        connect(search,&QLineEdit::textChanged,&dialog,[&]{populate();});
        connect(list,&QListWidget::currentRowChanged,&dialog,[&]{preview();});
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        populate();
        if(dialog.exec()!=QDialog::Accepted||!list->currentItem())return;
        const int previous=m_capturedStyle;
        m_capturedStyle=list->currentItem()->data(Qt::UserRole).toInt();
        applyCapturedStyle();
        m_capturedStyle=previous;
    }
    void captureStyle(){
        const auto* cell=m_model->storedCell(m_view->currentIndex());
        if(!cell||cell->style<0||cell->style>=m_model->styleCount()){
            m_status->setText(tr("Chọn ô có định dạng trong workbook."));return;
        }
        m_capturedStyle=cell->style;m_status->setText(tr("Đã lấy định dạng ô. Chọn vùng đích và bấm Áp định dạng."));
    }
    void applyCapturedStyle(){
        if(m_capturedStyle<0||m_capturedStyle>=m_model->styleCount()||m_editXml.isEmpty()||
           !m_workbook.sourcePresent()||!m_view->isEnabled()){
            m_status->setText(tr("Cần lấy định dạng và chọn sheet cho phép chỉnh sửa."));return;
        }
        const auto ranges=m_view->selectionModel()->selection();
        if(ranges.size()!=1){m_status->setText(tr("Chọn một vùng hình chữ nhật."));return;}
        const auto range=ranges.first();
        if(qint64(range.height())*range.width()>nativeEditLimit){
            m_status->setText(tr("Vùng định dạng vượt quá giới hạn."));return;
        }
        EditBatch edits;NativeStyleChanges styles;
        for(int r=range.top();r<=range.bottom();++r)for(int c=range.left();c<=range.right();++c){
            const auto* cell=m_model->storedCell(m_model->index(r,c));
            if(!cell){m_status->setText(tr("Hiện chỉ áp định dạng lên ô có sẵn; chưa thay đổi vùng nào."));return;}
            if(cell->style==m_capturedStyle)continue;
            NativeCell after=*cell;after.style=m_capturedStyle;
            edits.append({r,c,*cell,after,false});styles.insert(cellKey(r,c),m_capturedStyle);
        }
        if(edits.isEmpty())return;
        if(pendingCount()+edits.size()>nativeEditLimit){
            m_status->setText(tr("Đã tới giới hạn thao tác. Hãy lưu bản sao."));return;
        }
        QByteArray verified;QString error;
        if(!patchNativeStyles(m_editXml,styles,m_model->styleCount(),&verified,&error)){
            m_status->setText(tr("Không áp được định dạng: %1").arg(error));return;
        }
        QVector<NativeGridModel::CellUpdate> updates;updates.reserve(edits.size());
        for(const auto& edit:edits)updates.append({edit.row,edit.column,edit.after});
        if(!m_model->restoreCells(updates)){m_status->setText(tr("Không áp dụng được vùng thay đổi."));return;}
        m_pending.append(std::move(edits));m_redoEdits.clear();refreshEdits();
        m_status->setText(tr("Định dạng đã áp dụng, có thể hoàn tác hoặc lưu bản sao."));
    }
    void undoEdit(bool redo){
        auto& from=redo?m_redoEdits:m_pending;auto& to=redo?m_pending:m_redoEdits;
        if(from.isEmpty())return;
        const auto batch=from.last();
        QVector<NativeGridModel::CellUpdate> updates;updates.reserve(batch.size());
        for(const auto& edit:batch)updates.append({edit.row,edit.column,redo?std::optional<NativeCell>(edit.after):edit.before});
        if(!m_model->restoreCells(updates)){m_status->setText(tr("Không thể khôi phục vùng thay đổi."));return;}
        from.removeLast();to.append(batch);
        const auto ix=m_model->index(batch.first().row,batch.first().column);
        m_view->setCurrentIndex(ix);m_formula->setText(m_model->formulaOrValue(ix));refreshEdits();
        m_status->setText(tr("%1 ô thay đổi chờ lưu").arg(pendingCount()));
    }
    void saveCopy(){
        if(m_pending.isEmpty()&&m_geometry.empty())return;
        const auto name=m_sheets->currentText();
        const auto sourceInfo=QFileInfo(m_preferredSavePath.isEmpty()?m_source:m_preferredSavePath);
        const auto dest=QFileDialog::getSaveFileName(this,tr("Lưu bản XLSX mới"),
            sourceInfo.absolutePath()+"/"+sourceInfo.completeBaseName()+"-native.xlsx",tr("Excel (*.xlsx)"));
        if(dest.isEmpty())return;
        QVector<PlainCellChange> changes;
        NativeStyleChanges styles;
        for(const auto& batch:m_pending)for(const auto& edit:batch){
            if(edit.valueChanged)changes.append({edit.row,edit.column,edit.after.value});
            else styles.insert(cellKey(edit.row,edit.column),edit.after.style);
        }
        QString error;
        if(!savePlainCellCopy(m_source,m_sourceHash,m_sheets->currentData().toInt(),changes,dest,&error,m_geometry,styles)){
            QMessageBox::warning(this,tr("Không lưu được XLSX"),error);return;
        }
        m_pending.clear();m_redoEdits.clear();m_geometry={};
        m_savedCopyPath=dest;m_preferredSavePath=dest;
        if(!openWorkbook(dest,name,&error)){
            QMessageBox::warning(this,tr("Đã lưu bản sao"),tr("Đã lưu %1 nhưng chưa mở lại được: %2").arg(dest,error));
            QDialog::done(QDialog::Accepted);return;
        }
        m_status->setText(tr("Đã lưu bản sao đã kiểm tra: %1").arg(dest));
    }
    void applySheetGeometry(const NativeSheetData& data){
        // Reset only the sections customized by the preceding sheet; never
        // loop over the million-row virtual grid.
        m_applyingGeometry=true;
        auto* h=m_view->horizontalHeader();auto* v=m_view->verticalHeader();
        auto rowPixels=[](double pt){return qBound(1,qRound(pt*96.0/72.0),546);};
        auto colPixels=[](double chars){return qBound(1,qRound(chars*7.0+5.0),1790);};
        h->setDefaultSectionSize(colPixels(data.defaultColumnChars));
        v->setDefaultSectionSize(rowPixels(data.defaultRowPoints));
        for(int c:m_customColumns){h->showSection(c);h->resizeSection(c,h->defaultSectionSize());}
        for(int r:m_customRows){v->showSection(r);v->resizeSection(r,v->defaultSectionSize());}
        m_customColumns.clear();m_customRows.clear();
        for(auto it=data.columnChars.cbegin();it!=data.columnChars.cend();++it){
            h->resizeSection(it.key(),colPixels(it.value()));m_customColumns.insert(it.key());
        }
        for(auto it=data.rowPoints.cbegin();it!=data.rowPoints.cend();++it){
            v->resizeSection(it.key(),rowPixels(it.value()));m_customRows.insert(it.key());
        }
        for(int c:data.hiddenColumns){h->hideSection(c);m_customColumns.insert(c);}
        for(int r:data.hiddenRows){v->hideSection(r);m_customRows.insert(r);}
        m_applyingGeometry=false;
    }
    bool loadSheet(int index,QString* error=nullptr){
        if(index<0)return false;
        NativeSheetData data;QString why;
        if(!m_workbook.readSheet(m_sheets->itemData(index).toInt(),&data,&why)){
            m_editXml.clear();m_model->editRequested={};m_model->setSheet({});m_view->setEnabled(false);m_formula->clear();
            m_status->setText(tr("Không đọc được sheet: %1").arg(why));return ooxml::fail(error,why);
        }
        m_redoEdits.clear();refreshEdits();
        m_editXml.clear();
        ft::ZipReader zip;QString ignored;
        QByteArray candidate;
        if(m_editingAllowed&&zip.open(m_source,&ignored)&&ooxml::readPart(zip,m_workbook.sheets().at(m_sheets->itemData(index).toInt()).part,&candidate,&ignored,4LL*1024*1024)&&
           plainWorksheetForSave(candidate,&ignored))m_editXml=std::move(candidate);
        const auto count=data.cells.size();
        m_model->editRequested={};
        if(!m_editXml.isEmpty())m_model->editRequested=[this](const QModelIndex& ix,const QString& value){return stageEdit(ix,value);};
        const bool limited=data.geometryLimited;
        m_applyingGeometry=true;
        m_model->setSheet(data);
        applySheetGeometry(data);m_view->setEnabled(true);
        m_view->setCurrentIndex(m_model->index(0,0));
        m_status->setText(m_editXml.isEmpty()?tr("%1 ô · chỉ đọc · dùng trình chỉnh sửa đầy đủ cho sheet này").arg(count):tr("%1 ô · nhấp đúp để sửa · lưu bản sao").arg(count));
        if(limited)m_status->setText(m_status->text()+tr(" · kích thước một số hàng chưa hiển thị."));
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
                auto value=m_model->rawValue(m_model->index(r,c));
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
    QString m_source,m_preferredSavePath,m_savedCopyPath;QByteArray m_sourceHash,m_editXml;
    bool m_editingAllowed=true;
    QVector<EditBatch> m_pending,m_redoEdits;
    NativeGeometryChanges m_geometry;
    int m_capturedStyle=-1;
    QPushButton *m_undo=nullptr,*m_redo=nullptr,*m_save=nullptr;
    QSet<int> m_customRows,m_customColumns;
    bool m_applyingGeometry=false;
    NativeWorkbook m_workbook;
    NativeGridModel* m_model=nullptr;QTableView* m_view=nullptr;
    QComboBox* m_sheets=nullptr;QLineEdit *m_address=nullptr,*m_formula=nullptr;QLabel* m_status=nullptr;
};
}
