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
#include <QBuffer>
#include <QImageReader>
namespace slideshow {
// Relationship IDs are scoped to a slide. Match embedded image content,
// not rId numbers or user-facing filenames. No external resources are read.
inline QHash<QString,QString> morphMediaKeys(ft::ZipReader& zip,const QString& slideEntry,
                                             QHash<QString,QString>& digestCache,
                                             QHash<QString,MorphMediaPreview>* previews=nullptr,
                                             QHash<QString,MorphMediaPreview>* previewCache=nullptr){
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
            const auto type=a.value(QLatin1String("Type"));
            const bool originalPhoto=type==QLatin1String("http://schemas.microsoft.com/office/2007/relationships/hdphoto");
            if((type!=imageType&&!originalPhoto)||
               a.value(QLatin1String("TargetMode"))==QLatin1String("External"))continue;
            const auto raw=a.value(QLatin1String("Target")).toString();
            if(raw.contains(QLatin1Char('\\'))||raw.contains(QLatin1Char(':')))continue;
            const auto target=QDir::cleanPath(raw.startsWith('/')?raw.mid(1):info.path()+"/"+raw);
            if(!target.startsWith(QLatin1String("ppt/media/"))||
               (originalPhoto&&QFileInfo(target).suffix().compare("wdp",Qt::CaseInsensitive)!=0))continue;
            if(originalPhoto){
                // Original photo is used only as a stable identity. Do not
                // decode JPEG XR or replace the engine's rendered PNG pixels.
                if(!digestCache.contains(target)){
                    const auto* media=zip.find(target);QByteArray bytes;
                    if(!media||media->usize>32ULL*1024*1024||uncachedBytes+qint64(media->usize)>128LL*1024*1024||
                       !zip.read(*media,&bytes,&error,32LL*1024*1024))continue;
                    uncachedBytes+=qint64(media->usize);
                    digestCache.insert(target,QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()));
                }
                result.insert(id,digestCache.value(target));continue;
            }
            if(!digestCache.contains(target)||(previews&&(!previewCache||!previewCache->contains(target)))){
                const auto* media=zip.find(target);
                if(!media||media->usize>32ULL*1024*1024||uncachedBytes+qint64(media->usize)>128LL*1024*1024)continue;
                uncachedBytes+=qint64(media->usize);
                QByteArray bytes;
                if(!zip.read(*media,&bytes,&error,32LL*1024*1024))continue;
                digestCache.insert(target,QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()));
                if(previews){
                    MorphMediaPreview preview;
                    QBuffer buffer(&bytes);buffer.open(QIODevice::ReadOnly);
                    QImageReader reader(&buffer);
                    const auto size=reader.size();
                    // Only bounded raster images; do not load SVG or external content.
                    const auto format=reader.format().toLower();
                    if((format=="png"||format=="jpeg"||format=="jpg"||format=="bmp"||format=="webp")&&
                       size.isValid()&&!size.isEmpty()&&qint64(size.width())*size.height()<=40000000){
                        reader.setScaledSize(size.scaled(QSize(256,256),Qt::KeepAspectRatio));
                        const auto image=reader.read();
                        if(!image.isNull()){
                            preview.sourceSize=size;
                            preview.thumbnail=image.scaled(64,64,Qt::IgnoreAspectRatio,Qt::SmoothTransformation)
                                .convertToFormat(QImage::Format_RGBA8888_Premultiplied);
                        }
                    }
                    if(previewCache)previewCache->insert(target,preview);
                    previews->insert(id,preview);
                }
            }
            if(previews&&previewCache&&previewCache->contains(target))previews->insert(id,previewCache->value(target));
            result.insert(id,digestCache.value(target));
        }else if(r.isEndElement())--depth;
    }
    return r.hasError()?QHash<QString,QString>{}:result;
}
// Keep the relationship closure of a one-slide scratch presentation. The
// source archive remains untouched; unknown URI encodings fall back to the
// full package. Preserve themes, layouts, masters, notes and shared media.
inline bool morphScratchSubset(ft::ZipReader& zip,const QString& selected,QHash<QString,QByteArray>* changes,QSet<QString>* keep){
    if(!changes||!keep)return false;
    const QString pr=QStringLiteral("http://schemas.openxmlformats.org/package/2006/relationships");
    const QString slideType=QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide");
    const QString pres=QStringLiteral("ppt/presentation.xml"),ct=QStringLiteral("[Content_Types].xml");
    QSet<QString> visited;QStringList queue{QString()};
    QHash<QString,QByteArray> edits=*changes;
    QSet<QString> retained{ct};
    // The scratch shape batch has already removed unrelated objects.
    // Collect all explicit relationship references, including a14:imgLayer,
    // before pruning only unreferenced image/HD Photo relationships.
    QSet<QString> referenced;
    const QString relAttr=QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships");
    if(!edits.contains(selected))return false;
    QXmlStreamReader refs(edits.value(selected));
    while(!refs.atEnd()){
        refs.readNext();if(refs.isDTD())return false;
        if(refs.isStartElement())for(const auto& attr:refs.attributes())
            if(attr.namespaceUri()==relAttr)referenced.insert(attr.value().toString());
    }
    if(refs.hasError())return false;
    QString error;
    for(qsizetype index=0;index<queue.size();++index){
        if(queue.size()>12000)return false;
        const QString owner=queue[index];
        if(visited.contains(owner))continue;
        visited.insert(owner);
        if(!owner.isEmpty()){
            if(!zip.find(owner))return false;
            retained.insert(owner);
        }
        const QFileInfo info(owner);
        const QString rel=owner.isEmpty()?QStringLiteral("_rels/.rels"):
            (info.path()==QLatin1String(".")?QString():info.path()+"/")+QStringLiteral("_rels/")+info.fileName()+QStringLiteral(".rels");
        const auto* part=zip.find(rel);
        if(!part){if(owner.isEmpty()||owner==pres)return false;continue;}
        retained.insert(rel);
        QByteArray xml;if(!zip.read(*part,&xml,&error,4LL*1024*1024))return false;
        QXmlStreamReader reader(xml);QByteArray rewritten;QXmlStreamWriter writer(&rewritten);
        const bool rewrite=owner==pres||owner==selected;
        int depth=0,selectedCount=0;bool root=false;QSet<QString> ids;
        while(!reader.atEnd()){
            reader.readNext();if(reader.isDTD())return false;
            if(reader.isStartElement()){
                ++depth;
                if(depth==1){
                    root=reader.namespaceUri()==pr&&reader.name()==QLatin1String("Relationships");
                    if(!root)return false;
                    if(rewrite){writer.writeStartDocument();writer.writeStartElement("Relationships");writer.writeDefaultNamespace(pr);}
                    continue;
                }
                if(depth!=2||reader.namespaceUri()!=pr||reader.name()!=QLatin1String("Relationship"))return false;
                const auto attrs=reader.attributes();
                const auto id=attrs.value("Id").toString(),raw=attrs.value("Target").toString(),type=attrs.value("Type").toString();
                const auto mode=attrs.value("TargetMode").toString();
                if(id.isEmpty()||raw.isEmpty()||type.isEmpty()||ids.contains(id))return false;
                ids.insert(id);
                const bool pictureDependency=type==relAttr+QStringLiteral("/image")||
                    type==QLatin1String("http://schemas.microsoft.com/office/2007/relationships/hdphoto");
                bool retain=!(owner==selected&&pictureDependency&&!referenced.contains(id));
                if(mode!="External"){
                    if(!mode.isEmpty()&&mode!="Internal")return false;
                    if(raw.contains('%')||raw.contains('#')||raw.contains('?')||raw.contains(':')||raw.contains(QLatin1Char('\\')))return false;
                    const auto base=owner.isEmpty()||info.path()=="."?QString():info.path()+"/";
                    const auto target=QDir::cleanPath(raw.startsWith('/')?raw.mid(1):base+raw);
                    if(target.isEmpty()||target.startsWith("../")||target==".."||!zip.find(target))return false;
                    if(owner==pres&&type==slideType){
                        retain=target==selected;if(retain)++selectedCount;
                    }
                    if(retain&&!visited.contains(target))queue.append(target);
                }else if(owner==pres&&type==slideType)return false;
                if(rewrite&&retain){
                    writer.writeEmptyElement("Relationship");
                    for(const auto& attr:attrs){
                        if(!attr.namespaceUri().isEmpty())return false;
                        writer.writeAttribute(attr.name().toString(),attr.value().toString());
                    }
                }
            }else if(reader.isEndElement())--depth;
        }
        if(reader.hasError()||!root)return false;
        if(rewrite){
            writer.writeEndElement();writer.writeEndDocument();
            if(writer.hasError()||(owner==pres&&selectedCount!=1))return false;
            if(owner==selected)for(const auto& id:referenced)if(!ids.contains(id))return false;
            edits.insert(rel,rewritten);
        }
    }
    if(!retained.contains(pres)||!retained.contains(selected))return false;
    for(auto it=edits.cbegin();it!=edits.cend();++it)if(!retained.contains(it.key()))return false;
    const auto* types=zip.find(ct);QByteArray xml;
    if(!types||!zip.read(*types,&xml,&error,4LL*1024*1024))return false;
    const QString ns=QStringLiteral("http://schemas.openxmlformats.org/package/2006/content-types");
    QXmlStreamReader reader(xml);QByteArray rewritten;QXmlStreamWriter writer(&rewritten);
    int depth=0;bool root=false;
    while(!reader.atEnd()){
        reader.readNext();if(reader.isDTD())return false;
        if(reader.isStartElement()){
            ++depth;
            if(depth==1){
                root=reader.namespaceUri()==ns&&reader.name()==QLatin1String("Types");
                if(!root)return false;
                writer.writeStartDocument();writer.writeStartElement("Types");writer.writeDefaultNamespace(ns);
            }else{
                if(depth!=2||reader.namespaceUri()!=ns)return false;
                const auto attrs=reader.attributes();
                if(reader.name()==QLatin1String("Override")){
                    const auto name=attrs.value("PartName").toString();
                    if(!name.startsWith('/')||name.contains('%'))return false;
                    if(!retained.contains(name.mid(1)))continue;
                }else if(reader.name()!=QLatin1String("Default"))return false;
                writer.writeEmptyElement(reader.name().toString());
                for(const auto& attr:attrs){
                    if(!attr.namespaceUri().isEmpty())return false;
                    writer.writeAttribute(attr.name().toString(),attr.value().toString());
                }
            }
        }else if(reader.isEndElement())--depth;
    }
    writer.writeEndElement();writer.writeEndDocument();
    if(reader.hasError()||writer.hasError()||!root)return false;
    edits.insert(ct,rewritten);
    *changes=std::move(edits);*keep=std::move(retained);return true;
}
inline bool createMorphScratchCopy(const QString& source,const QString& slideEntry,int part,const QSizeF& page,
                                   const QVector<MorphObject>& objects,const QTemporaryDir& temp,
                                   QString* destination,MorphScratch* scratch,QString* error,bool allowCompact=true,bool* usedCompact=nullptr,const QSet<unsigned>& selected={}){
    if(usedCompact)*usedCompact=false;
    if(!destination||!scratch||!temp.isValid()||objects.isEmpty()||part<0)return false;
    destination->clear();
    ft::ZipReader zip;
    if(!zip.open(source,error))return false;
    const auto* s=zip.find(slideEntry);
    const auto* p=zip.find(QStringLiteral("ppt/presentation.xml"));
    QByteArray slide,presentation,newPresentation;
    if(!s||!p||!zip.read(*s,&slide,error,32LL*1024*1024)||
       !zip.read(*p,&presentation,error,4LL*1024*1024))return false;
    MorphScratch plan;
    if(!morphScratchSlide(slide,objects,page,&plan,selected)||
       !morphScratchPresentation(presentation,plan.canvasEmu,&newPresentation,part)){
        if(error)*error=QStringLiteral("Không thể cô lập đối tượng Morph an toàn.");
        return false;
    }
    const auto output=temp.filePath(QStringLiteral("sprites.pptx"));
    if(QFile::exists(output)||slideEntry==QLatin1String("ppt/presentation.xml"))return false;
    const QHash<QString,QByteArray> fullChanges{{slideEntry,plan.slideXml},{QStringLiteral("ppt/presentation.xml"),newPresentation}};
    auto changes=fullChanges;QSet<QString> keep;
    bool compact=false;
    if(allowCompact&&morphScratchSubset(zip,slideEntry,&changes,&keep)&&keep.size()<zip.entries().size()){
        compact=dung::word::subsetZipEntries(source,output,changes,keep,error);
    }
    if(!compact){
        if(QFile::exists(output))QFile::remove(output);
        if(!dung::word::replaceZipEntries(source,output,fullChanges,error))return false;
    }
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
    if(usedCompact)*usedCompact=compact;
    *scratch=std::move(plan);*destination=output;return true;
}
}
