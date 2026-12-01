// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "../tools/filetools/ZipLite.h"
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QXmlStreamReader>
namespace dung::ooxml {
inline bool fail(QString* error,const QString& message){if(error)*error=message;return false;}
inline QByteArray fingerprint(const QString& path){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!hash.addData(&file)||file.error()!=QFileDevice::NoError)return {};
    return hash.result();
}
inline bool validPart(const QString& name){
    if(name.isEmpty()||name.startsWith('/')||name.contains('\\')||name.contains(':')||
       name.contains('?')||name.contains('#')||name.contains(QChar(0)))return false;
    for(const auto& segment:name.split('/'))if(segment.isEmpty()||segment=="."||segment=="..")return false;
    return true;
}
inline QString resolvePart(const QString& owner,const QString& target){
    if(target.isEmpty()||target.contains('\\')||target.contains(':')||target.contains('%')||
       target.contains('?')||target.contains('#')||target.startsWith("//"))return {};
    const auto base=owner.left(owner.lastIndexOf('/')+1);
    const auto path=QDir::cleanPath(target.startsWith('/')?target.mid(1):base+target);
    return validPart(path)?path:QString{};
}
inline QString relationshipPart(const QString& owner){
    if(owner.isEmpty())return QStringLiteral("_rels/.rels");
    if(!validPart(owner))return {};
    const int slash=owner.lastIndexOf('/');
    return owner.left(slash+1)+"_rels/"+owner.mid(slash+1)+".rels";
}
struct Relationship {QString type,target;bool external=false;};
inline bool relationships(const QByteArray& xml,const QString& owner,QHash<QString,Relationship>* out,QString* error=nullptr){
    if(!out)return fail(error,"Missing relationship output");
    QHash<QString,Relationship> result;
    QXmlStreamReader r(xml);int depth=0;bool root=false;
    const QString ns="http://schemas.openxmlformats.org/package/2006/relationships";
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            if(++depth==1){root=r.namespaceUri()==ns&&r.name()==QLatin1String("Relationships");if(!root)return fail(error,"Invalid relationship root");}
            if(depth==2&&r.namespaceUri()==ns&&r.name()==QLatin1String("Relationship")){
                const auto a=r.attributes();const auto id=a.value("Id").toString();
                Relationship rel;rel.type=a.value("Type").toString();
                rel.external=a.value("TargetMode")==QLatin1String("External");
                rel.target=rel.external?QString{}:resolvePart(owner,a.value("Target").toString());
                if(id.isEmpty()||rel.type.isEmpty()||result.contains(id)||result.size()>=65535)return fail(error,"Invalid or duplicate relationship");
                // Unknown or unsupported target paths remain unresolved.
                result.insert(id,rel);
            }
        }else if(r.isEndElement())--depth;
    }
    if(r.hasError()||!root)return fail(error,"Malformed relationship XML");
    *out=std::move(result);if(error)error->clear();return true;
}
inline bool readPart(const ft::ZipReader& zip,const QString& name,QByteArray* out,QString* error=nullptr,qint64 limit=32LL*1024*1024){
    if(!out||!validPart(name)||limit<0||limit>64LL*1024*1024)return fail(error,"Invalid OOXML part request");
    const auto* entry=zip.find(name);
    if(!entry)return fail(error,"Missing OOXML part: "+name);
    return zip.read(*entry,out,error,limit);
}
inline bool uniqueEntries(const ft::ZipReader& zip,QString* error=nullptr){
    QSet<QString> names;
    for(const auto& item:zip.entries()){
        if(names.contains(item.name))return fail(error,"Duplicate OOXML package entry");
        names.insert(item.name);
    }
    return true;
}
}
