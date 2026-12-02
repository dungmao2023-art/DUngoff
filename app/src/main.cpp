// Dũng Office — điểm vào ứng dụng.
// SPDX-License-Identifier: MPL-2.0
#include "MainWindow.h"
#include "EngineHost.h"
#include "ExitTrace.h"
#include "recovery/RecoveryStore.h"
#include "SingleInstance.h"
#include "Theme.h"
#include "update/UpdateChecker.h"
#include "update/UpdateDialog.h"

#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QStatusBar>
#include <QSettings>
#include <QTimer>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QMessageBox>
#include <cstdlib>
#include <vector>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

int main(int argc, char* argv[]) {
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("DungOffice"));
    QApplication::setApplicationDisplayName(QStringLiteral("Dũng Office"));
    QApplication::setOrganizationName(QStringLiteral("DungOffice"));
    QApplication::setApplicationVersion(QStringLiteral(DUNG_VERSION));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/dungoffice.png")));
    QApplication::setStyle(QStringLiteral("Fusion"));

    QFont f(QStringLiteral("Segoe UI"));
    f.setPointSizeF(9.5);
    QApplication::setFont(f);
    app.setStyleSheet(theme::styleSheet());

    // Isolated post-update health check: never load real user documents,
    // profile, recovery or preferences. A supervisor handles the deadline.
    if(app.arguments().value(1)==QStringLiteral("--update-health-check")){
        if(app.arguments().size()!=3||app.arguments().at(2)!=app.applicationVersion())return 11;
        QTemporaryDir scratch;
        if(!scratch.isValid())return 12;
#ifdef Q_OS_WIN
        const auto program=QDir(app.applicationDirPath()).filePath("engine/program");
        if(!QFileInfo::exists(QDir(program).filePath("mergedlo.dll")))return 13;
#else
        const auto program=EngineHost::findRuntime();
#endif
        std::string error;
        auto engine=dung::Engine::create(toPath(program),toPath(scratch.filePath("profile")),toPath(scratch.filePath("work")),&error);
        if(!engine)return 14;
        for(const auto kind:{dung::DocKind::Text,dung::DocKind::Spreadsheet,dung::DocKind::Presentation}){
            auto doc=engine->createNew(kind,&error);
            if(!doc||doc->kind()!=kind)std::_Exit(15);
            std::vector<uint8_t> pixels(256*256*4,255);
            doc->paintTile(pixels.data(),256,256,0,0,3840,3840);
        }
        // Same process-exit policy as production Windows; LOK shutdown can
        // wedge. All synthetic documents have already been destroyed.
        std::_Exit(0);
    }

