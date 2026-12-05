// SPDX-License-Identifier: MPL-2.0
#include "ConvertTool.h"
#include "../ToolRegistry.h"
#include "../../EngineHost.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QTemporaryDir>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>
#include <cstdlib>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <unistd.h>
#endif

int runOfficeConversionWorker(const QStringList& args){
    if(args.size()!=3)return 2;
    const QString source=args[0],out=args[1];
    const bool accepted=args[2]==QLatin1String("allow-loss");
    const QFileInfo target(out);
    // Accept only the temporary worker contract; never expose an arbitrary
    // output destination or report path to the engine command.
    if(!target.isAbsolute()||!target.dir().dirName().startsWith(QLatin1String(".dung-convert-"))||
       target.completeBaseName()!=QLatin1String("output")||
       QFileInfo(target.absolutePath()).isSymLink())return 2;
    const auto resultPath=target.dir().filePath(QStringLiteral("result.txt"));
    auto finish=[&](int code,const QString& message){
        QFile report(resultPath);
        if(report.open(QIODevice::WriteOnly|QIODevice::NewOnly)){
            const auto bytes=message.toUtf8();
            if(report.write(bytes)!=bytes.size()||!report.flush())code=3;
            report.close();
            if(report.error()!=QFileDevice::NoError)code=3;
        }else code=3;
        // This disposable worker owns no user tabs or recovery state. Every
        // LOK document has been closed, and the staged output and report are
        // closed before exit. Avoid library-global destructor failures on both
        // platforms (Linux LocaleDataWrapper teardown, Windows DLL detach).
        // The parent removes the entire private directory after process exit.
        if(dung::liveDocumentCount()==0){
#ifdef Q_OS_WIN
            TerminateProcess(GetCurrentProcess(),static_cast<UINT>(code));
#endif
            std::_Exit(code);
        }
        return 4;
    };
    if(target.exists()||target.isSymLink()||!QFileInfo(source).isFile())
        return finish(2,QObject::tr("Tệp nguồn hoặc tệp đích không hợp lệ."));
    const auto* input=dung::formatForPath(toPath(source));
    const auto* output=dung::formatForPath(toPath(out));
    const bool pdf=target.suffix().compare(QLatin1String("pdf"),Qt::CaseInsensitive)==0;
    if(!input||!output||(!pdf&&(output->kind!=input->kind||output->fidelity!=dung::Fidelity::Native))||
       (pdf&&input->kind==dung::DocKind::Drawing)||
       input->ext==output->ext)
        return finish(2,QObject::tr("Cặp định dạng không hỗ trợ chuyển đổi."));
    if(!accepted&&(pdf||input->fidelity==dung::Fidelity::ReadOnly))
        return finish(2,QObject::tr("Cần xác nhận giới hạn chuyển đổi trước khi xuất."));
    QTemporaryDir isolated(target.dir().filePath(QStringLiteral("engine-XXXXXX")));
    if(!isolated.isValid())return finish(2,QObject::tr("Không tạo được thư mục engine riêng."));
    const auto runtime=EngineHost::findRuntime();
    if(runtime.isEmpty())return finish(2,QObject::tr("Không tìm thấy engine tài liệu."));
    std::string error;
    auto engine=dung::Engine::create(toPath(runtime),toPath(isolated.filePath("profile")),toPath(isolated.filePath("work")),&error);
    if(!engine)return finish(2,qs(error));
    auto doc=engine->open(toPath(source),&error);
    if(!doc)return finish(2,qs(error));
    dung::SaveOptions opts;
    opts.allowLossyExport=accepted;
    opts.allowFeatureLoss=accepted;
    const auto result=doc->saveAs(toPath(out),opts);
    doc.reset();
    // Keep the isolated profile until process exit; its parent owns cleanup.
    // Do not destroy a runtime profile while native background threads live.
    isolated.setAutoRemove(false);
    // Parent publishes only after a successful process exit and valid staging file.
    return finish(result.ok?0:2,qs(result.message));
}

