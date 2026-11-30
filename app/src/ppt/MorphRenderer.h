// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "MorphGeometry.h"
#include <QPainter>
#include <QTransform>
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
// Determine the actual painted extent, including transparent padding,
// shadows, rotation and flip. Use page coordinates and a two-screen-pixel
// margin to preserve filtering at the slide edge. Off-slide objects still
// participate in matching and their entire trajectories are kept.
inline bool morphSpriteOnPage(const QRectF& local,const MorphPose& pose,const QSizeF& page,
                               const QRectF& viewport,bool flipH=false,bool flipV=false){
    if(!local.isValid()||!pose.bounds.isValid()||page.isEmpty()||viewport.isEmpty())return true;
    const auto b=pose.bounds;
    const QRectF dest((local.x()-.5)*b.width(),(local.y()-.5)*b.height(),
                      local.width()*b.width(),local.height()*b.height());
    QTransform transform;transform.translate(b.center().x(),b.center().y());
    transform.rotate(pose.rotation);transform.scale(flipH?-1:1,flipV?-1:1);
    const auto painted=transform.mapRect(dest);
    const qreal mx=2*page.width()/viewport.width(),my=2*page.height()/viewport.height();
    return painted.intersects(QRectF(-mx,-my,page.width()+2*mx,page.height()+2*my));
}
inline void paintMorphSprite(QPainter& p,const QRectF& viewport,const QSizeF& page,
                             const MorphSprite& sprite,const MorphPose& pose,
                             bool flipH,bool flipV,qreal opacity){
    if(!sprite.valid()||opacity<=0||pose.opacity<=0)return;
    if(!morphSpriteOnPage(sprite.localRect,pose,page,viewport,flipH,flipV))return;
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
// Normalize changed textures to a shared local extent once, preserving
// transparent overflow and each endpoint's flip. During playback blend
// premultiplied channels additively and composite the result just once.
struct MorphTexturePair {
    MorphSprite source,destination;
    bool valid() const {return source.valid()&&destination.valid()&&source.image.size()==destination.image.size()&&source.localRect==destination.localRect;}
};
inline QRectF flippedMorphRect(QRectF rect,bool h,bool v){
    if(h)rect.moveLeft(1-rect.right());
    if(v)rect.moveTop(1-rect.bottom());
    return rect;
}
inline MorphTexturePair prepareMorphTexturePair(const MorphSprite& a,const MorphSprite& b,
                                                bool ah,bool av,bool bh,bool bv,int maxPixels=1024*1024){
    if(!a.valid()||!b.valid()||maxPixels<1)return {};
    const auto ar=flippedMorphRect(a.localRect,ah,av),br=flippedMorphRect(b.localRect,bh,bv);
    const auto extent=ar.united(br);
    if(!extent.isValid()||!std::isfinite(extent.width())||!std::isfinite(extent.height()))return {};
    const double rw=qMax(double(a.image.width())/ar.width(),double(b.image.width())/br.width())*extent.width();
    const double rh=qMax(double(a.image.height())/ar.height(),double(b.image.height())/br.height())*extent.height();
    if(!std::isfinite(rw)||!std::isfinite(rh)||rw<=0||rh<=0)return {};
    const double scale=qMin(qMin(1.0,1024.0/qMax(rw,rh)),std::sqrt(double(maxPixels)/rw/rh));
    int w=qBound(1,int(std::floor(rw*scale)),1024),h=qBound(1,int(std::floor(rh*scale)),1024);
    // Thin connectors can round their minor axis up to 1. Clamp again
    // to the actual budget even in that degenerate case.
    if(w*h>maxPixels){if(w>=h)w=qMax(1,maxPixels/h);else h=qMax(1,maxPixels/w);}
    const QSize size(w,h);
    auto normalize=[&](const MorphSprite& sprite,const QRectF& rect,bool h,bool v){
        QImage image(size,QImage::Format_ARGB32_Premultiplied);
        if(image.isNull())return MorphSprite{};
        image.fill(Qt::transparent);
        QPainter p(&image);p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF dest((rect.x()-extent.x())/extent.width()*size.width(),
                          (rect.y()-extent.y())/extent.height()*size.height(),
                          rect.width()/extent.width()*size.width(),rect.height()/extent.height()*size.height());
        p.drawImage(dest,h||v?sprite.image.mirrored(h,v):sprite.image);p.end();
        return MorphSprite{image,extent};
    };
    return {normalize(a,ar,ah,av),normalize(b,br,bh,bv)};
}
inline MorphSprite blendMorphTextures(const MorphTexturePair& pair,qreal t){
    if(!pair.valid())return {};
    if(t<=0)return pair.source;
    if(t>=1)return pair.destination;
    QImage blend(pair.source.image.size(),QImage::Format_ARGB32_Premultiplied);
    if(blend.isNull())return {};
    // QPainter opacity quantization can round both weights down on some
    // raster backends. Interpolate premultiplied channels with one shared
    // complementary fixed-point weight; opaque + opaque stays opaque.
    const QImage source=pair.source.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage destination=pair.destination.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if(source.isNull()||destination.isNull()||source.size()!=destination.size())return {};
    const unsigned b=unsigned(qBound(0,qRound(t*256),256)),a=256-b;
    // Two independent 16-bit lanes per multiply. Each weighted sum is
    // <= 255*256+128, so no carry can cross lanes. Preserve exactly the
    // previous rounding for every premultiplied R/G/B/A channel.
    constexpr quint32 lanes=0x00ff00ffu,rounding=0x00800080u;
    for(int y=0;y<blend.height();++y){
        const auto* from=reinterpret_cast<const QRgb*>(source.constScanLine(y));
        const auto* to=reinterpret_cast<const QRgb*>(destination.constScanLine(y));
        auto* out=reinterpret_cast<QRgb*>(blend.scanLine(y));
        for(int x=0;x<blend.width();++x){
            const quint32 u=from[x],v=to[x];
            const quint32 rb=(((u&lanes)*a+(v&lanes)*b+rounding)>>8)&lanes;
            const quint32 ag=(( ((u>>8)&lanes)*a+((v>>8)&lanes)*b+rounding)>>8)&lanes;
            out[x]=rb|(ag<<8);
        }
    }
    return {blend,pair.source.localRect};
}
// Compare large images and sort layer order just once per transition.
struct MorphPaintPlan {
    QVector<MorphPair> sourceOrder,destinationOrder;
    QSet<int> sameSpriteDestinations;
    QHash<int,MorphTexturePair> changedTextures;
    QImage opaqueDestinationBackground;
    bool sameBackground=false;
    bool valid=false;
};
inline MorphPaintPlan prepareMorphPaint(const MorphScene& from,const MorphScene& to,const QVector<MorphPair>& pairs){
    MorphPaintPlan plan;
    if(!from.valid()||!to.valid()||from.pageEmu!=to.pageEmu)return plan;
    QSet<int> usedFrom,usedTo;
    // Divide a hard intermediate texture budget between visible changed
    // pairs. Previously the last large image could exceed the global
    // cap and turn an otherwise valid Morph into a whole-slide Fade.
    // Original sprites remain intact for the exact endpoints.
    int remainingPairs=0;
    for(const auto& pair:pairs){
        if(pair.from>=0&&pair.from<from.objects.size()&&pair.to>=0&&pair.to<to.objects.size()&&
           from.visible[pair.from]&&to.visible[pair.to]){
            const auto& a=from.objects[pair.from];const auto& b=to.objects[pair.to];
            const auto& old=from.sprites[pair.from];const auto& next=to.sprites[pair.to];
            if(old.localRect==next.localRect&&a.flipH==b.flipH&&a.flipV==b.flipV&&old.image==next.image)
                plan.sameSpriteDestinations.insert(pair.to);
            else ++remainingPairs;
        }
    }
    constexpr qint64 maxBlendPixels=4LL*1024*1024; // 32 MiB for two premultiplied textures
    qint64 remainingPixels=maxBlendPixels;
    for(const auto& pair:pairs){
        if(pair.from< -1||pair.to< -1||(pair.from<0&&pair.to<0)||
           pair.from>=from.objects.size()||pair.to>=to.objects.size())return {};
        if(pair.from>=0){if(usedFrom.contains(pair.from))return {};usedFrom.insert(pair.from);}
        if(pair.to>=0){if(usedTo.contains(pair.to))return {};usedTo.insert(pair.to);}
        if(pair.from>=0&&pair.to>=0){
            const auto& a=from.objects[pair.from];const auto& b=to.objects[pair.to];
            const auto& old=from.sprites[pair.from];const auto& next=to.sprites[pair.to];
            const bool visible=from.visible[pair.from]&&to.visible[pair.to];
            if(visible&&!plan.sameSpriteDestinations.contains(pair.to)){
                const int allowance=int(qMin<qint64>(1024*1024,remainingPixels/qMax(1,remainingPairs)));
                auto textures=prepareMorphTexturePair(old,next,a.flipH,a.flipV,b.flipH,b.flipV,allowance);
                if(!textures.valid())return {};
                remainingPixels-=qint64(textures.source.image.width())*textures.source.image.height();
                if(remainingPixels<0)return {};
                plan.changedTextures.insert(pair.to,std::move(textures));
                --remainingPairs;
            }
        }
    }
    if(usedFrom.size()!=from.objects.size()||usedTo.size()!=to.objects.size())return {};
    plan.sourceOrder=morphPaintOrder(pairs,0);
    plan.destinationOrder=morphPaintOrder(pairs,1);
    plan.sameBackground=from.background==to.background;
    // Flatten transparency once, not on every animation frame. This makes
    // the intermediate background converge continuously to the white-backed endpoint.
    if(!plan.sameBackground&&to.background.hasAlphaChannel()){
        plan.opaqueDestinationBackground=QImage(to.background.size(),QImage::Format_RGB32);
        if(plan.opaqueDestinationBackground.isNull())return {};
        plan.opaqueDestinationBackground.fill(Qt::white);
        QPainter backing(&plan.opaqueDestinationBackground);
        backing.drawImage(0,0,to.background);
        backing.end();
    }
    plan.valid=true;return plan;
}
inline bool paintMorph(QPainter& p,const QRectF& viewport,const MorphScene& from,
                       const MorphScene& to,const MorphPaintPlan& plan,qreal progress){
    if(!plan.valid||viewport.isEmpty())return false;
    const qreal raw=qBound(qreal(0),progress,qreal(1));
    const qreal t=raw*raw*(3-2*raw);
    p.save();p.setClipRect(viewport,Qt::IntersectClip);
    p.setRenderHint(QPainter::SmoothPixmapTransform,true);
    // Use the same backing as composeMorphScene. At the destination
    // endpoint, transparent pixels must not reveal the preceding slide.
    p.fillRect(viewport,Qt::white);
    if(t>=1){
        p.drawImage(viewport,to.background);
    }else{
        p.drawImage(viewport,from.background);
        if(t>0&&!plan.sameBackground){
            const auto& background=plan.opaqueDestinationBackground.isNull()?to.background:plan.opaqueDestinationBackground;
            p.save();p.setOpacity(t);p.drawImage(viewport,background);p.restore();
        }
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
                // Preserve exact native endpoint textures; at intermediate
                // frames use a single premultiplied-alpha blended texture.
                if(t<=0)paintMorphSprite(p,viewport,from.pageEmu,old,pose,ao->flipH,ao->flipV,1);
                else if(t>=1)paintMorphSprite(p,viewport,to.pageEmu,next,pose,bo->flipH,bo->flipV,1);
                else{
                    const auto it=plan.changedTextures.constFind(pair.to);
                    if(it==plan.changedTextures.cend()){p.restore();return false;}
                    // The normalized textures share one extent. Avoid
                    // allocating and blending pixels for an object that
                    // cannot contribute to the current frame.
                    if(!morphSpriteOnPage(it.value().source.localRect,pose,to.pageEmu,viewport))continue;
                    const auto blended=blendMorphTextures(it.value(),t);
                    if(!blended.valid()){p.restore();return false;}
                    paintMorphSprite(p,viewport,to.pageEmu,blended,pose,false,false,1);
                }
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
