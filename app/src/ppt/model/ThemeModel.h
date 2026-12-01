// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "PresentationModel.h"
#include <QColor>
#include <QDir>
#include <QSet>
#include <QRectF>

namespace dung::pptmodel {
inline QString relatedPart(const PresentationModel& model,const QString& owner,const QString& type,const QString& prefix){
    const QFileInfo info(owner);
    QByteArray xml;
    if(!model.readPart(info.path()+"/_rels/"+info.fileName()+".rels",&xml,nullptr,4LL*1024*1024))return {};
    const QString ns="http://schemas.openxmlformats.org/package/2006/relationships";
    const QString rel="http://schemas.openxmlformats.org/officeDocument/2006/relationships/";
    QXmlStreamReader r(xml);QString result;int depth=0;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(r.isStartElement()){
            ++depth;
            if(depth==1&&(r.namespaceUri()!=ns||r.name()!=QStringLiteral("Relationships")))return {};
            if(depth!=2||r.namespaceUri()!=ns||r.name()!=QStringLiteral("Relationship"))continue;
            const auto a=r.attributes();
            if(a.value("Type")!=rel+type)continue;
            const auto mode=a.value("TargetMode");
            if(!mode.isEmpty()&&mode!=QStringLiteral("Internal"))return {};
            const auto raw=a.value("Target").toString();
            if(raw.isEmpty()||raw.contains(':')||raw.contains('\\')||raw.contains('%')||raw.contains('?')||raw.contains('#'))return {};
            const auto target=QDir::cleanPath(raw.startsWith('/')?raw.mid(1):info.path()+"/"+raw);
            if(!target.startsWith(prefix)||!target.endsWith(".xml")||!result.isEmpty())return {};
            result=target;
        }else if(r.isEndElement())--depth;
    }
    return r.hasError()?QString():result;
}
struct ThemeContext{
    QString layout,master,theme,majorLatin,minorLatin;
    QHash<QString,QColor> palette;
    QHash<QString,QString> mapping;
    // Keep the original list indexes, including unsupported entries.
    // A value of phClr delegates color to the referencing bgRef.
    QHash<int,QString> solidBackgroundStyles;
    QColor backgroundStyleColor(int index,const QColor& placeholder)const{
        const auto value=solidBackgroundStyles.value(index);
        if(value=="phClr")return placeholder;
        if(value.startsWith('#'))return QColor(value);
        return color(value);
    }
    QColor color(const QString& role)const{
        return palette.value(mapping.value(role,role));
    }
    QString font(const QString& family)const{
        if(family=="+mj-lt")return majorLatin;
        if(family=="+mn-lt")return minorLatin;
        return family.startsWith('+')?QString():family;
    }
};
inline void readColorMap(const QByteArray& xml,QHash<QString,QString>* mapping,bool overrideOnly){
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main",a="http://schemas.openxmlformats.org/drawingml/2006/main";
    QXmlStreamReader r(xml);int depth=0;QHash<QString,QString> result;bool found=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return;
        if(r.isStartElement()){
            if(++depth>96)return;
            if((!overrideOnly&&depth==2&&r.namespaceUri()==p&&r.name()==QStringLiteral("clrMap"))||
               (overrideOnly&&depth==3&&r.namespaceUri()==a&&r.name()==QStringLiteral("overrideClrMapping"))){
                if(found)return;found=true;
                for(const auto& attr:r.attributes())if(attr.namespaceUri().isEmpty())result.insert(attr.name().toString(),attr.value().toString());
            }
        }else if(r.isEndElement())--depth;
    }
    if(!r.hasError()&&found)for(auto i=result.cbegin();i!=result.cend();++i)mapping->insert(i.key(),i.value());
}
inline QHash<int,QString> readSolidBackgroundStyles(const QByteArray& xml){
    const QString a="http://schemas.openxmlformats.org/drawingml/2006/main";
    QXmlStreamReader r(xml);int depth=0,list=0,style=0,index=0,colors=0;QString value;bool supported=false;
    QHash<int,QString> result;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(r.isStartElement()){
            if(++depth>96)return {};
            const auto ns=r.namespaceUri(),name=r.name();
            if(depth==4&&ns==a&&name==QStringLiteral("bgFillStyleLst")){if(list)return {};list=depth;index=1000;}
            else if(list&&depth==list+1){
                ++index;style=depth;colors=0;value.clear();
                supported=ns==a&&name==QStringLiteral("solidFill");
            }else if(style&&depth==style+1&&ns==a&&(name==QStringLiteral("srgbClr")||name==QStringLiteral("schemeClr"))){
                if(++colors!=1)supported=false;
                const auto val=r.attributes().value("val").toString();
                if(name==QStringLiteral("srgbClr")){
                    if(val.size()!=6||!QColor("#"+val).isValid())supported=false;
                    else value="#"+val;
                }else value=val;
            }else if(style&&depth>style)supported=false;
        }else if(r.isEndElement()){
            if(depth==style){
                if(supported&&colors==1&&!value.isEmpty())result.insert(index,value);
                style=0;
            }
            if(depth==list)list=0;
            --depth;
        }
    }
    return r.hasError()?QHash<int,QString>{}:result;
}
inline ThemeContext loadTheme(const PresentationModel& model,int slideIndex){
    ThemeContext ctx;
    ctx.mapping={{"bg1","lt1"},{"tx1","dk1"},{"bg2","lt2"},{"tx2","dk2"}};
    ctx.layout=relatedPart(model,model.slidePart(slideIndex),"slideLayout","ppt/slideLayouts/");
    if(ctx.layout.isEmpty())return ctx;
    ctx.master=relatedPart(model,ctx.layout,"slideMaster","ppt/slideMasters/");
    if(ctx.master.isEmpty())return ctx;
    ctx.theme=relatedPart(model,ctx.master,"theme","ppt/theme/");
    QByteArray bytes;
    if(model.readPart(ctx.master,&bytes))readColorMap(bytes,&ctx.mapping,false);
    if(model.readPart(ctx.layout,&bytes))readColorMap(bytes,&ctx.mapping,true);
    if(model.slideXml(slideIndex,&bytes))readColorMap(bytes,&ctx.mapping,true);
    if(ctx.theme.isEmpty()||!model.readPart(ctx.theme,&bytes,nullptr,8LL*1024*1024))return ctx;
    const QString a="http://schemas.openxmlformats.org/drawingml/2006/main";
    QXmlStreamReader r(bytes);int depth=0,scheme=0,fonts=0,fontGroup=0;QString key;bool major=false;
    QHash<QString,QColor> palette;QString majorFont,minorFont;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return ctx;
        if(r.isStartElement()){
            if(++depth>96)return ctx;
            if(r.namespaceUri()!=a)continue;
            const auto name=r.name();const auto at=r.attributes();
            if(depth==1&&name!=QStringLiteral("theme"))return ctx;
            if(depth==3&&name==QStringLiteral("clrScheme"))scheme=depth;
            if(scheme&&depth==scheme+1)key=name.toString();
            if(scheme&&depth==scheme+2&&!key.isEmpty()){
                QString hex;
                if(name==QStringLiteral("srgbClr"))hex=at.value("val").toString();
                else if(name==QStringLiteral("sysClr"))hex=at.value("lastClr").toString();
                if(hex.size()==6){QColor c("#"+hex);if(c.isValid())palette.insert(key,c);}
            }
            if(depth==3&&name==QStringLiteral("fontScheme"))fonts=depth;
            if(fonts&&depth==fonts+1&&(name==QStringLiteral("majorFont")||name==QStringLiteral("minorFont"))){fontGroup=depth;major=name==QStringLiteral("majorFont");}
            if(fontGroup&&depth==fontGroup+1&&name==QStringLiteral("latin")){
                if(major)majorFont=at.value("typeface").toString();else minorFont=at.value("typeface").toString();
            }
        }else if(r.isEndElement()){
            if(depth==scheme+1)key.clear();
            if(depth==scheme)scheme=0;
            if(depth==fontGroup)fontGroup=0;
            if(depth==fonts)fonts=0;--depth;
        }
    }
    if(!r.hasError()){ctx.palette=std::move(palette);ctx.majorLatin=majorFont;ctx.minorLatin=minorFont;ctx.solidBackgroundStyles=readSolidBackgroundStyles(bytes);}
    return ctx;
}
}
