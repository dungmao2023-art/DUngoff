// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "MorphGeometry.h"
#include "../tools/filetools/ZipLite.h"
#include <QDir>
#include <QFileInfo>
#include <QCryptographicHash>
namespace slideshow {
// Relationship IDs are scoped to a slide. Match embedded image content,
// not rId numbers or user-facing filenames. No external resources are read.
inline QHash<QString,QString> morphMediaKeys(ft::ZipReader& zip,const QString& slideEntry,
                                             QHash<QString,QString>& digestCache){
    const QString relNs=QStringLiteral("http://schemas.openxmlformats.org/package/2006/relationships");
    const QString imageType=QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships/image");
    const QFileInfo info(slideEntry);
    const auto relPath=info.path()+QStringLiteral("/_rels/")+info.fileName()+QStringLiteral(".rels");
    const auto* entry=zip.find(relPath);
    QByteArray xml;QString error;
    if(!entry||!zip.read(*entry,&xml,&error,2*1024*1024))return {};
    QXmlStreamReader r(xml);
    QHash<QString,QString> result;
    QSet<QString> seen;
    int depth=0;
    qint64 uncachedBytes=0;
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return {};
        if(r.isStartElement()){
            ++depth;
            if(depth!=2||r.namespaceUri()!=relNs||r.name()!=QLatin1String("Relationship"))continue;
            const auto a=r.attributes();
            const auto id=a.value(QLatin1String("Id")).toString();
            if(id.isEmpty()||seen.contains(id))return {};
            seen.insert(id);
            if(a.value(QLatin1String("Type"))!=imageType||
               a.value(QLatin1String("TargetMode"))==QLatin1String("External"))continue;
            const auto raw=a.value(QLatin1String("Target")).toString();
            if(raw.contains(QLatin1Char('\\'))||raw.contains(QLatin1Char(':')))continue;
            const auto target=QDir::cleanPath(raw.startsWith('/')?raw.mid(1):info.path()+"/"+raw);
            if(!target.startsWith(QLatin1String("ppt/media/")))continue;
            if(!digestCache.contains(target)){
                const auto* media=zip.find(target);
                if(!media||media->usize>32ULL*1024*1024||uncachedBytes+qint64(media->usize)>128LL*1024*1024)continue;
                uncachedBytes+=qint64(media->usize);
                QByteArray bytes;
                if(!zip.read(*media,&bytes,&error,32LL*1024*1024))continue;
                digestCache.insert(target,QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()));
            }
            result.insert(id,digestCache.value(target));
        }else if(r.isEndElement())--depth;
    }
    return r.hasError()?QHash<QString,QString>{}:result;
}
}
