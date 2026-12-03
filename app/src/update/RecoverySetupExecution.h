// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "RecoveryHealthProbe.h"
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <string>
#endif
namespace update {
struct RecoverySetupResult {
    InstallOutcome outcome=InstallOutcome::Pending;
    bool restartRequired=false;
    int exitCode=-1;
    QString detail;
};
// Inno Setup exit codes: only 4 proves an error during installation.
// Cancellation or an uncertain exit must never authorize a rollback.
inline RecoverySetupResult classifyRecoverySetupExit(int code){
    switch(code){
        case 0:return {InstallOutcome::Completed,false,code,{}};
        case 2:case 5:return {InstallOutcome::Cancelled,false,code,{}};
        case 4:return {InstallOutcome::Failed,false,code,{}};
        case 8:case 3010:return {InstallOutcome::Pending,true,code,{}};
        default:return {InstallOutcome::Pending,false,code,QStringLiteral("Setup outcome requires manual inspection")};
    }
}
#ifdef Q_OS_WIN
class RecoveryHandle {
    HANDLE h=INVALID_HANDLE_VALUE;
public:
    explicit RecoveryHandle(HANDLE value):h(value){}
    ~RecoveryHandle(){if(valid())CloseHandle(h);}
    RecoveryHandle(const RecoveryHandle&)=delete;
    RecoveryHandle& operator=(const RecoveryHandle&)=delete;
    bool valid()const{return h!=nullptr&&h!=INVALID_HANDLE_VALUE;}
    HANDLE get()const{return h;}
};
// Conservatively reject running Office instances, including other sessions.
// Failure to enumerate is not a proof of absence.
inline bool recoveryOfficeStopped(){
    RecoveryHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(!snapshot.valid())return false;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(!Process32FirstW(snapshot.get(),&entry))return false;
    do{
        const auto name=QString::fromWCharArray(entry.szExeFile);
        if(name.compare(QStringLiteral("DungOffice.exe"),Qt::CaseInsensitive)==0||
           name.compare(QStringLiteral("dung-pptnativeprobe.exe"),Qt::CaseInsensitive)==0)
            return false;
    }while(Process32NextW(snapshot.get(),&entry));
    return GetLastError()==ERROR_NO_MORE_FILES;
}
#endif
// BLOCKING, for an independent supervisor only. The caller must obtain
// expectedHash from the official release during this authorized transaction,
// own its exclusive lock and prevent new Office launches until completion.
// Never call with a hash obtained only from a cached receipt.
inline RecoverySetupResult runRecoverySetup(const QString& installer,
    const QString& expectedVersion,const QString& expectedHash,
    const QString& installRoot,const QString& transactionDir){
    if(!safeReleaseSegment(expectedVersion)||
       !parseVersion(expectedVersion).pre.isEmpty()||
       QFileInfo(installer).fileName()!=QStringLiteral("DungOffice-Setup-")+expectedVersion+QStringLiteral("-x64.exe")||
       !ordinaryRecoveryPath(installer,false)||
       !ordinaryRecoveryPath(installRoot,true)||
       !ordinaryRecoveryPath(transactionDir,true))
        return {InstallOutcome::Pending,false,-1,QStringLiteral("Unsafe installer identity or path")};
#ifndef Q_OS_WIN
    Q_UNUSED(expectedHash);
    return {InstallOutcome::Pending,false,-1,QStringLiteral("Windows execution required")};
#else
    if(!recoveryOfficeStopped())
        return {InstallOutcome::Pending,false,-1,QStringLiteral("Office process still running or unknown")};
    const auto exe=QDir::toNativeSeparators(installer).toStdWString();
    // Deny write/delete sharing for the full verification and execution
    // interval; do not follow a final reparse point.
    RecoveryHandle pin(CreateFileW(exe.c_str(),GENERIC_READ,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if(!pin.valid()||!GetFileInformationByHandle(pin.get(),&info)||
       (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
       !verifyFile(installer,expectedHash,nullptr)||
       !recoveryOfficeStopped())
        return {InstallOutcome::Pending,false,-1,QStringLiteral("Installer verification or process guard failed")};
    const auto root=QDir::toNativeSeparators(QDir::cleanPath(installRoot)).toStdWString();
    const auto work=QDir::toNativeSeparators(QDir::cleanPath(transactionDir)).toStdWString();
    // No shell, no caller-provided flags, no automatic restart or forced
    // application closure. Preserve existing tasks via Inno's defaults.
    const auto log=QDir::toNativeSeparators(QDir(transactionDir).filePath(
        QStringLiteral("setup-")+expectedVersion+QStringLiteral(".log"))).toStdWString();
    std::wstring command=L"\""+exe+L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NOCLOSEAPPLICATIONS /NORESTARTAPPLICATIONS /RESTARTEXITCODE=3010 /DIR=\""+root+L"\" /LOG=\""+log+L"\"";
    STARTUPINFOW startup{};startup.cb=sizeof(startup);
    PROCESS_INFORMATION proc{};
    if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,
                       work.c_str(),&startup,&proc))
        return {InstallOutcome::Pending,false,-1,QStringLiteral("Could not start installer")};
    RecoveryHandle process(proc.hProcess),thread(proc.hThread);
    // Never terminate a live installer on timeout. Keep the package pinned
    // until it exits. Unexpected wait errors stop the transaction.
    if(WaitForSingleObject(process.get(),INFINITE)!=WAIT_OBJECT_0)
        return {InstallOutcome::Pending,false,-1,QStringLiteral("Installer wait failed; inspect before proceeding")};
    DWORD code=0;
    if(!GetExitCodeProcess(process.get(),&code))
        return {InstallOutcome::Pending,false,-1,QStringLiteral("Could not obtain installer result")};
    return classifyRecoverySetupExit(static_cast<int>(code));
#endif
}
} // namespace update
