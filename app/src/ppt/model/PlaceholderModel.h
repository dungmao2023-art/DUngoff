// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "ThemeModel.h"
#include <QVector>
#include <cmath>
namespace dung::pptmodel {
struct PlaceholderKey {
    bool present=false;
    QString type="obj";
    QString index="0";
};
inline PlaceholderKey placeholderKey(const QXmlStreamAttributes& a){
    PlaceholderKey k;k.present=true;
    if(a.hasAttribute("type"))k.type=a.value("type").toString();
    if(a.hasAttribute("idx"))k.index=a.value("idx").toString();
    return k;
}
struct PlaceholderPose {
    PlaceholderKey key;
    QRectF bounds;
    qreal rotation=0;
    bool flipH=false,flipV=false,valid=false;
};
// Read explicit geometry of top-level placeholders only. Do not invent
// positions for missing transforms, groups or ambiguous placeholder matches.
inline QVector<PlaceholderPose> placeholderPoses(const QByteArray& xml){
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main",
                  a="http://schemas.openxmlformats.org/drawingml/2006/main";
    QXmlStreamReader r(xml);QVector<PlaceholderPose> result;
    int depth=0,tree=0,obj=0,props=0,xf=0;bool off=false,ext=false,valid=true;
    PlaceholderPose pose;
    auto number=[](const QXmlStreamAttributes& at,const QString& key,qreal* n){
        bool ok=false;const auto v=at.value(key).toDouble(&ok);
        if(!ok||!std::isfinite(v)||qAbs(v)>1e9)return false;
        *n=v;return true;
    };
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(r.isStartElement()){
            if(++depth>96)return {};
            const auto ns=r.namespaceUri(),name=r.name();const auto at=r.attributes();
            if(depth==1&&(ns!=p||(name!=QStringLiteral("sldLayout")&&name!=QStringLiteral("sldMaster"))))return {};
            if(depth==3&&ns==p&&name==QStringLiteral("spTree"))tree=depth;
            if(tree&&depth==tree+1&&ns==p&&(name==QStringLiteral("sp")||name==QStringLiteral("pic"))){
                obj=depth;pose={};off=ext=false;valid=true;
            }
            if(!obj)continue;
            if(depth==obj+3&&ns==p&&name==QStringLiteral("ph"))pose.key=placeholderKey(at);
            if(depth==obj+1&&ns==p&&name==QStringLiteral("spPr"))props=depth;
            if(props&&depth==props+1&&ns==a&&name==QStringLiteral("xfrm")){
                xf=depth;
                if(at.hasAttribute("rot")){qreal v=0;valid=number(at,"rot",&v)&&valid;pose.rotation=v/60000.;}
                pose.flipH=at.value("flipH")==QStringLiteral("1")||at.value("flipH")==QStringLiteral("true");
                pose.flipV=at.value("flipV")==QStringLiteral("1")||at.value("flipV")==QStringLiteral("true");
            }
            if(xf&&depth==xf+1&&ns==a){
                qreal x=0,y=0;
                if(name==QStringLiteral("off")){off=number(at,"x",&x)&&number(at,"y",&y);pose.bounds.moveTopLeft(QPointF(x,y));}
                if(name==QStringLiteral("ext")){ext=number(at,"cx",&x)&&number(at,"cy",&y)&&x>0&&y>0;pose.bounds.setSize(QSizeF(x,y));}
            }
        }else if(r.isEndElement()){
            if(depth==xf)xf=0;if(depth==props)props=0;
            if(depth==obj){
                if(pose.key.present){pose.valid=valid&&off&&ext;result.append(pose);if(result.size()>4096)return {};}
                obj=0;
            }
            if(depth==tree)tree=0;--depth;
        }
    }
    return r.hasError()?QVector<PlaceholderPose>{}:result;
}
inline const PlaceholderPose* uniquePlaceholder(const QVector<PlaceholderPose>& poses,const PlaceholderKey& key,bool byIndex){
    if(!key.present)return nullptr;
    const PlaceholderPose* result=nullptr;
    for(const auto& pose:poses){
        const bool match=byIndex?pose.key.index==key.index:pose.key.type==key.type;
        if(!match)continue;
        if(result)return nullptr;
        result=&pose;
    }
    return result;
}
inline PlaceholderPose inheritedPose(const QVector<PlaceholderPose>& layout,
                                     const QVector<PlaceholderPose>& master,const PlaceholderKey& key){
    // Slide -> layout by idx, layout -> master by type. Conservative:
    // no guessing across unrelated placeholder categories.
    const auto* l=uniquePlaceholder(layout,key,true);
    if(!l)return {};
    if(l->valid)return *l;
    const auto* m=uniquePlaceholder(master,l->key,false);
    return m&&m->valid?*m:PlaceholderPose{};
}
}
