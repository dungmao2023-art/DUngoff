// SPDX-License-Identifier: MPL-2.0
#include "UpdateDialog.h"

#include "UpdateChecker.h"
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
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>

static const char* kReleasesPage = "https://github.com/dungmao2023-art/DUngoff/releases";

bool UpdateDialog::autoCheckEnabled() { return QSettings().value(QStringLiteral("update/autoCheck"), false).toBool(); }

bool UpdateDialog::autoCheckDue() {
    if (!autoCheckEnabled()) return false;
    const qint64 last = QSettings().value(QStringLiteral("update/lastCheck"), 0).toLongLong();
    return QDateTime::currentSecsSinceEpoch() - last > 24 * 3600;
}

void UpdateDialog::markChecked() { QSettings().setValue(QStringLiteral("update/lastCheck"), QDateTime::currentSecsSinceEpoch()); }

UpdateDialog::UpdateDialog(QWidget* parent) : QDialog(parent), m_checker(new UpdateChecker(this)) {
    setWindowTitle(tr("Cập nhật Dũng Office"));
    resize(560, 460);
    auto* v = new QVBoxLayout(this);
    v->addWidget(new QLabel(tr("<b>Phiên bản hiện tại:</b> %1<br><span style='color:#697992'>Ứng dụng chỉ kết nối mạng khi bạn bấm \"Kiểm tra\" (hoặc khi bạn tự bật kiểm tra hằng ngày bên dưới). "
                               "Không bao giờ tự cài: bộ cài chỉ chạy khi bạn bấm, sau khi đã kiểm tra SHA-256.</span>")
                               .arg(QCoreApplication::applicationVersion()), this));
    m_status = new QLabel(tr("Chưa kiểm tra."), this);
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
                tr("Bộ cập nhật sẽ sao lưu bản hiện tại, cài bản mới và kiểm tra engine. Nếu thất bại, tự khôi phục bản cũ. Hãy lưu và đóng tài liệu trước.\nCập nhật bây giờ?")) != QMessageBox::Yes) return;
#ifdef Q_OS_WIN
        const QString path=m_installer, hash=m_installerHash;
        const auto version=m_release.version;
        const auto installRoot=QCoreApplication::applicationDirPath();
        const auto script=QDir(installRoot).filePath("update-transaction.ps1");
        const auto powershell=QDir(qEnvironmentVariable("SystemRoot","C:/Windows")).filePath("System32/WindowsPowerShell/v1.0/powershell.exe");
        if(!QFileInfo(script).isFile()||!QFileInfo(powershell).isFile()||
           QFileInfo(path).fileName()!=QStringLiteral("DungOffice-Setup-%1-x64.exe").arg(version)){
            QMessageBox::warning(this,tr("Cập nhật"),tr("Thiếu bộ giám sát hoặc bộ cài không khớp phiên bản. Không thay đổi bản đang dùng."));return;
        }
        const auto standardRoot=QDir::cleanPath(QDir(qEnvironmentVariable("LOCALAPPDATA")).filePath("Programs/DungOffice"));
        if(QDir::cleanPath(installRoot).compare(standardRoot,Qt::CaseInsensitive)!=0){
            QMessageBox::warning(this,tr("Cập nhật"),tr("Rollback tự động hiện yêu cầu đường dẫn cài đặt tiêu chuẩn."));return;
        }
        const auto data=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if(data.isEmpty()||!QDir().mkpath(data+"/update-transactions")){
            QMessageBox::warning(this,tr("Cập nhật"),tr("Không tạo được thư mục giao dịch."));return;
        }
        auto transaction=std::make_shared<QTemporaryDir>(data+"/update-transactions/run-XXXXXX");
        const auto supervisor=transaction->filePath("update-transaction.ps1");
        if(!transaction->isValid()||!QFile::copy(script,supervisor)){
            QMessageBox::warning(this,tr("Cập nhật"),tr("Không chuẩn bị được bộ giám sát độc lập."));return;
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
        QTimer::singleShot(0,owner.data(),[owner,path,hash,version,installRoot,powershell,transaction,supervisor]{
            if(!owner)return;
            QString error;
            if(!update::verifyFile(path,hash,&error)){
                QMessageBox::warning(owner.data(),QObject::tr("Kiểm tra bộ cài"),error);return;
            }
            if(!owner->close())return;
            const QStringList args{"-NoProfile","-NonInteractive","-File",supervisor,
                "-InstallRoot",installRoot,"-Installer",path,"-Sha256",hash,
                "-ExpectedVersion",version,"-ParentPid",QString::number(QCoreApplication::applicationPid()),
                "-RunDir",transaction->path()};
            // Keep the supervisor outside the replacement directory. Respect
            // the machine's PowerShell execution policy; never bypass it.
            if(!QProcess::startDetached(powershell,args,transaction->path())){
                owner->show();
                QMessageBox::warning(owner.data(),QObject::tr("Cập nhật"),QObject::tr("Không khởi chạy được bộ giám sát. Bản đang dùng không bị thay đổi."));
            }else transaction->setAutoRemove(false);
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
