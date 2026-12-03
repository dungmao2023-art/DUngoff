// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QStandardPaths>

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
