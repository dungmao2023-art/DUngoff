// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "RecoveryHealthProbe.h"
#include "RecoveryStartupGate.h"
#include <QRegularExpression>
#include <QSet>

namespace update {
struct StagedRecoveryHelper {
    QString executable,transaction,error;
};
// Local inventory detects accidental damage; official installer authenticity
// is established independently by the helper's fresh network checks.
inline StagedRecoveryHelper stageRecoveryHelper(const QString& installed,
        const QString& previous,const QString& root){
    auto fail=[](const QString& message){return StagedRecoveryHelper{{},{},message};};
    if(inspectRecoveryInstalledIdentity(installed,previous,nullptr,true)!=InstalledIdentity::Verified)
        return fail(QStringLiteral("Không xác minh được phiên bản đang cài."));
    if(root.isEmpty()||!QDir().mkpath(root)||!safeRecoveryGateRoot(root))
        return fail(QStringLiteral("Không tạo được thư mục giao dịch cập nhật an toàn."));
    const auto source=QDir(installed).filePath(QStringLiteral("update-helper"));
    const auto inventory=QDir(installed).filePath(QStringLiteral("PROGRAM-FILES.sha256"));
    if(!ordinaryRecoveryPath(source,true)||!ordinaryRecoveryPath(inventory,false))
        return fail(QStringLiteral("Thiếu bộ giám sát cập nhật trong bản đã cài."));
    QFile file(inventory);
    if(!file.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("Không đọc được danh sách tệp chương trình."));
    const auto bytes=file.read(4*1024*1024+1);
    if(bytes.size()>4*1024*1024||!file.atEnd())
        return fail(QStringLiteral("Danh sách tệp chương trình quá lớn."));
    QString manifest=QString::fromUtf8(bytes);
    if(manifest.startsWith(QChar(0xfeff)))manifest.remove(0,1);
    QMap<QString,QString> entries;
    QSet<QString> seen;
    static const QRegularExpression lineRe(QStringLiteral("^([0-9a-fA-F]{64})  (.+)$"));
    for(auto line:manifest.split(QLatin1Char('\n'))){
        if(line.endsWith(QLatin1Char('\r')))line.chop(1);
        const auto match=lineRe.match(line);
        if(!match.hasMatch())continue;
        auto relative=match.captured(2);
        relative.replace(QLatin1Char('\\'),QLatin1Char('/'));
        constexpr auto prefix="update-helper/";
        if(!relative.startsWith(QLatin1String(prefix),Qt::CaseInsensitive))continue;
        relative=relative.mid(int(sizeof("update-helper/")-1));
        const auto parts=relative.split(QLatin1Char('/'));
        const auto key=relative.toLower();
        bool safe=!relative.isEmpty()&&parts.size()<=4&&!seen.contains(key);
        for(const auto& part:parts)safe=safe&&safeAssetName(part);
        safe=safe&&(key.endsWith(QStringLiteral(".dll"))||
                    key==QStringLiteral("dungofficeupdatehelper.exe"));
        if(!safe||entries.size()>=128)
            return fail(QStringLiteral("Danh sách tệp bộ giám sát không hợp lệ."));
        seen.insert(key);entries.insert(relative,match.captured(1).toLower());
    }
    for(const auto& name:{QStringLiteral("dungofficeupdatehelper.exe"),
                          QStringLiteral("qt6core.dll"),QStringLiteral("qt6network.dll"),
                          QStringLiteral("tls/qschannelbackend.dll")})
        if(!seen.contains(name))
            return fail(QStringLiteral("Thiếu thư viện bộ giám sát: ")+name);
    QTemporaryDir transaction(QDir(root).filePath(QStringLiteral("txn-XXXXXX")));
    if(!transaction.isValid()||!ordinaryRecoveryPath(transaction.path(),true))
        return fail(QStringLiteral("Không tạo được giao dịch cập nhật."));
    const auto helper=QDir(transaction.path()).filePath(QStringLiteral("helper"));
    if(!QDir().mkpath(helper)||!ordinaryRecoveryPath(helper,true))
        return fail(QStringLiteral("Không tạo được thư mục bộ giám sát."));
    for(auto i=entries.cbegin();i!=entries.cend();++i){
        const auto src=QDir(source).filePath(i.key()),dst=QDir(helper).filePath(i.key());
        if(!ordinaryRecoveryPath(src,false)||!verifyFile(src,i.value(),nullptr)||
           !QDir().mkpath(QFileInfo(dst).absolutePath())||
           !ordinaryRecoveryPath(QFileInfo(dst).absolutePath(),true)||
           !QFile::copy(src,dst)||!ordinaryRecoveryPath(dst,false)||
           !verifyFile(dst,i.value(),nullptr))
            return fail(QStringLiteral("Tệp bộ giám sát bị thiếu hoặc không khớp: ")+i.key());
    }
    const auto exe=QDir(helper).filePath(QStringLiteral("DungOfficeUpdateHelper.exe"));
    if(!ordinaryRecoveryPath(exe,false))return fail(QStringLiteral("Thiếu chương trình giám sát."));
    transaction.setAutoRemove(false);
    return {exe,transaction.path(),{}};
}
} // namespace update
