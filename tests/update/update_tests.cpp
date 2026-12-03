// Kiểm thử lõi cập nhật + một phiên duy nhất. Không dùng mạng. SPDX-License-Identifier: MPL-2.0
#include "SingleInstance.h"
#include "UpdateCore.h"
#include "RecoveryHealthProbe.h"
#include "RecoverySetupExecution.h"
#include "RecoverySupervisor.h"
#include "RecoveryStartupGate.h"
#include "RecoveryHelperStage.h"
#include "RecoveryResultReport.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* name, const QString& detail = QString()) {
    if (ok) { ++g_pass; std::printf("[ĐẠT]  %s\n", name); }
    else { ++g_fail; std::printf("[LỖI]  %s\n", name); if (!detail.isEmpty()) std::printf("       %s\n", qPrintable(detail)); }
    std::fflush(stdout);
}

static QByteArray hexOf(const QByteArray& d) { return QCryptographicHash::hash(d, QCryptographicHash::Sha256).toHex(); }

static void testVersions() {
    using namespace update;
    auto newer = [](const char* a, const char* b) { return isNewer(QString::fromLatin1(a), QString::fromLatin1(b)); };
    check(newer("0.1.0", "0.2.0"), "0.2.0 mới hơn 0.1.0");
    check(newer("0.9.0", "0.10.0"), "so sánh theo số: 0.10.0 mới hơn 0.9.0 (không theo chuỗi)");
    check(!newer("1.0.0", "v1.0.0"), "v1.0.0 bằng 1.0.0, không phải bản mới");
    check(!newer("1.0.0", "1.0"), "1.0 bằng 1.0.0");
    check(!newer("1.0.0", "0.9.9"), "bản cũ hơn không được coi là mới");
    check(!newer("1.0.0", "1.0.0-beta.1"), "bản thử nghiệm nhỏ hơn bản chính thức cùng số");
    check(newer("1.0.0-beta.1", "1.0.0"), "bản chính thức mới hơn bản thử nghiệm của nó");
    check(newer("1.0.0-beta.2", "1.0.0-beta.10"), "beta.10 mới hơn beta.2 (so sánh số trong hậu tố)");
    check(newer("1.0.0-alpha", "1.0.0-beta"), "alpha < beta");
    check(newer("1.0.0", "1.0.1+build7"), "bỏ phần +build khi so sánh");
    QString err;
    check(!isNewer(QStringLiteral("1.0.0"), QStringLiteral("abc"), &err) && !err.isEmpty(), "phiên bản sai định dạng -> không kết luận 'mới' và có lý do", err);
    check(!isNewer(QStringLiteral("1.0.0"), QString(), &err) && !err.isEmpty(), "phiên bản rỗng bị từ chối");
    check(!parseVersion(QStringLiteral("1.2.x")).valid, "1.2.x không hợp lệ");
    check(!parseVersion(QStringLiteral("1..2")).valid, "1..2 không hợp lệ");
    check(!parseVersion(QStringLiteral("1.2.3-")).valid, "hậu tố rỗng không hợp lệ");
    check(!parseVersion(QStringLiteral("1.2.3.4.5")).valid, "quá nhiều thành phần bị từ chối");
    check(!parseVersion(QStringLiteral("99999999999.0")).valid, "số quá lớn bị từ chối");
}

static void testUrls() {
    using update::isTrustedUrl;
    check(isTrustedUrl(QUrl(QStringLiteral("https://github.com/dungmao2023-art/DUngoff/releases/download/v1/a.exe"))), "github.com https tin cậy");
    check(isTrustedUrl(QUrl(QStringLiteral("https://objects.githubusercontent.com/x"))), "objects.githubusercontent.com tin cậy");
    check(isTrustedUrl(QUrl(QStringLiteral("https://api.github.com/repos/a/b"))), "api.github.com tin cậy");
    check(!isTrustedUrl(QUrl(QStringLiteral("http://github.com/x"))), "http (không mã hoá) bị từ chối");
    check(!isTrustedUrl(QUrl(QStringLiteral("https://evilgithub.com/x"))), "evilgithub.com bị từ chối");
    check(!isTrustedUrl(QUrl(QStringLiteral("https://github.com.evil.com/x"))), "github.com.evil.com bị từ chối");
    check(!isTrustedUrl(QUrl(QStringLiteral("https://github.com@evil.com/x"))), "user@host lừa đảo bị từ chối");
    check(!isTrustedUrl(QUrl(QStringLiteral("https://user:pw@github.com/x"))), "URL có thông tin đăng nhập bị từ chối");
    check(!isTrustedUrl(QUrl(QStringLiteral("file:///C:/a.exe"))), "file:// bị từ chối");
    check(!isTrustedUrl(QUrl(QStringLiteral("ftp://github.com/a"))), "ftp bị từ chối");
    check(!isTrustedUrl(QUrl()), "URL rỗng bị từ chối");
}

static QByteArray sampleRelease(const QString& assetsJson, const QString& tag = QStringLiteral("v0.2.0")) {
    return QStringLiteral("{\"tag_name\":\"%1\",\"name\":\"Bản %1\",\"body\":\"Ghi chú <b>x</b>\",\"html_url\":\"https://github.com/dungmao2023-art/DUngoff/releases/tag/%1\","
                          "\"prerelease\":false,\"draft\":false,\"assets\":%2}").arg(tag, assetsJson).toUtf8();
}

