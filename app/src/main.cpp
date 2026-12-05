// Dũng Office — điểm vào ứng dụng.
// SPDX-License-Identifier: MPL-2.0
#include "MainWindow.h"
#include "toolbox/tools/ConvertTool.h"
#include "EngineHost.h"
#include "ExitTrace.h"
#include "recovery/RecoveryStore.h"
#include "SingleInstance.h"
#include "Theme.h"
#include "update/UpdateChecker.h"
#include "update/UpdateDialog.h"
#include "update/RecoveryStartupGate.h"
#include <QDebug>
#include <cstdlib>

#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QStatusBar>
#include <QSettings>
#include <QTimer>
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

    // Installed-binary QA: warm four synthetic documents twice, with a
    // separate profile and no user recovery, tabs, or recent documents.
    if(qEnvironmentVariableIsSet("DUNG_OFFICE_WARMUP_TEST_DIR")){
        qputenv("DUNG_NO_ENGINE","1"); // suppress constructor's automatic start
        QApplication::setOrganizationName(QStringLiteral("DungOfficeQA"));
        QApplication::setApplicationName(QStringLiteral("DungOfficeWarmupQA"));
        int result=1;
        {
            MainWindow w;
            result=w.checkOfficeWarmup(qEnvironmentVariable("DUNG_OFFICE_WARMUP_TEST_DIR"));
        }
        QSettings().sync();
        // This isolated health probe owns only synthetic documents. The window
        // and report streams are already destroyed, and settings are flushed.
        // Linux LOK also has a process-global teardown race (observed after
        // every warmup and open-after-stop assertion passed). Match the
        // existing Windows probe exit policy, not the ordinary app lifecycle.
        if(dung::liveDocumentCount()!=0)return 1;
#ifdef Q_OS_WIN
        TerminateProcess(GetCurrentProcess(),static_cast<UINT>(result));
#endif
        std::_Exit(result);
    }

#ifdef Q_OS_WIN
    // The synthetic warmup above is the independent supervisor's probe.
    // Do not create a regular window, single-instance server or recovery
    // session while the shared update lock is held. Exit immediately so the
    // installer is not blocked by a modal dialog in this process.
    const auto transactionRoot=update::recoveryTransactionRoot();
    // Keep shared admission alive until process exit, not just the startup check.
    update::RecoveryAdmission admission(transactionRoot,false);
    const auto gate=admission.acquired()?update::checkRecoveryStartupGate(transactionRoot):admission.status();
    if(gate!=update::StartupGate::Allowed){
        qWarning("Dũng Office: update transaction active or lock unavailable.");
        return 6;
    }
#endif

    if(QApplication::arguments().value(1)==QLatin1String("--convert-copy"))
        return runOfficeConversionWorker(QApplication::arguments().mid(2));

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

    // Focused editor screenshots: isolated QA profile, actual engine and fixtures.
    if(qEnvironmentVariableIsSet("DUNG_FOCUSED_UI_ACCEPT_DIR")){
        qputenv("DUNG_NO_ENGINE","1");
        qputenv("DUNG_DISABLE_WARMUP","1");
        QApplication::setOrganizationName(QStringLiteral("DungOfficeQA"));
        QApplication::setApplicationName(QStringLiteral("DungOfficeFocusedUIQA"));
        MainWindow w;
        return w.captureFocusedWorkspace(QApplication::arguments().mid(1),qEnvironmentVariable("DUNG_FOCUSED_UI_ACCEPT_DIR"));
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

        // Only the normal primary application observes an update attempt.
        // A visible, running event loop is weaker than full health acceptance.
        if(!pptPreview)QTimer::singleShot(0,&w,[&w]{
            const auto message=UpdateDialog::observePendingAttempt();
            if(!message.isEmpty())w.statusBar()->showMessage(message,30000);
        });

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

