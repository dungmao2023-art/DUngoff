// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "MorphGeometry.h"
#include <QPainter>
#include <QImage>
#include <algorithm>
namespace slideshow {
// A sprite contains the isolated, UNROTATED object and its painted extent
// in local normalized object coordinates. Transparent padding is preserved;
// e.g. text overflow and shadows can extend outside [0,1].
struct MorphSprite {
    QImage image;
    QRectF localRect{0,0,1,1};
    bool valid() const {return !image.isNull()&&localRect.isValid();}
};
struct MorphScene {
    QSizeF pageEmu;
    QVector<MorphObject> objects;
    QVector<MorphSprite> sprites;
    QVector<bool> visible;
    QImage background;
    // Independent reference frames from the original native slide layers,
    // never from the scratch package used to obtain isolated sprites.
    QImage nativeInitial,nativeFinal;
    bool valid() const {
        if(!pageEmu.isValid()||pageEmu.isEmpty()||objects.size()!=sprites.size()||
           objects.size()!=visible.size()||objects.isEmpty()||background.isNull())return false;
        for(int i=0;i<objects.size();++i)if(visible[i]&&!sprites[i].valid())return false;
        return true;
    }
};
inline void paintMorphSprite(QPainter& p,const QRectF& viewport,const QSizeF& page,
                             const MorphSprite& sprite,const MorphPose& pose,
                             bool flipH,bool flipV,qreal opacity){
    if(!sprite.valid()||opacity<=0||pose.opacity<=0)return;
    const qreal sx=viewport.width()/page.width(),sy=viewport.height()/page.height();
    const auto b=pose.bounds;
    // Rotate in page coordinates before mapping to the screen, preserving
    // the original non-square object ratio and full off-slide trajectories.
    p.save();
    p.translate(viewport.topLeft());p.scale(sx,sy);
    p.translate(b.center());p.rotate(pose.rotation);
    p.scale(flipH?-1:1,flipV?-1:1);
    const auto local=sprite.localRect;
    const QRectF dest((local.x()-.5)*b.width(),(local.y()-.5)*b.height(),
                      local.width()*b.width(),local.height()*b.height());
    p.setOpacity(qBound(qreal(0),opacity*pose.opacity,qreal(1)));
    p.drawImage(dest,sprite.image);
    p.restore();
}
// Compare the entire reference at a fixed bounded resolution. A mild
// tolerance permits native raster/antialiasing differences, not missing shapes.
inline bool morphFrameMatches(const QImage& actual,const QImage& reference){
    if(actual.isNull()||reference.isNull())return false;
    const QSize sampleSize=reference.size().scaled(QSize(256,256),Qt::KeepAspectRatio);
    if(sampleSize.isEmpty())return false;
    const auto a=actual.scaled(sampleSize,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    const auto b=reference.scaled(sampleSize,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    if(a.isNull()||b.isNull())return false;
    qint64 total=0;int severe=0;
    for(int y=0;y<sampleSize.height();++y){
        const auto* ar=reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const auto* br=reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for(int x=0;x<sampleSize.width();++x){
            const int d=qMax(qAbs(qRed(ar[x])-qRed(br[x])),qMax(qAbs(qGreen(ar[x])-qGreen(br[x])),qAbs(qBlue(ar[x])-qBlue(br[x]))));
            total+=d;if(d>64)++severe;
        }
    }
    const int count=sampleSize.width()*sampleSize.height();
    return total<=12LL*count&&severe*10<=count;
}
inline QImage composeMorphScene(const MorphScene& scene,bool initial){
    if(!scene.valid())return {};
    QImage frame(scene.background.size(),QImage::Format_ARGB32_Premultiplied);
    if(frame.isNull())return {};
    frame.fill(Qt::white);
    QPainter p(&frame);p.setRenderHint(QPainter::SmoothPixmapTransform,true);
    const QRectF view(QPointF(0,0),QSizeF(frame.size()));
    p.drawImage(view,scene.background);
    p.setClipRect(view,Qt::IntersectClip);
    for(int i=0;i<scene.objects.size();++i){
        const auto& o=scene.objects[i];
        if(o.hidden||(initial&&!scene.visible[i]))continue;
        if(!scene.sprites[i].valid())return {};
        paintMorphSprite(p,view,scene.pageEmu,scene.sprites[i],{o.bounds,o.rotation,1},o.flipH,o.flipV,1);
    }
    p.end();return frame;
}
// Pair order follows native slide stacking. Unmatched outgoing objects remain
// in their original relative order and disappear without a whole-slide fade.
// During a changed stacking order, switch ordering at the midpoint.
inline QVector<MorphPair> morphPaintOrder(const QVector<MorphPair>& pairs,qreal t){
    auto result=pairs;
    std::stable_sort(result.begin(),result.end(),[t](const MorphPair& a,const MorphPair& b){
        const auto key=[t](const MorphPair& p){
            if(p.from>=0&&p.to>=0)return t<.5?p.from:p.to;
            if(p.from>=0)return p.from;
            return p.to;
        };
        return key(a)<key(b);
    });
    return result;
}
// Compare large images and sort layer order just once per transition.
struct MorphPaintPlan {
    QVector<MorphPair> sourceOrder,destinationOrder;
    QSet<int> sameSpriteDestinations;
    bool sameBackground=false;
    bool valid=false;
};
inline MorphPaintPlan prepareMorphPaint(const MorphScene& from,const MorphScene& to,const QVector<MorphPair>& pairs){
    MorphPaintPlan plan;
    if(!from.valid()||!to.valid()||from.pageEmu!=to.pageEmu)return plan;
    QSet<int> usedFrom,usedTo;
    for(const auto& pair:pairs){
        if(pair.from< -1||pair.to< -1||(pair.from<0&&pair.to<0)||
           pair.from>=from.objects.size()||pair.to>=to.objects.size())return {};
        if(pair.from>=0){if(usedFrom.contains(pair.from))return {};usedFrom.insert(pair.from);}
        if(pair.to>=0){if(usedTo.contains(pair.to))return {};usedTo.insert(pair.to);}
        if(pair.from>=0&&pair.to>=0){
            const auto& a=from.objects[pair.from];const auto& b=to.objects[pair.to];
            const auto& old=from.sprites[pair.from];const auto& next=to.sprites[pair.to];
            if(old.localRect==next.localRect&&a.flipH==b.flipH&&a.flipV==b.flipV&&old.image==next.image)
                plan.sameSpriteDestinations.insert(pair.to);
        }
    }
    if(usedFrom.size()!=from.objects.size()||usedTo.size()!=to.objects.size())return {};
    plan.sourceOrder=morphPaintOrder(pairs,0);
    plan.destinationOrder=morphPaintOrder(pairs,1);
    plan.sameBackground=from.background==to.background;
    plan.valid=true;return plan;
}
inline bool paintMorph(QPainter& p,const QRectF& viewport,const MorphScene& from,
                       const MorphScene& to,const MorphPaintPlan& plan,qreal progress){
    if(!plan.valid||viewport.isEmpty())return false;
    const qreal raw=qBound(qreal(0),progress,qreal(1));
    const qreal t=raw*raw*(3-2*raw);
    p.save();p.setClipRect(viewport,Qt::IntersectClip);
    p.setRenderHint(QPainter::SmoothPixmapTransform,true);
    p.drawImage(viewport,from.background);
    if(t>0&&!plan.sameBackground){
        p.save();p.setOpacity(t);p.drawImage(viewport,to.background);p.restore();
    }
    for(const auto& pair:(t<.5?plan.sourceOrder:plan.destinationOrder)){
        const bool a=pair.from>=0&&from.visible[pair.from];
        const bool b=pair.to>=0&&to.visible[pair.to];
        if(!a&&!b)continue;
        const MorphObject* ao=pair.from>=0?&from.objects[pair.from]:nullptr;
        const MorphObject* bo=pair.to>=0?&to.objects[pair.to]:nullptr;
        auto pose=morphPose(ao,bo,t);
        if(a&&b){
            const auto& old=from.sprites[pair.from];const auto& next=to.sprites[pair.to];
            // Identical pixels: one moving texture, no double-opacity artifact.
            if(plan.sameSpriteDestinations.contains(pair.to)){
                paintMorphSprite(p,viewport,from.pageEmu,old,pose,ao->flipH,ao->flipV,1);
            }else{
                // Text/style/crop changes are blended at the interpolated pose,
                // rather than cross-fading the entire slide.
                paintMorphSprite(p,viewport,from.pageEmu,old,pose,ao->flipH,ao->flipV,1-t);
                paintMorphSprite(p,viewport,to.pageEmu,next,pose,bo->flipH,bo->flipV,t);
            }
        }else if(a){
            pose.opacity=1;paintMorphSprite(p,viewport,from.pageEmu,from.sprites[pair.from],pose,ao->flipH,ao->flipV,1-t);
        }else{
            pose.opacity=1;paintMorphSprite(p,viewport,to.pageEmu,to.sprites[pair.to],pose,bo->flipH,bo->flipV,t);
        }
    }
    p.restore();return true;
}
inline bool paintMorph(QPainter& p,const QRectF& viewport,const MorphScene& from,
                       const MorphScene& to,const QVector<MorphPair>& pairs,qreal progress){
    return paintMorph(p,viewport,from,to,prepareMorphPaint(from,to,pairs),progress);
}
}
