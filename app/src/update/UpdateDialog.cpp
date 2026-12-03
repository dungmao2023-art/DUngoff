// SPDX-License-Identifier: MPL-2.0
#include "UpdateDialog.h"

#include "UpdateChecker.h"
#include "RecoveryHelperStage.h"
#include "RecoveryResultReport.h"
#include "../templates/TemplateLibrary.h"
#include <QStandardPaths>

#include <QCheckBox>
#include <QPointer>
#include <QTimer>
#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QThread>
#include <memory>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QVariantMap>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

static const char* kReleasesPage = "https://github.com/dungmao2023-art/DUngoff/releases";

bool UpdateDialog::autoCheckEnabled() { return QSettings().value(QStringLiteral("update/autoCheck"), false).toBool(); }

bool UpdateDialog::autoCheckDue() {
    if (!autoCheckEnabled()) return false;
    const qint64 last = QSettings().value(QStringLiteral("update/lastCheck"), 0).toLongLong();
    return QDateTime::currentSecsSinceEpoch() - last > 24 * 3600;
}

void UpdateDialog::markChecked() { QSettings().setValue(QStringLiteral("update/lastCheck"), QDateTime::currentSecsSinceEpoch()); }

namespace {
const QString kAttempt=QStringLiteral("update/lastInstallAttempt");
QString attemptMessage(const QVariantMap& record){
    const auto target=record.value(QStringLiteral("target")).toString();
    if(!update::safeReleaseSegment(target))return {};
    if(record.value(QStringLiteral("launchFailed")).toBool())
        return QObject::tr("Lần cập nhật %1: không khởi chạy được bộ cài. Có thể thử Repair.").arg(target);
    const auto transaction=record.value(QStringLiteral("transaction")).toString();
    if(!transaction.isEmpty()){
        const auto previous=record.value(QStringLiteral("previous")).toString();
        using R=update::RecordedRecovery;
        const auto result=update::recordedRecovery(update::recoveryTransactionRoot(),
            transaction,previous,target,QCoreApplication::applicationVersion());
        switch(result){
            case R::Updated:
                return QObject::tr("Nhật ký cập nhật: đã cài bản %1 và kiểm tra khởi động bốn công cụ.").arg(target);
            case R::Restored:
                return QObject::tr("Nhật ký cập nhật: đã tự phục hồi bản %1 sau lỗi ở bản %2.").arg(previous,target);
            case R::InProgress:
            case R::ManualReview:
            case R::Inconsistent:
                return QObject::tr("Chưa xác nhận hoàn tất lần cập nhật %1. Xem báo cáo phục hồi; không tự thử lại.").arg(target);
            default: break;
        }
    }
    if(!record.contains(QStringLiteral("observed")))return QObject::tr("Chưa xác nhận kết quả lần cài %1.").arg(target);
    const auto observed=record.value(QStringLiteral("observed")).toString();
    using O=update::AttemptObservation;
    switch(update::observeUpdateAttempt(record.value(QStringLiteral("previous")).toString(),target,observed)){
        case O::OlderThanTarget:return QObject::tr("Chưa chạy được bản %1; phiên bản hiện mở là %2. Có thể lần cài đã bị hủy hoặc lỗi. Kiểm tra bộ cài dự phòng.").arg(target,observed);
        case O::TargetReached:return QObject::tr("Đã mở ứng dụng phiên bản %1 sau lần cập nhật; chưa xác minh toàn bộ công cụ.").arg(observed);
        case O::NewerThanTarget:return QObject::tr("Đang mở phiên bản %1 mới hơn lần cài %2.").arg(observed,target);
        case O::RepairUnconfirmed:return QObject::tr("Đã mở lại phiên bản %1; chưa xác nhận kết quả Repair.").arg(observed);
        default:return {};
    }
}
}
QString UpdateDialog::observePendingAttempt(){
    QSettings settings;
    auto record=settings.value(kAttempt).toMap();
    if(record.isEmpty()||record.contains(QStringLiteral("observed")))return {};
    record.insert(QStringLiteral("observed"),QCoreApplication::applicationVersion());
    settings.setValue(kAttempt,record);
    settings.sync();
    return attemptMessage(record);
}