namespace {
// Both paths are on the same volume. No replacement, even if a destination
// appeared after the initial existence check. Never fall back to a partial copy.
bool publishConverted(const QString& stage,const QString& dest){
#ifdef Q_OS_WIN
    return MoveFileW(reinterpret_cast<LPCWSTR>(stage.utf16()),reinterpret_cast<LPCWSTR>(dest.utf16()))!=0;
#else
    const auto src=QFile::encodeName(stage),dst=QFile::encodeName(dest);
    return ::link(src.constData(),dst.constData())==0;
#endif
}
class ConvertWidget final:public QWidget{
public:
    explicit ConvertWidget(QWidget* parent):QWidget(parent){
        auto* layout=new QVBoxLayout(this);
        auto* intro=new QLabel(tr("Chuyển Word, Excel, PowerPoint và OpenDocument sang định dạng tương ứng hoặc PDF. Kết quả luôn là tệp mới, không ghi đè nguồn."),this);
        intro->setWordWrap(true);layout->addWidget(intro);
        auto* row=new QHBoxLayout;
        source_=new QLineEdit(this);source_->setReadOnly(true);source_->setPlaceholderText(tr("Chọn tài liệu nguồn…"));
        pick_=new QPushButton(tr("Chọn tệp…"),this);row->addWidget(source_,1);row->addWidget(pick_);layout->addLayout(row);
        target_=new QComboBox(this);layout->addWidget(target_);
        auto* warning=new QLabel(tr("Chuyển định dạng có thể làm đổi bố cục hoặc mất macro, hiệu ứng và công thức khi xuất PDF."),this);
        warning->setWordWrap(true);layout->addWidget(warning);
        consent_=new QCheckBox(tr("Tôi hiểu giới hạn chuyển đổi."),this);
        layout->addWidget(consent_);
        auto* actions=new QHBoxLayout;
        start_=new QPushButton(tr("Chuyển đổi…"),this);start_->setObjectName(QStringLiteral("OfficeConvertStart"));
        stop_=new QPushButton(tr("Dừng"),this);stop_->setEnabled(false);
        open_=new QPushButton(tr("Mở kết quả"),this);open_->setEnabled(false);
        actions->addWidget(start_);actions->addWidget(stop_);actions->addStretch(1);actions->addWidget(open_);layout->addLayout(actions);
        progress_=new QProgressBar(this);progress_->setRange(0,0);progress_->setTextVisible(false);progress_->hide();layout->addWidget(progress_);
        status_=new QLabel(tr("Chưa chọn tệp."),this);status_->setWordWrap(true);status_->setTextFormat(Qt::PlainText);layout->addWidget(status_);layout->addStretch(1);
        process_=new QProcess(this);
        process_->setProgram(QCoreApplication::applicationFilePath());
        // Never inherit QA-mode flags that would bypass the child command.
        auto env=QProcessEnvironment::systemEnvironment();
        for(const auto& key:env.keys())if(key.startsWith(QLatin1String("DUNG_"))&&(key.endsWith(QLatin1String("_DIR"))||key==QLatin1String("DUNG_NO_ENGINE")||key==QLatin1String("DUNG_PPT_PREVIEW")))env.remove(key);
        process_->setProcessEnvironment(env);
        connect(pick_,&QPushButton::clicked,this,[this]{
            const auto path=QFileDialog::getOpenFileName(this,tr("Chọn tài liệu nguồn"),{},tr("Tài liệu (*.docx *.doc *.odt *.rtf *.txt *.xlsx *.xls *.xlsm *.xlsb *.ods *.csv *.pptx *.ppt *.odp *.odg *.pdf)"));
            if(path.isEmpty())return;
            source_->setText(path);target_->clear();output_.clear();open_->setEnabled(false);consent_->setChecked(false);
            if(const auto* info=dung::formatForPath(toPath(path))){
                for(const auto* fmt:dung::nativeSaveFormats(info->kind))if(fmt->ext!=info->ext)target_->addItem(qs(fmt->label),qs(fmt->ext));
                if(info->kind!=dung::DocKind::Drawing&&info->kind!=dung::DocKind::Other)target_->addItem(tr("PDF — bản in"),QStringLiteral("pdf"));
            }
            status_->setText(target_->count()?tr("Chọn định dạng đích và xác nhận giới hạn chuyển đổi."):tr("Không có định dạng đích được hỗ trợ."));
            refresh();
        });
        connect(consent_,&QCheckBox::toggled,this,[this]{refresh();});
        connect(start_,&QPushButton::clicked,this,[this]{begin();});
        connect(stop_,&QPushButton::clicked,this,[this]{cancelled_=true;stop_->setEnabled(false);status_->setText(tr("Đang dừng chuyển đổi…"));process_->kill();});
        connect(open_,&QPushButton::clicked,this,[this]{if(!output_.isEmpty())QDesktopServices::openUrl(QUrl::fromLocalFile(output_));});
        connect(process_,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
            if(e==QProcess::FailedToStart){status_->setText(tr("Không khởi động được tiến trình chuyển đổi."));finishUi();}
        });
        connect(process_,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus state){complete(code,state);});
        refresh();
    }
    ~ConvertWidget() override{
        if(process_->state()!=QProcess::NotRunning){
            disconnect(process_,nullptr,this,nullptr);
            process_->kill();process_->waitForFinished(3000);
        }
    }
