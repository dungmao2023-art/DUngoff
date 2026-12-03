// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "RecoveryStartupGate.h"
#include "RecoveryHealthProbe.h"
#include <QRegularExpression>

namespace update {
enum class RecordedRecovery {
    Unavailable, InProgress, Updated, Restored, ManualReview, Inconsistent
};
// Informational only. A local journal is not package authorization and
// must never be used to decide whether to execute another installer.
inline RecordedRecovery parseRecordedRecovery(const QByteArray& bytes,
    const QString& previous,const QString& target,const QString& running){
    if(bytes.isEmpty()||bytes.size()>65536||
       !safeReleaseSegment(previous)||!safeReleaseSegment(target)||
       !isNewer(previous,target)||!safeReleaseSegment(running))
        return RecordedRecovery::Unavailable;
    QJsonParseError error{};
    const auto doc=QJsonDocument::fromJson(bytes,&error);
    if(error.error!=QJsonParseError::NoError||!doc.isObject())
        return RecordedRecovery::Unavailable;
    const auto obj=doc.object();
    if(obj.value(QStringLiteral("previous")).toString()!=previous||
       obj.value(QStringLiteral("target")).toString()!=target)
        return RecordedRecovery::Inconsistent;
    const auto result=obj.value(QStringLiteral("result")).toString();
    if(result==QStringLiteral("updated"))
        return running==target?RecordedRecovery::Updated:RecordedRecovery::Inconsistent;
    if(result==QStringLiteral("restored"))
        return running==previous?RecordedRecovery::Restored:RecordedRecovery::Inconsistent;
    if(result==QStringLiteral("installing")||result==QStringLiteral("restoring"))
        return RecordedRecovery::InProgress;
    if(result==QStringLiteral("manual-review")||result==QStringLiteral("restore-unconfirmed"))
        return RecordedRecovery::ManualReview;
    return RecordedRecovery::Unavailable;
}
inline RecordedRecovery recordedRecovery(const QString& root,const QString& transaction,
    const QString& previous,const QString& target,const QString& running){
    static const QRegularExpression name(QStringLiteral("^txn-[A-Za-z0-9]{6}$"));
    if(!name.match(transaction).hasMatch()||!safeRecoveryGateRoot(root))
        return RecordedRecovery::Unavailable;
    const auto dir=QDir(root).filePath(transaction);
    const auto path=QDir(dir).filePath(QStringLiteral("result.json"));
    if(!ordinaryRecoveryPath(dir,true))return RecordedRecovery::Unavailable;
    // An install claim survives crashes, including a failure to publish the
    // first journal. It is not proof that the installer ran or succeeded.
    const auto claim=QFileInfo(QDir(dir).filePath(QStringLiteral("install.claim")));
    const bool claimed=claim.exists()||claim.isSymLink()||claim.isJunction();
    const auto unresolved=claimed?RecordedRecovery::ManualReview:RecordedRecovery::Unavailable;
    if(!ordinaryRecoveryPath(path,false))return unresolved;
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return unresolved;
    const auto bytes=file.read(65537);
    if(!file.atEnd())return unresolved;
    const auto result=parseRecordedRecovery(bytes,previous,target,running);
    if(result==RecordedRecovery::InProgress&&
       checkRecoveryStartupGate(root)!=StartupGate::Updating)
        return RecordedRecovery::ManualReview;
    return result==RecordedRecovery::Unavailable?unresolved:result;
}
} // namespace update