UpdateDialog::UpdateDialog(QWidget* parent) : QDialog(parent), m_checker(new UpdateChecker(this)) {
    setWindowTitle(tr("Cập nhật Dũng Office"));
    resize(560, 460);
    auto* v = new QVBoxLayout(this);
    v->addWidget(new QLabel(tr("<b>Phiên bản hiện tại:</b> %1<br><span style='color:#697992'>Ứng dụng chỉ kết nối mạng khi bạn bấm \"Kiểm tra\" (hoặc khi bạn tự bật kiểm tra hằng ngày bên dưới). "
                               "Không bao giờ tự cài: bộ cài chỉ chạy khi bạn bấm, sau khi đã kiểm tra SHA-256.</span>")
                               .arg(QCoreApplication::applicationVersion()), this));
    const auto previousAttempt=attemptMessage(QSettings().value(kAttempt).toMap());
    m_status = new QLabel(previousAttempt.isEmpty()?tr("Chưa kiểm tra."):previousAttempt.toHtmlEscaped(), this);
    m_status->setWordWrap(true);
    v->addWidget(m_status);
    m_notes = new QTextBrowser(this);
    m_notes->setOpenLinks(false);
    m_notes->setPlaceholderText(tr("Ghi chú phát hành sẽ hiện ở đây."));
    v->addWidget(m_notes, 1);
    m_bar = new QProgressBar(this);
    m_bar->setVisible(false);
    v->addWidget(m_bar);
    auto* row = new QHBoxLayout;
    m_check = new QPushButton(tr("Kiểm tra bản mới"), this);
    m_download = new QPushButton(tr("Tải về và kiểm tra SHA-256"), this);
    m_run = new QPushButton(tr("Chạy bộ cài…"), this);
    m_page = new QPushButton(tr("Mở trang phát hành"), this);
    m_download->setEnabled(false);
    m_run->setEnabled(false);
    for (auto* b : {m_check, m_download, m_run, m_page}) row->addWidget(b);
    v->addLayout(row);
    auto* maintenance=new QHBoxLayout;
    auto* templates=new QPushButton(tr("Cập nhật mẫu PPT"),this);
    auto* clean=new QPushButton(tr("Dọn gói tải cũ"),this);
    auto* reset=new QPushButton(tr("Reset Update"),this);
    templates->setEnabled(false);
    for(auto* b:{templates,clean,reset})maintenance->addWidget(b);
    v->addLayout(maintenance);
    auto* recovery=new QPushButton(tr("Tìm bộ cài dự phòng"),this);
    recovery->setToolTip(tr("Kiểm tra bộ cài phiên bản cũ đã tải, không tự chạy bộ cài."));
    v->addWidget(recovery);
    connect(recovery,&QPushButton::clicked,this,[this,recovery]{
        const auto data=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if(data.isEmpty())return;
        recovery->setEnabled(false);
        m_status->setText(tr("Đang xác minh bộ cài dự phòng…"));
        auto result=std::make_shared<update::CachedRollback>();
        const auto root=data+QStringLiteral("/updates"),version=QCoreApplication::applicationVersion();
        auto* worker=QThread::create([result,root,version]{*result=update::findCachedRollback(root,version);});
        connect(worker,&QThread::finished,worker,&QObject::deleteLater);
        connect(worker,&QThread::finished,this,[this,recovery,result]{
            recovery->setEnabled(true);
            if(result->path.isEmpty()){
                m_status->setText(tr("Không có bộ cài cũ khớp phiên bản và SHA-256 đã lưu."));return;
            }
            m_status->setText(tr("Tìm thấy bộ cài dự phòng %1. SHA-256 cục bộ khớp; chưa xác thực lại từ máy chủ.")
                .arg(result->version.toHtmlEscaped()));
            if(QMessageBox::question(this,tr("Bộ cài dự phòng"),
                tr("Tìm thấy bản %1. Mở thư mục chứa bộ cài? Không tự chạy hoặc hạ phiên bản.").arg(result->version))==QMessageBox::Yes)
                QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(result->path).absolutePath()));
        });
        worker->start();
    });
    auto* prepare=new QPushButton(tr("Chuẩn bị bộ cài phục hồi bản đang dùng"),this);
    prepare->setToolTip(tr("Tải đúng bản chính thức hiện tại, xác minh SHA-256 từ máy chủ; không tự cài."));
    v->addWidget(prepare);
    connect(prepare,&QPushButton::clicked,this,[this]{
        // Separate modal operation: recovery results cannot replace m_installer
        // or change the target of a previously downloaded update.
        QDialog dlg(this);dlg.setWindowTitle(tr("Chuẩn bị phục hồi"));dlg.resize(460,160);
        auto* layout=new QVBoxLayout(&dlg);
        auto* status=new QLabel(tr("Đang tìm release đúng phiên bản đang dùng…"),&dlg);
        status->setWordWrap(true);status->setTextFormat(Qt::PlainText);layout->addWidget(status);
        auto* bar=new QProgressBar(&dlg);bar->setRange(0,0);layout->addWidget(bar);
        auto* close=new QPushButton(tr("Đóng"),&dlg);layout->addWidget(close);
        auto* checker=new UpdateChecker(&dlg);
        connect(close,&QPushButton::clicked,&dlg,&QDialog::reject);
        connect(checker,&UpdateChecker::progress,&dlg,[bar](qint64 done,qint64 total){
            bar->setRange(0,total>0?int(total/1024):0);bar->setValue(int(done/1024));
        });
        connect(checker,&UpdateChecker::failed,&dlg,[status,bar](const QString& message){
            bar->hide();status->setText(message);
        });
        connect(checker,&UpdateChecker::verified,&dlg,[status,bar](const QString& path,const QString&){
            bar->hide();status->setText(QObject::tr("Đã xác minh bộ cài đúng phiên bản hiện tại. Gói được giữ trong cache để phục hồi khi cần.\n%1").arg(path));
        });
        QTimer::singleShot(0,checker,&UpdateChecker::prepareRecovery);
        dlg.exec();
    });
    m_auto = new QCheckBox(tr("Tự kiểm tra khi mở ứng dụng (mặc định TẮT, tối đa mỗi ngày một lần)"), this);
    m_auto->setChecked(autoCheckEnabled());
    v->addWidget(m_auto);
    connect(m_auto, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("update/autoCheck"), on); });

    connect(m_check, &QPushButton::clicked, this, &UpdateDialog::startCheck);
    connect(m_page, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kReleasesPage))); });
    connect(m_checker, &UpdateChecker::checked, this, &UpdateDialog::onChecked);
    connect(m_checker,&UpdateChecker::checked,this,[this,templates,clean,reset](const update::Release& r,bool,const QString& message){
        const auto pack=update::findDesignPack(r);
        templates->setEnabled(r.ok&&!r.draft&&!r.prerelease&&message.isEmpty()&&!pack.name.isEmpty()&&!update::findChecksumAsset(r,pack.name).name.isEmpty());
        clean->setEnabled(true);reset->setEnabled(true);
    });
    connect(m_check,&QPushButton::clicked,this,[templates,clean,reset]{templates->setEnabled(false);clean->setEnabled(false);reset->setEnabled(false);});
    connect(clean,&QPushButton::clicked,this,[this]{
        if(QMessageBox::question(this,tr("Dọn gói tải"),tr("Xóa bộ cài và gói mẫu tải cũ. Giữ bản đang dùng và một bộ cài cũ gần nhất nếu có. Không xóa tài liệu hay mẫu đã cài."))!=QMessageBox::Yes)return;
        const auto data=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if(data.isEmpty())return;
        if(!update::safeReleaseSegment(QCoreApplication::applicationVersion())){
            m_status->setText(tr("Không xác minh được phiên bản đang dùng. Không xóa gói nào."));return;
        }
        QStringList failures;
        const int n=update::cleanDownloadCache(data+QStringLiteral("/updates"),QCoreApplication::applicationVersion(),&failures);
        // Cleanup keeps current and newer packages. Retain a verified
        // pending installer rather than making the user download it again.
        if(!m_installer.isEmpty()&&!QFileInfo::exists(m_installer)){
            m_installer.clear();m_installerHash.clear();m_run->setEnabled(false);
        }
        m_status->setText(tr("Đã dọn %1 gói tải cũ. %2 tệp không xóa được.").arg(n).arg(failures.size()));
    });
    connect(reset,&QPushButton::clicked,this,[this,templates]{
        if(QMessageBox::question(this,tr("Reset Update"),tr("Chỉ đặt lại tùy chọn và trạng thái kiểm tra cập nhật; không xóa tài liệu, mẫu, ghi chú hoặc cấu hình khác."))!=QMessageBox::Yes)return;
        QSettings settings;settings.remove(QStringLiteral("update/autoCheck"));settings.remove(QStringLiteral("update/lastCheck"));
        m_auto->setChecked(false);m_installer.clear();m_installerHash.clear();m_release={};
        m_run->setEnabled(false);m_download->setEnabled(false);templates->setEnabled(false);m_notes->clear();
        m_status->setText(tr("Đã đặt lại Update."));
    });
    connect(templates,&QPushButton::clicked,this,[this,templates,clean,reset]{
        templates->setEnabled(false);clean->setEnabled(false);reset->setEnabled(false);m_check->setEnabled(false);m_download->setEnabled(false);m_run->setEnabled(false);
        m_status->setText(tr("Đang tải riêng gói mẫu PPT…"));m_checker->downloadAndVerify(m_release,true);
    });
    connect(m_checker,&UpdateChecker::templatesVerified,this,[this,templates,clean,reset](const QString& path,const QString& hash){
        QString error;
        if(!update::verifyFile(path,hash,&error))m_status->setText(error.toHtmlEscaped());
        else if(QMessageBox::question(this,tr("Cập nhật mẫu"),tr("Thay thư viện mẫu PPT offline bằng gói vừa xác minh? Các tài liệu đã tạo vẫn giữ nguyên."))==QMessageBox::Yes){
            const auto result=tpl::installFromZip(path,false,QStringLiteral("ppt-offline-design"));
            m_status->setText(result.message.toHtmlEscaped());
        }else m_status->setText(tr("Chưa cài gói mẫu."));
        m_bar->setVisible(false);m_check->setEnabled(true);templates->setEnabled(true);clean->setEnabled(true);reset->setEnabled(true);
    });
    connect(m_checker, &UpdateChecker::progress, this, [this](qint64 d, qint64 t) {
        m_bar->setVisible(true);
        m_bar->setMaximum(t > 0 ? int(t / 1024) : 0);
        m_bar->setValue(int(d / 1024));
    });
    connect(m_checker, &UpdateChecker::failed, this, [this,templates,clean,reset](const QString& m) {
        templates->setEnabled(!update::findDesignPack(m_release).name.isEmpty());clean->setEnabled(true);reset->setEnabled(true);
        m_bar->setVisible(false);
        m_download->setEnabled(true);
        m_check->setEnabled(true);
        m_status->setText(tr("<span style='color:#B3261E'><b>Không thể cập nhật tự động:</b></span> %1<br>Tệp chưa được dùng. Bạn có thể tải thủ công ở trang phát hành.").arg(m.toHtmlEscaped()));
    });
    connect(m_checker, &UpdateChecker::verified, this, [this,templates,clean,reset](const QString& path, const QString& hash) {
        templates->setEnabled(!update::findDesignPack(m_release).name.isEmpty());clean->setEnabled(true);reset->setEnabled(true);
        m_bar->setVisible(false);
        m_installer = path;
        m_installerHash = hash;
        m_run->setEnabled(true);
        m_check->setEnabled(true);
        m_status->setText(tr("<span style='color:#21866E'><b>Đã tải xong, SHA-256 khớp.</b></span> Đóng tài liệu đang mở rồi bấm \"Chạy bộ cài…\"."));
    });
    connect(m_download, &QPushButton::clicked, this, [this,templates,clean,reset] {
        templates->setEnabled(false);clean->setEnabled(false);reset->setEnabled(false);m_run->setEnabled(false);
        m_download->setEnabled(false);
        m_check->setEnabled(false);
        m_status->setText(tr("Đang tải bộ cài…"));
        m_checker->downloadAndVerify(m_release);
    });
    connect(m_run, &QPushButton::clicked, this, [this] {
        if (m_installer.isEmpty() || !QFileInfo::exists(m_installer)) return;
        if (QMessageBox::question(this, tr("Chạy bộ cài"),
                tr("Bộ cài sẽ chạy riêng. Hãy lưu và đóng mọi tài liệu của Dũng Office trước.\nChạy bộ cài bây giờ?")) != QMessageBox::Yes) return;
#ifdef Q_OS_WIN
        const QString path=m_installer, hash=m_installerHash,target=m_release.version;
        const QString previous=QCoreApplication::applicationVersion();
        if(update::observeUpdateAttempt(previous,target,previous)==update::AttemptObservation::Invalid){
            QMessageBox::warning(this,tr("Cập nhật"),tr("Không xác minh được phiên bản bộ cài."));return;
        }
        // A version upgrade must go through the independent supervisor.
        // Never silently fall back to the old direct installer path if staging
        // fails. Same-version repair retains the existing explicit workflow.
        if(update::isNewer(previous,target)){
            if(!update::matchesRecoveryRelease(m_release,target)){
                QMessageBox::warning(this,tr("Cập nhật"),tr("Release không có đúng bộ cài chính thức và SHA-256."));return;
            }
            QPointer<QWidget> owner=parentWidget()?parentWidget()->window():nullptr;
            if(!owner){QMessageBox::warning(this,tr("Cập nhật"),tr("Không tìm được cửa sổ chính."));return;}
            m_run->setEnabled(false);
            m_status->setText(tr("Đang chuẩn bị bộ giám sát cập nhật độc lập…"));
            const auto installed=QCoreApplication::applicationDirPath();
            const auto root=update::recoveryTransactionRoot();
            auto staged=std::make_shared<update::StagedRecoveryHelper>();
            auto* worker=QThread::create([staged,installed,previous,root]{
                *staged=update::stageRecoveryHelper(installed,previous,root);
            });
            connect(worker,&QThread::finished,worker,&QObject::deleteLater);
            connect(worker,&QThread::finished,this,[this,staged,owner,path,hash,target,previous]{
                if(m_release.version!=target||m_installer!=path||m_installerHash!=hash)return;
                m_run->setEnabled(true);
                if(!staged->error.isEmpty()||staged->executable.isEmpty()){
                    m_status->setText(staged->error.toHtmlEscaped());return;
                }
                if(!owner)return;
                accept();
                QTimer::singleShot(0,owner.data(),[owner,staged,target,previous]{
                    if(!owner||!owner->close())return;
                    QSettings settings;
                    QVariantMap record{{QStringLiteral("previous"),previous},
                        {QStringLiteral("target"),target},
                        {QStringLiteral("started"),QDateTime::currentSecsSinceEpoch()},
                        {QStringLiteral("transaction"),QFileInfo(staged->transaction).fileName()}};
                    settings.setValue(kAttempt,record);settings.sync();
                    bool launched=false;
                    if(settings.status()==QSettings::NoError){
                        QProcess helper;
                        helper.setProgram(staged->executable);
                        helper.setArguments({previous,target});
                        helper.setWorkingDirectory(QFileInfo(staged->executable).absolutePath());
                        auto env=QProcessEnvironment::systemEnvironment();
                        for(const auto& key:env.keys()){
                            const auto name=key.toUpper();
                            if(name.startsWith(QStringLiteral("DUNG_"))||
                               name.startsWith(QStringLiteral("QT_"))||
                               name.startsWith(QStringLiteral("QML")))env.remove(key);
                        }
                        helper.setProcessEnvironment(env);
                        launched=helper.startDetached();
                    }
                    if(!launched){
                        record.insert(QStringLiteral("launchFailed"),true);
                        settings.setValue(kAttempt,record);settings.sync();
                        owner->show();
                        QMessageBox::warning(owner.data(),QObject::tr("Cập nhật"),
                            QObject::tr("Không khởi chạy được bộ giám sát. Chưa chạy bộ cài."));
                    }
                });
            });
            worker->start();
            return;
        }
        if(update::compare(update::parseVersion(previous),update::parseVersion(target))!=0){
            QMessageBox::warning(this,tr("Cập nhật"),tr("Không tự hạ phiên bản."));return;
        }
        QString error;
        if(!update::verifyFile(path,hash,&error)){
            m_run->setEnabled(false);QMessageBox::warning(this,tr("Kiểm tra bộ cài"),error);return;
        }
        QPointer<QWidget> owner=parentWidget()?parentWidget()->window():nullptr;
        if(!owner){QMessageBox::warning(this,tr("Cập nhật"),tr("Không tìm được cửa sổ chính."));return;}
        // Leave the modal dialog first, then invoke MainWindow::closeEvent:
        // the existing save/discard/cancel prompts and workspace flush remain authoritative.
        accept();
        QTimer::singleShot(0,owner.data(),[owner,path,hash,target,previous]{
            if(!owner)return;
            QString error;
            if(!update::verifyFile(path,hash,&error)){
                QMessageBox::warning(owner.data(),QObject::tr("Kiểm tra bộ cài"),error);return;
            }
            if(!owner->close())return;
            // Store an attempt before launching. A crash, cancellation or
            // failed installer must not silently be recorded as success.
            QSettings settings;
            QVariantMap record{{QStringLiteral("previous"),previous},{QStringLiteral("target"),target},
                               {QStringLiteral("started"),QDateTime::currentSecsSinceEpoch()}};
            settings.setValue(kAttempt,record);settings.sync();
            if(settings.status()!=QSettings::NoError){
                owner->show();
                QMessageBox::warning(owner.data(),QObject::tr("Cập nhật"),QObject::tr("Không ghi được trạng thái phục hồi; chưa chạy bộ cài."));
                return;
            }
            if(!QProcess::startDetached(path,{})){
                record.insert(QStringLiteral("launchFailed"),true);
                settings.setValue(kAttempt,record);settings.sync();
                owner->show();
                QMessageBox::warning(owner.data(),QObject::tr("Cập nhật"),QObject::tr("Không khởi chạy được bộ cài. Hãy mở lại mục Update."));
            }
        });
#else
        QMessageBox::information(this,tr("Cập nhật"),tr("Bộ cài này dành cho Windows."));
#endif
    });
}

