// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "UpdateCore.h"
#include "RecoveryHealthReport.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>

namespace update {
struct RecoveryHealthResult {
    StartupOutcome outcome=StartupOutcome::Indeterminate;
    QString detail;
};
inline bool ordinaryRecoveryPath(const QString& path,bool directory){
    const QFileInfo info(path);
    if(!info.isAbsolute()||!info.exists()||info.isSymLink()||info.isJunction()||
       (directory?!info.isDir():!info.isFile()))return false;
#ifdef Q_OS_WIN
    constexpr auto sensitivity=Qt::CaseInsensitive;
#else
    constexpr auto sensitivity=Qt::CaseSensitive;
#endif
    return QDir::cleanPath(info.absoluteFilePath()).compare(
        QDir::cleanPath(info.canonicalFilePath()),sensitivity)==0;
}
// The build manifest is evidence of the installed version, not an
// authenticity signature. The supervisor must separately authenticate the
// installer against the official release before executing it.
inline bool recoveryInstalledIdentity(const QString& root,const QString& expected,
                                      QString* executableHash){
    if(!ordinaryRecoveryPath(root,true)||!safeReleaseSegment(expected))return false;
    const QDir dir(root);
    const auto path=dir.filePath(QStringLiteral("BUILD-INFO.json"));
    const auto exe=dir.filePath(QStringLiteral("DungOffice.exe"));
    if(!ordinaryRecoveryPath(path,false)||!ordinaryRecoveryPath(exe,false))return false;
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly))return false;
    auto bytes=f.read(65537);
    if(bytes.size()>65536||!f.atEnd())return false;
    if(bytes.startsWith(QByteArray::fromHex("efbbbf")))bytes.remove(0,3);
    QJsonParseError error{};
    const auto json=QJsonDocument::fromJson(bytes,&error);
    if(error.error!=QJsonParseError::NoError||!json.isObject())return false;
    const auto obj=json.object();
    const auto hash=obj.value(QStringLiteral("application_sha256")).toString();
    if(obj.value(QStringLiteral("schema")).toInt()!=1||
       obj.value(QStringLiteral("application_version")).toString()!=expected||
       !verifyFile(exe,hash,nullptr))return false;
    if(executableHash)*executableHash=hash;
    return true;
}
// BLOCKING: only an independent update supervisor may invoke this function.
// Requires a private stable transaction directory, an exclusive update lock,
// a verified install root and no running user Office session. It never
// launches the ordinary user workspace or opens user documents.
inline RecoveryHealthResult probeRecoveryHealth(const QString& installRoot,
    const QString& transactionDir,const QString& expectedVersion,
    bool requireReportVersion=true){
#ifndef Q_OS_WIN
    Q_UNUSED(installRoot);Q_UNUSED(transactionDir);Q_UNUSED(expectedVersion);
    Q_UNUSED(requireReportVersion);
    return {StartupOutcome::Indeterminate,QStringLiteral("Windows probe required")};
#else
    QString beforeHash;
    if(!ordinaryRecoveryPath(transactionDir,true)||
       !recoveryInstalledIdentity(installRoot,expectedVersion,&beforeHash))
        return {StartupOutcome::Indeterminate,QStringLiteral("Installed identity not verified")};
    QTemporaryDir report(QDir(transactionDir).filePath(QStringLiteral("health-XXXXXX")));
    if(!report.isValid()||!ordinaryRecoveryPath(report.path(),true))
        return {StartupOutcome::Indeterminate,QStringLiteral("Cannot create isolated health report")};
    report.setAutoRemove(false); // keep diagnostic report within transaction
    auto env=QProcessEnvironment::systemEnvironment();
    for(const auto& key:env.keys()){
        const auto name=key.toUpper();
        if(name.startsWith(QStringLiteral("DUNG_"))||name.startsWith(QStringLiteral("QT_"))||
           name.startsWith(QStringLiteral("QML")))
            env.remove(key);
    }
    env.insert(QStringLiteral("DUNG_OFFICE_WARMUP_TEST_DIR"),report.path());
    QProcess process;
    process.setProcessEnvironment(env);
    process.setWorkingDirectory(installRoot);
    process.setProgram(QDir(installRoot).filePath(QStringLiteral("DungOffice.exe")));
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start();
    if(!process.waitForStarted(10000))
        return {StartupOutcome::Indeterminate,QStringLiteral("Probe could not be launched")};
    if(!process.waitForFinished(120000)){
        // This is our isolated synthetic QA child, not a user's document
        // process. A timeout is deliberately not rollback authorization.
        if(process.state()!=QProcess::NotRunning){
            process.kill();process.waitForFinished(5000);
        }
        return {StartupOutcome::Indeterminate,QStringLiteral("Health probe timeout or wait error")};
    }
    QString afterHash;
    if(!recoveryInstalledIdentity(installRoot,expectedVersion,&afterHash)||afterHash!=beforeHash)
        return {StartupOutcome::Indeterminate,QStringLiteral("Installed identity changed during probe")};
    if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0)
        return {StartupOutcome::Failed,QStringLiteral("Isolated health executable exited unsuccessfully")};
    const auto logPath=QDir(report.path()).filePath(QStringLiteral("office-warmup.log"));
    if(!ordinaryRecoveryPath(logPath,false))
        return {StartupOutcome::Indeterminate,QStringLiteral("Health report missing")};
    QFile log(logPath);
    if(!log.open(QIODevice::ReadOnly))
        return {StartupOutcome::Indeterminate,QStringLiteral("Health report unreadable")};
    const auto bytes=log.read(65537);
    const auto version=expectedVersion.toStdString();
    if(!log.atEnd()||!validRecoveryHealthReport(
            std::string_view(bytes.constData(),static_cast<std::size_t>(bytes.size())),
            version,requireReportVersion))
        return {StartupOutcome::Indeterminate,QStringLiteral("Incomplete or inconsistent health report")};
    return {StartupOutcome::Healthy,QStringLiteral("Installed version and four-tool warmup confirmed")};
#endif
}
} // namespace update
