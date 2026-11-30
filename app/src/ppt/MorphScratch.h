// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "MorphGeometry.h"
#include <QXmlStreamWriter>
#include <QXmlStreamReader>
#include <QSet>
#include <QSizeF>
#include <QVector>
namespace slideshow {
// Scratch slides preserve original styling, text, groups, relationships and
// image effects. Move only each top-level transform to the middle of a larger
// canvas, then mark every object for isolated native layer rendering.
struct MorphScratch {
    QByteArray slideXml;
    QSizeF canvasEmu;
    QVector<QRectF> centered;
    QVector<bool> initiallyVisible;
    QVector<unsigned> shapeIds;
};
inline bool morphScratchSlide(const QByteArray& xml,const QVector<MorphObject>& objects,
                              const QSizeF& page,MorphScratch* out,const QSet<unsigned>& selected={}){
    if(!out||objects.isEmpty()||objects.size()>32||page.width()<=0||page.height()<=0)return false;
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    const QString a=QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main");
    const QString mc=QStringLiteral("http://schemas.openxmlformats.org/markup-compatibility/2006");
    MorphScratch draft;
    QSet<unsigned> ids,entrances;
    qreal maxW=page.width(),maxH=page.height();
    for(const auto& o:objects){
        if(!o.shapeId||ids.contains(o.shapeId)||!o.bounds.isValid())return false;
        ids.insert(o.shapeId);
        if(selected.isEmpty()||selected.contains(o.shapeId)){
            maxW=qMax(maxW,o.bounds.width());maxH=qMax(maxH,o.bounds.height());
            draft.shapeIds.append(o.shapeId);
        }
    }
    if(draft.shapeIds.isEmpty()||(!selected.isEmpty()&&draft.shapeIds.size()!=selected.size()))return false;
    // Leave room for shadow and text overflow, while retaining source extents
    // so wrapping, font size and picture cropping stay native.
    draft.canvasEmu=QSizeF(std::ceil(maxW*1.3),std::ceil(maxH*1.3));
    if(draft.canvasEmu.width()>51206400||draft.canvasEmu.height()>51206400)return false;
    for(const auto& o:objects){
        if(!selected.isEmpty()&&!selected.contains(o.shapeId))continue;
        QRectF b=o.bounds;
        b.moveCenter(QPointF(draft.canvasEmu.width()/2,draft.canvasEmu.height()/2));
        b.moveTopLeft(QPointF(qRound64(b.x()),qRound64(b.y())));
        draft.centered.append(b);
    }
    // Identify original entrance targets for the initial frame of the
    // destination scene; only top-level whole-shape targets are supported.
    QXmlStreamReader scan(xml);
    int depth=0,timing=0,entrance=0;
    while(!scan.atEnd()){
        scan.readNext();
        if(scan.isDTD())return false;
        if(scan.isStartElement()){
            if(++depth>64)return false;
            if(depth==2&&scan.namespaceUri()==p&&scan.name()==QLatin1String("timing"))timing=depth;
            if(timing&&scan.namespaceUri()==p&&scan.name()==QLatin1String("cTn")&&
               scan.attributes().value(QLatin1String("presetClass"))==QLatin1String("entr")){
                if(entrance)return false;
                entrance=depth;
            }
            if(entrance&&scan.namespaceUri()==p&&scan.name()==QLatin1String("spTgt")){
                bool ok=false;const auto id=scan.attributes().value(QLatin1String("spid")).toUInt(&ok);
                if(!ok||!ids.contains(id))return false;
                entrances.insert(id);
            }
        }else if(scan.isEndElement()){
            if(depth==entrance)entrance=0;
            if(depth==timing)timing=0;
            --depth;
        }
    }
    if(scan.hasError())return false;
    for(const auto& o:objects)if(selected.isEmpty()||selected.contains(o.shapeId))
        draft.initiallyVisible.append(!o.hidden&&!entrances.contains(o.shapeId));

    QXmlStreamReader r(xml);QXmlStreamWriter w(&draft.slideXml);
    depth=0;int tree=0,object=0,props=0,transform=0,skip=0,index=-1,selectedIndex=-1;
    bool wroteTiming=false,root=false;
    auto emitTiming=[&]{
        // Each target has its own OnClick visibility node. The layer renderer
        // returns a separate animated bitmap per target, even when overlapping.
        auto start=[&](const char* n){w.writeStartElement(QStringLiteral("p:")+QLatin1String(n));};
        auto attr=[&](const char* n,const QString& v){w.writeAttribute(QLatin1String(n),v);};
        auto end=[&]{w.writeEndElement();};
        auto id=3;
        auto condition=[&](const QString& delay){
            start("stCondLst");start("cond");attr("delay",delay);end();end();
        };
        start("timing");w.writeNamespace(p,QStringLiteral("p"));start("tnLst");start("par");
        start("cTn");attr("id","1");attr("dur","indefinite");attr("restart","never");attr("nodeType","tmRoot");
        start("childTnLst");start("seq");attr("concurrent","1");attr("nextAc","seek");
        start("cTn");attr("id","2");attr("dur","indefinite");attr("nodeType","mainSeq");start("childTnLst");
        for(unsigned shape:draft.shapeIds){
            start("par");start("cTn");attr("id",QString::number(id++));attr("fill","hold");condition("indefinite");start("childTnLst");
            start("par");start("cTn");attr("id",QString::number(id++));attr("fill","hold");condition("0");start("childTnLst");
            start("par");start("cTn");attr("id",QString::number(id++));attr("presetID","1");attr("presetClass","entr");
            attr("presetSubtype","0");attr("nodeType","clickEffect");attr("fill","hold");condition("0");start("childTnLst");
            start("set");start("cBhvr");start("cTn");attr("id",QString::number(id++));attr("dur","1");attr("fill","hold");condition("0");end();
            start("tgtEl");start("spTgt");attr("spid",QString::number(shape));end();end();
            start("attrNameLst");w.writeTextElement(QStringLiteral("p:attrName"),QStringLiteral("style.visibility"));end();end();
            start("to");start("strVal");attr("val","visible");end();end();end();
            end();end();end();end();end();end();end();end();end();
        }
        end();end();
        auto nav=[&](const char* list,const char* evt){
            start(list);start("cond");attr("evt",QLatin1String(evt));attr("delay","0");
            start("tgtEl");start("sldTgt");end();end();end();end();
        };
        nav("prevCondLst","onPrev");nav("nextCondLst","onNext");
        end();end();end();end();end();end();
        wroteTiming=true;
    };
    // Copy namespace declarations and all attributes except the narrowly
    // selected transform attributes. Do not rewrite child group geometry.
    auto rewriteStart=[&](bool removeRotation,bool centerOffset,bool clearHidden){
        w.writeStartElement(r.qualifiedName().toString());
        for(const auto& ns:r.namespaceDeclarations())w.writeNamespace(ns.namespaceUri().toString(),ns.prefix().toString());
        for(const auto& attr:r.attributes()){
            const auto name=attr.name();
            if(attr.namespaceUri().isEmpty()&&((removeRotation&&(name==QLatin1String("rot")||name==QLatin1String("flipH")||name==QLatin1String("flipV")))||
               (centerOffset&&(name==QLatin1String("x")||name==QLatin1String("y")))||
               (clearHidden&&name==QLatin1String("hidden"))))continue;
            w.writeAttribute(attr.qualifiedName().toString(),attr.value().toString());
        }
        if(centerOffset){
            w.writeAttribute(QStringLiteral("x"),QString::number(qRound64(draft.centered[selectedIndex].x())));
            w.writeAttribute(QStringLiteral("y"),QString::number(qRound64(draft.centered[selectedIndex].y())));
        }
    };
    int transforms=0,offsets=0;
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return false;
        if(r.isStartElement()){
            if(++depth>64)return false;
            const auto ns=r.namespaceUri(),name=r.name();
            if(depth==1){root=ns==p&&name==QLatin1String("sld");if(!root)return false;}
            if(skip)continue;
            if(depth==2&&((ns==p&&(name==QLatin1String("timing")||name==QLatin1String("transition")))||
               (ns==mc&&name==QLatin1String("AlternateContent")))){skip=depth;continue;}
            if(depth==2&&ns==p&&name==QLatin1String("extLst")&&!wroteTiming)emitTiming();
            if(depth==3&&ns==p&&name==QLatin1String("spTree"))tree=depth;
            if(tree&&depth==tree+1&&ns==p&&(name==QLatin1String("sp")||name==QLatin1String("pic")||
               name==QLatin1String("grpSp")||name==QLatin1String("cxnSp")||name==QLatin1String("graphicFrame"))){
                if(++index>=objects.size()||objects[index].kind!=name)return false;
                if(!selected.isEmpty()&&!selected.contains(objects[index].shapeId)){skip=depth;continue;}
                ++selectedIndex;object=depth;transforms=0;offsets=0;
            }
            // A top-level connector's attached shapes are independently
            // centered in this scratch slide. Keep its stored preset geometry
            // and offsets but detach external endpoints so Impress does not
            // reroute it to the new positions of its neighbours.
            // Nested group connections stay untouched.
            if(object&&objects[index].kind==QLatin1String("cxnSp")&&depth==object+3&&ns==a&&
               (name==QLatin1String("stCxn")||name==QLatin1String("endCxn"))){
                skip=depth;continue;
            }
            if(object&&depth==object+1&&ns==p&&(name==QLatin1String("spPr")||name==QLatin1String("grpSpPr")))props=depth;
            if(object&&((props&&depth==props+1&&ns==a&&name==QLatin1String("xfrm"))||
                (depth==object+1&&ns==p&&name==QLatin1String("xfrm")))){
                if(++transforms!=1)return false;
                transform=depth;rewriteStart(true,false,false);
            }else if(transform&&depth==transform+1&&ns==a&&name==QLatin1String("off")){
                if(++offsets!=1)return false;
                rewriteStart(false,true,false);
            }else if(object&&depth==object+2&&ns==p&&name==QLatin1String("cNvPr")){
                if(r.attributes().value(QLatin1String("id")).toUInt()!=objects[index].shapeId)return false;
                rewriteStart(false,false,true);
            }else w.writeCurrentToken(r);
        }else if(r.isEndElement()){
            if(skip){if(depth==skip)skip=0;--depth;continue;}
            if(depth==transform)transform=0;
            if(depth==props)props=0;
            if(depth==object){if(transforms!=1||offsets!=1)return false;object=0;}
            if(depth==tree)tree=0;
            if(depth==1&&!wroteTiming)emitTiming();
            w.writeCurrentToken(r);--depth;
        }else if(!skip)w.writeCurrentToken(r);
    }
    if(r.hasError()||w.hasError()||!root||index+1!=objects.size()||
       selectedIndex+1!=draft.shapeIds.size()||!wroteTiming)return false;
    // Verify the final scratch XML independently, including exactly one
    // generated shape target per original object.
    QXmlStreamReader verify(draft.slideXml);QSet<unsigned> verified;
    while(!verify.atEnd()){
        verify.readNext();
        if(verify.isStartElement()&&verify.namespaceUri()==p&&verify.name()==QLatin1String("spTgt")){
            bool ok=false;const auto shape=verify.attributes().value(QLatin1String("spid")).toUInt(&ok);
            if(!ok||!ids.contains(shape)||verified.contains(shape))return false;
            verified.insert(shape);
        }
    }
    if(verify.hasError()||verified!=(selected.isEmpty()?ids:selected))return false;
    *out=std::move(draft);return true;
}
inline bool morphScratchPresentation(const QByteArray& xml,const QSizeF& canvas,QByteArray* out,int selectedPart=-1){
    if(!out||canvas.isEmpty()||canvas.width()>51206400||canvas.height()>51206400||selectedPart< -1)return false;
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    QByteArray result;QXmlStreamReader r(xml);QXmlStreamWriter w(&result);
    int depth=0,found=0,listDepth=0,skip=0,slideIndex=0,kept=0,listCount=0;
    bool root=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return false;
        if(r.isStartElement()){
            if(++depth>64)return false;
            if(depth==1){root=r.namespaceUri()==p&&r.name()==QLatin1String("presentation");if(!root)return false;}
            if(skip)continue;
            if(selectedPart>=0&&depth==2&&r.namespaceUri()==p&&r.name()==QLatin1String("sldIdLst")){
                if(++listCount!=1)return false;
                listDepth=depth;
            }
            if(listDepth&&depth==listDepth+1&&r.namespaceUri()==p&&r.name()==QLatin1String("sldId")){
                if(slideIndex++!=selectedPart){skip=depth;continue;}
                ++kept;
            }
            if(depth==2&&r.namespaceUri()==p&&r.name()==QLatin1String("sldSz")){
                if(++found!=1)return false;
                w.writeStartElement(r.qualifiedName().toString());
                for(const auto& ns:r.namespaceDeclarations())w.writeNamespace(ns.namespaceUri().toString(),ns.prefix().toString());
                w.writeAttribute(QStringLiteral("cx"),QString::number(qRound64(canvas.width())));
                w.writeAttribute(QStringLiteral("cy"),QString::number(qRound64(canvas.height())));
                w.writeAttribute(QStringLiteral("type"),QStringLiteral("custom"));
            }else w.writeCurrentToken(r);
        }else if(r.isEndElement()){
            if(skip){if(depth==skip)skip=0;--depth;continue;}
            if(depth==listDepth)listDepth=0;
            w.writeCurrentToken(r);--depth;
        }else if(!skip)w.writeCurrentToken(r);
    }
    if(r.hasError()||w.hasError()||!root||found!=1||
       (selectedPart>=0&&(listCount!=1||kept!=1)))return false;
    *out=result;return true;
}
}