#ifdef Q_OS_WIN
    // The independently running updater holds an exclusive Windows file
    // handle while the old installation is being copied or replaced.
    // The isolated health probe above deliberately bypasses this gate.
    const auto standardInstall=QDir::cleanPath(QDir(qEnvironmentVariable("LOCALAPPDATA")).filePath("Programs/DungOffice"));
    if(QDir::cleanPath(app.applicationDirPath()).compare(standardInstall,Qt::CaseInsensitive)==0){
        const auto lockPath=QDir(QFileInfo(standardInstall).absolutePath()).filePath("DungOffice-update.lock");
        const HANDLE probe=CreateFileW(reinterpret_cast<LPCWSTR>(lockPath.utf16()),GENERIC_READ,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(probe!=INVALID_HANDLE_VALUE)CloseHandle(probe);
        else{
            const DWORD reason=GetLastError();
            if(reason!=ERROR_FILE_NOT_FOUND&&reason!=ERROR_PATH_NOT_FOUND){
                QMessageBox::information(nullptr,QObject::tr("Dũng Office đang cập nhật"),
                    QObject::tr("Không thể xác nhận thư mục cài đặt sẵn sàng. Bộ cập nhật có thể đang thay thế chương trình; hãy mở lại sau khi giao dịch kết thúc."));
                return 26;
            }
        }
    }
#endif

    if(qEnvironmentVariableIsSet("DUNG_NATIVE_PDF_OPEN_QA")){
        qputenv("DUNG_NO_ENGINE","1");
        QApplication::setOrganizationName(QStringLiteral("DungOfficeQA"));
        QApplication::setApplicationName(QStringLiteral("DungOfficePdfOpenQA"));
        MainWindow w;
        return w.checkNativePdfOpen(qEnvironmentVariable("DUNG_NATIVE_PDF_OPEN_QA"));
    }

    // Integrated creative workspace QA uses synthetic files and never starts the engine.
    if(qEnvironmentVariableIsSet("DUNG_CREATIVE_TEST_DIR")){
        qputenv("DUNG_NO_ENGINE","1");
        QApplication::setOrganizationName(QStringLiteral("DungOfficeQA"));
        QApplication::setApplicationName(QStringLiteral("DungOfficeCreativeQA"));
        MainWindow w;return w.captureCreativeWorkspace(qEnvironmentVariable("DUNG_CREATIVE_TEST_DIR"));
    }

    // Independent lifecycle regression test, no engine or real document modifications.
    if (qEnvironmentVariableIsSet("DUNG_FLOAT_TEST_DIR")) {
        qputenv("DUNG_NO_ENGINE","1");
        MainWindow w;
        return w.checkFloatLifecycle(QString::fromLocal8Bit(qgetenv("DUNG_FLOAT_TEST_DIR")))==0 ? 0 : 4;
    }

    // Chế độ chụp giao diện cho CI: DUNG_UI_SHOT_DIR=<thư mục> (kèm DUNG_NO_ENGINE=1) — không động tới phiên/engine.
    if (qEnvironmentVariableIsSet("DUNG_UI_SHOT_DIR")) {
        qputenv("DUNG_NO_ENGINE", "1");
        MainWindow w;
        return w.captureShots(QString::fromLocal8Bit(qgetenv("DUNG_UI_SHOT_DIR"))) == 0 ? 0 : 3;
    }

    // Real engine + real document UI regression; never modify the fixture.
    if(qEnvironmentVariableIsSet("DUNG_PPT_UI_ACCEPT_DIR")) {
        // Do not use the installed application's profile, recovery or settings.
        QApplication::setOrganizationName(QStringLiteral("DungOfficeQA"));
        QApplication::setApplicationName(QStringLiteral("DungOfficePptQA"));
        const auto args=QApplication::arguments();
        if(args.size()!=2)return 5;
        MainWindow w;
        return w.capturePptWorkspace(args.at(1),qEnvironmentVariable("DUNG_PPT_UI_ACCEPT_DIR"));
    }

    // Một phiên duy nhất: nhấp đúp tệp khi app đang chạy -> chuyển tệp sang cửa sổ cũ rồi thoát.
    const bool pptPreview=qEnvironmentVariableIntValue("DUNG_PPT_PREVIEW")==1;
    if(pptPreview){
        QApplication::setOrganizationName(QStringLiteral("DungOfficeQA"));
        QApplication::setApplicationName(QStringLiteral("DungOfficePptPreview"));
        QApplication::setApplicationDisplayName(QStringLiteral("Dũng Office · PPT Preview"));
    }
    const QStringList files = QApplication::arguments().mid(1);
    SingleInstance single(SingleInstance::defaultKey()+(pptPreview?QStringLiteral("-ppt-preview"):QString()));
    if (single.sendToRunning(files)) return 0;
    single.listen();  // không mở được kênh thì vẫn chạy bình thường, chỉ mất tính năng một phiên

    recovery::Session::instance().begin();
    int rc = 0;
    {
        MainWindow w;
        w.show();
        QObject::connect(&single, &SingleInstance::filesReceived, &w, &MainWindow::openFiles);
        QObject::connect(&single, &SingleInstance::raiseRequested, &w, [&w] {
            // A previous instance may be hidden behind the floating menu.
            // raise()/activateWindow() alone do not show a hidden window.
            if (w.isMinimized()) w.showNormal();
            else if (!w.isVisible()) w.show();
            w.raise();
            w.activateWindow();
        });
        if (!files.isEmpty()) w.openFiles(files);

        // Tự kiểm tra cập nhật: MẶC ĐỊNH TẮT; chỉ khi người dùng tự bật, tối đa mỗi ngày một lần, chỉ hiện thông báo nhỏ.
        if (!pptPreview && UpdateDialog::autoCheckDue()) {
            QTimer::singleShot(8000, &w, [&w] {
                auto* uc = new UpdateChecker(&w);
                QObject::connect(uc, &UpdateChecker::checked, &w, [&w, uc](const update::Release&, bool newer, const QString&) {
                    UpdateDialog::markChecked();
                    if (newer) w.statusBar()->showMessage(QObject::tr("Có bản mới của Dũng Office — vào Dự án › Update để xem."), 20000);
                    uc->deleteLater();
                });
                uc->checkLatest();
            });
        }
        exittrace::log("main: vào vòng lặp sự kiện");
        rc = app.exec();
        exittrace::log("main: app.exec() trả về");
    }
    exittrace::log("main: cửa sổ và các tab đã đóng");
    recovery::Session::instance().end();  // thoát bình thường: xoá bản phục hồi của phiên này
    exittrace::log("main: recovery đã kết thúc phiên");
    QSettings().sync();
    exittrace::log("main: QSettings đã ghi");

#ifdef Q_OS_WIN
    // Thoát cứng có điều kiện. Trên Windows, phần dọn dẹp của LibreOffice (lok destroy, DLL detach) có thể
    // treo hoặc sập khi thoát, làm tiến trình sống mãi sau khi cửa sổ đã đóng (khoá tệp, chặn gỡ/cập nhật).
    // Chỉ thoát cứng khi MỌI tài liệu đã đóng (closeEvent đã hỏi người dùng lưu hay bỏ từng tài liệu chưa lưu)
    // và mọi trạng thái đã ghi xong ở trên. Còn tài liệu mở thì đi đường thoát bình thường, không ép.
    // DUNG_EXIT_CLEAN=1: bỏ thoát cứng để chẩn đoán đường thoát bình thường (xem DUNG_TRACE_EXIT).
    const bool wantClean = qEnvironmentVariableIntValue("DUNG_EXIT_CLEAN") == 1;
    if (!wantClean && dung::liveDocumentCount() == 0) {
        exittrace::log("main: thoát cứng (không còn tài liệu mở)");
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(rc));
    }
    exittrace::log(wantClean ? "main: DUNG_EXIT_CLEAN=1, thoát bình thường" : "main: còn tài liệu mở, thoát bình thường");
#endif
    return rc;
}

