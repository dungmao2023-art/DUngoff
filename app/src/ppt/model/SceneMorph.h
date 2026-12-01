// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "SceneModel.h"
#include "../MorphGeometry.h"

namespace dung::pptmodel {
// Use the existing conservative identity matching and pose math, but
// never call the scratch-package or LibreOffice bitmap renderer.
inline QVector<slideshow::MorphObject> morphSceneObjects(const SlideScene& scene){
    QVector<slideshow::MorphObject> objects;
    for(const auto& n:scene.nodes){
        if(n.hidden||!n.hasTransform||n.bounds.isEmpty())continue;
        if(n.kind!="sp"&&n.kind!="pic"&&n.kind!="grpSp"&&n.kind!="cxnSp")continue;
        if(n.kind=="grpSp"&&(n.groupChildBounds.isEmpty()||n.children.isEmpty()))continue;
        if(n.kind=="cxnSp"&&!n.connectorSupported)continue;
        slideshow::MorphObject o;
        o.kind=n.kind;o.name=n.name;o.creationId=n.creationId;o.shapeId=n.id;
        o.bounds=n.bounds;o.rotation=n.rotation;o.flipH=n.flipH;o.flipV=n.flipV;
        // Media part names refer to the same immutable package, not local rIds.
        o.mediaKey=n.mediaPart;o.text=n.text.simplified();
        objects.append(std::move(o));
    }
    return objects;
}
inline bool sameTextRuns(const QVector<SceneTextRun>& a,const QVector<SceneTextRun>& b){
    if(a.size()!=b.size())return false;
    for(qsizetype i=0;i<a.size();++i){
        const auto& x=a[i];const auto& y=b[i];
        if(x.start!=y.start||x.length!=y.length||x.family!=y.family||x.pt!=y.pt||x.color!=y.color||
           x.bold!=y.bold||x.italic!=y.italic||x.underline!=y.underline||x.strike!=y.strike)return false;
    }
    return true;
}
inline bool sameMorphAppearance(const SceneNode& a,const SceneNode& b);
inline bool sameGroupChildren(const SceneNode& a,const SceneNode& b){
    if(a.children.size()!=b.children.size())return false;
    if(a.children.isEmpty())return a.kind!="grpSp";
    if(a.groupChildBounds.isEmpty()||b.groupChildBounds.isEmpty())return false;
    auto normalized=[](const QRectF& child,const QRectF& parent){
        return QRectF((child.x()-parent.x())/parent.width(),(child.y()-parent.y())/parent.height(),
                      child.width()/parent.width(),child.height()/parent.height());
    };
    for(qsizetype i=0;i<a.children.size();++i){
        const auto& x=a.children[i];const auto& y=b.children[i];
        const auto p=normalized(x.bounds,a.groupChildBounds),q=normalized(y.bounds,b.groupChildBounds);
        if(qAbs(p.x()-q.x())>1e-6||qAbs(p.y()-q.y())>1e-6||
           qAbs(p.width()-q.width())>1e-6||qAbs(p.height()-q.height())>1e-6||
           x.rotation!=y.rotation||x.hidden!=y.hidden||x.hasTransform!=y.hasTransform||
           !sameMorphAppearance(x,y))return false;
    }
    return true;
}
inline bool sameMorphAppearance(const SceneNode& a,const SceneNode& b){
    // Identical rendered content needs only one texture. Changed content
    // is handled by crossfading the two independently transformed nodes.
    return a.kind==b.kind&&a.geometry==b.geometry&&a.mediaPart==b.mediaPart&&
           a.imageCrop==b.imageCrop&&a.pictureEffects==b.pictureEffects&&a.strokeEmu==b.strokeEmu&&a.connectorBend==b.connectorBend&&a.roundRectAdjust==b.roundRectAdjust&&
           a.connectorSupported==b.connectorSupported&&sameGroupChildren(a,b)&&
           a.text==b.text&&sameTextRuns(a.textRuns,b.textRuns)&&a.fontFamily==b.fontFamily&&a.fontPt==b.fontPt&&
           a.bold==b.bold&&a.fill==b.fill&&a.gradient==b.gradient&&a.shadow==b.shadow&&a.stroke==b.stroke&&a.textColor==b.textColor&&
           a.flipH==b.flipH&&a.flipV==b.flipV&&a.alignment==b.alignment&&a.anchor==b.anchor&&
           a.insetLeft==b.insetLeft&&a.insetRight==b.insetRight&&a.insetTop==b.insetTop&&a.insetBottom==b.insetBottom&&
           (a.text.isEmpty()||a.bounds.size()==b.bounds.size());
}
}