void UpdateDialog::startCheck() {
    m_installer.clear();m_installerHash.clear();m_release={};m_notes->clear();
    m_check->setEnabled(false);
    m_download->setEnabled(false);
    m_run->setEnabled(false);
    m_status->setText(tr("Đang kiểm tra…"));
    m_checker->checkLatest();
}

void UpdateDialog::onChecked(const update::Release& r, bool newer, const QString& message) {
    m_check->setEnabled(true);
    markChecked();
    if (!r.ok) {
        m_status->setText(tr("<span style='color:#B3261E'><b>Lỗi:</b></span> %1").arg(message.toHtmlEscaped()));
        return;
    }
    m_notes->setPlainText(r.notes.isEmpty() ? tr("(Không có ghi chú)") : r.notes);  // văn bản thuần, không hiển thị HTML từ mạng
    if (!message.isEmpty()) {
        m_status->setText(message.toHtmlEscaped());
        return;
    }
    if(r.draft||r.prerelease){m_status->setText(tr("Bỏ qua bản nháp hoặc bản thử nghiệm."));return;}
    m_release = r;
    const bool same=update::compare(update::parseVersion(QCoreApplication::applicationVersion()),update::parseVersion(r.version))==0;
    if (!newer && !same) {
        m_status->setText(tr("Bản đang dùng mới hơn bản phát hành (%1). Không tự hạ phiên bản.").arg(r.version.toHtmlEscaped()));
        return;
    }
    m_download->setText(same?tr("Tải bộ cài sửa chữa"):tr("Tải bản cập nhật"));
    QString txt = same?tr("<b>Đang dùng bản mới nhất: %1</b><br>Có thể tải lại bộ cài để sửa chữa thành phần lỗi.").arg(r.version.toHtmlEscaped()):tr("<b>Có bản mới: %1</b>").arg(r.version.toHtmlEscaped());
    if (r.prerelease) txt += tr(" <span style='color:#AF791D'>(bản thử nghiệm)</span>");
    const bool hasInst = !update::findInstaller(r).name.isEmpty();
    const bool hasSum = hasInst && !update::findChecksumAsset(r, update::findInstaller(r).name).name.isEmpty();
    if (!hasInst) txt += tr("<br>Bản này chưa có bộ cài Windows x64 — hãy mở trang phát hành.");
    else if (!hasSum) txt += tr("<br>Bản này <b>không có tệp SHA-256</b> nên mình không tải để cài. Hãy tải thủ công và tự kiểm tra.");
    m_status->setText(txt);
    m_download->setEnabled(hasInst && hasSum);
}