private:
    void refresh(){
        start_->setEnabled(!busy_&&!source_->text().isEmpty()&&target_->count()>0&&consent_->isChecked());
        pick_->setEnabled(!busy_);target_->setEnabled(!busy_);consent_->setEnabled(!busy_);stop_->setEnabled(busy_);progress_->setVisible(busy_);
    }
    void begin(){
        if(busy_||!consent_->isChecked())return;
        const QString ext=target_->currentData().toString();
        const QFileInfo input(source_->text());
        auto dest=QFileDialog::getSaveFileName(this,tr("Lưu kết quả mới"),input.dir().filePath(input.completeBaseName()+QStringLiteral("-chuyen-doi.")+ext),QStringLiteral("*.")+ext,nullptr,QFileDialog::DontConfirmOverwrite);
        if(dest.isEmpty())return;
        if(!dest.endsWith(QStringLiteral(".")+ext,Qt::CaseInsensitive))dest+=QStringLiteral(".")+ext;
        if(QFileInfo::exists(dest)){status_->setText(tr("Tệp đích đã tồn tại. Chọn tên mới."));return;}
        dest_=QFileInfo(dest).absoluteFilePath();
        stage_=std::make_unique<QTemporaryDir>(QFileInfo(dest_).dir().filePath(QStringLiteral(".dung-convert-XXXXXX")));
        if(!stage_->isValid()){status_->setText(tr("Không tạo được thư mục chuyển đổi tạm."));stage_.reset();return;}
        stagedPath_=stage_->filePath(QStringLiteral("output.")+ext);
        busy_=true;cancelled_=false;output_.clear();open_->setEnabled(false);refresh();
        status_->setText(tr("Đang chuyển đổi bằng engine riêng. Có thể dừng mà không thay đổi tệp nguồn."));
        process_->setArguments({QStringLiteral("--convert-copy"),input.absoluteFilePath(),stagedPath_,QStringLiteral("allow-loss")});
        process_->start();
    }
    void finishUi(){busy_=false;stage_.reset();refresh();}
    void complete(int code,QProcess::ExitStatus state){
        if(!busy_)return;
        QString report;
        QFile file(stage_->filePath(QStringLiteral("result.txt")));
        if(file.open(QIODevice::ReadOnly)){report=QString::fromUtf8(file.read(65536));file.close();}
        if(cancelled_)status_->setText(tr("Đã dừng. Không xuất tệp kết quả."));
        else if(state!=QProcess::NormalExit||code!=0||!QFileInfo(stagedPath_).isFile()||QFileInfo(stagedPath_).size()<=0)
            status_->setText(tr("Chuyển đổi thất bại: %1").arg(report.isEmpty()?tr("Engine không hoàn tất."):report));
        else if(!publishConverted(stagedPath_,dest_))
            status_->setText(tr("Không đưa được kết quả ra đích. Không ghi đè tệp có sẵn."));
        else{output_=dest_;open_->setEnabled(true);status_->setText(tr("Đã tạo tệp mới: %1").arg(output_));}
        finishUi();
    }
    QLineEdit* source_;QComboBox* target_;QCheckBox* consent_;QPushButton *pick_,*start_,*stop_,*open_;
    QProgressBar* progress_;QLabel* status_;QProcess* process_;
    std::unique_ptr<QTemporaryDir> stage_;QString dest_,stagedPath_,output_;bool busy_=false,cancelled_=false;
};
QWidget* createConvertWidget(QWidget* parent){return new ConvertWidget(parent);}
}
DUNG_REGISTER_TOOL(chuyen_doi_tep,"Chuyển đổi tài liệu","Tạo bản mới PDF hoặc định dạng Office tương ứng; không ghi đè","Văn phòng","export",createConvertWidget)