static void testRelease() {
    using namespace update;
    const QString good =
        "[{\"name\":\"DungOffice-Setup-0.2.0-x64.exe\",\"browser_download_url\":\"https://github.com/dungmao2023-art/DUngoff/releases/download/v0.2.0/DungOffice-Setup-0.2.0-x64.exe\",\"size\":193000000},"
        "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"https://github.com/dungmao2023-art/DUngoff/releases/download/v0.2.0/SHA256SUMS.txt\",\"size\":120}]";
    Release r = parseRelease(sampleRelease(good));
    check(r.ok && r.version == QLatin1String("0.2.0") && r.assets.size() == 2, "phân tích release hợp lệ");
    check(findInstaller(r).name == QLatin1String("DungOffice-Setup-0.2.0-x64.exe"), "tìm đúng bộ cài x64");
    check(matchesRecoveryRelease(r,"0.2.0"),"accept exact stable recovery release and repository assets");
    check(!matchesRecoveryRelease(r,"0.1.0")&&!matchesRecoveryRelease(r,"0.2"),"reject different version and numeric alias");
    auto foreign=r;
    foreign.assets[0].url=QStringLiteral("https://github.com/other/project/releases/download/v0.2.0/DungOffice-Setup-0.2.0-x64.exe");
    check(!matchesRecoveryRelease(foreign,"0.2.0"),"reject recovery asset from another repository");
    foreign=r;foreign.prerelease=true;
    check(!matchesRecoveryRelease(foreign,"0.2.0"),"reject prerelease as stable recovery package");
    foreign=r;foreign.assets.removeLast();
    check(!matchesRecoveryRelease(foreign,"0.2.0"),"reject missing recovery checksum");
    auto wrong=r;
    wrong.assets[0].name=QStringLiteral("DungOffice-Setup-0.1.0-x64.exe");
    check(findInstaller(wrong).name.isEmpty(),"reject installer with version different from release tag");
    auto mixed=r;
    mixed.assets.prepend(wrong.assets.first());
    check(findInstaller(mixed).name==findInstaller(r).name,"choose exact release installer rather than first executable");
    mixed.assets.append(r.assets.first());
    check(findInstaller(mixed).name.isEmpty(),"reject ambiguous duplicate installer assets");

    check(findChecksumAsset(r, findInstaller(r).name).name == QLatin1String("SHA256SUMS.txt"), "tìm đúng tệp checksum");
    check(r.notes.contains(QLatin1String("<b>")), "ghi chú giữ nguyên chữ (hiển thị dạng văn bản thuần ở giao diện)");

    const QString perFile =
        "[{\"name\":\"DungOffice-Setup-0.2.0-x64.exe\",\"browser_download_url\":\"https://github.com/a/b/x.exe\"},"
        "{\"name\":\"DungOffice-Setup-0.2.0-x64.exe.sha256\",\"browser_download_url\":\"https://github.com/a/b/x.exe.sha256\"}]";
    r = parseRelease(sampleRelease(perFile));
    check(findChecksumAsset(r, QStringLiteral("DungOffice-Setup-0.2.0-x64.exe")).name.endsWith(QLatin1String(".sha256")), "ưu tiên tệp .sha256 riêng của bộ cài");

    const QString evil =
        "[{\"name\":\"DungOffice-Setup-0.2.0-x64.exe\",\"browser_download_url\":\"https://evil.example.com/x.exe\"},"
        "{\"name\":\"../../boot.exe\",\"browser_download_url\":\"https://github.com/a/b/x\"},"
        "{\"name\":\"a\\\\b.exe\",\"browser_download_url\":\"https://github.com/a/b/y\"},"
        "{\"name\":\"plain.exe\",\"browser_download_url\":\"http://github.com/a/b/z\"}]";
    r = parseRelease(sampleRelease(evil));
    check(r.ok && r.assets.isEmpty() && r.rejected.size() == 4, "tệp có URL lạ/tên chứa đường dẫn/http đều bị loại", QString::number(r.assets.size()));
    check(findInstaller(r).name.isEmpty(), "không có bộ cài tin cậy -> không chọn gì");

    check(!parseRelease("not json").ok, "JSON hỏng bị từ chối");
    check(!parseRelease("[]").ok, "JSON không phải đối tượng bị từ chối");
    check(!parseRelease("{\"assets\":[]}").ok, "thiếu tag_name bị từ chối");
    check(!parseRelease(sampleRelease("[]", QStringLiteral("không-phải-số"))).ok, "tag sai định dạng bị từ chối");
    check(parseRelease(sampleRelease("[]")).assets.isEmpty(), "release không có tệp đính kèm vẫn phân tích được");
    r = parseRelease("{\"tag_name\":\"v1.0.0\",\"draft\":true,\"prerelease\":true,\"assets\":[]}");
    check(r.ok && r.draft && r.prerelease, "nhận biết bản nháp và bản thử nghiệm");
}

static void testChecksums() {
    using namespace update;
    const QByteArray h1 = hexOf("a"), h2 = hexOf("b");
    const QString txt = QString::fromLatin1(h1 + "  DungOffice-Setup-0.2.0-x64.exe\r\n# ghi chú\r\n\r\n" + h2.toUpper() + " *Other.zip\r\nrác không phải mã\r\n"
                                           "1234  tooshort.bin\r\n");
    auto m = parseChecksums(txt);
    check(m.size() == 2 && m.value(QStringLiteral("dungoffice-setup-0.2.0-x64.exe")) == QString::fromLatin1(h1), "đọc định dạng sha256sum, bỏ dòng rác/mã ngắn");
    check(m.value(QStringLiteral("other.zip")) == QString::fromLatin1(h2), "mã chữ hoa được chuẩn hoá, dấu * (nhị phân) được chấp nhận");
    QString err;
    check(expectedHash(txt, QStringLiteral("DungOffice-Setup-0.2.0-x64.exe"), &err) == QString::fromLatin1(h1), "lấy đúng mã cho bộ cài (không phân biệt hoa/thường tên)");
    check(expectedHash(txt, QStringLiteral("khong-co.exe"), &err).isEmpty() && !err.isEmpty(), "tên không có trong checksum -> từ chối", err);
    const QString conflict = QString::fromLatin1(h1 + "  a.exe\n" + h2 + "  a.exe\n");
    err.clear();
    check(expectedHash(conflict, QStringLiteral("a.exe"), &err).isEmpty() && !err.isEmpty(), "hai mã khác nhau cho cùng một tên -> từ chối", err);
    check(expectedHash(QString::fromLatin1(h1 + "\n"), QStringLiteral("whatever.exe"), &err) == QString::fromLatin1(h1), "tệp .sha256 chỉ có một mã không kèm tên được chấp nhận");
    check(expectedHash(QString::fromLatin1(h1 + "\n"),QStringLiteral("whatever.exe"),&err,false).isEmpty(),
          "aggregate checksum without an explicit filename is rejected");
    check(expectedHash(txt,QStringLiteral("DungOffice-Setup-0.2.0-x64.exe"),&err,false)==QString::fromLatin1(h1),
          "aggregate checksum with matching filename is accepted");
    check(expectedHash(conflict,QStringLiteral("a.exe"),&err,false).isEmpty(),
          "aggregate checksum conflict stays rejected");
    check(expectedHash(QString::fromLatin1(h1 + "\n" + h2 + "\n"), QStringLiteral("whatever.exe"), &err).isEmpty(), "hai mã không kèm tên -> từ chối (mơ hồ)");
    check(expectedHash(QString(), QStringLiteral("a.exe"), &err).isEmpty(), "tệp checksum rỗng -> từ chối");
}

