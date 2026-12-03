// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QStandardPaths>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace update {
// Use the same normal application identity in the app and future helper.
// Call before a QA mode changes organization/application names.
inline QString recoveryTransactionRoot(){
    const auto base=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return base.isEmpty()?QString():QDir(base).filePath(QStringLiteral("updates/transactions"));
}
inline QString recoveryLockPath(const QString& root){
    return QDir(root).filePath(QStringLiteral("update.lock"));
}
inline bool safeRecoveryGateRoot(const QString& root){
    const QFileInfo info(root);
    if(root.isEmpty()||!info.isAbsolute()||!info.isDir()||info.isSymLink()||info.isJunction())
        return false;
#ifdef Q_OS_WIN
    constexpr auto cs=Qt::CaseInsensitive;
#else
    constexpr auto cs=Qt::CaseSensitive;
#endif
    return QDir::cleanPath(info.absoluteFilePath()).compare(
        QDir::cleanPath(info.canonicalFilePath()),cs)==0;
}
enum class StartupGate { Allowed, Updating, Unavailable };
#ifdef Q_OS_WIN
// Shared admission for normal Office processes, exclusive for the updater.
// Windows enforces sharing until the process/handle exits, including crashes.
// Ordinary second instances can still forward their command line.
class RecoveryAdmission {
    HANDLE handle=INVALID_HANDLE_VALUE;
    StartupGate outcome=StartupGate::Unavailable;
public:
    RecoveryAdmission(const QString& root,bool exclusive){
        if(root.isEmpty()||!QFileInfo(root).isAbsolute()||
           !QDir().mkpath(root)||!safeRecoveryGateRoot(root))return;
        const auto path=QDir::toNativeSeparators(
            QDir(root).filePath(QStringLiteral("office-admission.lock"))).toStdWString();
        handle=CreateFileW(path.c_str(),exclusive?(GENERIC_READ|GENERIC_WRITE):GENERIC_READ,
            exclusive?0:FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(handle==INVALID_HANDLE_VALUE){
            if(GetLastError()==ERROR_SHARING_VIOLATION)outcome=StartupGate::Updating;
            return;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(handle,&info)||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||
           info.nNumberOfLinks!=1){
            CloseHandle(handle);handle=INVALID_HANDLE_VALUE;return;
        }
        outcome=StartupGate::Allowed;
    }
    ~RecoveryAdmission(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
    RecoveryAdmission(const RecoveryAdmission&)=delete;
    RecoveryAdmission& operator=(const RecoveryAdmission&)=delete;
    StartupGate status()const{return outcome;}
    bool acquired()const{return outcome==StartupGate::Allowed;}
};
#endif

inline StartupGate checkRecoveryStartupGate(const QString& root){
    if(root.isEmpty())return StartupGate::Unavailable;
    const QFileInfo info(root);
    // Older installations have no transaction directory. No updater can
    // hold our lock before the directory exists. A racing startup is also
    // detected by the supervisor's process enumeration before execution.
    if(!info.exists()&&!info.isSymLink()&&!info.isJunction())return StartupGate::Allowed;
    if(!safeRecoveryGateRoot(root))return StartupGate::Unavailable;
    QLockFile lock(recoveryLockPath(root));
    lock.setStaleLockTime(0);
    if(lock.tryLock(0))return StartupGate::Allowed;
    return lock.error()==QLockFile::LockFailedError?
        StartupGate::Updating:StartupGate::Unavailable;
}
} // namespace update
