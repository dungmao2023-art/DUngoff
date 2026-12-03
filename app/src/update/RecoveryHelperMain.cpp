// SPDX-License-Identifier: MPL-2.0
// Independent updater. This process must be staged outside the installation.
// It accepts only version numbers; installer URLs/hashes come from GitHub.
#include "RecoverySupervisor.h"
#include "UpdateChecker.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QSettings>
#include <QRegularExpression>
#include <QDebug>
#include <QSslSocket>
#include <QFileInfo>

namespace {
struct Package { QString path,hash,error; };
bool stableVersion(const QString& v){
    static const QRegularExpression re(QStringLiteral("^[0-9]{1,9}\\.[0-9]{1,9}\\.[0-9]{1,9}$"));
    return re.match(v).hasMatch()&&update::parseVersion(v).valid;
}
Package fetchPackage(const QString& version,bool previous){
    Package result;
    QEventLoop loop;
    UpdateChecker checker;
    QTimer timeout;timeout.setSingleShot(true);
    QObject::connect(&timeout,&QTimer::timeout,&loop,[&]{
        result.error=QStringLiteral("Release verification timed out");
        loop.quit();
    });
    QObject::connect(&checker,&UpdateChecker::failed,&loop,[&](const QString& error){
        result.error=error;loop.quit();
    });
    QObject::connect(&checker,&UpdateChecker::verified,&loop,[&](const QString& path,const QString& hash){
        result.path=path;result.hash=hash;loop.quit();
    });
    QObject::connect(&checker,&UpdateChecker::checked,&loop,
        [&](const update::Release& release,bool newer,const QString& error){
            if(!error.isEmpty()||!newer||!update::matchesRecoveryRelease(release,version)){
                result.error=QStringLiteral("Requested target is not the current verified stable release");
                loop.quit();return;
            }
            checker.downloadAndVerify(release);
        });
    timeout.start(20*60*1000);
    QTimer::singleShot(0,&checker,[&]{
        if(previous)checker.prepareRecovery();else checker.checkLatest();
    });
    loop.exec();
    timeout.stop();
    if(!result.error.isEmpty())checker.cancel();
    return result;
}
bool stagePackage(const Package& p,const QString& dest){
    return p.error.isEmpty()&&!p.path.isEmpty()&&
        update::ordinaryRecoveryPath(p.path,false)&&
        update::verifyFile(p.path,p.hash,nullptr)&&
        !QFileInfo::exists(dest)&&QFile::copy(p.path,dest)&&
        update::ordinaryRecoveryPath(dest,false)&&update::verifyFile(dest,p.hash,nullptr);
}
#ifdef Q_OS_WIN
int showFailure(const QString& message){
    MessageBoxW(nullptr,reinterpret_cast<LPCWSTR>(message.utf16()),L"Dũng Office",
                MB_OK|MB_ICONWARNING|MB_SETFOREGROUND);
    return 2;
}
QString registeredInstallRoot(){
    QSettings registry(QStringLiteral(
        "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{6C1E7B53-2F7B-4C4B-9C59-0D0A1B2C3D4E}_is1"),
        QSettings::Registry64Format);
    const auto path=QDir::fromNativeSeparators(registry.value(QStringLiteral("InstallLocation")).toString());
    return path.isEmpty()?QString():QDir::cleanPath(path);
}
#endif
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DungOffice"));
    QCoreApplication::setApplicationName(QStringLiteral("DungOffice"));
    QCoreApplication::setLibraryPaths({QCoreApplication::applicationDirPath()});
#ifdef Q_OS_WIN
    // Windows native TLS avoids depending on a separately installed OpenSSL.
    if(!QSslSocket::setActiveBackend(QStringLiteral("schannel")))return 3;
#endif
    const auto args=app.arguments();
    // Packaged helper smoke test has no network, writes or installer launches.
    if(args.size()==2&&args.at(1)==QStringLiteral("--self-test"))return QSslSocket::supportsSsl()?0:3;
#ifndef Q_OS_WIN
    return 2;
#else
    if(args.size()!=3||!stableVersion(args.at(1))||!stableVersion(args.at(2))||
       !update::isNewer(args.at(1),args.at(2)))return 2;
    update::SupervisorRequest request;
    request.previous=args.at(1);request.target=args.at(2);
    app.setApplicationVersion(request.previous);
    request.transactionRoot=update::recoveryTransactionRoot();
    const auto helperDir=QCoreApplication::applicationDirPath();
    const QDir parent(helperDir+QStringLiteral("/.."));
    request.transactionDir=QDir::cleanPath(parent.absolutePath());
    request.installRoot=registeredInstallRoot();
    if(QFileInfo(helperDir).fileName()!=QStringLiteral("helper")||
       !update::ordinaryRecoveryPath(helperDir,true)||
       !update::safeRecoveryGateRoot(request.transactionRoot)||
       !update::ordinaryRecoveryPath(request.transactionDir,true)||
       QFileInfo(request.transactionDir).absolutePath().compare(
           QDir::cleanPath(request.transactionRoot),Qt::CaseInsensitive)!=0||
       !update::recoveryInstalledIdentity(request.installRoot,request.previous,nullptr))
        return showFailure(QStringLiteral("Không xác minh được thư mục hoặc phiên bản đã cài. Chưa chạy bộ cài."));
    // Do not allow arbitrary CLI flags to authorize rollback. The user must
    // explicitly consent to both updating and one verified recovery attempt.
    const auto prompt=QStringLiteral(
        "Cập nhật Dũng Office %1 lên %2?\n\n"
        "Bộ giám sát sẽ xác minh hai bộ cài chính thức, cài bản mới, "
        "kiểm tra bốn công cụ và chỉ phục hồi bản %1 một lần nếu xác nhận cài đặt lỗi.\n"
        "Hãy lưu và đóng mọi tài liệu trước khi tiếp tục.").arg(request.previous,request.target);
    if(MessageBoxW(nullptr,reinterpret_cast<LPCWSTR>(prompt.utf16()),L"Dũng Office — cập nhật",
        MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION|MB_SETFOREGROUND)!=IDYES)return 1;
    request.authorized=true;
    // Independent process, not the application's GUI thread.
    const auto previous=fetchPackage(request.previous,true);
    if(!previous.error.isEmpty()||previous.path.isEmpty())
        return showFailure(QStringLiteral("Không xác thực được bộ cài phục hồi. Không cập nhật.\n")+previous.error);
    const auto target=fetchPackage(request.target,false);
    if(!target.error.isEmpty()||target.path.isEmpty())
        return showFailure(QStringLiteral("Không xác thực được bộ cài mới. Không cập nhật.\n")+target.error);
    const QDir dir(request.transactionDir);
    request.previousInstaller=dir.filePath(QStringLiteral("DungOffice-Setup-")+request.previous+QStringLiteral("-x64.exe"));
    request.targetInstaller=dir.filePath(QStringLiteral("DungOffice-Setup-")+request.target+QStringLiteral("-x64.exe"));
    request.previousHash=previous.hash;request.targetHash=target.hash;
    if(!stagePackage(previous,request.previousInstaller)||!stagePackage(target,request.targetInstaller))
        return showFailure(QStringLiteral("Không chuẩn bị được đủ hai gói đã xác minh. Chưa cài đặt."));
    const auto result=update::superviseRecovery(request);
    if(result==update::SupervisorResult::Updated){
        MessageBoxW(nullptr,L"Cập nhật thành công; đã kiểm tra bốn công cụ.",L"Dũng Office",MB_OK|MB_ICONINFORMATION);
        return 0;
    }
    if(result==update::SupervisorResult::Restored){
        MessageBoxW(nullptr,L"Đã phục hồi và kiểm tra phiên bản trước.",L"Dũng Office",MB_OK|MB_ICONINFORMATION);
        return 0;
    }
    return showFailure(QStringLiteral("Chưa xác nhận cập nhật hoặc phục hồi thành công. Không tự thử lại.\n"
                                      "Xem báo cáo tại: ")+request.transactionDir);
#endif
}