static void testVerify() {
    QTemporaryDir td;
    const QString path = td.path() + QStringLiteral("/setup.exe");
    const QByteArray data(300000, 'x');
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
    f.close();
    QString err;
    check(update::verifyFile(path, QString::fromLatin1(hexOf(data)), &err), "SHA-256 khớp -> chấp nhận");
    check(update::verifyFile(path, QString::fromLatin1(hexOf(data).toUpper()), &err), "mã chữ hoa vẫn khớp");
    err.clear();
    check(!update::verifyFile(path, QString::fromLatin1(hexOf("khác")), &err) && err.contains(QStringLiteral("KHÔNG khớp")), "SHA-256 sai -> từ chối", err);
    check(!update::verifyFile(path, QString(), &err), "mã rỗng -> từ chối");
    check(!update::verifyFile(path, QStringLiteral("abc"), &err), "mã sai độ dài -> từ chối");
    check(!update::verifyFile(path, QString(64, QLatin1Char('z')), &err), "mã không phải hex -> từ chối");
    check(!update::verifyFile(td.path() + QStringLiteral("/khong-co.exe"), QString::fromLatin1(hexOf(data)), &err), "thiếu tệp -> từ chối");
    // Một byte bị đổi
    QFile g(path);
    g.open(QIODevice::ReadWrite);
    g.seek(1000);
    g.write("Y");
    g.close();
    check(!update::verifyFile(path, QString::fromLatin1(hexOf(data)), &err), "tệp bị sửa 1 byte -> từ chối");
}

static void testParseMessage() {
    QTemporaryDir td;
    const QString real = td.path() + QStringLiteral("/Tài liệu có dấu.docx");
    QFile f(real);
    f.open(QIODevice::WriteOnly);
    f.write("x");
    f.close();
    bool raise = false;
    QStringList got = SingleInstance::parseMessage(SingleInstance::buildMessage({real}), &raise);
    check(raise && got.size() == 1 && got[0] == QFileInfo(real).absoluteFilePath(), "thông điệp hợp lệ giữ tệp thật (tên tiếng Việt)");
    got = SingleInstance::parseMessage(SingleInstance::buildMessage({real, td.path(), td.path() + QStringLiteral("/khong-co.docx"), QStringLiteral("tuong-doi.docx")}), &raise);
    check(raise && got.size() == 1, "thư mục, tệp không tồn tại, đường dẫn tương đối đều bị bỏ", QString::number(got.size()));
    got = SingleInstance::parseMessage(SingleInstance::buildMessage({}), &raise);
    check(raise && got.isEmpty(), "thông điệp không có tệp vẫn là yêu cầu đưa cửa sổ lên");
    got = SingleInstance::parseMessage("rác", &raise);
    check(!raise && got.isEmpty(), "thông điệp không phải JSON bị bỏ");
    got = SingleInstance::parseMessage("{\"v\":2,\"files\":[]}", &raise);
    check(!raise && got.isEmpty(), "phiên bản giao thức lạ bị bỏ");
    got = SingleInstance::parseMessage(QByteArray(2 * 1024 * 1024, 'a'), &raise);
    check(!raise && got.isEmpty(), "thông điệp quá lớn bị bỏ");
    QStringList many;
    for (int i = 0; i < 80; ++i) many << real;
    got = SingleInstance::parseMessage(SingleInstance::buildMessage(many), &raise);
    check(got.size() == 50, "tối đa 50 tệp một lần", QString::number(got.size()));
}

