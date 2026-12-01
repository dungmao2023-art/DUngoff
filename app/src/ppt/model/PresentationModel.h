// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "../PptTransition.h"
#include "../../tools/filetools/ZipLite.h"
#include "../../word/PageMargins.h"
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <utility>
#include <QHash>
#include <QVector>
#include <QSizeF>
#include <QXmlStreamReader>

namespace dung::pptmodel {
// First native model milestone. OOXML parts, not LOK documents, own the state.
// Slide indexes are zero-based; source remains immutable. No engine or GUI
// dependencies. Untouched ZIP parts are copied by the existing lossless writer.
class PresentationModel {
public:
    bool open(const QString& path, QString* error=nullptr){
        const QString source=QFileInfo(path).absoluteFilePath();
        const auto hash=ppttransition::sourceFingerprint(source);
        if(hash.size()!=32)return fail(error,"Cannot fingerprint PPTX source.");
        QString why;
        const auto order=ppttransition::slideEntries(source,&why);
        if(order.isEmpty())return fail(error,why);
        ft::ZipReader zip;
        if(!zip.open(source,&why))return fail(error,why);
        const auto* part=zip.find("ppt/presentation.xml");
        QByteArray xml;
        if(!part||!zip.read(*part,&xml,&why,4LL*1024*1024))return fail(error,why);
        QXmlStreamReader r(xml); QSizeF size;int depth=0;
        const QString ns="http://schemas.openxmlformats.org/presentationml/2006/main";
        while(!r.atEnd()){
            r.readNext();
            if(r.isDTD())return fail(error,"DTD is not supported.");
            if(r.isStartElement()){
                ++depth;
                if(depth==2&&r.namespaceUri()==ns&&r.name()==QStringLiteral("sldSz")){
                    bool xok=false,yok=false;
                    const auto x=r.attributes().value("cx").toLongLong(&xok);
                    const auto y=r.attributes().value("cy").toLongLong(&yok);
                    if(!xok||!yok||x<=0||y<=0||x>1000000000||y>1000000000)
                        return fail(error,"Invalid page size.");
                    size=QSizeF(x,y);
                }
            }else if(r.isEndElement())--depth;
        }
        if(r.hasError()||!size.isValid()||size.isEmpty())return fail(error,"Missing slide size.");
        if(ppttransition::sourceFingerprint(source)!=hash)return fail(error,"Source changed during open.");
        m_path=source;m_hash=hash;m_zip=std::move(zip);m_order=order;m_size=size;
        m_changes.clear();m_undo.clear();m_redo.clear();m_historyBytes=0;
        m_slideCache.clear();m_slideCacheOrder.clear();m_slideCacheBytes=0;
        const QFileInfo info(source);
        m_fileSize=info.size();m_modified=info.lastModified().toMSecsSinceEpoch();
        if(error)error->clear();
        return true;
    }
    int slideCount()const{return int(m_order.size());}
    QSizeF pageEmu()const{return m_size;}
    QString slidePart(int index)const{return m_order.value(index);}
    int changedPartCount()const{return int(m_changes.size());}
    bool canUndo()const{return !m_undo.isEmpty();}
    bool canRedo()const{return !m_redo.isEmpty();}
    bool slideXml(int index,QByteArray* xml,QString* error=nullptr)const{
        if(!xml||index<0||index>=slideCount())return fail(error,"Invalid slide.");
        if(!sourcePresent())return fail(error,"Source file changed.");
        const auto name=m_order.at(index);
        const auto changed=m_changes.constFind(name);
        if(changed!=m_changes.cend()){*xml=changed.value();if(error)error->clear();return true;}
        // Cache immutable original slide parts only; staged edits always take
        // precedence. Never bypass the source identity check above.
        const auto cached=m_slideCache.constFind(name);
        if(cached!=m_slideCache.cend()){
            *xml=cached.value();
            m_slideCacheOrder.removeAll(name);m_slideCacheOrder.append(name);
            if(error)error->clear();return true;
        }
        if(!original(name,xml,error))return false;
        constexpr qint64 cacheBudget=16LL*1024*1024;
        if(xml->size()<=cacheBudget){
            while(!m_slideCacheOrder.isEmpty()&&
                  (m_slideCacheOrder.size()>=4||m_slideCacheBytes+xml->size()>cacheBudget)){
                const auto oldest=m_slideCacheOrder.takeFirst();
                m_slideCacheBytes-=m_slideCache.value(oldest).size();m_slideCache.remove(oldest);
            }
            m_slideCache.insert(name,*xml);m_slideCacheOrder.append(name);m_slideCacheBytes+=xml->size();
        }
        return true;
    }
    // Renderer reads only internal package entries, never filesystem paths
    // or external URLs. Keep compressed media lazy and bounded.
    bool readPart(const QString& name,QByteArray* out,QString* error=nullptr,
                  qint64 limit=32LL*1024*1024)const{
        if(!out||limit<0||limit>64LL*1024*1024||!sourcePresent())
            return fail(error,"Invalid part request or source changed.");
        if(name.isEmpty()||name.startsWith('/')||name.contains(QLatin1Char(0x5c))||
           name.contains(':')||name.split('/').contains(".."))
            return fail(error,"Invalid internal part name.");
        const auto it=m_changes.constFind(name);
        if(it!=m_changes.cend()){
            if(it.value().size()>limit)return fail(error,"Part exceeds limit.");
            *out=it.value();if(error)error->clear();return true;
        }
        const auto* entry=m_zip.find(name);
        if(!entry)return fail(error,"Part not found.");
        return m_zip.read(*entry,out,error,limit);
    }
    bool geometry(int index,QList<ppttransition::NativeGeometry>* out,QString* error=nullptr)const{
        QByteArray xml;
        if(!slideXml(index,&xml,error))return false;
        const auto result=ppttransition::nativeGeometry(xml,out);
        return result.ok?true:fail(error,result.error);
    }
    bool moveOrResize(int index,const ppttransition::NativeGeometry& expected,
                      const ppttransition::NativeGeometry& replacement,QString* error=nullptr){
        QByteArray before,after;
        if(!slideXml(index,&before,error))return false;
        const auto result=ppttransition::patchNativeGeometry(before,expected,replacement,&after);
        if(!result.ok)return fail(error,result.error);
        return commit(index,before,after,error);
    }
    bool editText(int index,int run,const ppttransition::NativeTextRun& expected,
                  const QString& replacement,QString* error=nullptr){
        QByteArray before,after;
        if(!slideXml(index,&before,error))return false;
        const auto result=ppttransition::patchNativeTextRun(before,run,expected,replacement,&after);
        if(!result.ok)return fail(error,result.error);
        return commit(index,before,after,error);
    }
    bool undo(QString* error=nullptr){
        if(m_undo.isEmpty())return fail(error,"Nothing to undo.");
        const auto cmd=m_undo.last();
        if(!setPart(cmd.part,cmd.before,error))return false;
        m_undo.removeLast();m_redo.append(cmd);return true;
    }
    bool redo(QString* error=nullptr){
        if(m_redo.isEmpty())return fail(error,"Nothing to redo.");
        const auto cmd=m_redo.last();
        if(!setPart(cmd.part,cmd.after,error))return false;
        m_redo.removeLast();m_undo.append(cmd);return true;
    }
    // Export only on explicit save. Never overwrite source or destination.
    // The full fingerprint is rechecked here, not on each mouse gesture.
    bool saveCopy(const QString& destination,QString* error=nullptr)const{
        if(!sourcePresent()||ppttransition::sourceFingerprint(m_path)!=m_hash)
            return fail(error,"Source file changed; save refused.");
        const QFileInfo target(destination);
        if(target.exists()||target.isSymLink())return fail(error,"Destination already exists.");
        QString why;
        const bool ok=m_changes.isEmpty()?QFile::copy(m_path,destination):
            dung::word::replaceZipEntries(m_path,destination,m_changes,&why);
        if(!ok)return fail(error,why.isEmpty()?QStringLiteral("Cannot save PPTX copy."):why);
        if(ppttransition::sourceFingerprint(m_path)!=m_hash){
            QFile::remove(destination);return fail(error,"Source changed during save.");
        }
        if(error)error->clear();
        return true;
    }
private:
    struct Command{QString part;QByteArray before,after;};
    static bool fail(QString* error,const QString& message){if(error)*error=message;return false;}
    bool sourcePresent()const{
        const QFileInfo info(m_path);
        return !m_path.isEmpty()&&info.isFile()&&info.size()==m_fileSize&&
               info.lastModified().toMSecsSinceEpoch()==m_modified;
    }
    bool original(const QString& name,QByteArray* out,QString* error)const{
        const auto* entry=m_zip.find(name);
        if(!entry)return fail(error,"Missing slide part.");
        return m_zip.read(*entry,out,error,32LL*1024*1024);
    }
    bool setPart(const QString& name,const QByteArray& xml,QString* error){
        if(!sourcePresent())return fail(error,"Source file changed.");
        QByteArray initial;
        if(!original(name,&initial,error))return false;
        qint64 bytes=xml.size();
        for(auto it=m_changes.cbegin();it!=m_changes.cend();++it)if(it.key()!=name)bytes+=it.value().size();
        if(bytes>128LL*1024*1024)return fail(error,"Edited part memory limit.");
        if(xml==initial)m_changes.remove(name);else m_changes.insert(name,xml);
        if(error)error->clear();
        return true;
    }
    static qint64 cost(const Command& c){return qint64(c.before.size())+c.after.size();}
    bool commit(int index,const QByteArray& before,const QByteArray& after,QString* error){
        if(before==after){if(error)error->clear();return true;}
        Command cmd{m_order.at(index),before,after};
        constexpr qint64 budget=64LL*1024*1024;
        if(cost(cmd)>budget)return fail(error,"Undo memory limit.");
        if(!setPart(cmd.part,after,error))return false;
        for(const auto& c:m_redo)m_historyBytes-=cost(c);
        m_redo.clear();
        m_historyBytes+=cost(cmd);m_undo.append(std::move(cmd));
        while(m_undo.size()>64||m_historyBytes>budget){
            m_historyBytes-=cost(m_undo.first());m_undo.removeFirst();
        }
        return true;
    }
    QString m_path;QByteArray m_hash;ft::ZipReader m_zip;QStringList m_order;
    QSizeF m_size;qint64 m_fileSize=-1,m_modified=-1,m_historyBytes=0;
    QHash<QString,QByteArray> m_changes;
    mutable QHash<QString,QByteArray> m_slideCache;
    mutable QStringList m_slideCacheOrder;
    mutable qint64 m_slideCacheBytes=0;
    QVector<Command> m_undo,m_redo;
};
}
