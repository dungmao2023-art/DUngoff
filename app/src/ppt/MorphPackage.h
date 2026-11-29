// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "MorphGeometry.h"
#include "MorphScratch.h"
#include "../word/PageMargins.h"
#include <QTemporaryDir>
#include <QFile>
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
inline bool createMorphScratchCopy(const QString& source,const QString& slideEntry,const QSizeF& page,
                                   const QVector<MorphObject>& objects,const QTemporaryDir& temp,
                                   QString* destination,MorphScratch* scratch,QString* error){
    if(!destination||!scratch||!temp.isValid()||objects.isEmpty())return false;
    destination->clear();
    ft::ZipReader zip;
    if(!zip.open(source,error))return false;
    const auto* s=zip.find(slideEntry);
    const auto* p=zip.find(QStringLiteral("ppt/presentation.xml"));
    QByteArray slide,presentation,newPresentation;
    if(!s||!p||!zip.read(*s,&slide,error,32LL*1024*1024)||
       !zip.read(*p,&presentation,error,4LL*1024*1024))return false;
    MorphScratch plan;
    if(!morphScratchSlide(slide,objects,page,&plan)||
       !morphScratchPresentation(presentation,plan.canvasEmu,&newPresentation)){
        if(error)*error=QStringLiteral("Không thể cô lập đối tượng Morph an toàn.");
        return false;
    }
    const auto intermediate=temp.filePath(QStringLiteral("geometry.pptx"));
    const auto output=temp.filePath(QStringLiteral("sprites.pptx"));
    if(QFile::exists(intermediate)||QFile::exists(output))return false;
    if(!dung::word::replaceZipEntry(source,intermediate,slideEntry,plan.slideXml,error)||
       !dung::word::replaceZipEntry(intermediate,output,QStringLiteral("ppt/presentation.xml"),newPresentation,error)){
        QFile::remove(intermediate);QFile::remove(output);return false;
    }
    QFile::remove(intermediate);
    ft::ZipReader verify;
    if(!verify.open(output,error)){QFile::remove(output);return false;}
    const auto* vs=verify.find(slideEntry);
    const auto* vp=verify.find(QStringLiteral("ppt/presentation.xml"));
    QByteArray checkSlide,checkPresentation;
    if(!vs||!vp||!verify.read(*vs,&checkSlide,error,32LL*1024*1024)||
       !verify.read(*vp,&checkPresentation,error,4LL*1024*1024)||
       checkSlide!=plan.slideXml||checkPresentation!=newPresentation){
        QFile::remove(output);return false;
    }
    *scratch=std::move(plan);*destination=output;return true;
}
}
