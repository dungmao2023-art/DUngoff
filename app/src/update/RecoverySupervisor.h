// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "RecoverySetupExecution.h"
#include "RecoveryStartupGate.h"
#include <QFile>
#include <QLockFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QFileInfo>
#ifdef Q_OS_WIN
#include <io.h>
#endif
namespace update {
enum class SupervisorResult {
    Refused, UpdatePending, Updated, RecoveryRequired, Restored, RecoveryUnconfirmed
};
// Supplied by a trusted update launcher only after independently obtaining
// both exact installer hashes from official release metadata, explicit user
// authorization, and closing all document sessions. Never deserialize this
// structure directly from arbitrary command-line or journal values.
struct SupervisorRequest {
    QString previous,target,previousInstaller,targetInstaller;
    QString previousHash,targetHash,installRoot,transactionRoot,transactionDir;
    bool authorized=false;
};
inline bool writeRecoveryMarker(const QString& directory,const QString& name){
    if(!ordinaryRecoveryPath(directory,true))return false;
    QFile marker(QDir(directory).filePath(name));
    // A pre-existing, empty or truncated marker also blocks retry. Once
    // created, never delete it, even if the write or flush fails.
    if(!marker.open(QIODevice::WriteOnly|QIODevice::NewOnly))return false;
    const QByteArray bytes("attempted\n");
    if(marker.write(bytes)!=bytes.size()||!marker.flush())return false;
#ifdef Q_OS_WIN
    if(_commit(marker.handle())!=0)return false;
#else
    // Execution is Windows-only. No claim of crash durability on other OS.
    return false;
#endif
    marker.close();
    return marker.error()==QFileDevice::NoError;
}
inline bool publishRecoveryResult(const SupervisorRequest& r,const QString& result,
                                  const QString& detail){
    QSaveFile out(QDir(r.transactionDir).filePath(QStringLiteral("result.json")));
    out.setDirectWriteFallback(false);
    if(!out.open(QIODevice::WriteOnly))return false;
    const QJsonObject obj{{QStringLiteral("previous"),r.previous},
        {QStringLiteral("target"),r.target},{QStringLiteral("result"),result},
        {QStringLiteral("detail"),detail},{QStringLiteral("utc"),
        QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
    const auto bytes=QJsonDocument(obj).toJson();
    if(out.write(bytes)!=bytes.size()){out.cancelWriting();return false;}
    return out.commit();
}
inline bool recoveryRequestValid(const SupervisorRequest& r){
    const auto previous=parseVersion(r.previous),target=parseVersion(r.target);
    if(!r.authorized||!previous.valid||!target.valid||
       !previous.pre.isEmpty()||!target.pre.isEmpty()||
       !safeReleaseSegment(r.previous)||!safeReleaseSegment(r.target)||
       compare(previous,target)>=0)return false;
    if(!ordinaryRecoveryPath(r.transactionRoot,true)||
       !ordinaryRecoveryPath(r.transactionDir,true)||
       !ordinaryRecoveryPath(r.installRoot,true))return false;
    const auto root=QDir::cleanPath(QFileInfo(r.transactionRoot).absoluteFilePath());
    const auto parent=QDir::cleanPath(QFileInfo(r.transactionDir).absolutePath());
    const auto installed=QDir::cleanPath(QFileInfo(r.installRoot).absoluteFilePath());
#ifdef Q_OS_WIN
    constexpr auto cs=Qt::CaseInsensitive;
#else
    constexpr auto cs=Qt::CaseSensitive;
#endif
    if(parent.compare(root,cs)!=0||root.compare(installed,cs)==0||
       root.startsWith(installed+QLatin1Char('/'),cs)||
       installed.startsWith(root+QLatin1Char('/'),cs))return false;
    if(!ordinaryRecoveryPath(r.previousInstaller,false)||
       !ordinaryRecoveryPath(r.targetInstaller,false))return false;
    // Stage both verified packages inside the private transaction directory.
    const auto dir=QDir::cleanPath(QFileInfo(r.transactionDir).absoluteFilePath());
    for(const auto& package:{r.previousInstaller,r.targetInstaller})
        if(QDir::cleanPath(QFileInfo(package).absolutePath()).compare(dir,cs)!=0)
            return false;
    if(QFileInfo(r.previousInstaller).fileName()!=QStringLiteral("DungOffice-Setup-")+r.previous+QStringLiteral("-x64.exe")||
       QFileInfo(r.targetInstaller).fileName()!=QStringLiteral("DungOffice-Setup-")+r.target+QStringLiteral("-x64.exe"))
        return false;
    return verifyFile(r.previousInstaller,r.previousHash,nullptr)&&
           verifyFile(r.targetInstaller,r.targetHash,nullptr);
}
// Blocking worker core for a supervisor located OUTSIDE the installation.
// Every ordinary application startup must honor the same update lock;
// that startup gate and independent authenticated launcher are prerequisites.
// The independent helper owns admission and the lock throughout execution.
inline SupervisorResult superviseRecovery(const SupervisorRequest& r){
#ifndef Q_OS_WIN
    Q_UNUSED(r);
    return SupervisorResult::Refused;
#else
    // The helper must use the same standard path as ordinary application startup.
    if(!recoveryRequestValid(r)||!safeRecoveryGateRoot(recoveryTransactionRoot())||
       QDir::cleanPath(r.transactionRoot).compare(QDir::cleanPath(recoveryTransactionRoot()),Qt::CaseInsensitive)!=0)
        return SupervisorResult::Refused;
    QLockFile lock(recoveryLockPath(r.transactionRoot));
    lock.setStaleLockTime(0);
    if(!lock.tryLock(0))return SupervisorResult::Refused;
    // Hold an OS-enforced exclusive admission until the last health check
    // and journal update. The ordinary app cannot race into installation.
    RecoveryAdmission admission(r.transactionRoot,true);
    if(!admission.acquired())return SupervisorResult::Refused;
    if(!recoveryOfficeStopped()||!recoveryRequestValid(r)||
       inspectRecoveryInstalledIdentity(r.installRoot,r.previous,nullptr,true)!=InstalledIdentity::Verified||
       !writeRecoveryMarker(r.transactionDir,QStringLiteral("install.claim")))
        return SupervisorResult::Refused;
    if(!publishRecoveryResult(r,QStringLiteral("installing"),{}))
        return SupervisorResult::Refused;
    const auto setup=runRecoverySetup(r.targetInstaller,r.target,r.targetHash,
                                      r.installRoot,r.transactionDir);
    RecoveryHealthResult health;
    if(setup.outcome==InstallOutcome::Completed)
        health=probeRecoveryHealth(r.installRoot,r.transactionDir,r.target,true);
    RecoveryFacts facts;
    facts.previous=r.previous;facts.target=r.target;facts.recoveryVersion=r.previous;
    facts.install=setup.outcome;facts.startup=health.outcome;
    facts.consent=r.authorized;facts.allProcessesStopped=recoveryOfficeStopped();
    facts.recoveryVerified=verifyFile(r.previousInstaller,r.previousHash,nullptr);
    facts.rollbackAlreadyAttempted=QFileInfo::exists(
        QDir(r.transactionDir).filePath(QStringLiteral("rollback.claim")));
    const auto decision=decideRecovery(facts);
    if(decision==RecoveryDecision::Finished){
        return publishRecoveryResult(r,QStringLiteral("updated"),health.detail)?
            SupervisorResult::Updated:SupervisorResult::UpdatePending;
    }
    if(decision!=RecoveryDecision::RestorePrevious){
        publishRecoveryResult(r,QStringLiteral("manual-review"),setup.detail+QStringLiteral(" ")+health.detail);
        return SupervisorResult::UpdatePending;
    }
    // Persist a one-shot claim BEFORE calling the older installer. Every
    // error after the claim consumes the attempt; no automatic retry.
    if(!writeRecoveryMarker(r.transactionDir,QStringLiteral("rollback.claim"))||
       !publishRecoveryResult(r,QStringLiteral("restoring"),{}))
        return SupervisorResult::RecoveryRequired;
    const auto restored=runRecoverySetup(r.previousInstaller,r.previous,r.previousHash,
                                         r.installRoot,r.transactionDir);
    if(restored.outcome!=InstallOutcome::Completed){
        publishRecoveryResult(r,QStringLiteral("restore-unconfirmed"),restored.detail);
        return SupervisorResult::RecoveryUnconfirmed;
    }
    // A rollback-capable previous version must advertise the isolated probe
    // and report its exact version as well as all four tool results.
    const auto oldHealth=probeRecoveryHealth(r.installRoot,r.transactionDir,r.previous,true);
    if(oldHealth.outcome!=StartupOutcome::Healthy){
        publishRecoveryResult(r,QStringLiteral("restore-unconfirmed"),oldHealth.detail);
        return SupervisorResult::RecoveryUnconfirmed;
    }
    return publishRecoveryResult(r,QStringLiteral("restored"),oldHealth.detail)?
        SupervisorResult::Restored:SupervisorResult::RecoveryUnconfirmed;
#endif
}
} // namespace update
