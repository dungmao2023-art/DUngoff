// SPDX-License-Identifier: MPL-2.0
#include "NativeEditor.h"
#include "NativePlayer.h"
#include "model/PresentationModel.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QMessageBox>
#include <QTimer>
#include <QQuickWindow>
#include <QSignalBlocker>
#include <QFileInfo>
#include <QWidget>
#include <memory>

namespace dung::pptnative {
namespace {
using pptmodel::PresentationModel;
class Editor final : public QDialog {
public:
    Editor(QWidget* parent,const QString& source,std::shared_ptr<PresentationModel> model)
        : QDialog(parent),m_source(source),m_model(std::move(model)){
        setWindowTitle(tr("PowerPoint OOXML — %1").arg(QFileInfo(source).fileName()));
        resize(1280,780);
        auto* layout=new QVBoxLayout(this);
        auto* bar=new QHBoxLayout;
        m_slide=new QSpinBox(this);m_slide->setRange(1,m_model->slideCount());
        bar->addWidget(new QLabel(tr("Trang chiếu"),this));bar->addWidget(m_slide);
        auto button=[&](const QString& text,auto action){
            auto* b=new QPushButton(text,this);bar->addWidget(b);
            connect(b,&QPushButton::clicked,this,action);return b;
        };
        m_undo=button(tr("Hoàn tác"),[this]{history(false);});
        m_redo=button(tr("Làm lại"),[this]{history(true);});
        button(tr("Trình chiếu"),[this]{play();});
        button(tr("Lưu bản sao"),[this]{saveCopy();});
        bar->addStretch();layout->addLayout(bar);
        auto* body=new QHBoxLayout;
        QString error;
        m_canvas=createWindow(m_model,0,true,&error);
        if(!m_canvas){m_error=error;return;}
        auto* host=QWidget::createWindowContainer(m_canvas,this);
        host->setMinimumSize(480,270);
        body->addWidget(host,1);
        auto* panel=new QWidget(this);
        panel->setMinimumWidth(290);panel->setMaximumWidth(360);
        auto* form=new QFormLayout(panel);
        m_objects=new QComboBox(panel);form->addRow(tr("Đối tượng"),m_objects);
        const QString labels[]={tr("X (EMU)"),tr("Y (EMU)"),tr("Rộng (EMU)"),tr("Cao (EMU)"),tr("Góc (1/60000°)")};
        for(int i=0;i<5;++i){
            m_geometry[i]=new QSpinBox(panel);
            m_geometry[i]->setRange(i==2||i==3?1:-1000000000,i==4?21600000:1000000000);
            form->addRow(labels[i],m_geometry[i]);
        }
        auto* apply=new QPushButton(tr("Áp dụng hình học"),panel);form->addRow(apply);
        m_runs=new QComboBox(panel);form->addRow(tr("Đoạn chữ"),m_runs);
        m_text=new QLineEdit(panel);form->addRow(tr("Nội dung"),m_text);
        auto* textApply=new QPushButton(tr("Áp dụng chữ"),panel);form->addRow(textApply);
        body->addWidget(panel);layout->addLayout(body,1);
        m_status=new QLabel(this);m_status->setWordWrap(true);layout->addWidget(m_status);
        connect(m_slide,qOverload<int>(&QSpinBox::valueChanged),this,[this]{reload();});
        connect(m_objects,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{syncGeometry();});
        connect(m_runs,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{syncText();});
        connect(apply,&QPushButton::clicked,this,[this]{applyGeometry();});
        connect(textApply,&QPushButton::clicked,this,[this]{applyText();});
        setEditorGestureCallback(m_canvas,[this](unsigned id,bool committed,const QString& error){
            if(committed){m_dirty=true;reload(false);}
            int selected=-1;
            for(int i=0;i<m_shapes.size();++i)if(m_shapes[i].shapeId==id){selected=i;break;}
            m_objects->setCurrentIndex(selected);
            if(!error.isEmpty())fail(error);
        });
        reload();
    }
    bool ready() const{return m_canvas!=nullptr;}
    QString error()const{return m_error;}
protected:
    void reject()override{if(confirmClose())QDialog::reject();}
private:
    int slide()const{return m_slide->value()-1;}
    bool confirmClose(){
        if(!m_dirty)return true;
        const auto choice=QMessageBox::question(this,tr("Thay đổi chưa lưu"),
            tr("Lưu bản sao PPTX trước khi đóng?"),QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
        if(choice==QMessageBox::Save)return saveCopy();
        return choice==QMessageBox::Discard;
    }
    void fail(const QString& error){m_status->setText(error);}
    void reload(bool render=true){
        if(render&&!refreshWindow(m_canvas,slide())){fail(tr("Không đọc được trang chiếu; giữ bản chỉnh sửa trong bộ nhớ."));return;}
        QString error;QByteArray xml;
        if(!m_model->geometry(slide(),&m_shapes,&error)){m_shapes.clear();fail(error);}
        if(!m_model->slideXml(slide(),&xml,&error)||!ppttransition::nativeTextRuns(xml,&m_textRuns).ok)m_textRuns.clear();
        {
            const QSignalBlocker a(m_objects),b(m_runs);
            m_objects->clear();m_runs->clear();
            for(const auto& shape:m_shapes)m_objects->addItem(QString("%1 — %2").arg(shape.shapeId).arg(shape.name));
            for(const auto& run:m_textRuns)m_runs->addItem(QString("%1 — %2").arg(run.shapeName,run.text.left(48)));
        }
        syncGeometry();syncText();
        m_undo->setEnabled(m_model->canUndo());m_redo->setEnabled(m_model->canRedo());
        m_status->setText(tr("OOXML trong bộ nhớ • %1 phần thay đổi • Kéo hình để di chuyển; kéo góc dưới phải để đổi kích thước theo tỷ lệ").arg(m_model->changedPartCount()));
    }
    void syncGeometry(){
        const int i=m_objects->currentIndex();
        const bool ok=i>=0&&i<m_shapes.size();
        for(auto* field:m_geometry)field->setEnabled(ok);
        selectEditorShape(m_canvas,ok?m_shapes[i].shapeId:0);
        if(!ok)return;
        const auto& s=m_shapes[i];
        const qint64 values[]={s.x,s.y,s.w,s.h,s.rotation};
        for(int k=0;k<5;++k)m_geometry[k]->setValue(int(values[k]));
    }
    void syncText(){
        const int i=m_runs->currentIndex();
        const bool ok=i>=0&&i<m_textRuns.size();
        m_text->setEnabled(ok);m_text->setText(ok?m_textRuns[i].text:QString());
    }
    void applyGeometry(){
        const int i=m_objects->currentIndex();
        if(i<0||i>=m_shapes.size())return;
        auto value=m_shapes[i];value.x=m_geometry[0]->value();value.y=m_geometry[1]->value();
        value.w=m_geometry[2]->value();value.h=m_geometry[3]->value();value.rotation=m_geometry[4]->value();
        QString error;
        if(!m_model->moveOrResize(slide(),m_shapes[i],value,&error)){fail(error);return;}
        m_dirty=true;reload();
        m_objects->setCurrentIndex(i);
    }
    void applyText(){
        const int i=m_runs->currentIndex();
        if(i<0||i>=m_textRuns.size())return;
        QString error;
        if(!m_model->editText(slide(),i,m_textRuns[i],m_text->text(),&error)){fail(error);return;}
        m_dirty=true;reload();m_runs->setCurrentIndex(i);
    }
    void history(bool redo){
        QString error;
        if(!(redo?m_model->redo(&error):m_model->undo(&error))){fail(error);return;}
        m_dirty=true;reload();
    }
    bool saveCopy(){
        const QFileInfo file(m_source);
        QString dest=QFileDialog::getSaveFileName(this,tr("Lưu PPTX mới"),
            file.absolutePath()+"/"+file.completeBaseName()+" - Dung Office.pptx",tr("PowerPoint (*.pptx)"));
        if(dest.isEmpty())return false;
        if(!dest.endsWith(".pptx",Qt::CaseInsensitive))dest+=".pptx";
        QString error;
        if(!m_model->saveCopy(dest,&error)){fail(error);QMessageBox::warning(this,tr("Chưa lưu"),error);return false;}
        m_dirty=false;m_status->setText(tr("Đã lưu bản sao: %1").arg(dest));return true;
    }
    void play(){
        QString error;
        auto* window=createWindow(m_model,slide(),false,&error);
        if(!window){fail(error);return;}
        QDialog playback(this);playback.setWindowTitle(tr("Trình chiếu mô hình đang sửa"));
        auto* layout=new QVBoxLayout(&playback);
        auto* host=QWidget::createWindowContainer(window,&playback);
        layout->addWidget(host,1);
        auto* close=new QPushButton(tr("Về chỉnh sửa"),&playback);layout->addWidget(close);
        connect(close,&QPushButton::clicked,&playback,&QDialog::accept);
        playback.resize(1152,720);
        // The modal player uses the exact same in-memory model. The editor
        // cannot mutate it while playback is active.
        QTimer::singleShot(0,window,[window]{startWindowPlayback(window);});
        playback.exec();
    }
    QString m_source,m_error;
    std::shared_ptr<PresentationModel> m_model;
    QQuickWindow* m_canvas=nullptr;
    QSpinBox* m_slide=nullptr;QComboBox* m_objects=nullptr;QComboBox* m_runs=nullptr;
    QSpinBox* m_geometry[5]={};QLineEdit* m_text=nullptr;QLabel* m_status=nullptr;
    QPushButton* m_undo=nullptr;QPushButton* m_redo=nullptr;
    QList<ppttransition::NativeGeometry> m_shapes;QList<ppttransition::NativeTextRun> m_textRuns;
    bool m_dirty=false;
};
}
bool openEditor(QWidget* parent,const QString& path){
    auto model=std::make_shared<pptmodel::PresentationModel>();QString error;
    if(!model->open(path,&error)){QMessageBox::warning(parent,QObject::tr("OOXML"),error);return false;}
    Editor dialog(parent,path,std::move(model));
    if(!dialog.ready()){QMessageBox::warning(parent,QObject::tr("OOXML"),dialog.error());return false;}
    dialog.exec();return true;
}
}