// Kiểm thử đa tiến trình: chính tiến trình này chạy lại với --send để đóng vai "lần nhấp đúp thứ hai".
static void testSingleInstance(const QString& self) {
    const QString key = QStringLiteral("DungOffice-test-%1").arg(QCoreApplication::applicationPid());
    QTemporaryDir td;
    const QString real = td.path() + QStringLiteral("/Hồ sơ.xlsx");
    QFile f(real);
    f.open(QIODevice::WriteOnly);
    f.write("x");
    f.close();

    {   // Không có phiên nào -> tiến trình mới phải tự chạy (trả false)
        SingleInstance lone(key);
        check(!lone.sendToRunning({real}, 300), "không có phiên đang chạy -> trả false (tiến trình mới tự chạy)");
    }

    SingleInstance primary(key);
    check(primary.listen(), "phiên chính mở được kênh lắng nghe");
    QStringList received;
    int raised = 0;
    QObject::connect(&primary, &SingleInstance::filesReceived, [&](const QStringList& l) { received += l; });
    QObject::connect(&primary, &SingleInstance::raiseRequested, [&] { ++raised; });

    auto runChild = [&](const QStringList& files) {
        QProcess p;
        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(&p, &QProcess::finished, &loop, &QEventLoop::quit);
        p.start(self, QStringList{QStringLiteral("--send"), key} + files);
        timeout.start(15000);
        loop.exec();
        if (p.state() != QProcess::NotRunning) { p.kill(); p.waitForFinished(); return -99; }
        return p.exitCode();
    };

    int code = runChild({real});
    check(code == 0, "tiến trình thứ hai gửi tệp tới phiên chính và nhận xác nhận (mã thoát 0)", QString::number(code));
    check(received.size() == 1 && received[0] == QFileInfo(real).absoluteFilePath(), "phiên chính nhận đúng đường dẫn tệp tiếng Việt");
    check(raised == 1, "phiên chính được yêu cầu đưa cửa sổ lên");

    received.clear();
    code = runChild({});
    check(code == 0 && received.isEmpty() && raised == 2, "chạy lại không kèm tệp chỉ đưa cửa sổ lên");

    received.clear();
    code = runChild({td.path() + QStringLiteral("/khong-ton-tai.xlsx"), real});
    check(code == 0 && received.size() == 1, "tệp không tồn tại bị lọc, tệp thật vẫn được mở");
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();  // Unicode đúng trên Windows (argv là bảng mã ANSI)
    if (args.size() >= 3 && args[1] == QLatin1String("--send")) {
        SingleInstance s(args[2]);
        return s.sendToRunning(args.mid(3), 5000) ? 0 : 3;
    }
#ifdef Q_OS_WIN
    // Only used by the synthetic broken-upgrade fixture. The test executable
    // is never distributed as an application.
    if(qEnvironmentVariableIsSet("DUNG_OFFICE_WARMUP_TEST_DIR")&&
       QFileInfo(app.applicationFilePath()).fileName().compare(
         QStringLiteral("DungOffice.exe"),Qt::CaseInsensitive)==0)return 42;
    // Actual Windows rollback with a CI-built failing upgrade fixture and
    // the current run's full installer as the known-good previous version.
    // Never exposed by the production updater or included in its payload.
    if(args.size()==9&&args.at(1)==QStringLiteral("--installed-rollback-smoke")){
        if(qEnvironmentVariable("GITHUB_ACTIONS")!=QStringLiteral("true"))return 2;
        QCoreApplication::setOrganizationName(QStringLiteral("DungOffice"));
        QCoreApplication::setApplicationName(QStringLiteral("DungOffice"));
        update::SupervisorRequest r;
        r.installRoot=args.at(2);r.previous=args.at(3);r.target=args.at(4);
        r.previousHash=args.at(5);r.targetHash=args.at(6);
        const auto previousSource=args.at(7),targetSource=args.at(8);
        if(!update::recoveryInstalledIdentity(r.installRoot,r.previous,nullptr)||
           !update::isNewer(r.previous,r.target)||
           !update::verifyFile(previousSource,r.previousHash,nullptr)||
           !update::verifyFile(targetSource,r.targetHash,nullptr))return 11;
        r.transactionRoot=update::recoveryTransactionRoot();
        if(r.transactionRoot.isEmpty()||!QDir().mkpath(r.transactionRoot)||
           !update::safeRecoveryGateRoot(r.transactionRoot))return 12;
        QTemporaryDir txn(QDir(r.transactionRoot).filePath(QStringLiteral("rollback-qa-XXXXXX")));
        if(!txn.isValid())return 13;
        r.transactionDir=txn.path();txn.setAutoRemove(false);
        const QDir dir(r.transactionDir);
        r.previousInstaller=dir.filePath(QStringLiteral("DungOffice-Setup-")+r.previous+QStringLiteral("-x64.exe"));
        r.targetInstaller=dir.filePath(QStringLiteral("DungOffice-Setup-")+r.target+QStringLiteral("-x64.exe"));
        if(!QFile::copy(previousSource,r.previousInstaller)||!QFile::copy(targetSource,r.targetInstaller))return 14;
        r.authorized=true;
        std::printf("RECOVERY_QA_TRANSACTION %s\n",qPrintable(r.transactionDir));
        std::fflush(stdout);
        const auto result=update::superviseRecovery(r);
        if(result!=update::SupervisorResult::Restored){
            std::printf("FAIL rollback result %d\n",static_cast<int>(result));return 15;
        }
        if(!update::recoveryInstalledIdentity(r.installRoot,r.previous,nullptr)||
           !QFileInfo::exists(dir.filePath("install.claim"))||
           !QFileInfo::exists(dir.filePath("rollback.claim")))return 16;
        QFile report(dir.filePath("result.json"));
        if(!report.open(QIODevice::ReadOnly)||
           QJsonDocument::fromJson(report.readAll()).object().value("result").toString()!="restored")return 17;
        if(update::superviseRecovery(r)!=update::SupervisorResult::Refused)return 18;
        std::puts("PASS failed target health restored actual full previous installer; second attempt refused");
        return 0;
    }
    // CI-only installed-app test. This test executable is never shipped.
    // Exercise the real setup adapter using this CI run's full installer,
    // not an arbitrary release or a synthetic executable.
    if(args.size()==7&&args.at(1)==QStringLiteral("--installed-repair-smoke")){
        if(qEnvironmentVariable("GITHUB_ACTIONS")!=QStringLiteral("true"))return 2;
        QCoreApplication::setOrganizationName(QStringLiteral("DungOffice"));
        QCoreApplication::setApplicationName(QStringLiteral("DungOffice"));
        const auto setup=args.at(2),installed=args.at(3),version=args.at(4),
                   hash=args.at(5),report=args.at(6);
        if(!update::recoveryInstalledIdentity(installed,version,nullptr)||
           !update::ordinaryRecoveryPath(report,true)||
           !update::ordinaryRecoveryPath(setup,false)||
           !update::verifyFile(setup,hash,nullptr))return 3;
        const auto root=update::recoveryTransactionRoot();
        if(root.isEmpty()||!QDir().mkpath(root)||!update::safeRecoveryGateRoot(root))return 4;
        QLockFile lock(update::recoveryLockPath(root));
        lock.setStaleLockTime(0);
        if(!lock.tryLock(0))return 5;
        update::RecoveryAdmission admission(root,true);
        if(!admission.acquired()||!update::recoveryOfficeStopped())return 5;
        QProcess blocked;
        auto env=QProcessEnvironment::systemEnvironment();
        for(const auto& key:env.keys())
            if(key.toUpper().startsWith(QStringLiteral("DUNG_")))env.remove(key);
        blocked.setProcessEnvironment(env);
        blocked.setWorkingDirectory(installed);
        blocked.start(QDir(installed).filePath(QStringLiteral("DungOffice.exe")),QStringList{});
        if(!blocked.waitForStarted(10000))return 6;
        if(!blocked.waitForFinished(30000)){
            // Only the child just launched by this CI test, without documents.
            blocked.kill();blocked.waitForFinished(5000);return 7;
        }
        if(blocked.exitStatus()!=QProcess::NormalExit||blocked.exitCode()!=6)return 8;
        std::puts("PASS installed normal startup blocked by transaction lock");
        const auto result=update::runRecoverySetup(setup,version,hash,installed,report);
        std::printf("REAL_SETUP_EXIT %d\n",result.exitCode);
        if(result.outcome!=update::InstallOutcome::Completed)return 9;
        const auto health=update::probeRecoveryHealth(installed,report,version,true);
        if(health.outcome!=update::StartupOutcome::Healthy){
            std::printf("FAIL installed health: %s\n",qPrintable(health.detail));return 10;
        }
        std::puts("PASS installed same-version repair via Windows adapter and four-tool health");
        return 0;
    }
#endif
    testVersions();
    {
        using R=update::RecordedRecovery;
        auto journal=[](const QString& result,const QString& target=QStringLiteral("1.2.4")){
            return QJsonDocument(QJsonObject{{"previous","1.2.3"},{"target",target},{"result",result}}).toJson();
        };
        auto read=[&](const QByteArray& data,const QString& running){
            return update::parseRecordedRecovery(data,"1.2.3","1.2.4",running);
        };
        check(read(journal("updated"),"1.2.4")==R::Updated,"Journal recognizes completed target");
        check(read(journal("restored"),"1.2.3")==R::Restored,"Journal recognizes restored previous version");
        check(read(journal("updated"),"1.2.3")==R::Inconsistent,"Journal cannot claim target success on old version");
        check(read(journal("restored"),"1.2.4")==R::Inconsistent,"Journal cannot claim restoration on target version");
        check(read(journal("updated","1.2.5"),"1.2.4")==R::Inconsistent,"Journal must match exact transaction versions");
        check(read(journal("installing"),"1.2.3")==R::InProgress&&read(journal("restoring"),"1.2.3")==R::InProgress,"Do not report an in-progress transaction as complete");
        check(read(journal("manual-review"),"1.2.3")==R::ManualReview&&read(journal("restore-unconfirmed"),"1.2.3")==R::ManualReview,"Report unresolved recovery explicitly");
        check(read("broken json","1.2.3")==R::Unavailable&&read(QByteArray(65537,'a'),"1.2.3")==R::Unavailable,"Reject malformed or oversized journal");
        QTemporaryDir temp;
        check(update::recordedRecovery(temp.path(),"../result","1.2.3","1.2.4","1.2.3")==R::Unavailable,
              "Reject traversal in recorded transaction ID");
        const QDir root(temp.path());
        const QString id="txn-abc123";
        const auto txn=root.filePath(id);
        check(root.mkpath(id),"Create interrupted recovery fixture");
        auto put=[&](const QString& name,const QByteArray& data){
            QFile f(QDir(txn).filePath(name));
            return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(data)==data.size();
        };
        auto recorded=[&]{return update::recordedRecovery(temp.path(),id,"1.2.3","1.2.4","1.2.3");};
        check(recorded()==R::Unavailable,"Staged transaction without claim is not a failed install");
        check(put("install.claim","attempted")&&recorded()==R::ManualReview,
              "Durable claim without journal requires inspection");
        check(put("result.json",journal("installing"))&&recorded()==R::ManualReview,
              "Abandoned installing journal is not an active transaction");
        {
            QLockFile lock(update::recoveryLockPath(temp.path()));
            lock.setStaleLockTime(0);
            check(lock.tryLock(0)&&recorded()==R::InProgress,
                  "Active transaction lock preserves in-progress state");
        }
        check(put("result.json",journal("restored"))&&recorded()==R::Restored,
              "Completed restored journal remains visible after lock release");
        check(put("result.json","invalid")&&recorded()==R::ManualReview,
              "Damaged journal with durable claim requires inspection");
    }

    {
        QTemporaryDir fixture;
        QDir root(fixture.path());
        check(fixture.isValid()&&root.mkpath("installed/update-helper/tls"),"Create isolated helper staging fixture");
        const auto installed=root.filePath("installed"),transactions=root.filePath("transactions");
        const QDir appDir(installed);
        auto write=[](const QString& path,const QByteArray& data){
            QFile f(path);return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(data)==data.size();
        };
        const QByteArray dummy="fixture binary, not executable";
        const auto digest=hexOf(dummy);
        const QJsonObject identity{{QStringLiteral("schema"),1},
            {QStringLiteral("recovery_probe_protocol"),1},
            {QStringLiteral("application_version"),QStringLiteral("1.2.3")},
            {QStringLiteral("application_sha256"),QString::fromLatin1(digest)}};
        bool ok=write(appDir.filePath("DungOffice.exe"),dummy)&&
            write(appDir.filePath("BUILD-INFO.json"),QByteArray::fromHex("efbbbf")+QJsonDocument(identity).toJson());
        QByteArray inventory=QByteArray::fromHex("efbbbf");
        for(const auto& name:{QStringLiteral("DungOfficeUpdateHelper.exe"),
            QStringLiteral("Qt6Core.dll"),QStringLiteral("Qt6Network.dll"),
            QStringLiteral("tls/qschannelbackend.dll")}){
            ok=ok&&write(appDir.filePath("update-helper/"+name),dummy);
            auto path=QStringLiteral("update-helper/")+name;
            path.replace(QLatin1Char('/'),QLatin1Char('\\'));
            inventory+=digest+"  "+path.toUtf8()+"\r\n";
        }
        const auto list=appDir.filePath("PROGRAM-FILES.sha256");
        check(ok&&write(list,inventory),"Create BOM and Windows separator helper manifest");
        const auto staged=update::stageRecoveryHelper(installed,"1.2.3",transactions);
        check(staged.error.isEmpty()&&!staged.executable.isEmpty()&&
              update::verifyFile(staged.executable,QString::fromLatin1(digest),nullptr),
              "Stage verified helper independently without executing fixture");
        check(!update::stageRecoveryHelper(installed,"1.2.4",transactions).error.isEmpty(),
              "Reject staging with wrong installed version");
        check(write(appDir.filePath("update-helper/Qt6Core.dll"),"tampered")&&
              !update::stageRecoveryHelper(installed,"1.2.3",transactions).error.isEmpty(),
              "Reject staging corrupted helper DLL");
        check(write(appDir.filePath("update-helper/Qt6Core.dll"),dummy)&&
              write(list,inventory+digest+"  update-helper/../escape.dll\n")&&
              !update::stageRecoveryHelper(installed,"1.2.3",transactions).error.isEmpty(),
              "Reject traversal in helper inventory");
        check(write(list,inventory+digest+"  update-helper/qt6core.dll\n")&&
              !update::stageRecoveryHelper(installed,"1.2.3",transactions).error.isEmpty(),
              "Reject duplicate case-insensitive helper inventory entry");
    }

    {
        using update::StartupGate;
        QTemporaryDir dir;
        const QDir root(dir.path());
        const auto missing=root.filePath("transactions");
        check(dir.isValid()&&update::checkRecoveryStartupGate(missing)==StartupGate::Allowed,
              "Legacy install without transaction directory may start");
        check(root.mkpath("transactions")&&update::checkRecoveryStartupGate(missing)==StartupGate::Allowed,
              "No active transaction permits startup");
        {
            QLockFile active(update::recoveryLockPath(missing));
            active.setStaleLockTime(0);
            check(active.tryLock(0),"Acquire shared update transaction lock");
            check(update::checkRecoveryStartupGate(missing)==StartupGate::Updating,
                  "Active supervisor blocks normal startup");
        }
        check(update::checkRecoveryStartupGate(missing)==StartupGate::Allowed,
              "Release lock permits startup");
        QFile notDirectory(root.filePath("ordinary-file"));
        check(notDirectory.open(QIODevice::WriteOnly),"Create invalid gate root fixture");
        notDirectory.close();
        check(update::checkRecoveryStartupGate(notDirectory.fileName())==StartupGate::Unavailable,
              "Reject non-directory gate root");
        check(update::checkRecoveryStartupGate(QString())==StartupGate::Unavailable,
              "Reject unknown gate root");
#ifdef Q_OS_WIN
        {
            update::RecoveryAdmission first(missing,false);
            update::RecoveryAdmission second(missing,false);
            check(first.acquired()&&second.acquired(),
                  "Ordinary Office instances can share admission for command forwarding");
            update::RecoveryAdmission exclusive(missing,true);
            check(!exclusive.acquired()&&exclusive.status()==StartupGate::Updating,
                  "Updater cannot enter while any Office lifetime admission is held");
        }
        {
            update::RecoveryAdmission exclusive(missing,true);
            check(exclusive.acquired(),"Updater acquires exclusive admission after Office closes");
            update::RecoveryAdmission ordinary(missing,false);
            update::RecoveryAdmission otherUpdater(missing,true);
            check(!ordinary.acquired()&&!otherUpdater.acquired(),
                  "Exclusive updater admission denies new Office and other updater processes");
        }
        {
            update::RecoveryAdmission ordinary(missing,false);
            check(ordinary.acquired(),"Office admission available after updater exits");
        }
#endif

    }

    {
        QTemporaryDir fixture;
        QDir root(fixture.path());
        check(fixture.isValid()&&root.mkpath("updates/transaction")&&root.mkpath("installed"),
              "Create isolated supervisor transaction fixture");
        update::SupervisorRequest req;
        req.previous="1.0.0";req.target="2.0.0";
        req.installRoot=root.filePath("installed");
        req.transactionRoot=root.filePath("updates");
        req.transactionDir=root.filePath("updates/transaction");
        req.previousInstaller=QDir(req.transactionDir).filePath("DungOffice-Setup-1.0.0-x64.exe");
        req.targetInstaller=QDir(req.transactionDir).filePath("DungOffice-Setup-2.0.0-x64.exe");
        auto write=[](const QString& path,const QByteArray& data){
            QFile f(path);return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(data)==data.size();
        };
        const QByteArray previous="synthetic previous package; never execute",target="synthetic target package; never execute";
        req.previousHash=QString::fromLatin1(hexOf(previous));req.targetHash=QString::fromLatin1(hexOf(target));
        check(write(req.previousInstaller,previous)&&write(req.targetInstaller,target),"Create synthetic packages");
        check(!update::recoveryRequestValid(req),"Supervisor rejects missing consent");
        req.authorized=true;
        check(update::recoveryRequestValid(req),"Supervisor validates exact package identities and isolated paths");
        auto invalid=req;invalid.target=invalid.previous;
        check(!update::recoveryRequestValid(invalid),"Supervisor rejects same-version recovery transaction");
        invalid=req;invalid.previousHash=req.targetHash;
        check(!update::recoveryRequestValid(invalid),"Supervisor rejects mismatched package digest");
        invalid=req;invalid.transactionRoot=req.installRoot;
        check(!update::recoveryRequestValid(invalid),"Supervisor rejects install tree as transaction root");
        invalid=req;invalid.previousInstaller=req.targetInstaller;
        check(!update::recoveryRequestValid(invalid),"Supervisor rejects wrong installer name");
        check(update::superviseRecovery(req)==update::SupervisorResult::Refused,
              "Supervisor refuses synthetic installation without installed identity; never launches fixture");
        check(!QFileInfo::exists(QDir(req.transactionDir).filePath("install.claim")),
              "Refusal does not mark installation attempted");
#ifdef Q_OS_WIN
        check(update::writeRecoveryMarker(req.transactionDir,"rollback.claim"),"Persist one-shot Windows rollback claim");
        check(!update::writeRecoveryMarker(req.transactionDir,"rollback.claim"),"Reject duplicate persistent claim");
        check(write(QDir(req.transactionDir).filePath("install.claim"),"")&&
              !update::writeRecoveryMarker(req.transactionDir,"install.claim"),"Empty marker still consumes install claim");
#endif
        check(update::publishRecoveryResult(req,"fixture-result","no execution"),"Write atomic transaction result");
        QFile report(QDir(req.transactionDir).filePath("result.json"));
        check(report.open(QIODevice::ReadOnly)&&QJsonDocument::fromJson(report.readAll()).object()
              .value("result").toString()=="fixture-result","Read published transaction result");
    }

    {
        using update::classifyRecoverySetupExit;
        using I=update::InstallOutcome;
        check(classifyRecoverySetupExit(0).outcome==I::Completed,"Setup exit 0 completed");
        check(classifyRecoverySetupExit(4).outcome==I::Failed,"Only fatal installation error authorizes recovery consideration");
        check(classifyRecoverySetupExit(2).outcome==I::Cancelled&&classifyRecoverySetupExit(5).outcome==I::Cancelled,"Setup cancellations are not fatal failures");
        check(classifyRecoverySetupExit(8).restartRequired&&classifyRecoverySetupExit(3010).restartRequired,"Setup restart required blocks automatic recovery");
        bool safe=true;
        for(int code:{-1,1,3,6,7,9,12345})
            safe=safe&&classifyRecoverySetupExit(code).outcome==I::Pending;
        check(safe,"Unknown or pre-installation failures never authorize recovery");
        QTemporaryDir temp;
        check(update::runRecoverySetup(temp.filePath("invalid.exe"),"1.2.3","",temp.path(),temp.path()).outcome==I::Pending,
              "Reject unknown installer without starting a process");
    }

    {
        using update::validRecoveryHealthReport;
        const std::string version="APP_VERSION 1.2.3\n";
        const std::string engine="ENGINE_START_MS 125\n";
        const std::string word="PASS Word first_ms=14 repeat_ms=2 no_hidden_documents=1\n";
        const std::string excel="PASS Excel first_ms=12 repeat_ms=0 no_hidden_documents=1\n";
        const std::string ppt="PASS PowerPoint first_ms=99 repeat_ms=7 no_hidden_documents=1\n";
        const std::string pdf="PASS PDF first_ms=42 repeat_ms=3 no_hidden_documents=1\n";
        const auto good=version+engine+word+excel+ppt+pdf;
        check(validRecoveryHealthReport(good,"1.2.3",true),"Recovery health exact version and four successful tools");
        check(!validRecoveryHealthReport(good,"1.2.4",true),"Recovery health rejects wrong version");
        check(!validRecoveryHealthReport(engine+word+excel+ppt+pdf,"1.2.3",true),"New version report must contain version");
        check(validRecoveryHealthReport(engine+word+excel+ppt+pdf,"1.2.3",false),"Explicit legacy report allowance");
        check(!validRecoveryHealthReport(good+pdf,"1.2.3",true),"Reject duplicate tool result");
        check(!validRecoveryHealthReport(version+engine+word+excel+ppt,"1.2.3",true),"Reject missing PDF result");
        check(!validRecoveryHealthReport(good+"FAIL PDF\n","1.2.3",true),"Reject failure even with four PASS lines");
        check(!validRecoveryHealthReport(version+engine+word+excel+ppt+"PASS PDF first_ms=0 repeat_ms=0 no_hidden_documents=0\n","1.2.3",true),"Reject unexpected open documents");
        check(!validRecoveryHealthReport(version+engine+word+excel+ppt+"PASS PDF first_ms=-1 repeat_ms=0 no_hidden_documents=1\n","1.2.3",true),"Reject invalid timing");
        check(!validRecoveryHealthReport(version+engine+word+excel+ppt+"PASS PDF first_ms=0 repeat_ms=0 no_hidden_documents=1 extra\n","1.2.3",true),"Reject unexpected report fields");
        check(!validRecoveryHealthReport(std::string(65537,'a'),"1.2.3",true),"Reject oversized health report");
        std::string crlf;for(char c:good){if(c=='\n')crlf+='\r';crlf+=c;}
        check(validRecoveryHealthReport(crlf,"1.2.3",true),"Accept Windows CRLF report");
        QTemporaryDir dir;
        const QDir root(dir.path());
        const auto exe=root.filePath("DungOffice.exe");
        const auto manifest=root.filePath("BUILD-INFO.json");
        auto write=[](const QString& path,const QByteArray& data){
            QFile f(path);return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(data)==data.size();
        };
        const auto hash=QString::fromLatin1(hexOf("synthetic exe, never executed"));
        const QJsonObject obj{{QStringLiteral("schema"),1},
            {QStringLiteral("recovery_probe_protocol"),1},
            {QStringLiteral("application_version"),QStringLiteral("1.2.3")},
            {QStringLiteral("application_sha256"),hash}};
        check(dir.isValid()&&write(exe,"synthetic exe, never executed")&&
              write(manifest,QJsonDocument(obj).toJson()),"Create isolated installed identity fixture");
        QString actual;
        check(update::recoveryInstalledIdentity(dir.path(),"1.2.3",&actual)&&actual==hash,"Installed identity matches version and executable SHA");
        check(!update::recoveryInstalledIdentity(dir.path(),"1.2.4",nullptr),"Installed identity rejects incorrect version");
        auto legacy=obj;
        legacy.remove(QStringLiteral("recovery_probe_protocol"));
        check(write(manifest,QJsonDocument(legacy).toJson())&&
              update::recoveryInstalledIdentity(dir.path(),"1.2.3",nullptr)&&
              update::inspectRecoveryInstalledIdentity(dir.path(),"1.2.3",nullptr,true)==update::InstalledIdentity::Unconfirmed,
              "Older package identity valid but cannot authorize isolated recovery probe");
        check(update::probeRecoveryHealth(dir.path(),dir.path(),"1.2.3").outcome==update::StartupOutcome::Indeterminate,
              "Unknown probe protocol never launches ordinary application");
        check(write(manifest,QJsonDocument(obj).toJson()),"Restore supported protocol fixture");
        check(write(exe,"changed")&&!update::recoveryInstalledIdentity(dir.path(),"1.2.3",nullptr),"Installed identity rejects changed executable");
        using Identity=update::InstalledIdentity;
        check(update::inspectRecoveryInstalledIdentity(dir.path(),"1.2.3")==Identity::Broken,
              "Readable executable hash mismatch is definite broken identity");
#ifdef Q_OS_WIN
        check(update::probeRecoveryHealth(dir.path(),dir.path(),"1.2.3").outcome==update::StartupOutcome::Failed,
              "Broken installed identity is failed health; invalid executable never launched");
#else
        check(update::probeRecoveryHealth(dir.path(),dir.path(),"1.2.3").outcome==update::StartupOutcome::Indeterminate,
              "Non-Windows health probe cannot authorize recovery");
#endif
        check(write(exe,"synthetic exe, never executed")&&
              update::inspectRecoveryInstalledIdentity(dir.path(),"1.2.4")==Identity::Broken,
              "Readable wrong installed version is definite mismatch");
        check(write(manifest,"malformed")&&
              update::inspectRecoveryInstalledIdentity(dir.path(),"1.2.3")==Identity::Unconfirmed,
              "Malformed metadata is inconclusive, not rollback authorization");
    }
    // Recovery policy tests: this code makes a decision only; no executable
    // is launched. The future external supervisor must supply verified facts.
    {
        using I=update::InstallOutcome;
        using S=update::StartupOutcome;
        using D=update::RecoveryDecision;
        update::RecoveryFacts f;
        f.previous="1.0.0";f.target="2.0.0";f.recoveryVersion="1.0.0";
        f.consent=true;f.recoveryVerified=true;f.allProcessesStopped=true;
        check(update::decideRecovery(f)==D::Wait,"Pending install does not trigger rollback");
        f.install=I::Cancelled;
        check(update::decideRecovery(f)==D::NoAutomaticRecovery,"User cancellation never triggers rollback");
        f.install=I::Completed;f.startup=S::Healthy;
        check(update::decideRecovery(f)==D::Finished,"Healthy startup completes update");
        f.startup=S::Pending;
        check(update::decideRecovery(f)==D::Wait,"Pending startup is not failure");
        f.startup=S::Indeterminate;
        check(update::decideRecovery(f)==D::NoAutomaticRecovery,"Ambiguous startup must not trigger rollback");
        f.startup=S::Failed;
        check(update::decideRecovery(f)==D::RestorePrevious,"Confirmed startup failure permits verified rollback");
        f.install=I::Failed;f.startup=S::NotStarted;
        check(update::decideRecovery(f)==D::RestorePrevious,"Confirmed installer failure permits verified rollback");
        auto unsafe=f;unsafe.consent=false;
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Rollback requires prior consent");
        unsafe=f;unsafe.recoveryVerified=false;
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Unverified rollback package rejected");
        unsafe=f;unsafe.recoveryVersion="0.9.0";
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Rollback only to exact previous release");
        unsafe=f;unsafe.recoveryVersion="1.0";
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Reject aliases for rollback package version");
        unsafe=f;unsafe.allProcessesStopped=false;
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"No rollback over running process");
        unsafe=f;unsafe.rollbackAlreadyAttempted=true;
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Prevent rollback loop");
        unsafe=f;unsafe.target=f.previous;
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Same-version repair is not upgrade rollback");
        unsafe=f;unsafe.target="0.9.0";
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Reject downgrade attempt");
        unsafe=f;unsafe.target="2.0.0-beta";
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Reject prerelease automatic recovery");
        unsafe=f;unsafe.previous="../bad";
        check(update::decideRecovery(unsafe)==D::NoAutomaticRecovery,"Reject invalid release names");
    }
    using Observation=update::AttemptObservation;
    check(update::observeUpdateAttempt("1.0.0","2.0.0","1.0.0")==Observation::OlderThanTarget,
          "old version after update attempt is not success");
    check(update::observeUpdateAttempt("1.0.0","2.0.0","2.0.0")==Observation::TargetReached,
          "observe target version after app startup");
    check(update::observeUpdateAttempt("1.0.0","2.0.0","3.0.0")==Observation::NewerThanTarget,
          "newer installed version is not a rollback");
    check(update::observeUpdateAttempt("2.0.0","2.0.0","2.0.0")==Observation::RepairUnconfirmed,
          "same version launch cannot prove repair succeeded");
    check(update::observeUpdateAttempt("2.0.0","1.0.0","1.0.0")==Observation::Invalid&&
          update::observeUpdateAttempt("1.0.0","bad","1.0.0")==Observation::Invalid,
          "invalid or unauthorized downgrade attempt rejected");
    testUrls();
    testRelease();
    testChecksums();
    testVerify();
    check(!update::parseVersion(QStringLiteral("1.2.3+../../bad")).valid,"reject unsafe build metadata");
    check(!update::safeAssetName(QStringLiteral("CON.exe"))&&!update::safeAssetName(QStringLiteral("a:b.exe")),"reject device name and alternate stream");
    check(update::safeReleaseSegment(QStringLiteral("v1.2.3-beta.1+build7")),"safe version cache segment");
    {
        QTemporaryDir dir; QDir root(dir.path());root.mkpath("1.0.0");root.mkpath("2.0.0");root.mkpath("3.0.0");
        auto write=[&](const QString& name){QFile f(root.filePath(name));return f.open(QIODevice::WriteOnly)&&f.write("fixture")==7;};
        const QString old=QStringLiteral("1.0.0/DungOffice-Setup-1.0.0-x64.exe"),previous=QStringLiteral("2.0.0/DungOffice-Setup-2.0.0-x64.exe"),keep=QStringLiteral("3.0.0/DungOffice-Setup-3.0.0-x64.exe"),document=QStringLiteral("1.0.0/Personal.docx");
        root.mkpath("v3.0.0");root.mkpath("4.0.0");root.mkpath("2.5.0");
        const QString alias=QStringLiteral("v3.0.0/DungOffice-Setup-3.0.0-x64.exe"),
            future=QStringLiteral("4.0.0/DungOffice-Setup-4.0.0-x64.exe"),
            empty=QStringLiteral("2.5.0/DungOffice-Setup-2.5.0-x64.exe");
        QFile emptyFile(root.filePath(empty));
        const bool emptyCreated=emptyFile.open(QIODevice::WriteOnly);
        emptyFile.close();
        check(write(old)&&write(previous)&&write(keep)&&write(document)&&write(alias)&&write(future)&&emptyCreated,
              "create updater cache regression fixture");
        check(update::cleanDownloadCache(dir.path(),QStringLiteral("unknown"))==0&&root.exists(old)&&root.exists(previous)&&root.exists(future),
              "unknown installed version must not delete cached installers");
        check(update::cleanDownloadCache(dir.path(),QStringLiteral("3.0.0"))==2&&!root.exists(old)&&!root.exists(empty)&&
              root.exists(previous)&&root.exists(keep)&&root.exists(alias)&&root.exists(future)&&root.exists(document),
              "cleanup only stale recognized downloads; keep previous usable candidate, equivalent and future versions and unrelated files");
    }
    {
        QTemporaryDir dir;QDir root(dir.path());
        root.mkpath("1.0.0");root.mkpath("2.0.0");root.mkpath("2.5.0");
        const auto old=root.filePath("1.0.0/DungOffice-Setup-1.0.0-x64.exe"),
            verified=root.filePath("2.0.0/DungOffice-Setup-2.0.0-x64.exe"),
            corrupt=root.filePath("2.5.0/DungOffice-Setup-2.5.0-x64.exe");
        auto write=[](const QString& path,const QByteArray& data){
            QFile file(path);return file.open(QIODevice::WriteOnly|QIODevice::Truncate)&&file.write(data)==data.size();
        };
        const auto hash=QString::fromLatin1(hexOf("fixture"));
        check(write(old,"fixture")&&write(verified,"fixture")&&write(corrupt,"fixture"),"create cached installer fixtures");
        check(update::saveInstallerReceipt(old,hash)&&update::saveInstallerReceipt(verified,hash)&&
              update::saveInstallerReceipt(corrupt,hash),"persist valid installer receipts");
        QString found;
        check(update::verifyCachedInstaller(verified,&found)&&found==hash,"recheck cached installer SHA-256");
        check(write(corrupt,"changed")&&!update::verifyCachedInstaller(corrupt,&found)&&found.isEmpty(),
              "reject tampered installer with unchanged receipt");
        root.mkpath("2.8.0");root.mkpath("4.0.0");
        const auto mismatch=root.filePath("2.8.0/DungOffice-Setup-1.0.0-x64.exe"),
            future=root.filePath("4.0.0/DungOffice-Setup-4.0.0-x64.exe");
        check(write(mismatch,"fixture")&&write(future,"fixture")&&update::saveInstallerReceipt(mismatch,hash)&&
              update::saveInstallerReceipt(future,hash),"create mismatched and future rollback fixtures");
        const auto rollback=update::findCachedRollback(dir.path(),"3.0.0");
        check(rollback.version=="2.0.0"&&rollback.path==verified&&rollback.sha256==hash,
              "select verified older installer; skip corrupt, wrong version and future");
        check(update::findCachedRollback(dir.path(),"unknown").path.isEmpty()&&
              update::findCachedRollback(dir.path(),"1.0.0").path.isEmpty(),"no rollback for invalid version or no older installer");
        check(update::cleanDownloadCache(dir.path(),"3.0.0")==2&&
              update::verifyCachedInstaller(verified)&&QFileInfo::exists(mismatch)&&!QFileInfo::exists(corrupt)&&!QFileInfo::exists(old),
              "cleanup preserves actual verified rollback even when newer directory contains wrong installer");

    }
    testParseMessage();
    testSingleInstance(QCoreApplication::applicationFilePath());
    std::printf("\nKẾT QUẢ: %s (đạt %d, lỗi %d)\n", g_fail ? "CÓ LỖI" : "TẤT CẢ ĐẠT", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
