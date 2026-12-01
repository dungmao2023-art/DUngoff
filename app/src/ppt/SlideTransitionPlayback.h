// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QImage>
#include <QtGlobal>
#include <cmath>
namespace slideshow {
enum class TransitionKind { Cut, Fade, Push, Wipe, Dissolve, SilkWave, PrismTiles, FocusLens, InkBloom, HologramScan, Blinds, Circle, Diamond, Wheel, Checkerboard, Split, Fly, Zoom, Cover, Pull };
enum class SignatureStyle { Native, SilkWave, PrismTiles, FocusLens, InkBloom, HologramScan };
struct TransitionPlan {
    TransitionKind kind=TransitionKind::Cut;
    int durationMs=0;
    // Direction in screen coordinates, from the incoming edge.
    int dx=0,dy=0;
    int spokes=4;
};
inline TransitionPlan signaturePlan(SignatureStyle style){
    switch(style){
    case SignatureStyle::SilkWave:return {TransitionKind::SilkWave,850,0,0};
    case SignatureStyle::PrismTiles:return {TransitionKind::PrismTiles,1000,0,0};
    case SignatureStyle::FocusLens:return {TransitionKind::FocusLens,900,0,0};
    case SignatureStyle::InkBloom:return {TransitionKind::InkBloom,1100,0,0};
    case SignatureStyle::HologramScan:return {TransitionKind::HologramScan,950,0,0};
    default:return {};
    }
}
inline qreal smoothStep(qreal value){
    const qreal x=qBound(qreal(0),value,qreal(1));
    return x*x*(3-2*x);
}
inline TransitionPlan transitionPlan(const QJsonObject& slide){
    TransitionPlan p;
    const auto type=slide.value("transitionType").toString();
    const auto sub=slide.value("transitionSubtype").toString();
    const auto duration=slide.value("transitionDuration");
    if(!duration.isDouble()||!std::isfinite(duration.toDouble())||duration.toDouble()<=0)return p;
    p.durationMs=qBound(1,int(qMin(10000.0,duration.toDouble())),10000);
    if(type=="Fade"&&sub=="CrossFade")p.kind=TransitionKind::Fade;
    else if(type=="Dissolve"&&(sub.isEmpty()||sub=="Default"))p.kind=TransitionKind::Dissolve;
    else if(type=="PushWipe"){
        if(sub=="FromLeft")p.dx=-1;
        else if(sub=="FromRight")p.dx=1;
        else if(sub=="FromTop")p.dy=-1;
        else if(sub=="FromBottom")p.dy=1;
        else return {};
        p.kind=TransitionKind::Push;
    }else if(type=="BarWipe"&&slide.value("transitionDirection").isBool()){
        const int sign=slide.value("transitionDirection").toBool()?-1:1;
        if(sub=="LeftToRight")p.dx=sign;
        else if(sub=="TopToBottom")p.dy=sign;
        else return {};
        p.kind=TransitionKind::Wipe;
    }else if(type=="BlindWipe"&&(sub=="Vertical"||sub=="Horizontal")){
        p.kind=TransitionKind::Blinds;p.dx=sub=="Vertical"?1:0;
    }else if(type=="EllipseWipe"&&(sub=="Horizontal"||sub=="Circle")){
        p.kind=TransitionKind::Circle;
    }else if(type=="IrisWipe"&&sub=="Diamond"){
        p.kind=TransitionKind::Diamond;
    }else if(type=="PineWheelWipe"&&sub=="4Blade"){
        p.kind=TransitionKind::Wheel;
    }else if(type=="CheckerBoardWipe"&&(sub=="Across"||sub=="Down")){
        p.kind=TransitionKind::Checkerboard;p.dx=sub=="Across"?1:0;
    }else if(type=="BarnDoorWipe"&&(sub=="Vertical"||sub=="Horizontal")){
        p.kind=TransitionKind::Split;p.dx=sub=="Vertical"?1:0;
    }else return {};
    if((p.kind==TransitionKind::Circle||p.kind==TransitionKind::Diamond||p.kind==TransitionKind::Split)&&
       slide.value("transitionDirection").isBool()&&!slide.value("transitionDirection").toBool())return {};
    return p;
}
inline bool isObjectMotion(const TransitionPlan& plan){
    return plan.kind==TransitionKind::Fly||plan.kind==TransitionKind::Zoom;
}
// Draw an isolated transparent object bitmap at its native position. The
// caller composites the remaining layers in their original z-order.
inline void paintMotionLayer(QPainter& painter,const QRectF& slide,const QImage& layer,
                             const QRect& bounds,const TransitionPlan& plan,qreal progress){
    if(layer.isNull()||bounds.isEmpty()||progress<=0)return;
    const qreal t=qBound(qreal(0),progress,qreal(1));
    const qreal sx=slide.width()/layer.width(),sy=slide.height()/layer.height();
    QRectF target(slide.left()+bounds.x()*sx,slide.top()+bounds.y()*sy,bounds.width()*sx,bounds.height()*sy);
    if(plan.kind==TransitionKind::Fly){
        const qreal dx=plan.dx<0?slide.left()-target.right():plan.dx>0?slide.right()-target.left():0;
        const qreal dy=plan.dy<0?slide.top()-target.bottom():plan.dy>0?slide.bottom()-target.top():0;
        target.translate(dx*(1-t),dy*(1-t));
    }else if(plan.kind==TransitionKind::Zoom){
        const auto center=target.center();target.setSize(target.size()*t);target.moveCenter(center);
    }
    painter.save();painter.setClipRect(slide,Qt::IntersectClip);painter.drawImage(target,layer,QRectF(bounds));painter.restore();
}
// Shared geometric reveal mask for the retained and raster players.
inline QPainterPath transitionRevealMask(const QRectF& r,const TransitionPlan& plan,qreal progress){
    const qreal t=qBound(qreal(0),progress,qreal(1));
    if(t<=0)return {};
    if(t>=1){QPainterPath full;full.addRect(r);return full;}
    QPainterPath mask;mask.setFillRule(Qt::WindingFill);
    const auto center=r.center();
    if(plan.kind==TransitionKind::Blinds){
        constexpr int count=8;
        for(int i=0;i<count;++i){
            if(plan.dx)mask.addRect(QRectF(r.left()+i*r.width()/count,r.top(),r.width()*t/count,r.height()));
            else mask.addRect(QRectF(r.left(),r.top()+i*r.height()/count,r.width(),r.height()*t/count));
        }
    }else if(plan.kind==TransitionKind::Circle){
        const qreal radius=std::hypot(r.width(),r.height())*.5*t;
        mask.addEllipse(center,radius,radius);
    }else if(plan.kind==TransitionKind::Diamond){
        mask.moveTo(center+QPointF(0,-r.height()*t));mask.lineTo(center+QPointF(r.width()*t,0));
        mask.lineTo(center+QPointF(0,r.height()*t));mask.lineTo(center-QPointF(r.width()*t,0));mask.closeSubpath();
    }else if(plan.kind==TransitionKind::Wheel){
        const qreal radius=std::hypot(r.width(),r.height())*.5+1;
        const QRectF disk(center-QPointF(radius,radius),QSizeF(2*radius,2*radius));
        const int spokes=qBound(1,plan.spokes,8);
        const qreal sector=360.0/spokes;
        for(int i=0;i<spokes;++i){mask.moveTo(center);mask.arcTo(disk,sector*i,sector*t);mask.closeSubpath();}
    }else if(plan.kind==TransitionKind::Checkerboard){
        constexpr int cols=10,rows=6;
        for(int y=0;y<rows;++y)for(int x=0;x<cols;++x){
            const qreal phase=(x+y)%2?.3:0;
            const qreal f=qBound(qreal(0),(t-phase)/(1-phase),qreal(1));
            const QRectF cell(r.left()+x*r.width()/cols,r.top()+y*r.height()/rows,r.width()/cols,r.height()/rows);
            mask.addRect(QRectF(cell.topLeft(),QSizeF(cell.width()*(plan.dx?f:1),cell.height()*(plan.dx?1:f))));
        }
    }else{
        if(plan.dy<0){
            if(plan.dx){
                const qreal w=r.width()*t/2;
                mask.addRect(QRectF(r.left(),r.top(),w,r.height()));
                mask.addRect(QRectF(r.right()-w,r.top(),w,r.height()));
            }else{
                const qreal h=r.height()*t/2;
                mask.addRect(QRectF(r.left(),r.top(),r.width(),h));
                mask.addRect(QRectF(r.left(),r.bottom()-h,r.width(),h));
            }
        }else if(plan.dx)mask.addRect(QRectF(center.x()-r.width()*t/2,r.top(),r.width()*t,r.height()));
        else mask.addRect(QRectF(r.left(),center.y()-r.height()*t/2,r.width(),r.height()*t));
    }
    return mask;
}
// Pure renderer; input images are immutable. Unknown transitions use a cut.
inline void paintTransition(QPainter& painter,const QRectF& r,const QImage& oldFrame,
                            const QImage& newFrame,const TransitionPlan& plan,qreal progress){
    const qreal t=qBound(qreal(0),progress,qreal(1));
    painter.save();painter.setClipRect(r,Qt::IntersectClip);
    if(plan.kind==TransitionKind::Cut||oldFrame.isNull()||t>=1){
        painter.drawImage(r,newFrame);painter.restore();return;
    }
    if(t<=0){painter.drawImage(r,oldFrame);painter.restore();return;}
    if(plan.kind==TransitionKind::Push||plan.kind==TransitionKind::Cover||plan.kind==TransitionKind::Pull){
        const QPointF offset(plan.dx*r.width(),plan.dy*r.height());
        if(plan.kind==TransitionKind::Pull){
            painter.drawImage(r,newFrame);
            painter.drawImage(r.translated(-offset*t),oldFrame);
        }else{
            painter.drawImage(plan.kind==TransitionKind::Cover?r:r.translated(-offset*t),oldFrame);
            painter.drawImage(r.translated(offset*(1-t)),newFrame);
        }
    }else{
        painter.drawImage(r,oldFrame);
        if(plan.kind==TransitionKind::Fade){
            painter.setOpacity(t);painter.drawImage(r,newFrame);
        }else if(plan.kind==TransitionKind::Wipe){
            QRectF clip=r;
            if(plan.dx!=0){clip.setWidth(r.width()*t);if(plan.dx>0)clip.moveRight(r.right());}
            else{clip.setHeight(r.height()*t);if(plan.dy>0)clip.moveBottom(r.bottom());}
            painter.setClipRect(clip,Qt::IntersectClip);painter.drawImage(r,newFrame);
        }else if(plan.kind==TransitionKind::Blinds||plan.kind==TransitionKind::Circle||
                 plan.kind==TransitionKind::Diamond||plan.kind==TransitionKind::Wheel||
                 plan.kind==TransitionKind::Checkerboard||plan.kind==TransitionKind::Split){
            const auto mask=transitionRevealMask(r,plan,t);
            painter.setClipPath(mask,Qt::IntersectClip);painter.drawImage(r,newFrame);
        }else if(plan.kind==TransitionKind::SilkWave){
            // Alternating silk ribbons reveal the destination with a travelling phase.
            QPainterPath clip;
            constexpr int bands=18;
            for(int band=0;band<bands;++band){
                const qreal phase=.23*band/(bands-1);
                const qreal reveal=smoothStep((t-phase)/.77);
                const qreal w=r.width()*reveal;
                if(w<=0)continue;
                const qreal y=r.top()+band*r.height()/bands;
                const qreal x=band%2?r.right()-w:r.left();
                clip.addRect(QRectF(x,y,w,r.height()/bands+.01));
            }
            painter.setClipPath(clip,Qt::IntersectClip);painter.drawImage(r,newFrame);
        }else if(plan.kind==TransitionKind::PrismTiles){
            // Each tile flips around its centre in a diagonal wave, with a shaded edge.
            constexpr int cols=12,rows=7;
            const QRectF source(0,0,newFrame.width(),newFrame.height());
            for(int y=0;y<rows;++y)for(int x=0;x<cols;++x){
                const qreal phase=.36*(x+y)/qreal(cols+rows-2);
                const qreal f=smoothStep((t-phase)/.64);
                if(f<=0)continue;
                const QRectF cell(r.left()+x*r.width()/cols,r.top()+y*r.height()/rows,
                                  r.width()/cols,r.height()/rows);
                painter.save();painter.setClipRect(cell,Qt::IntersectClip);
                if(f<.5){
                    painter.fillRect(cell,QColor(0,0,0,qRound(65*f*2)));
                }else{
                    painter.fillRect(cell,Qt::black);
                    const qreal scale=(f-.5)*2;
                    const QRectF target(cell.center().x()-cell.width()*scale/2,cell.top(),
                                        cell.width()*scale,cell.height());
                    const QRectF src(x*source.width()/cols,y*source.height()/rows,
                                     source.width()/cols,source.height()/rows);
                    if(scale>0)painter.drawImage(target,newFrame,src);
                }
                painter.restore();
            }
        }else if(plan.kind==TransitionKind::FocusLens){
            // Gentle optical zoom, revealed by an expanding circular aperture.
            const qreal eased=smoothStep(t);
            const qreal radius=std::hypot(r.width(),r.height())*.5*eased;
            QPainterPath aperture;aperture.addEllipse(r.center(),radius,radius);
            painter.setClipPath(aperture,Qt::IntersectClip);
            const qreal scale=1.12-.12*eased;
            const QSizeF sz=r.size()*scale;
            const QRectF zoomed(r.center()-QPointF(sz.width()/2,sz.height()/2),sz);
            painter.drawImage(zoomed,newFrame);
        }else if(plan.kind==TransitionKind::InkBloom){
            // Overlapping irregular ink blooms. Use winding fill to avoid holes
            // where separate droplets meet, without per-frame randomness.
            QPainterPath ink;ink.setFillRule(Qt::WindingFill);
            const qreal extent=std::hypot(r.width(),r.height());
            for(int drop=0;drop<7;++drop){
                const qreal phase=drop*.033;
                const qreal f=smoothStep((t-phase)/(1-phase));
                if(f<=0)continue;
                const QPointF centre(r.left()+r.width()*(.12+.76*((drop*37)%7)/6.0),
                                     r.top()+r.height()*(.18+.64*((drop*13)%7)/6.0));
                QPainterPath blob;
                for(int k=0;k<=48;++k){
                    const qreal angle=k*6.283185307179586/48;
                    const qreal radius=extent*.72*f*(1+.12*std::sin(angle*5+drop)+.07*std::cos(angle*9-drop));
                    const QPointF point=centre+QPointF(radius*std::cos(angle),radius*std::sin(angle));
                    if(k==0)blob.moveTo(point);else blob.lineTo(point);
                }
                blob.closeSubpath();ink.addPath(blob);
            }
            painter.setClipPath(ink,Qt::IntersectClip);painter.drawImage(r,newFrame);
        }else if(plan.kind==TransitionKind::HologramScan){
            // A soft diagonal scanning edge reveals alternating scanline bands.
            // No flashing or periodic full-screen brightness change.
            const qreal edge=smoothStep(t)*(r.width()+r.height()*.25);
            constexpr int bands=32;
            for(int band=0;band<bands;++band){
                const qreal y=r.top()+r.height()*band/bands;
                const qreal width=qBound(qreal(0),edge-r.height()*.25*band/bands,r.width());
                if(width<=0)continue;
                const QRectF stripe(r.left(),y,width,r.height()/bands+.01);
                painter.save();painter.setClipRect(stripe,Qt::IntersectClip);painter.drawImage(r,newFrame);
                const qreal glowWidth=qMin(width,r.width()*.045);
                QLinearGradient glow(stripe.right()-glowWidth,y,stripe.right(),y);
                glow.setColorAt(0,QColor(70,220,255,0));
                glow.setColorAt(1,QColor(120,230,255,qRound(85*std::sin(t*3.141592653589793))));
                painter.fillRect(QRectF(stripe.right()-glowWidth,y,glowWidth,stripe.height()),glow);
                painter.restore();
            }
        }else if(plan.kind==TransitionKind::Dissolve){
            // Fixed deterministic permutation of 1024 cells. No per-frame random flicker.
            QPainterPath clip;
            for(int i=0;i<1024;++i){
                const int rank=(i*613+193)&1023;
                if(rank>=int(t*1024))continue;
                const qreal x=r.left()+(i%32)*r.width()/32;
                const qreal y=r.top()+(i/32)*r.height()/32;
                clip.addRect(QRectF(x,y,r.width()/32,r.height()/32));
            }
            painter.setClipPath(clip,Qt::IntersectClip);painter.drawImage(r,newFrame);
        }
    }
    painter.restore();
}
}
