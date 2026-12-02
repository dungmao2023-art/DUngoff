// SPDX-License-Identifier: MPL-2.0
// Native OOXML scene preview. No LibreOfficeKit, browser or network.
#include "NativePlayer.h"
#include "model/SceneModel.h"
#include "model/TimingModel.h"
#include "model/AnimationSchedule.h"
#include <QMouseEvent>
#include "model/SceneMorph.h"
#include "model/NativeTransition.h"
#include "model/DeckAudit.h"
#include <QJsonDocument>
#include <QSaveFile>
#include <cstdio>
#include "SlideNavigation.h"
#include <QMatrix4x4>
#include <QQuickItem>
#include "PptxAutomaticPlayback.h"
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QScreen>
#include <QQuickWindow>
#include <QQuickPaintedItem>
#include <QPainter>
#include <QPolygonF>
#include <QTextLayout>
#include <QTextCharFormat>
#include <QFontMetricsF>
#include <vector>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QTimer>
#include <QEventLoop>
#include <QDebug>
#include <QCache>
#include <QtMath>
#include <memory>
#include <utility>
#include <cmath>

using namespace dung::pptmodel;
namespace {
constexpr qreal kWidth=1280;
// The retained scene uses the same elapsed-time semantics for animations
// and transitions. A blank screen must not consume either timeline.
class PlaybackClock {
public:
    void start(){m_clock.start();m_hold.reset();}
    qint64 elapsed()const{return m_clock.isValid()?m_hold.elapsed(m_clock.elapsed()):0;}
    void hold(){if(m_clock.isValid())m_hold.hold(m_clock.elapsed());}
    void resume(){if(m_clock.isValid())m_hold.resume(m_clock.elapsed());}
private:
    QElapsedTimer m_clock;
    slideshow::PlaybackHold m_hold;
};
class PoseScale final : public QQuickTransform {
public:
    explicit PoseScale(QQuickItem* item):QQuickTransform(item){appendToItem(item);}
    void setFactors(qreal x,qreal y,QSizeF size){
        if(m_x==x&&m_y==y&&m_size==size)return;
        m_x=x;m_y=y;m_size=size;update();
    }
    void applyTo(QMatrix4x4* matrix)const override{
        matrix->translate(m_size.width()/2,m_size.height()/2);
        matrix->scale(m_x,m_y,1);
        matrix->translate(-m_size.width()/2,-m_size.height()/2);
    }
private:
    qreal m_x=1,m_y=1;QSizeF m_size;
};
// Decode enough source pixels for the visible cropped region, bounded
// by the same per-image resolution cap as ordinary pictures.
QSize pictureDecodeSize(const SceneNode& node,QSize target){
    return QSize(qBound(1,qCeil(target.width()/qMax(qreal(.001),node.imageCrop.width())),2048),
                 qBound(1,qCeil(target.height()/qMax(qreal(.001),node.imageCrop.height())),2048));
}
// Layout each paragraph with explicit character formats in logical pixels.
// Qt handles shaping, Vietnamese combining marks, wrapping and bidi.
void drawRichText(QPainter* p,const SceneNode& node,const QRectF& rect,qreal scale,const QFont& base){
    if(rect.isEmpty())return;
    struct Paragraph {std::unique_ptr<QTextLayout> layout;qreal y=0;};
    std::vector<Paragraph> paragraphs;
    qreal height=0;int offset=0;
    for(const auto& text:node.text.split('\n')){
        if(height>rect.height()+2048)break;
        auto layout=std::make_unique<QTextLayout>(text,base);
        QTextOption option;option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        if(node.alignment=="ctr")option.setAlignment(Qt::AlignHCenter);
        else if(node.alignment=="r")option.setAlignment(Qt::AlignRight);
        else if(node.alignment=="just")option.setAlignment(Qt::AlignJustify);
        else option.setAlignment(Qt::AlignLeft);
        layout->setTextOption(option);
        QList<QTextLayout::FormatRange> formats;
        for(const auto& run:node.textRuns){
            const int first=qMax(offset,run.start),last=qMin(offset+int(text.size()),run.start+run.length);
            if(first>=last)continue;
            QTextCharFormat style;QFont font=base;
            if(!run.family.isEmpty())font.setFamily(run.family);
            if(run.pt>0)font.setPixelSize(qBound(1,qRound(run.pt*12700*scale),512));
            if(run.bold>=0)font.setBold(run.bold!=0);
            if(run.italic>=0)font.setItalic(run.italic!=0);
            if(run.underline>=0)font.setUnderline(run.underline!=0);
            if(run.strike>=0)font.setStrikeOut(run.strike!=0);
            style.setFont(font);
            style.setForeground(run.color.isValid()?run.color:node.textColor.isValid()?node.textColor:QColor(Qt::black));
            formats.append({first-offset,last-first,style});
        }
        layout->setFormats(formats);layout->beginLayout();
        qreal h=0;int count=0;
        while(count++<4096){
            auto line=layout->createLine();if(!line.isValid())break;
            line.setLineWidth(rect.width());line.setPosition(QPointF(0,h));h+=line.height();
            if(h>rect.height()+2048)break;
        }
        layout->endLayout();
        if(h<=0)h=QFontMetricsF(base).height();
        paragraphs.push_back({std::move(layout),height});height+=h;offset+=int(text.size())+1;
    }
    qreal y=rect.y();
    if(node.anchor=="ctr")y+=qMax(qreal(0),(rect.height()-height)/2);
    else if(node.anchor=="b")y+=qMax(qreal(0),rect.height()-height);
    p->save();p->setClipRect(rect,Qt::IntersectClip);
    for(const auto& paragraph:paragraphs)paragraph.layout->draw(p,QPointF(rect.x(),y+paragraph.y));
    p->restore();
}
// Shared painter for leaf nodes and bounded composite group textures.
void drawNode(QPainter* p,const SceneNode& node,const QImage& image,qreal emuScale,const QRectF& rect){
        p->save();
        p->translate(rect.center());p->scale(node.flipH?-1:1,node.flipV?-1:1);p->translate(-rect.center());
        if(!image.isNull()){
            const auto crop=node.imageCrop;
            const QRectF source(crop.x()*image.width(),crop.y()*image.height(),
                                crop.width()*image.width(),crop.height()*image.height());
            p->drawImage(rect,image,source);
        }
        else if(node.kind=="cxnSp"&&node.connectorSupported&&
                (node.geometry=="line"||node.geometry=="bentConnector3")){
            if(node.stroke.isValid()){
                const qreal stroke=qMax(qreal(.5),node.strokeEmu*emuScale);
                p->setPen(QPen(node.stroke,stroke,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                QPointF start=rect.topLeft(),end=rect.bottomRight();
                if(rect.width()<=stroke+0.01)start.setX(rect.center().x()),end.setX(rect.center().x());
                if(rect.height()<=stroke+0.01)start.setY(rect.center().y()),end.setY(rect.center().y());
                QPainterPath line;line.moveTo(start);
                if(node.geometry=="bentConnector3"){
                    const qreal x=start.x()+(end.x()-start.x())*node.connectorBend;
                    line.lineTo(x,start.y());line.lineTo(x,end.y());
                }
                line.lineTo(end);p->drawPath(line);
            }
        }
        else if(node.kind=="pic"||node.kind=="grpSp"||node.kind=="graphicFrame"||
                node.kind=="cxnSp"||(node.geometry!="rect"&&node.geometry!="ellipse"&&
                node.geometry!="roundRect"&& !node.geometry.isEmpty())){
            p->setPen(QPen(QColor("#b45309"),1,Qt::DashLine));
            p->setBrush(QColor(245,158,11,28));p->drawRect(rect.adjusted(1,1,-1,-1));
            p->setFont(QFont("Sans Serif",9));
            p->drawText(rect,Qt::AlignCenter|Qt::TextWordWrap,QStringLiteral("Chưa hỗ trợ: ")+node.name);
        }else{
            if(!node.gradient.stops.isEmpty()){
                const qreal radians=node.gradient.angle/60000.*3.14159265358979323846/180.;
                const QPointF axis(std::cos(radians),std::sin(radians));
                const QRectF area=node.gradient.scaled?QRectF(0,0,1,1):rect;
                const qreal half=(qAbs(axis.x())*area.width()+qAbs(axis.y())*area.height())/2;
                QLinearGradient gradient(area.center()-axis*half,area.center()+axis*half);
                if(node.gradient.scaled)gradient.setCoordinateMode(QGradient::ObjectBoundingMode);
                for(const auto& stop:node.gradient.stops)gradient.setColorAt(stop.first,stop.second);
                p->setBrush(QBrush(gradient));
            }else p->setBrush(node.fill.isValid()?QBrush(node.fill):QBrush(Qt::NoBrush));
            p->setPen(node.stroke.isValid()?QPen(node.stroke,1):QPen(Qt::NoPen));
            if(node.geometry=="ellipse")p->drawEllipse(rect);
            else if(node.geometry=="roundRect"){
                const qreal radius=qMin(rect.width(),rect.height())*node.roundRectAdjust;
                p->drawRoundedRect(rect,radius,radius);
            }
            else p->drawRect(rect);
            if(!node.text.isEmpty()){
                QFont font(node.fontFamily.isEmpty()?QStringLiteral("Sans Serif"):node.fontFamily);
                const qreal pt=node.fontPt>0?node.fontPt:18;
                font.setPixelSize(qBound(1,qRound(pt*12700*emuScale),512));
                font.setBold(node.bold);p->setFont(font);
                p->setPen(node.textColor.isValid()?node.textColor:QColor(Qt::black));
                int flags=Qt::TextWordWrap;
                if(node.alignment=="ctr")flags|=Qt::AlignHCenter;
                else if(node.alignment=="r")flags|=Qt::AlignRight;
                else if(node.alignment=="just")flags|=Qt::AlignJustify;
                else flags|=Qt::AlignLeft;
                if(node.anchor=="ctr")flags|=Qt::AlignVCenter;
                else if(node.anchor=="b")flags|=Qt::AlignBottom;
                else flags|=Qt::AlignTop;
                const auto textRect=rect.adjusted(node.insetLeft*emuScale,node.insetTop*emuScale,
                    -node.insetRight*emuScale,-node.insetBottom*emuScale);
                if(!textRect.isEmpty()){
                    if(!node.textRuns.isEmpty())drawRichText(p,node,textRect,emuScale,font);
                    else p->drawText(textRect,flags,node.text);
                }
            }
        }
        p->restore();
}
// All slide and group pictures share one bounded decoded/effected cache.
QImage cachedSceneImage(const PresentationModel& model,const SceneNode& node,QSize decodeSize,QCache<QString,QImage>& cache){
    const QString key=node.mediaPart+":"+QString::number(decodeSize.width())+"x"+QString::number(decodeSize.height())+pictureEffectsKey(node.pictureEffects);
    if(const auto* cached=cache.object(key))return *cached;
    QImage image=applyPictureEffects(decodeSceneImage(model,node.mediaPart,decodeSize),node.pictureEffects);
    if(!image.isNull()){
        const auto kib=qMax(qint64(1),qint64((image.sizeInBytes()+1023)/1024));
        if(kib<=cache.maxCost())cache.insert(key,new QImage(image),qsizetype(kib));
    }
    return image;
}
bool paintGroupChildren(QPainter& painter,const PresentationModel& model,const SceneNode& group,qreal s,int depth,QCache<QString,QImage>& cache,bool& complete){
    if(depth>16||group.groupChildBounds.isEmpty()||group.children.isEmpty())return false;
    painter.save();
    painter.scale(group.bounds.width()/group.groupChildBounds.width(),group.bounds.height()/group.groupChildBounds.height());
    painter.translate(-group.groupChildBounds.x()*s,-group.groupChildBounds.y()*s);
    for(const auto& child:group.children){
        if(child.hidden||!child.hasTransform||child.bounds.isEmpty())continue;
        const QRectF b(child.bounds.topLeft()*s,child.bounds.size()*s);
        painter.save();
        painter.translate(b.center());painter.rotate(child.rotation);painter.translate(-b.width()/2,-b.height()/2);
        if(child.kind=="grpSp"){
            painter.translate(b.width()/2,b.height()/2);
            painter.scale(child.flipH?-1:1,child.flipV?-1:1);
            painter.translate(-b.width()/2,-b.height()/2);
            if(!paintGroupChildren(painter,model,child,s,depth+1,cache,complete)){
                painter.restore();painter.restore();return false;
            }
        }else{
            QImage image;
            if(!child.mediaPart.isEmpty()){
                const QSize target(qBound(1,qCeil(b.width()),2048),qBound(1,qCeil(b.height()),2048));
                image=cachedSceneImage(model,child,pictureDecodeSize(child,target),cache);
                if(image.isNull())complete=false;
            }
            drawNode(&painter,child,image,s,QRectF(QPointF(),b.size()));
        }
        painter.restore();
    }
    painter.restore();return true;
}
QImage renderGroupTexture(const PresentationModel& model,const SceneNode& group,QSize texture,qreal s,QCache<QString,QImage>& cache,bool& complete){
    if(texture.isEmpty()||group.bounds.isEmpty()||group.groupChildBounds.isEmpty())return {};
    QImage image(texture,QImage::Format_ARGB32_Premultiplied);if(image.isNull())return {};
    image.fill(Qt::transparent);
    QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.scale(texture.width()/(group.bounds.width()*s),texture.height()/(group.bounds.height()*s));
    const bool ok=paintGroupChildren(painter,model,group,s,0,cache,complete);painter.end();
    return ok?image:QImage{};
}
// Bounded alpha-mask blur, evaluated once when a slide is loaded.
// The mask follows the authored crop and flips, never paints a solid box
// around transparent source pixels. Three box passes approximate a blur.
struct ShadowRaster {QImage image;QRectF bounds;};
ShadowRaster pictureShadowRaster(const SceneNode& node,const QImage& source,QSizeF size,qreal scale){
    if(!node.shadow.color.isValid()||source.isNull()||size.isEmpty())return {};
    const qreal ratio=qMin(qreal(1),1024./qMax(size.width(),size.height()));
    const QSize pixels(qMax(1,qCeil(size.width()*ratio)),qMax(1,qCeil(size.height()*ratio)));
    const int radius=qCeil(node.shadow.blur*scale*ratio/2);
    if(radius>64)return {};
    const int pad=radius*3+2,w=pixels.width()+2*pad,h=pixels.height()+2*pad;
    if(qint64(w)*h>2*1024*1024)return {};
    QImage mask(w,h,QImage::Format_ARGB32_Premultiplied);
    if(mask.isNull())return {};
    mask.fill(Qt::transparent);
    {
        QPainter painter(&mask);painter.setRenderHint(QPainter::SmoothPixmapTransform);
        QRectF target(pad,pad,pixels.width(),pixels.height());
        painter.translate(target.center());painter.scale(node.flipH?-1:1,node.flipV?-1:1);painter.translate(-target.center());
        const auto c=node.imageCrop;
        painter.drawImage(target,source,QRectF(c.x()*source.width(),c.y()*source.height(),c.width()*source.width(),c.height()*source.height()));
    }
    QVector<int> alpha(w*h),scratch(w*h);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)alpha[y*w+x]=qAlpha(mask.pixel(x,y));
    auto blur=[&](bool horizontal){
        const int lines=horizontal?h:w,length=horizontal?w:h;
        auto index=[&](int line,int i){return horizontal?line*w+i:i*w+line;};
        for(int line=0;line<lines;++line){
            int sum=0;
            for(int i=0;i<=radius&&i<length;++i)sum+=alpha[index(line,i)];
            for(int i=0;i<length;++i){
                scratch[index(line,i)]=sum/(2*radius+1);
                if(i-radius>=0)sum-=alpha[index(line,i-radius)];
                if(i+radius+1<length)sum+=alpha[index(line,i+radius+1)];
            }
        }
        alpha.swap(scratch);
    };
    if(radius)for(int pass=0;pass<3;++pass){blur(true);blur(false);}
    const auto color=node.shadow.color;
    for(int y=0;y<h;++y){
        auto* line=reinterpret_cast<QRgb*>(mask.scanLine(y));
        for(int x=0;x<w;++x)line[x]=qPremultiply(qRgba(color.red(),color.green(),color.blue(),alpha[y*w+x]*color.alpha()/255));
    }
    const qreal angle=(node.shadow.direction/60000.-(node.shadow.rotate?0:node.rotation))*3.14159265358979323846/180.;
    const QPointF delta(std::cos(angle)*node.shadow.distance*scale,std::sin(angle)*node.shadow.distance*scale);
    return {mask,QRectF(delta-QPointF(pad/ratio,pad/ratio),QSizeF(w/ratio,h/ratio))};
}
ShadowRaster textShadowRaster(const SceneNode& node,QSizeF size,qreal scale){
    if(size.isEmpty()||node.text.isEmpty()||!node.shadow.color.isValid())return {};
    const qreal ratio=qMin(qreal(1),1024./qMax(size.width(),size.height()));
    const QSize pixels(qMax(1,qCeil(size.width()*ratio)),qMax(1,qCeil(size.height()*ratio)));
    QImage glyphs(pixels,QImage::Format_ARGB32_Premultiplied);
    if(glyphs.isNull())return {};
    glyphs.fill(Qt::transparent);
    SceneNode mask=node;
    mask.fill=QColor();mask.stroke=QColor();mask.gradient=LinearShapeFill{};
    {
        QPainter p(&glyphs);p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::TextAntialiasing);
        p.scale(pixels.width()/size.width(),pixels.height()/size.height());
        drawNode(&p,mask,QImage{},scale,QRectF(QPointF(),size));
    }
    // drawNode already applied the flips. Do not repeat them on the glyph mask.
    mask.flipH=false;mask.flipV=false;mask.imageCrop=QRectF(0,0,1,1);
    return pictureShadowRaster(mask,glyphs,size,scale);
}
class Surface final : public QQuickPaintedItem {
public:
    explicit Surface(const QColor& color,QQuickItem* parent,QImage image={}):QQuickPaintedItem(parent),m_background(color),m_image(std::move(image)){}
    Surface(const SceneNode& node,QImage image,qreal emuScale,QQuickItem* parent):
        QQuickPaintedItem(parent),m_node(node),m_image(std::move(image)),m_emuScale(emuScale),m_isNode(true){
        setTransformOrigin(QQuickItem::Center);
        setAntialiasing(true);
    }
    void installShadow(const ShadowRaster& shadow){
        if(shadow.image.isNull())return;
        m_shadow=new Surface(QColor(Qt::transparent),this,shadow.image);
        m_shadow->setPosition(shadow.bounds.topLeft());m_shadow->setSize(shadow.bounds.size());
        m_shadow->setTextureSize(shadow.image.size());m_shadow->setZ(-1);
    }
    bool hasShadow()const{return m_shadow!=nullptr;}
    void setReveal(const slideshow::TransitionPlan& plan,qreal fraction){
        fraction=qBound(qreal(0),fraction,qreal(1));
        if(m_reveal.kind==plan.kind&&m_reveal.dx==plan.dx&&m_reveal.dy==plan.dy&&m_reveal.spokes==plan.spokes&&m_revealFraction==fraction)return;
        m_reveal=plan;m_revealFraction=fraction;if(m_shadow)m_shadow->setVisible(fraction>=1);update();
    }
    void paint(QPainter* p) override{
        p->setRenderHint(QPainter::Antialiasing);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF rect(0,0,width(),height());
        if(!m_isNode){p->fillRect(rect,m_background);if(!m_image.isNull())p->drawImage(rect,m_image);return;}
        if(m_revealFraction<=0)return;
        if(m_revealFraction<1){
            QPainterPath mask;mask.setFillRule(Qt::WindingFill);
            if(m_reveal.kind==slideshow::TransitionKind::Dissolve){
                for(int i=0;i<1024;++i)if(((i*613+193)&1023)<int(m_revealFraction*1024))
                    mask.addRect(QRectF((i%32)*rect.width()/32,(i/32)*rect.height()/32,rect.width()/32,rect.height()/32));
            }else mask=slideshow::transitionRevealMask(rect,m_reveal,m_revealFraction);
            p->setClipPath(mask,Qt::IntersectClip);
        }
        drawNode(p,m_node,m_image,m_emuScale,rect);

    }
private:
    Surface* m_shadow=nullptr;
    QColor m_background;
    SceneNode m_node;
    QImage m_image;
    qreal m_emuScale=1;
    bool m_isNode=false;
    slideshow::TransitionPlan m_reveal;
    qreal m_revealFraction=1;
};
static bool usesRevealMask(slideshow::TransitionKind kind){
    using K=slideshow::TransitionKind;
    return kind==K::Dissolve||kind==K::Split||kind==K::Blinds||kind==K::Checkerboard||
           kind==K::Circle||kind==K::Diamond||kind==K::Wheel;
}
class DissolveMask final : public QQuickPaintedItem {
public:
    DissolveMask(QImage frame,const slideshow::TransitionPlan& plan,QQuickItem* parent):QQuickPaintedItem(parent),m_frame(std::move(frame)),m_plan(plan){setAntialiasing(false);}
    void setProgress(qreal progress){m_progress=qBound(qreal(0),progress,qreal(1));update();}
    void paint(QPainter* p) override{
        const QRectF rect=boundingRect();
        if(m_frame.isNull()||rect.isEmpty()||m_progress>=1)return;
        QPainterPath mask;mask.setFillRule(Qt::WindingFill);
        if(m_plan.kind!=slideshow::TransitionKind::Dissolve){
            QPainterPath full;full.addRect(rect);
            mask=full.subtracted(slideshow::transitionRevealMask(rect,m_plan,m_progress));
        }else for(int i=0;i<1024;++i){
            if(((i*613+193)&1023)<int(m_progress*1024))continue;
            mask.addRect(QRectF((i%32)*rect.width()/32,(i/32)*rect.height()/32,rect.width()/32,rect.height()/32));
        }
        p->setClipPath(mask);p->drawImage(rect,m_frame);
    }
private:
    QImage m_frame;
    slideshow::TransitionPlan m_plan;
    qreal m_progress=0;
};
// Signature transitions reuse the existing QPainter compositor for two
// bounded scene snapshots; ordinary object animations stay retained.
class SignatureFrame final : public QQuickPaintedItem {
public:
    SignatureFrame(QImage before,QImage after,slideshow::TransitionPlan plan,QQuickItem* parent):
        QQuickPaintedItem(parent),m_before(std::move(before)),m_after(std::move(after)),m_plan(plan){}
    void setProgress(qreal progress){m_progress=progress;update();}
    void paint(QPainter* p)override{
        slideshow::paintTransition(*p,boundingRect(),m_before,m_after,m_plan,m_progress);
    }
private:
    QImage m_before,m_after;
    slideshow::TransitionPlan m_plan;
    qreal m_progress=0;
};
// A lightweight retained control strip, separate from the slide scene.
// It is created only for group preview, never in ordinary presentation mode.
class AnimationScrubber final : public QQuickPaintedItem {
public:
    explicit AnimationScrubber(QQuickItem* parent):QQuickPaintedItem(parent){setAntialiasing(true);setZ(10000);}
    QRectF track()const{return QRectF(76,24,qMax(qreal(1),width()-212),8);}
    int timeAt(qreal x)const{
        const auto r=track();
        return qRound(qBound(qreal(0),(x-r.left())/r.width(),qreal(1))*m_span);
    }
    void setTime(int elapsed,int span,bool playing){
        if(m_elapsed==elapsed&&m_span==span&&m_playing==playing)return;
        m_elapsed=elapsed;m_span=span;m_playing=playing;update();
    }
    void paint(QPainter* p)override{
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(Qt::NoPen);p->setBrush(QColor("#101827"));p->drawRect(boundingRect());
        p->setBrush(QColor("#334155"));p->drawRoundedRect(QRectF(12,10,44,36),8,8);
        p->setBrush(QColor("#F8FAFC"));
        if(m_playing){p->drawRoundedRect(QRectF(27,19,4,18),1,1);p->drawRoundedRect(QRectF(37,19,4,18),1,1);}
        else{QPolygonF triangle;triangle<<QPointF(28,18)<<QPointF(43,28)<<QPointF(28,38);p->drawPolygon(triangle);}
        const auto r=track();
        p->setBrush(QColor("#475569"));p->drawRoundedRect(r,4,4);
        const qreal fraction=qBound(qreal(0),qreal(m_elapsed)/qMax(1,m_span),qreal(1));
        const qreal x=r.left()+r.width()*fraction;
        p->setBrush(QColor("#60A5FA"));p->drawRoundedRect(QRectF(r.left(),r.top(),r.width()*fraction,r.height()),4,4);
        p->setBrush(QColor("#F8FAFC"));p->drawEllipse(QPointF(x,r.center().y()),7,7);
        p->setPen(QColor("#E2E8F0"));
        auto font=p->font();font.setPixelSize(12);p->setFont(font);
        p->drawText(QRectF(width()-126,8,116,40),Qt::AlignCenter,
                    QStringLiteral("%1 / %2 s").arg(m_elapsed/1000.0,0,'f',2).arg(m_span/1000.0,0,'f',2));
    }
private:
    int m_elapsed=0,m_span=1;bool m_playing=false;
};
class Preview final : public QQuickWindow {
public:
    Preview(){
        setColor(QColor("#18202d"));resize(1280,800);
        m_page=new QQuickItem(contentItem());m_page->setClip(true);
        m_animationTimer.setInterval(16);m_animationTimer.setTimerType(Qt::PreciseTimer);
        connect(&m_animationTimer,&QTimer::timeout,this,[this]{tickAnimations();});
        m_morphTimer.setInterval(16);m_morphTimer.setTimerType(Qt::PreciseTimer);
        connect(&m_morphTimer,&QTimer::timeout,this,[this]{tickMorph();});
        m_autoTimer.setSingleShot(true);
        connect(&m_autoTimer,&QTimer::timeout,this,[this]{advance();});
    }
    bool open(const QString& path,int initial,bool skipHidden=false){
        QString error;
        auto model=std::make_shared<PresentationModel>();
        if(!model->open(path,&error)){qCritical().noquote()<<error;return false;}
        return attachModel(std::move(model),initial,false,skipHidden);
    }
    bool attachModel(std::shared_ptr<PresentationModel> model,int initial,bool editorMode,bool skipHidden=false){
        if(!model||model->slideCount()<=0)return false;
        m_model=std::move(model);
        m_editorMode=editorMode;
        m_skipHidden=skipHidden;
        m_media.clear();
        const int requested=qBound(0,initial,m_model->slideCount()-1);
        const int first=visibleFrom(requested,1);
        const int start=first>=0?first:visibleFrom(requested,-1);
        return start>=0&&showSlide(start);
    }
    bool runEditorGestureQa(const QString& output){
        QList<ppttransition::NativeGeometry> before,after;
        QByteArray untouched;
        if(!m_editorMode||!m_model->geometry(0,&before)||before.size()!=1||
           !m_model->slideXml(1,&untouched)||!m_visuals.contains(before[0].shapeId))return false;
        const auto source=before.first();
        auto point=[&](QPointF local){return m_visuals.value(source.shapeId).root->mapToScene(local);};
        const auto center=point(QPointF(m_visuals.value(source.shapeId).size.width()/2,m_visuals.value(source.shapeId).size.height()/2));
        const auto end=center+QPointF(45,24);
        auto mouse=[&](QEvent::Type type,QPointF pos,Qt::MouseButton button,Qt::MouseButtons buttons){
            QMouseEvent event(type,pos,pos,button,buttons,Qt::NoModifier);
            QCoreApplication::sendEvent(this,&event);
        };
        mouse(QEvent::MouseButtonPress,center,Qt::LeftButton,Qt::LeftButton);
        mouse(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
        if(!m_dragging||m_model->canUndo())return false;
        mouse(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
        if(!m_model->geometry(0,&after)||after.size()!=1||
           after[0].x<=source.x||after[0].y<=source.y||after[0].w!=source.w||!m_model->canUndo())return false;
        const auto moved=after.first();
        const auto v=m_visuals.value(source.shapeId);
        const auto corner=point(QPointF(v.size.width()-4,v.size.height()-4));
        mouse(QEvent::MouseButtonPress,corner,Qt::LeftButton,Qt::LeftButton);
        mouse(QEvent::MouseMove,corner+QPointF(35,35),Qt::NoButton,Qt::LeftButton);
        if(!m_dragging||!m_dragResize)return false;
        mouse(QEvent::MouseButtonRelease,corner+QPointF(35,35),Qt::LeftButton,Qt::NoButton);
        if(!m_model->geometry(0,&after)||after.size()!=1||after[0].w<=moved.w||after[0].h<=moved.h||
           after[0].x!=moved.x||after[0].y!=moved.y)return false;
        if(!m_model->undo()||!m_model->geometry(0,&after)||after[0].w!=moved.w||
           !m_model->undo()||!m_model->geometry(0,&after)||after[0].x!=source.x||m_model->canUndo())return false;
        if(!m_model->redo()||!m_model->redo()||!m_model->geometry(0,&after)||after[0].w<=source.w)return false;
        QByteArray check;
        if(!m_model->slideXml(1,&check)||check!=untouched||!m_model->saveCopy(output))return false;
        qInfo()<<"NATIVE_EDITOR_GESTURE_QA PASS";
        return true;
    }
    void configureAutomaticPlayback(int intervalMs,bool nativeTiming){
        m_intervalMs=intervalMs;m_useNativeTiming=nativeTiming;
    }
    void setSignatureStyle(slideshow::SignatureStyle style){m_signature=style;}
    void setEditCallback(dung::pptnative::EditGestureCallback callback){m_editCallback=std::move(callback);}
    void selectShape(unsigned id){
        if(!m_editorMode)return;
        if(m_outline){delete m_outline;m_outline=nullptr;}
        m_selectedShape=m_visuals.contains(id)?id:0;
        if(m_selectedShape){
            const auto v=m_visuals.value(m_selectedShape);
            m_outline=new EditOutline(v.root);
            m_outline->setSize(v.size);
        }
    }
    bool showSlide(int index){
        SlideScene scene;QString error;
        if(!readScene(*m_model,index,&scene,&error)){qWarning().noquote()<<error;return false;}
        auto warn=[&](const QString& message){if(!scene.warnings.contains(message))scene.warnings.append(message);};
        // Construct only after parsing succeeds, preserving the previous page
        // on failure. Each shape is an independent retained scene item.
        m_autoTimer.stop();
        finishMorph(false);
        m_animationTimer.stop();finishAllAnimationGroups();
        QByteArray slideXml;
        const bool hasSlideXml=m_model->slideXml(index,&slideXml);
        const auto slideTiming=hasSlideXml?slideshow::nativeSlideTiming(slideXml):slideshow::NativeSlideTiming{};
        const bool forward=!m_editorMode&&isVisible()&&index>m_index&&index==visibleFrom(m_index+1,1)&&hasSlideXml;
        const bool signature=forward&&m_signature!=slideshow::SignatureStyle::Native;
        const int morphMs=forward&&!signature?slideTiming.morphMs:-1;
        auto incoming=forward?readNativeTransition(slideXml):NativeTransition{};
        if(signature){
            incoming.plan=slideshow::signaturePlan(m_signature);
            incoming.supported=true;
        }
        bool transitionReady=morphMs<=0&&incoming.supported&&incoming.plan.durationMs>0&&incoming.plan.kind!=slideshow::TransitionKind::Cut;
        m_dissolveFrame={};
        if(transitionReady&&(signature||usesRevealMask(incoming.plan.kind))){
            const QImage window=grabWindow();
            if(!window.isNull()&&width()>0&&height()>0){
                const qreal sx=qreal(window.width())/width(),sy=qreal(window.height())/height();
                const QRectF pageRect(m_page->position(),m_page->size()*m_page->scale());
                const QRect crop=QRectF(pageRect.x()*sx,pageRect.y()*sy,pageRect.width()*sx,pageRect.height()*sy).toAlignedRect().intersected(window.rect());
                if(!crop.isEmpty())m_dissolveFrame=window.copy(crop);
            }
            if(m_dissolveFrame.isNull()){transitionReady=false;warn("Geometric transition capture failed; cut");}
        }
        if(forward&&morphMs<=0&&incoming.present&&!incoming.supported)warn("Unsupported transition, cut: "+incoming.name);
        const unsigned selected=m_editorMode&&index==m_index?m_selectedShape:0;
        m_outline=nullptr;m_dragging=false;m_selectedShape=0;
        const auto children=m_page->childItems();
        if((morphMs>0||transitionReady)&&!children.isEmpty()){
            m_oldChildren=children;m_oldVisuals=m_visuals;m_oldScene=m_currentScene;
            for(auto* child:m_oldChildren)if(child->z()<0)child->setZ(-2);
        }else for(auto* child:children)delete child;
        m_visuals.clear();m_entrances.clear();m_groups.clear();m_group=-1;m_span=0;
        m_completedPoses.clear();m_completedGroup=-1;m_lastAppliedGroup=-2;m_poseCacheReady=false;m_motionPaths.clear();
        m_currentScene=scene;
        m_index=index;const qreal s=kWidth/scene.pageEmu.width();
        m_page->setSize(QSizeF(kWidth,scene.pageEmu.height()*s));
        QImage backgroundImage;
        if(!scene.backgroundMediaPart.isEmpty()){
            backgroundImage=decodeSceneImage(*m_model,scene.backgroundMediaPart,m_page->size().toSize());
            if(backgroundImage.isNull())warn("Embedded background image could not be decoded");
        }
        auto* background=new Surface(scene.background,m_page,std::move(backgroundImage));
        background->setSize(m_page->size());background->setZ(-1);
        qint64 textureBudget=96LL*1024*1024;
        int visible=0,omitted=0;
        for(const auto& node:scene.nodes){
            if(node.hidden)continue;
            if(!node.hasTransform){++omitted;continue;}
            const QRectF b(node.bounds.topLeft()*s,QSizeF(node.bounds.width()*s,node.bounds.height()*s));
            if(b.width()<=0||b.height()<=0||b.width()>16384||b.height()>16384){++omitted;continue;}
            const QSize pixels(qMax(1,qCeil(b.width())),qMax(1,qCeil(b.height())));
            const QSize tex=pixels.scaled(pixels.boundedTo(QSize(2048,2048)),Qt::KeepAspectRatio).expandedTo(QSize(1,1));
            const qint64 cost=qint64(tex.width())*tex.height()*4;
            if(cost>textureBudget){++omitted;continue;}
            textureBudget-=cost;
            QImage image;
            if(node.kind=="grpSp"){
                bool complete=true;
                image=renderGroupTexture(*m_model,node,tex,s,m_media,complete);
                if(!complete)warn("Group contains an image that could not be decoded");
            }else if(!node.mediaPart.isEmpty()){
                image=cachedSceneImage(*m_model,node,pictureDecodeSize(node,tex),m_media);
            }
            if((node.kind=="grpSp"||node.kind=="pic")&&image.isNull()){
                ++omitted;warn(QStringLiteral("Could not render %1 (shape %2)").arg(node.kind).arg(node.id));continue;
            }
            // Transform and clip the retained texture independently. Animation
            // changes item properties, not the slide XML or the texture pixels.
            auto* root=new QQuickItem(m_page);
            root->setPosition(b.topLeft());root->setSize(b.size());
            root->setTransformOrigin(QQuickItem::Center);root->setRotation(node.rotation);root->setZ(visible++);
            auto* clip=new QQuickItem(root);clip->setSize(b.size());clip->setClip(true);
            auto* poseScale=new PoseScale(clip);
            ShadowRaster shadow;
            if(node.shadow.color.isValid()){
                shadow=node.kind=="sp"?textShadowRaster(node,b.size(),s):pictureShadowRaster(node,image,b.size(),s);
                if(shadow.image.isNull()||shadow.image.sizeInBytes()>textureBudget){
                    shadow={};warn("Outer shadow exceeds native raster budget");
                }else textureBudget-=shadow.image.sizeInBytes();
            }
            auto* item=new Surface(node,std::move(image),s,clip);
            item->installShadow(shadow);
            if(item->hasShadow())clip->setClip(false);
            item->setSize(b.size());item->setTextureSize(tex);
            m_visuals.insert(node.id,{root,clip,item,poseScale,b.size(),b.topLeft(),node.rotation});
        }
        TimingTree timing;
        // Slide advance is independent of whether the animation tree compiles.
        // Reuse the already loaded slide XML for all playback metadata.
        m_nativeAdvanceMs=slideTiming.advanceMs;
        if(hasSlideXml&&readTimingTree(slideXml,&timing,&error)){
            // Reuse only the previously verified automatic-group decoder as
            // a bridge. Other timing trees remain explicitly unsupported.
            bool compiled=compileAnimationGroups(timing,&m_groups);
            for(const auto& group:m_groups)for(const auto& item:group.effects)
                if(!m_visuals.contains(item.shapeId))compiled=false;
            if(!compiled)m_groups.clear();
            else prepareMotionPaths();
            QVector<slideshow::PptxEntrance> plans;
            bool supported=slideshow::pptxAutomaticEntrances(slideXml,&plans);
            for(const auto& plan:plans)if(!m_visuals.contains(plan.shapeId))supported=false;
            if(!m_groups.isEmpty())qInfo()<<"Native scheduled animation groups"<<m_groups.size();
            else if(supported){m_entrances=std::move(plans);for(const auto& plan:m_entrances)m_span=qMax(m_span,plan.delayMs+plan.plan.durationMs);}
            else if(timing.present)scene.warnings.append("Timing tree parsed, playback not supported");
            qInfo()<<"OOXML timing effects"<<timing.effects.size()<<"verified automatic entrances"<<m_entrances.size();
        }else scene.warnings.append("Timing parse failed");
        m_omitted=omitted;
        fitPage();
        auto publishWarnings=[&]{
            m_currentScene.warnings=scene.warnings;
            setTitle(QStringLiteral("Dũng Office - Native PPTX preview | %1/%2 | %3 cảnh báo | %4 bỏ qua")
                .arg(index+1).arg(m_model->slideCount()).arg(scene.warnings.size()).arg(omitted));
            qInfo().noquote()<<title()<<scene.warnings.join("; ");
        };
        if(morphMs>0){
            if(!m_oldChildren.isEmpty()&&startMorph(morphMs,background)){publishWarnings();return true;}
            warn("Native Morph could not start; cut instead");
        }
        if(transitionReady&&!m_oldChildren.isEmpty()){
            if(signature){
                if(startSignature(incoming.plan)){publishWarnings();return true;}
                warn("Signature transition could not start; cut instead");
            }else{startTransition(incoming.plan);publishWarnings();return true;}
        }
        publishWarnings();
        finishMorph(false);
        // The editor always shows the authored geometry, not animation poses.
        // Every redraw reads the same staged XML and retains the existing media cache.
        if(m_editorMode){for(const auto& visual:m_visuals)resetVisual(visual);selectShape(selected);}
        else if(isVisible())playAnimations();else if(!m_groups.isEmpty())applyGroupFrame(-1,0);else applyAnimationFrame(0);
        return true;
    }
    // Deterministic rendered-frame acceptance for the public synthetic deck:
    // a cyan square moves horizontally across the slide. A global Fade
    // produces two stationary squares and fails the bounding-box check.
    // Export deterministic snapshots and real timings; never claims fidelity
    // without comparison against an independent reference presentation.
    bool runDeckQa(const QString& destination,bool animationFrames=false){
        const QFileInfo info(destination);
        if(destination.isEmpty()||info.exists()||!QDir().mkpath(destination)){
            qCritical()<<"QA directory must be new";return false;
        }
        const QDir dir(destination);
        QJsonArray results;bool ok=true,coverageComplete=true;
        int warningSlides=0,totalOmitted=0,totalSampledGroups=0,totalUnsampledGroups=0;
        QElapsedTimer total;total.start();
        for(int index=0;index<m_model->slideCount();++index){
            QElapsedTimer clock;clock.start();
            const bool loaded=showSlide(index);
            QJsonObject row{{"slide",index+1},{"loaded",loaded},{"loadMs",double(clock.elapsed())}};
            if(!loaded){ok=false;coverageComplete=false;results.append(row);continue;}
            m_morphTimer.stop();m_animationTimer.stop();
            const QString prefix=QStringLiteral("slide-%1").arg(index+1,3,10,QLatin1Char('0'));
            auto capture=[&](const QString& suffix){
                QElapsedTimer render;render.start();
                const QImage window=grabWindow();
                QImage image;
                QRect crop;
                // Export the slide, not the surrounding window/letterbox.
                // The OS can constrain window dimensions and device scaling.
                // Pixel acceptance must use document coordinates on all OSes.
                if(!window.isNull()&&width()>0&&height()>0){
                    const qreal sx=qreal(window.width())/width(),sy=qreal(window.height())/height();
                    const QRectF pageRect(m_page->position(),m_page->size()*m_page->scale());
                    crop=QRectF(pageRect.x()*sx,pageRect.y()*sy,pageRect.width()*sx,pageRect.height()*sy).toAlignedRect();
                    if(!crop.isEmpty()&&window.rect().contains(crop))image=window.copy(crop);
                }
                const QString name=prefix+suffix+".png";
                const bool saved=!image.isNull()&&image.save(dir.filePath(name),"PNG");
                if(!saved)ok=false;
                return QJsonObject{{"file",name},{"saved",saved},{"captureMs",double(render.elapsed())},
                    {"width",image.width()},{"height",image.height()},
                    {"windowWidth",window.width()},{"windowHeight",window.height()},
                    {"slideCropX",crop.x()},{"slideCropY",crop.y()}};
            };
            row.insert("warnings",QJsonArray::fromStringList(m_currentScene.warnings));
            if(!m_currentScene.warnings.isEmpty()){++warningSlides;coverageComplete=false;}
            if(m_omitted>0){totalOmitted+=m_omitted;coverageComplete=false;}
            row.insert("omittedObjects",m_omitted);
            row.insert("retainedObjects",int(m_visuals.size()));
            row.insert("morphPairs",int(m_moving.size()));
            row.insert("transitionActive",!m_oldChildren.isEmpty());
            QJsonArray frames;
            if(!m_oldChildren.isEmpty()){
                for(const int percent:{0,50,100}){
                    const qreal t=percent/100.;
                    if(m_transitionNew)applySlideTransition(t);else applyMorphFrame(t);
                    frames.append(capture(QStringLiteral("-transition-%1").arg(percent)));
                }
            }
            finishMorph(false);
            playAnimations();m_animationTimer.stop();
            m_autoTimer.stop();
            frames.append(capture("-entrance-start"));
            int sampledGroups=0;
            if(animationFrames){
                // Bound disk use on complex decks. Report any groups not
                // sampled rather than silently claiming complete coverage.
                sampledGroups=qMin(8,int(m_groups.size()));
                for(int g=0;g<sampledGroups;++g){
                    const int span=m_groups[g].span;
                    for(int percent:{0,50,100}){
                        const int ms=span*percent/100;
                        QElapsedTimer evaluate;evaluate.start();
                        applyGroupFrame(g,ms);
                        const double evaluateMs=evaluate.nsecsElapsed()/1000000.;
                        auto frame=capture(QStringLiteral("-animation-%1-%2").arg(g+1,3,10,QLatin1Char('0')).arg(percent));
                        frame.insert("group",g+1);frame.insert("elapsedMs",ms);
                        frame.insert("spanMs",span);frame.insert("percent",percent);
                        frame.insert("evaluateMs",evaluateMs);
                        frames.append(frame);
                    }
                }
                totalSampledGroups+=sampledGroups;
                totalUnsampledGroups+=int(m_groups.size())-sampledGroups;
                row.insert("sampledAnimationGroups",sampledGroups);
                row.insert("unsampledAnimationGroups",int(m_groups.size())-sampledGroups);
            }
            finishAllAnimationGroups();
            frames.append(capture("-final"));
            row.insert("frames",frames);
            row.insert("animationGroups",int(m_groups.size()));
            row.insert("automaticEntrances",int(m_entrances.size()));
            int scheduledEffects=0;
            for(const auto& group:m_groups)scheduledEffects+=int(group.effects.size());
            row.insert("scheduledEffects",scheduledEffects);
            row.insert("playedEffects",m_groups.isEmpty()?int(m_entrances.size()):scheduledEffects);
            row.insert("totalMs",double(clock.elapsed()));
            results.append(row);
        }
        const QJsonObject report{{"mode","rendered-snapshots-not-reference-comparison"},
            {"captureSpace","slide-pixels"},
            {"slideCount",m_model->slideCount()},{"completed",ok},{"coverageComplete",ok&&coverageComplete},
            {"warningSlides",warningSlides},{"omittedObjects",totalOmitted},{"visualReviewStillRequired",true},
            {"elapsedMs",double(total.elapsed())},{"animationFrameSampling",animationFrames},
            {"sampledAnimationGroups",totalSampledGroups},{"unsampledAnimationGroups",totalUnsampledGroups},
            {"allScheduledGroupsSampled",animationFrames&&totalUnsampledGroups==0&&ok},{"slides",results}};
        QSaveFile output(dir.filePath("render-report.json"));
        const auto json=QJsonDocument(report).toJson(QJsonDocument::Indented);
        if(!output.open(QIODevice::WriteOnly)||output.write(json)!=json.size()||!output.commit())return false;
        qInfo()<<"DECK_RENDER_QA"<<ok<<"slides"<<m_model->slideCount()<<"elapsedMs"<<total.elapsed();
        return ok;
    }
    bool runEntranceQa(){
        using K=slideshow::TransitionKind;
        if(m_model->slideCount()!=2)return false;
        for(int index=0;index<2;++index){
            if(!showSlide(index)||m_groups.size()!=1||!m_groups.first().automatic||
               m_groups.first().effects.size()!=1)return false;
            m_animationTimer.stop();
            const auto& effect=m_groups.first().effects.first();
            const auto kind=index==0?K::Fade:K::Wipe;
            if(effect.kind!=kind||effect.durationMs!=1000)return false;
            const auto v=m_visuals.value(effect.shapeId);
            if(!v.root)return false;
            const auto a=v.root->mapToScene(QPointF()),b=v.root->mapToScene(QPointF(v.size.width(),v.size.height()));
            auto sample=[&](int ms){
                applyGroupFrame(0,ms);
                const auto image=grabWindow();
                if(image.isNull()||width()<=0||height()<=0)return -1.;
                const auto pa=windowPixel(a,image),pb=windowPixel(b,image);
                const QRect region=QRectF(pa,pb).toAlignedRect().adjusted(3,3,-3,-3);
                if(region.isEmpty()||!image.rect().contains(region))return -1.;
                qint64 strength=0;int count=0;
                for(int y=region.top();y<=region.bottom();++y)for(int x=region.left();x<=region.right();++x){
                    const auto color=image.pixelColor(x,y);
                    strength+=255-color.red();++count;
                }
                return count?double(strength)/count:0.;
            };
            const double start=sample(0),middle=sample(500),end=sample(1000);
            const bool pass=start>=0&&start<5&&end>210&&middle/end>.42&&middle/end<.58;
            qInfo()<<"ENTRANCE_QA"<<index+1<<pass<<"strength"<<start<<middle<<end;
            if(!pass)return false;
        }
        return true;
    }
    bool runGroupCacheQa(){
        if(!showSlide(0)||m_groups.size()!=2)return false;
        m_animationTimer.stop();m_morphTimer.stop();finishMorph(false);
        if(m_groups[0].effects.size()!=1||m_groups[1].effects.size()!=1||
           m_groups[0].effects[0].shapeId==m_groups[1].effects[0].shapeId)return false;
        const auto first=m_visuals.value(m_groups[0].effects[0].shapeId);
        const auto second=m_visuals.value(m_groups[1].effects[0].shapeId);
        if(!first.root||!second.root)return false;
        applyGroupFrame(-1,0);
        if(first.root->isVisible()||second.root->isVisible())return false;
        applyGroupFrame(0,500);
        if(!first.root->isVisible()||second.root->isVisible()||qAbs(first.root->opacity()-.5)>.01)return false;
        applyGroupFrame(1,700);
        if(!first.root->isVisible()||qAbs(first.root->opacity()-1)>.01||
           !second.root->isVisible()||qAbs(second.root->opacity()-.5)>.01)return false;
        applyGroupFrame(1,0);
        if(second.root->isVisible()||qAbs(first.root->opacity()-1)>.01)return false;
        applyGroupFrame(1,1200);
        if(!second.root->isVisible()||qAbs(second.root->opacity()-1)>.01)return false;
        applyGroupFrame(0,250);
        if(second.root->isVisible()||qAbs(first.root->opacity()-.25)>.01)return false;
        applyGroupFrame(0,750);
        const bool pass=!second.root->isVisible()&&qAbs(first.root->opacity()-.75)<.01;
        qInfo()<<"GROUP_CACHE_QA"<<pass;
        return pass;
    }
    bool runPictureEffectsQa(){
        for(int index=0;index<2;++index){
            if(!showSlide(index)||m_currentScene.nodes.size()!=1)return false;
            const auto& node=m_currentScene.nodes.first();
            if(node.pictureEffects.size()!=(index==0?3:2))return false;
            const auto v=m_visuals.value(node.id);
            if(!v.root)return false;
            const auto image=grabWindow();
            if(image.isNull())return false;
            auto sample=[&](qreal x){
                const auto point=windowPixel(v.root->mapToScene(QPointF(v.size.width()*x,v.size.height()*.5)),image).toPoint();
                return image.rect().contains(point)?image.pixelColor(point):QColor();
            };
            const QColor dark=sample(.25),light=sample(.75);
            const int expected=index==0?182:108;
            const bool pass=dark.isValid()&&light.isValid()&&qAbs(dark.red()-expected)<=3&&qAbs(dark.green()-expected)<=3&&qAbs(dark.blue()-expected)<=3&&
                light.red()>=252&&light.green()>=252&&light.blue()>=252;
            qInfo()<<"PICTURE_EFFECTS_QA"<<index+1<<pass<<dark<<light;
            if(!pass)return false;
        }
        return true;
    }
    bool runTextQa(){
        if(m_currentScene.nodes.size()!=1)return false;
        const auto& node=m_currentScene.nodes.first();
        const auto& runs=node.textRuns;
        if(runs.size()!=2||runs[0].pt!=48||runs[1].pt!=36||
           runs[0].bold!=1||runs[1].bold!=0||runs[1].italic!=1||
           runs[0].color!=QColor(230,20,20)||runs[1].color!=QColor(17,177,193))return false;
        const auto image=grabWindow();int red=0,cyan=0;
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
            const auto c=image.pixelColor(x,y);
            if(c.red()>180&&c.green()<70&&c.blue()<70)++red;
            if(c.red()<55&&c.green()>140&&c.blue()>155&&c.green()<220&&c.blue()<235)++cyan;
        }
        const bool ok=red>100&&cyan>100;
        qInfo()<<"TEXT_QA"<<ok<<"red"<<red<<"cyan"<<cyan;
        return ok;
    }
    bool runGroupQa(bool cropQa=false){
        if(m_currentScene.nodes.size()!=1)return false;
        const auto& group=m_currentScene.nodes.first();
        if(cropQa){if(group.kind!="pic"||group.imageCrop!=QRectF(.5,0,.5,1))return false;}
        else if(group.kind!="grpSp"||group.children.size()!=1||group.children.first().kind!="grpSp"||
           group.children.first().children.size()!=1)return false;
        const auto image=grabWindow();
        int count=0,left=image.width(),right=-1,top=image.height(),bottom=-1;
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
            const auto c=image.pixelColor(x,y);
            if(c.red()<55&&c.green()>140&&c.blue()>155&&c.green()<220&&c.blue()<235){
                ++count;left=qMin(left,x);right=qMax(right,x);top=qMin(top,y);bottom=qMax(bottom,y);
            }
        }
        // Fixture is a 2-inch square on a 12-inch-wide page. Compare its
        // rendered bounds with the group's actual projected scene rectangle.
        const auto v=m_visuals.value(group.id);
        if(!v.root||image.isNull())return false;
        const auto a=v.root->mapToScene(QPointF()),b=v.root->mapToScene(QPointF(v.size.width(),v.size.height()));
        const auto pa=windowPixel(a,image),pb=windowPixel(b,image);
        const bool ok=count>100&&qAbs(left-pa.x())<4&&qAbs(top-pa.y())<4&&
            qAbs(right-pb.x())<4&&qAbs(bottom-pb.y())<4;
        qInfo()<<(cropQa?"CROP_QA":"GROUP_QA")<<ok<<"pixels"<<count<<"bounds"<<left<<top<<right<<bottom;
        return ok;
    }
    bool runSignatureQa(){
        if(m_model->slideCount()<2)return false;
        for(int i=int(slideshow::SignatureStyle::SilkWave);i<=int(slideshow::SignatureStyle::HologramScan);++i){
            if(m_index!=0&&!showSlide(0))return false;
            m_signature=static_cast<slideshow::SignatureStyle>(i);
            if(!showSlide(1)||!m_signatureFrame||!m_morphTimer.isActive())return false;
            m_morphTimer.stop();
            auto frame=[&](qreal progress){m_signatureFrame->setProgress(progress);return grabWindow();};
            const auto before=frame(0),middle=frame(.5),after=frame(1);
            const bool ok=!before.isNull()&&!middle.isNull()&&!after.isNull()&&
                before!=after&&middle!=before&&middle!=after;
            qInfo()<<"SIGNATURE_QA"<<i<<ok;
            finishMorph(false);
            if(!ok)return false;
        }
        m_signature=slideshow::SignatureStyle::Native;
        return true;
    }
    bool runMorphQa(){
        if(m_model->slideCount()!=2||m_index!=0||!showSlide(1)||!m_morphTimer.isActive()||m_moving.isEmpty())return false;
        m_morphTimer.stop();
        struct Pixels {int count=0,left=0,right=0;};
        auto frame=[&](qreal t){
            applyMorphFrame(t);
            const QImage image=grabWindow();
            Pixels result;result.left=image.width();
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
                const auto c=image.pixelColor(x,y);
                if(c.red()<55&&c.green()>140&&c.blue()>155&&c.green()<220&&c.blue()<235){
                    ++result.count;result.left=qMin(result.left,x);result.right=qMax(result.right,x);
                }
            }
            return result;
        };
        const auto a=frame(0),b=frame(.5),c=frame(1);
        const qreal centerA=(a.left+a.right)/2.,centerB=(b.left+b.right)/2.,centerC=(c.left+c.right)/2.;
        const int widthA=a.right-a.left+1,widthB=b.right-b.left+1,widthC=c.right-c.left+1;
        const bool ok=a.count>100&&b.count>100&&c.count>100&&centerC-centerA>widthA*2&&
            qAbs(centerB-(centerA+centerC)/2)<qMax(3.,widthA*.08)&&
            qAbs(widthB-widthA)<qMax(3.,widthA*.12)&&qAbs(widthC-widthA)<qMax(3.,widthA*.12);
        qInfo()<<"MORPH_QA"<<ok<<"centers"<<centerA<<centerB<<centerC<<"widths"<<widthA<<widthB<<widthC;
        finishMorph(false);return ok;
    }
    bool runAutoAdvanceQa(){
        QByteArray xml;TimingTree timing;QString error;
        if(m_index!=0||m_model->slideCount()!=2||!m_model->slideXml(0,&xml)||
           readTimingTree(xml,&timing,&error)||slideshow::nativeSlideTiming(xml).advanceMs!=150||
           m_nativeAdvanceMs!=150){qWarning()<<"FAIL authored advance fixture";return false;}
        configureAutomaticPlayback(0,true);
        playAnimations();
        if(!m_autoTimer.isActive()){qWarning()<<"FAIL authored advance not scheduled";return false;}
        QEventLoop loop;QTimer::singleShot(900,&loop,&QEventLoop::quit);loop.exec();
        const bool ok=m_index==1&&!m_autoTimer.isActive();
        qInfo()<<(ok?"PASS":"FAIL")<<"authored advance survives invalid animation tree and stops at last slide";
        return ok;
    }
    bool previewIncomingTransition(int target){
        if(target<=m_index||target!=visibleFrom(m_index+1,1))return false;
        QByteArray xml;
        if(!m_model->slideXml(target,&xml))return false;
        const auto transition=readNativeTransition(xml);
        if(slideshow::nativeSlideTiming(xml).morphMs<=0&&
           (!transition.supported||transition.plan.kind==slideshow::TransitionKind::Cut))return false;
        if(!showSlide(target))return false;
        return m_morphTimer.isActive();
    }
    bool setPreviewGroup(int index){
        if(index<0||index>=m_groups.size())return false;
        m_previewGroup=index;
        if(!m_scrubber)m_scrubber=new AnimationScrubber(contentItem());
        fitPage();updatePreviewTitle(0);return true;
    }
    void playAnimations(){
        if(m_editorMode||m_morphTimer.isActive())return;
        m_autoTimer.stop();
        m_animationTimer.stop();
        if(!m_groups.isEmpty()){
            m_group=-1;applyGroupFrame(-1,0);
            if(m_previewGroup>=0){startGroup(m_previewGroup);return;}
            if(m_groups.first().automatic)startGroup(0);else scheduleAdvance();
            return;
        }
        if(m_entrances.isEmpty()){scheduleAdvance();return;}
        applyAnimationFrame(0);m_animationClock.start();m_animationTimer.start();
    }
protected:
    void resizeEvent(QResizeEvent* event) override{QQuickWindow::resizeEvent(event);fitPage();}
    void mousePressEvent(QMouseEvent* event) override{
        if(m_editorMode){
            if(event->button()==Qt::LeftButton){beginEditGesture(event->position());event->accept();return;}
            QQuickWindow::mousePressEvent(event);return;
        }
        if(event->button()==Qt::LeftButton){
            if(m_previewGroup>=0){
                const auto pos=event->position();
                if(m_scrubber&&pos.y()>=m_scrubber->y()){
                    if(pos.x()>=12&&pos.x()<=56)togglePreviewPlayback();
                    else if(m_scrubber->track().adjusted(-10,-18,10,18).contains(QPointF(pos.x(),pos.y()-m_scrubber->y()))){
                        m_scrubbing=true;seekPreview(m_scrubber->timeAt(pos.x()));
                    }
                }else togglePreviewPlayback();
            }else advance();
            event->accept();return;
        }
        QQuickWindow::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event)override{
        if(m_editorMode&&m_dragging){
            if(event->buttons()&Qt::LeftButton)updateEditGesture(event->position());
            else cancelEditGesture();
            event->accept();return;
        }
        if(m_scrubbing&&m_scrubber&&(event->buttons()&Qt::LeftButton)){
            seekPreview(m_scrubber->timeAt(event->position().x()));event->accept();return;
        }
        if(!(event->buttons()&Qt::LeftButton))m_scrubbing=false;
        QQuickWindow::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event)override{
        if(m_editorMode&&m_dragging&&event->button()==Qt::LeftButton){
            finishEditGesture(event->position());event->accept();return;
        }
        if(m_scrubbing&&event->button()==Qt::LeftButton){
            m_scrubbing=false;seekPreview(m_scrubber->timeAt(event->position().x()));event->accept();return;
        }
        QQuickWindow::mouseReleaseEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override{
        if(m_editorMode){
            if(event->key()==Qt::Key_Escape&&m_dragging){cancelEditGesture();event->accept();return;}
            QQuickWindow::keyPressEvent(event);return;
        }
        if(m_previewGroup>=0){
            const int step=event->modifiers().testFlag(Qt::ControlModifier)?16:
                           event->modifiers().testFlag(Qt::ShiftModifier)?1000:100;
            if(event->key()==Qt::Key_Escape)close();
            else if(event->key()==Qt::Key_R)playAnimations();
            else if(event->key()==Qt::Key_Space)togglePreviewPlayback();
            else if(event->key()==Qt::Key_Left)seekPreview(previewElapsed()-step);
            else if(event->key()==Qt::Key_Right)seekPreview(previewElapsed()+step);
            else if(event->key()==Qt::Key_Home)seekPreview(0);
            else if(event->key()==Qt::Key_End)seekPreview(m_groups[m_previewGroup].span);
            event->accept();return;
        }
        if(event->key()==Qt::Key_T){
            if(!event->isAutoRepeat()){m_autoPaused=!m_autoPaused;scheduleAdvance();}
            event->accept();return;
        }
        if(event->key()==Qt::Key_B||event->key()==Qt::Key_W||event->key()==Qt::Key_Period||event->key()==Qt::Key_Comma){
            const int mode=(event->key()==Qt::Key_B||event->key()==Qt::Key_Period)?1:2;
            if(!event->isAutoRepeat())setBlank(m_blank==mode?0:mode);
            event->accept();return;
        }
        if(m_blank&&event->key()!=Qt::Key_Escape){setBlank(0);event->accept();return;}
        switch(event->key()){
        case Qt::Key_Right:case Qt::Key_Down:case Qt::Key_PageDown:
            advance();break;
        case Qt::Key_Left:case Qt::Key_Up:case Qt::Key_Backspace:case Qt::Key_PageUp:
            navigateVisible(m_index-1,-1);break;
        case Qt::Key_Home:navigateVisible(0,1);break;
        case Qt::Key_End:navigateVisible(m_model->slideCount()-1,-1);break;
        case Qt::Key_N:case Qt::Key_Return:case Qt::Key_Enter:case Qt::Key_Space:advance();break;
        case Qt::Key_P:navigateVisible(m_index-1,-1);break;
        case Qt::Key_R:playAnimations();break;
        case Qt::Key_Escape:close();break;
        default:QQuickWindow::keyPressEvent(event);return;
        }
        event->accept();
    }
private:
    struct Visual {QQuickItem* root=nullptr;QQuickItem* clip=nullptr;Surface* surface=nullptr;PoseScale* scale=nullptr;QSizeF size;QPointF position;qreal rotation=0;};
    class EditOutline final:public QQuickPaintedItem {
    public:
        explicit EditOutline(QQuickItem* parent):QQuickPaintedItem(parent){setZ(10000);setAcceptedMouseButtons(Qt::NoButton);}
        void paint(QPainter* p)override{
            p->setPen(QPen(QColor("#1676d2"),2));p->setBrush(Qt::NoBrush);
            p->drawRect(QRectF(1,1,qMax(qreal(0),width()-2),qMax(qreal(0),height()-2)));
            p->setBrush(Qt::white);
            p->drawRect(QRectF(qMax(qreal(0),width()-9),qMax(qreal(0),height()-9),8,8));
        }
    };
    QPointF pagePoint(const QPointF& pos)const{return m_page->mapFromScene(pos);}
    void beginEditGesture(const QPointF& position){
        if(m_dragging)cancelEditGesture();
        QList<ppttransition::NativeGeometry> shapes;
        if(!m_model->geometry(m_index,&shapes))return;
        unsigned hit=0;bool resize=false;
        qreal highest=-1e9;
        if(m_selectedShape&&m_visuals.contains(m_selectedShape)){
            const auto v=m_visuals.value(m_selectedShape);
            const auto point=v.root->mapFromScene(position);
            if(std::abs(v.rotation)<.0001&&QRectF(v.size.width()-12,v.size.height()-12,18,18).contains(point)){
                hit=m_selectedShape;resize=true;
            }
        }
        if(!hit)for(const auto& shape:shapes){
            if(!m_visuals.contains(shape.shapeId))continue;
            const auto v=m_visuals.value(shape.shapeId);
            if(v.root->z()>highest&&QRectF(QPointF(),v.size).contains(v.root->mapFromScene(position))){
                highest=v.root->z();hit=shape.shapeId;
            }
        }
        selectShape(hit);
        if(m_editCallback)m_editCallback(hit,false,{});
        if(!hit)return;
        for(const auto& shape:shapes)if(shape.shapeId==hit){
            m_dragOriginal=shape;m_dragValue=shape;m_dragStart=pagePoint(position);
            m_dragResize=resize;m_dragging=true;return;
        }
    }
    void updateEditGesture(const QPointF& position){
        if(!m_dragging||!m_visuals.contains(m_selectedShape))return;
        const auto v=m_visuals.value(m_selectedShape);
        const auto delta=pagePoint(position)-m_dragStart;
        const qreal emu=m_currentScene.pageEmu.width()/kWidth;
        m_dragValue=m_dragOriginal;
        if(m_dragResize){
            const qreal scale=qBound(qreal(.1),1+delta.x()/qMax(qreal(1),v.size.width()),qreal(5));
            m_dragValue.w=qRound64(m_dragOriginal.w*scale);m_dragValue.h=qRound64(m_dragOriginal.h*scale);
            v.root->setTransformOrigin(QQuickItem::TopLeft);v.root->setScale(scale);
        }else{
            m_dragValue.x=m_dragOriginal.x+qRound64(delta.x()*emu);
            m_dragValue.y=m_dragOriginal.y+qRound64(delta.y()*emu);
            v.root->setPosition(v.position+delta);
        }
    }
    void cancelEditGesture(){
        if(m_visuals.contains(m_selectedShape)){
            const auto v=m_visuals.value(m_selectedShape);
            v.root->setScale(1);v.root->setTransformOrigin(QQuickItem::Center);resetVisual(v);
        }
        m_dragging=false;
    }
    void finishEditGesture(const QPointF& position){
        updateEditGesture(position);
        const auto id=m_selectedShape;
        const bool changed=m_dragValue.x!=m_dragOriginal.x||m_dragValue.y!=m_dragOriginal.y||
                           m_dragValue.w!=m_dragOriginal.w||m_dragValue.h!=m_dragOriginal.h;
        cancelEditGesture();
        if(!changed)return;
        QString error;
        const bool committed=m_model->moveOrResize(m_index,m_dragOriginal,m_dragValue,&error);
        if(committed&&!showSlide(m_index))error=QStringLiteral("Saved in model; canvas refresh failed.");
        if(m_editCallback)m_editCallback(id,committed,error);
    }
    struct MovingPair {slideshow::MorphObject from,to;bool identical=false;};
    bool startMorph(int duration,QQuickItem* background){
        const auto from=morphSceneObjects(m_oldScene),to=morphSceneObjects(m_currentScene);
        const auto pairs=slideshow::matchMorphObjects(from,to);
        m_moving.clear();
        for(const auto& pair:pairs){
            if(pair.from<0||pair.to<0)continue;
            const auto& a=from[pair.from];const auto& b=to[pair.to];
            if(!m_oldVisuals.contains(a.shapeId)||!m_visuals.contains(b.shapeId))continue;
            bool identical=false;
            for(const auto& old:m_oldScene.nodes)if(old.id==a.shapeId)
                for(const auto& next:m_currentScene.nodes)if(next.id==b.shapeId)
                    identical=sameMorphAppearance(old,next);
            m_moving.append({a,b,identical});
        }
        if(m_moving.isEmpty()){
            qWarning()<<"Native Morph unsupported: no unique visible object pairs; cut, not Fade";
            return false;
        }
        m_morphBackground=background;m_morphDuration=qBound(1,duration,10000);
        applyMorphFrame(0);m_morphClock.start();m_morphTimer.start();
        qInfo()<<"Native Morph pairs"<<m_moving.size()<<"duration"<<m_morphDuration;
        return true;
    }
    void applyPose(const Visual& visual,const slideshow::MorphPose& pose,qreal opacity){
        const qreal s=kWidth/m_currentScene.pageEmu.width();
        const QSizeF size(pose.bounds.width()*s,pose.bounds.height()*s);
        visual.root->setPosition(pose.bounds.center()*s-QPointF(visual.size.width()/2,visual.size.height()/2));
        visual.root->setRotation(pose.rotation);
        visual.root->setVisible(opacity>0);
        visual.root->setOpacity(opacity);
        visual.scale->setFactors(size.width()/visual.size.width(),size.height()/visual.size.height(),visual.size);
    }
    void applyMorphFrame(qreal progress){
        for(const auto& visual:m_oldVisuals){visual.root->setVisible(progress<1);visual.root->setOpacity(1-progress);}
        for(const auto& visual:m_visuals){visual.root->setVisible(progress>0);visual.root->setOpacity(progress);}
        if(m_morphBackground)m_morphBackground->setOpacity(progress);
        for(const auto& pair:m_moving){
            const auto pose=slideshow::morphPose(&pair.from,&pair.to,progress);
            const auto a=m_oldVisuals.value(pair.from.shapeId),b=m_visuals.value(pair.to.shapeId);
            applyPose(a,pose,pair.identical?0:1-progress);
            applyPose(b,pose,pair.identical?1:progress);
        }
    }
    bool startSignature(const slideshow::TransitionPlan& plan){
        if(m_dissolveFrame.isNull())return false;
        for(auto* item:m_oldChildren)item->setVisible(false);
        const QImage window=grabWindow();
        if(window.isNull()||width()<=0||height()<=0)return false;
        const qreal sx=qreal(window.width())/width(),sy=qreal(window.height())/height();
        const QRectF pageRect(m_page->position(),m_page->size()*m_page->scale());
        const QRect crop=QRectF(pageRect.x()*sx,pageRect.y()*sy,pageRect.width()*sx,pageRect.height()*sy).toAlignedRect().intersected(window.rect());
        if(crop.isEmpty())return false;
        const auto after=window.copy(crop);
        if(after.isNull())return false;
        const QSize bounded=m_page->size().toSize().scaled(QSize(1280,1280),Qt::KeepAspectRatio);
        if(bounded.isEmpty())return false;
        m_signatureFrame=new SignatureFrame(
            m_dissolveFrame.scaled(bounded,Qt::KeepAspectRatio,Qt::SmoothTransformation),
            after.scaled(bounded,Qt::KeepAspectRatio,Qt::SmoothTransformation),plan,m_page);
        m_dissolveFrame={};
        m_signatureFrame->setSize(m_page->size());
        m_signatureFrame->setTextureSize(bounded);
        m_signatureFrame->setZ(100000);
        m_morphDuration=plan.durationMs;m_morphClock.start();m_morphTimer.start();
        return true;
    }
    void startTransition(const slideshow::TransitionPlan& plan){
        m_slideTransition=plan;
        const auto all=m_page->childItems();
        m_transitionOld=new QQuickItem(m_page);m_transitionOld->setSize(m_page->size());
        m_transitionNew=new QQuickItem(m_page);m_transitionNew->setSize(m_page->size());m_transitionNew->setZ(1);
        for(auto* item:all)item->setParentItem(m_oldChildren.contains(item)?m_transitionOld:m_transitionNew);
        if(usesRevealMask(plan.kind)&&!m_dissolveFrame.isNull()){
            m_dissolveMask=new DissolveMask(std::move(m_dissolveFrame),plan,m_page);
            m_dissolveMask->setSize(m_page->size());m_dissolveMask->setZ(3);
        }
        m_morphDuration=plan.durationMs;applySlideTransition(0);m_morphClock.start();m_morphTimer.start();
        qInfo()<<"Native slide transition"<<int(plan.kind)<<"duration"<<plan.durationMs;
    }
    void applySlideTransition(qreal t){
        const qreal w=m_page->width(),h=m_page->height();
        using K=slideshow::TransitionKind;
        if(usesRevealMask(m_slideTransition.kind)){if(m_dissolveMask)m_dissolveMask->setProgress(t);}
        else if(m_slideTransition.kind==K::Fade)m_transitionNew->setOpacity(t);
        else if(m_slideTransition.kind==K::Push){
            const QPointF delta(m_slideTransition.dx*w,m_slideTransition.dy*h);
            m_transitionOld->setPosition(-delta*t);m_transitionNew->setPosition(delta*(1-t));
        }else if(m_slideTransition.kind==K::Cover){
            const QPointF delta(m_slideTransition.dx*w,m_slideTransition.dy*h);
            m_transitionNew->setPosition(delta*(1-t));
        }else if(m_slideTransition.kind==K::Pull){
            const QPointF delta(m_slideTransition.dx*w,m_slideTransition.dy*h);
            m_transitionOld->setZ(2);
            m_transitionOld->setPosition(-delta*t);
        }else if(m_slideTransition.kind==K::Wipe){
            QRectF rect(QPointF(),m_page->size());
            if(m_slideTransition.dx){rect.setWidth(w*t);if(m_slideTransition.dx>0)rect.moveRight(w);}
            else{rect.setHeight(h*t);if(m_slideTransition.dy>0)rect.moveBottom(h);}
            m_transitionNew->setClip(true);m_transitionNew->setPosition(rect.topLeft());m_transitionNew->setSize(rect.size());
            // Keep the full incoming page stationary behind the moving clip.
            // Store positions once, avoiding accumulated offsets across frames.
            for(auto* child:m_transitionNew->childItems()){
                if(!m_transitionPositions.contains(child))m_transitionPositions.insert(child,child->position());
                child->setPosition(m_transitionPositions.value(child)-rect.topLeft());
            }
        }
    }
    void finishMorph(bool startEntrance){
        m_morphTimer.stop();
        delete m_signatureFrame;m_signatureFrame=nullptr;
        delete m_dissolveMask;m_dissolveMask=nullptr;m_dissolveFrame={};
        if(m_oldChildren.isEmpty())return;
        m_lastAppliedGroup=-2;
        if(m_transitionNew){
            for(auto* child:m_transitionNew->childItems()){
                if(m_transitionPositions.contains(child))child->setPosition(m_transitionPositions.value(child));
                child->setParentItem(m_page);
            }
            delete m_transitionNew;m_transitionNew=nullptr;
            m_transitionPositions.clear();
        }
        if(m_morphBackground)m_morphBackground->setOpacity(1);
        for(const auto& visual:m_visuals){
            visual.root->setPosition(visual.position);visual.root->setRotation(visual.rotation);
            visual.root->setOpacity(1);visual.root->setVisible(true);
            visual.scale->setFactors(1,1,visual.size);
        }
        for(auto* child:m_oldChildren)delete child;
        if(m_transitionOld){delete m_transitionOld;m_transitionOld=nullptr;}
        m_oldChildren.clear();m_oldVisuals.clear();m_moving.clear();m_morphBackground=nullptr;
        if(startEntrance)playAnimations();
    }
    void tickMorph(){
        if(m_blank)return;
        const qreal t=qBound(qreal(0),qreal(m_morphClock.elapsed())/m_morphDuration,qreal(1));
        if(m_signatureFrame)m_signatureFrame->setProgress(t);
        else if(m_transitionNew)applySlideTransition(slideshow::smoothStep(t));
        else applyMorphFrame(slideshow::smoothStep(t));
        if(t>=1)finishMorph(true);
    }
    void applyAnimationFrame(int elapsed){
        for(const auto& plan:m_entrances){
            const auto v=m_visuals.value(plan.shapeId);
            const auto& effect=plan.plan;
            const qreal t=qBound(qreal(0),qreal(elapsed-plan.delayMs)/qMax(1,effect.durationMs),qreal(1));
            v.root->setVisible(elapsed>=plan.delayMs);
            v.root->setOpacity(effect.kind==slideshow::TransitionKind::Fade?t:1);
            v.root->setScale(plan.turnAndGrow?qMax(qreal(.0001),t):1);
            v.root->setRotation(v.rotation+(plan.turnAndGrow?90*(1-t):0));
            QRectF clip(QPointF(0,0),v.size);
            if(effect.kind==slideshow::TransitionKind::Wipe){
                if(effect.dx){clip.setWidth(v.size.width()*t);if(effect.dx>0)clip.moveRight(v.size.width());}
                else{clip.setHeight(v.size.height()*t);if(effect.dy>0)clip.moveBottom(v.size.height());}
            }
            v.clip->setPosition(clip.topLeft());v.clip->setSize(clip.size());
            v.clip->setClip(!v.surface->hasShadow()||clip!=QRectF(QPointF(),v.size));
            v.surface->setPosition(-clip.topLeft());
        }
    }
    void resetVisual(const Visual& v){
        v.root->setPosition(v.position);v.root->setRotation(v.rotation);
        v.root->setVisible(true);v.root->setOpacity(1);v.root->setScale(1);
        v.clip->setPosition(QPointF());v.clip->setSize(v.size);v.surface->setPosition(QPointF());
        v.clip->setClip(!v.surface->hasShadow());
        v.scale->setFactors(1,1,v.size);
    }
    struct FramePose {
        QPointF position;
        qreal rotation=0,opacity=1,uniformScale=1;
        QSizeF factors{1,1};
        QRectF clip;
        slideshow::TransitionPlan reveal;
        qreal revealFraction=1;
        bool visible=true;
    };
    FramePose basePose(const Visual& v)const{
        FramePose p;p.position=v.position;p.rotation=v.rotation;p.clip=QRectF(QPointF(),v.size);return p;
    }
    using PreparedMotion=PreparedMotionPath;
    void prepareMotionPaths(){
        m_motionPaths.clear();
        for(const auto& group:m_groups)for(const auto& effect:group.effects){
            if(!effect.motion)continue;
            PreparedMotion prepared;prepared.prepare(effect.motionPath,m_page->size());
            m_motionPaths.insert(&effect,std::move(prepared));
        }
    }
    QHash<unsigned,FramePose> initialGroupPoses()const{
        QHash<unsigned,FramePose> poses;
        for(const auto& group:m_groups)for(const auto& e:group.effects){
            if(poses.contains(e.shapeId))continue;
            auto p=basePose(m_visuals.value(e.shapeId));
            p.visible=e.exit||e.emphasis;
            poses.insert(e.shapeId,p);
        }
        return poses;
    }
    void evaluateGroupPose(QHash<unsigned,FramePose>& poses,int g,int ms)const{
            const auto& group=m_groups[g];
            for(const auto& e:group.effects){
                if(ms<e.startMs)continue;
                const auto v=m_visuals.value(e.shapeId);
                auto& p=poses[e.shapeId];
                if(e.emphasis){
                    const qreal progress=emphasisProgress(e,ms);
                    const bool removed=!e.hold&&ms-e.startMs>=e.durationMs;
                    if(e.motion&&!removed){
                        const auto found=m_motionPaths.constFind(&e);
                        if(found!=m_motionPaths.cend()&&found->length>0){
                            p.position+=found->sample(progress);
                        }
                    }
                    p.rotation+=e.rotationBy*progress;
                    p.factors.setWidth(qBound(qreal(.0001),p.factors.width()*(1+(e.scaleX-1)*progress),qreal(100)));
                    p.factors.setHeight(qBound(qreal(.0001),p.factors.height()*(1+(e.scaleY-1)*progress),qreal(100)));
                    continue;
                }
                // An exit should start from the pose left by earlier groups,
                // including held Spin, Grow/Shrink and Motion Path effects.
                if(!e.exit)p=basePose(v);
                const auto origin=p.position;
                const auto rotation=p.rotation;
                const auto scale=p.uniformScale;
                const qreal t=qBound(qreal(0),qreal(ms-e.startMs)/qMax(1,e.durationMs),qreal(1));
                const qreal f=e.exit?1-t:t;
                // Exit cannot resurrect an object hidden by an earlier group.
                p.visible=e.exit?(p.visible&&t<1):true;
                p.opacity=e.kind==slideshow::TransitionKind::Fade?f:1;
                if(usesRevealMask(e.kind)){p.reveal={e.kind,e.durationMs,e.dx,e.dy,e.spokes};p.revealFraction=f;}
                if(e.kind==slideshow::TransitionKind::Fly){
                    const qreal dx=e.dx<0?-v.size.width()-origin.x():e.dx>0?m_page->width()-origin.x():0;
                    const qreal dy=e.dy<0?-v.size.height()-origin.y():e.dy>0?m_page->height()-origin.y():0;
                    p.position=origin+QPointF(dx,dy)*(1-f);
                }
                if(e.kind==slideshow::TransitionKind::Zoom||e.turnAndGrow)p.uniformScale=qMax(qreal(.0001),scale*f);
                if(e.turnAndGrow)p.rotation=rotation+90*(1-f);
                if(e.kind==slideshow::TransitionKind::Wipe){
                    if(e.dx){p.clip.setWidth(v.size.width()*f);if((e.dx>0)!=e.exit)p.clip.moveRight(v.size.width());}
                    else{p.clip.setHeight(v.size.height()*f);if((e.dy>0)!=e.exit)p.clip.moveBottom(v.size.height());}
                }
            }
    }
    void applyGroupFrame(int active,int elapsed){
        // Retain completed groups as a plain-value snapshot. Rebuild only
        // when moving backwards across group boundaries or loading a slide.
        if(!m_poseCacheReady||active<=m_completedGroup){
            m_completedPoses=initialGroupPoses();m_completedGroup=-1;m_poseCacheReady=true;
        }
        while(m_completedGroup+1<active&&m_completedGroup+1<m_groups.size()){
            ++m_completedGroup;
            evaluateGroupPose(m_completedPoses,m_completedGroup,m_groups[m_completedGroup].span);
        }
        // Full refresh at group boundaries (including backward scrubbing).
        // During a tick only active targets can change. Copy their base poses
        // even before their delay elapses, so backward seeks reset them.
        const bool valid=active>=0&&active<m_groups.size();
        const bool partial=valid&&active==m_lastAppliedGroup;
        QHash<unsigned,FramePose> poses;
        if(partial){
            poses.reserve(m_groups[active].effects.size());
            for(const auto& e:m_groups[active].effects)
                if(!poses.contains(e.shapeId))poses.insert(e.shapeId,m_completedPoses.value(e.shapeId));
        }else poses=m_completedPoses;
        if(valid)evaluateGroupPose(poses,active,elapsed);
        m_lastAppliedGroup=active;
        for(auto it=poses.cbegin();it!=poses.cend();++it){
            const auto v=m_visuals.value(it.key());const auto& p=it.value();
            if(v.root->position()!=p.position)v.root->setPosition(p.position);
            if(v.root->rotation()!=p.rotation)v.root->setRotation(p.rotation);
            if(v.root->opacity()!=p.opacity)v.root->setOpacity(p.opacity);
            if(v.root->scale()!=p.uniformScale)v.root->setScale(p.uniformScale);
            if(v.root->isVisible()!=p.visible)v.root->setVisible(p.visible);
            if(v.clip->position()!=p.clip.topLeft())v.clip->setPosition(p.clip.topLeft());
            if(v.clip->size()!=p.clip.size())v.clip->setSize(p.clip.size());
            if(v.surface->position()!=-p.clip.topLeft())v.surface->setPosition(-p.clip.topLeft());
            v.scale->setFactors(p.factors.width(),p.factors.height(),v.size);
            v.clip->setClip(!v.surface->hasShadow()||p.clip!=QRectF(QPointF(),v.size));
            v.surface->setReveal(p.reveal,p.revealFraction);
        }
    }
    int previewElapsed()const{
        if(m_previewGroup<0||m_previewGroup>=m_groups.size())return 0;
        const qint64 elapsed=qint64(m_previewOffset)+(m_animationTimer.isActive()?m_animationClock.elapsed():qint64(0));
        return int(qBound(qint64(0),elapsed,qint64(m_groups[m_previewGroup].span)));
    }
    void updatePreviewTitle(int elapsed){
        if(m_previewGroup<0)return;
        const auto title=QStringLiteral("Animation %1 | %2 / %3 s | %4 | Space: Play/Pause · ←/→: Seek · R: Replay · Esc: Close")
            .arg(m_previewGroup+1).arg(elapsed/1000.0,0,'f',2)
            .arg(m_groups[m_previewGroup].span/1000.0,0,'f',2)
            .arg(m_animationTimer.isActive()?QStringLiteral("Playing"):QStringLiteral("Paused"));
        if(this->title()!=title)setTitle(title);
        if(m_scrubber)m_scrubber->setTime(elapsed,m_groups[m_previewGroup].span,m_animationTimer.isActive());
    }
    void seekPreview(int elapsed){
        if(m_previewGroup<0)return;
        m_animationTimer.stop();
        m_group=m_previewGroup;
        m_previewOffset=qBound(0,elapsed,m_groups[m_previewGroup].span);
        applyGroupFrame(m_group,m_previewOffset);
        updatePreviewTitle(m_previewOffset);
    }
    void togglePreviewPlayback(){
        if(m_previewGroup<0)return;
        if(m_animationTimer.isActive()){seekPreview(previewElapsed());return;}
        if(m_previewOffset>=m_groups[m_previewGroup].span)m_previewOffset=0;
        m_group=m_previewGroup;
        applyGroupFrame(m_group,m_previewOffset);
        m_animationClock.start();m_animationTimer.start();
        updatePreviewTitle(m_previewOffset);
    }
    void startGroup(int index){
        m_autoTimer.stop();
        m_group=index;m_previewOffset=0;
        applyGroupFrame(index,0);m_animationClock.start();m_animationTimer.start();
        updatePreviewTitle(0);
    }
    void finishAllAnimationGroups(){
        if(!m_groups.isEmpty())applyGroupFrame(int(m_groups.size())-1,m_groups.last().span);
        else applyAnimationFrame(m_span);
    }
    int visibleFrom(int first,int direction){
        if(direction!=1&&direction!=-1)return -1;
        for(int i=first;i>=0&&i<m_model->slideCount();i+=direction){
            if(!m_skipHidden)return i;
            QByteArray xml;
            if(!m_model->slideXml(i,&xml)||!slideshow::nativeSlideHidden(xml))return i;
        }
        return -1;
    }
    void navigateVisible(int first,int direction){
        const int target=visibleFrom(first,direction);
        if(target>=0&&target!=m_index)showSlide(target);
    }
    void scheduleAdvance(){
        m_autoTimer.stop();
        if(m_previewGroup>=0||m_autoPaused||m_blank||!isVisible()||
           m_animationTimer.isActive()||m_morphTimer.isActive())return;
        const bool pending=m_group+1<m_groups.size();
        const bool next=visibleFrom(m_index+1,1)>=0;
        const int delay=slideshow::nativePlaybackAdvanceDelay(m_intervalMs,m_nativeAdvanceMs,m_useNativeTiming,pending,next,false);
        if(delay>0)m_autoTimer.start(delay);
    }
    void setBlank(int mode){
        const bool wasBlank=m_blank!=0;
        m_blank=mode;
        if(!wasBlank&&mode){
            m_animationClock.hold();m_morphClock.hold();
        }else if(wasBlank&&!mode){
            m_animationClock.resume();m_morphClock.resume();
        }
        m_page->setVisible(!mode);
        setColor(mode==1?QColor(Qt::black):mode==2?QColor(Qt::white):QColor("#18202d"));
        scheduleAdvance();
    }
    void advance(){
        m_autoTimer.stop();
        if(m_blank){setBlank(0);return;}
        if(m_morphTimer.isActive()){finishMorph(true);return;}
        if(m_animationTimer.isActive()){
            m_animationTimer.stop();
            if(m_group>=0&&!m_groups.isEmpty())applyGroupFrame(m_group,m_groups[m_group].span);
            else applyAnimationFrame(m_span);
            scheduleAdvance();return;
        }
        if(m_previewGroup>=0){startGroup(m_previewGroup);return;}
        if(m_group+1<m_groups.size()){startGroup(m_group+1);return;}
        navigateVisible(m_index+1,1);
    }
    void tickAnimations(){
        if(m_blank)return;
        if(!m_groups.isEmpty()&&m_group>=0){
            const int span=m_groups[m_group].span;
            const int elapsed=int(qMin(qint64(span),m_animationClock.elapsed()+qint64(m_previewGroup>=0?m_previewOffset:0)));
            applyGroupFrame(m_group,elapsed);
            if(elapsed>=span){m_animationTimer.stop();if(m_previewGroup>=0)m_previewOffset=span;else scheduleAdvance();}
            if(m_scrubber)m_scrubber->setTime(elapsed,span,m_animationTimer.isActive());
            if(m_previewGroup>=0&&(elapsed>=span||elapsed/100!=m_previewLastTitleTick)){
                m_previewLastTitleTick=elapsed/100;updatePreviewTitle(elapsed);
            }
            return;
        }
        const int elapsed=int(qMin(qint64(m_span),m_animationClock.elapsed()));
        applyAnimationFrame(elapsed);
        if(elapsed>=m_span){m_animationTimer.stop();scheduleAdvance();}
    }
    QPointF windowPixel(QPointF logical,const QImage& image)const{
        // Actual readback dimensions, not an assumed scalar DPR; fractional
        // DPI rounding can differ along the two axes.
        return QPointF(logical.x()*image.width()/qMax(1,width()),
                       logical.y()*image.height()/qMax(1,height()));
    }
    void fitPage(){
        if(!m_page||m_page->width()<=0||m_page->height()<=0)return;
        const qreal pageHeight=height()-(m_scrubber?56:0);
        if(m_scrubber){m_scrubber->setPosition(QPointF(0,pageHeight));m_scrubber->setSize(QSizeF(width(),56));}
        const qreal scale=qMax(qreal(.001),qMin((width()-24.)/m_page->width(),(pageHeight-24.)/m_page->height()));
        m_page->setTransformOrigin(QQuickItem::TopLeft);m_page->setScale(scale);
        m_page->setPosition(QPointF((width()-m_page->width()*scale)/2,(pageHeight-m_page->height()*scale)/2));
    }
    SlideScene m_currentScene,m_oldScene;
    QList<QQuickItem*> m_oldChildren;
    QHash<unsigned,Visual> m_oldVisuals;
    QVector<MovingPair> m_moving;
    QTimer m_morphTimer;PlaybackClock m_morphClock;
    QQuickItem* m_morphBackground=nullptr;int m_morphDuration=0;
    QQuickItem* m_transitionOld=nullptr;QQuickItem* m_transitionNew=nullptr;
    DissolveMask* m_dissolveMask=nullptr;QImage m_dissolveFrame;
    SignatureFrame* m_signatureFrame=nullptr;
    slideshow::SignatureStyle m_signature=slideshow::SignatureStyle::Native;
    QHash<QQuickItem*,QPointF> m_transitionPositions;
    slideshow::TransitionPlan m_slideTransition;
    QHash<unsigned,Visual> m_visuals;
    QVector<slideshow::PptxEntrance> m_entrances;
    QVector<AnimationGroup> m_groups;int m_group=-1,m_previewGroup=-1;
    int m_previewOffset=0,m_previewLastTitleTick=-1;
    AnimationScrubber* m_scrubber=nullptr;bool m_scrubbing=false;
    QHash<const ScheduledEffect*,PreparedMotion> m_motionPaths;
    QHash<unsigned,FramePose> m_completedPoses;
    int m_completedGroup=-1,m_lastAppliedGroup=-2;bool m_poseCacheReady=false;
    PlaybackClock m_animationClock;
    QTimer m_animationTimer;
    int m_span=0;
    std::shared_ptr<PresentationModel> m_model;
    bool m_editorMode=false;
    dung::pptnative::EditGestureCallback m_editCallback;
    EditOutline* m_outline=nullptr;
    unsigned m_selectedShape=0;
    bool m_dragging=false,m_dragResize=false;
    QPointF m_dragStart;
    ppttransition::NativeGeometry m_dragOriginal,m_dragValue;
    QCache<QString,QImage> m_media{32*1024};
    QQuickItem* m_page=nullptr;
    int m_index=0,m_omitted=0;
    bool m_skipHidden=false;
    QTimer m_autoTimer;
    int m_intervalMs=0,m_nativeAdvanceMs=-1,m_blank=0;
    bool m_autoPaused=false,m_useNativeTiming=false;
};
}
QQuickWindow* dung::pptnative::createWindow(std::shared_ptr<pptmodel::PresentationModel> model,
                                            int slide,bool editorMode,QString* error){
    auto window=std::make_unique<Preview>();
    if(!window->attachModel(std::move(model),slide,editorMode)){
        if(error)*error=QStringLiteral("Cannot render staged OOXML model.");
        return nullptr;
    }
    if(error)error->clear();
    return window.release();
}
bool dung::pptnative::refreshWindow(QQuickWindow* window,int slide){
    auto* native=dynamic_cast<Preview*>(window);
    return native&&native->showSlide(slide);
}
void dung::pptnative::startWindowPlayback(QQuickWindow* window){
    if(auto* native=dynamic_cast<Preview*>(window))native->playAnimations();
}
void dung::pptnative::setEditorGestureCallback(QQuickWindow* window,EditGestureCallback callback){
    if(auto* native=dynamic_cast<Preview*>(window))native->setEditCallback(std::move(callback));
}
void dung::pptnative::selectEditorShape(QQuickWindow* window,unsigned shapeId){
    if(auto* native=dynamic_cast<Preview*>(window))native->selectShape(shapeId);
}
int dung::pptnative::runCli(int argc,char** argv){
    QGuiApplication app(argc,argv);
    const auto args=app.arguments();
    if(args.size()<2){qCritical()<<"Usage: dung-pptnativeprobe file.pptx [zero-based slide] [--fullscreen|--audit|--render-deck NEW_DIRECTORY]";return 2;}
    if(args.contains("--audit")){
        PresentationModel model;QString error;
        if(!model.open(args[1],&error)){qCritical().noquote()<<error;return 1;}
        const auto report=auditDeck(model);
        const auto json=QJsonDocument(report).toJson(QJsonDocument::Indented);
        if(std::fwrite(json.constData(),1,size_t(json.size()),stdout)!=size_t(json.size()))return 1;
        return report.value("failedSlides").toInt()>0?1:0;
    }
    if(args.contains("--qa-editor-gesture")){
        const int at=args.indexOf("--qa-editor-gesture");
        const auto output=args.value(at+1);
        auto model=std::make_shared<PresentationModel>();
        if(output.isEmpty()||!model->open(args[1]))return 2;
        Preview window;
        if(!window.attachModel(model,0,true))return 1;
        window.show();
        QTimer::singleShot(400,&window,[&]{app.exit(window.runEditorGestureQa(output)?0:1);});
        return app.exec();
    }
    bool ok=false;const int index=args.value(2).toInt(&ok);
    const bool cropQa=args.contains("--qa-crop");
    const bool groupQa=args.contains("--qa-group")||cropQa;
    const bool textQa=args.contains("--qa-text");
    const bool pictureQa=args.contains("--qa-picture-effects");
    const bool signatureQa=args.contains("--qa-signature");
    const bool entranceQa=args.contains("--qa-entrance");
    const bool groupCacheQa=args.contains("--qa-group-cache");
    const bool autoAdvanceQa=args.contains("--qa-auto-advance");
    const int deckArg=args.indexOf("--render-deck");
    const bool deckQa=deckArg>=0;
    const bool animationFrames=args.contains("--render-animation-frames");
    if((deckQa&&args.value(deckArg+1).isEmpty())||(animationFrames&&!deckQa))return 2;
    const bool qa=args.contains("--qa-morph")||groupQa||textQa||deckQa||entranceQa||pictureQa||signatureQa||autoAdvanceQa||groupCacheQa;
    Preview window;
    if(!window.open(args[1],ok?index:0,!qa&&args.contains("--skip-hidden")))return 1;
    const int previewArg=args.indexOf("--preview-group");
    if(previewArg>=0){
        bool groupOk=false;const int group=args.value(previewArg+1).toInt(&groupOk);
        if(qa||!groupOk||!window.setPreviewGroup(group)){qCritical()<<"Invalid preview group";return 2;}
    }
    const int transitionArg=args.indexOf("--preview-transition");
    int transitionTarget=-1;
    if(transitionArg>=0){
        bool targetOk=false;
        transitionTarget=args.value(transitionArg+1).toInt(&targetOk);
        if(qa||previewArg>=0||!targetOk||transitionTarget<=0)return 2;
    }
    const int signatureArg=args.indexOf("--signature");
    if(signatureArg>=0){
        bool signatureOk=false;
        const int style=args.value(signatureArg+1).toInt(&signatureOk);
        if(qa||previewArg>=0||transitionArg>=0||!signatureOk||
           style<int(slideshow::SignatureStyle::SilkWave)||style>int(slideshow::SignatureStyle::HologramScan))return 2;
        window.setSignatureStyle(static_cast<slideshow::SignatureStyle>(style));
    }
    const int intervalArg=args.indexOf("--interval-ms");
    int intervalMs=0;
    if(intervalArg>=0){
        bool intervalOk=false;
        intervalMs=args.value(intervalArg+1).toInt(&intervalOk);
        if(qa||previewArg>=0||transitionArg>=0||!intervalOk||intervalMs<1000||intervalMs>600000)return 2;
    }
    window.configureAutomaticPlayback(intervalMs,!qa&&previewArg<0&&transitionArg<0&&args.contains("--fullscreen"));
    const int screenArg=args.indexOf("--screen");
    if(screenArg>=0){
        bool screenOk=false;
        const int screenIndex=args.value(screenArg+1).toInt(&screenOk);
        const auto screens=QGuiApplication::screens();
        if(qa||!screenOk||screenIndex<0||screenIndex>=screens.size()){
            qCritical()<<"Invalid presentation screen";return 2;
        }
        auto* screen=screens.at(screenIndex);
        window.setScreen(screen);
        if(args.contains("--fullscreen"))window.setGeometry(screen->geometry());
    }
    if(!qa&&args.contains("--fullscreen"))window.showFullScreen();else window.show();
    if(qa)QTimer::singleShot(400,&window,[&]{app.exit((groupCacheQa?window.runGroupCacheQa():autoAdvanceQa?window.runAutoAdvanceQa():deckQa?window.runDeckQa(args.value(deckArg+1),animationFrames):signatureQa?window.runSignatureQa():pictureQa?window.runPictureEffectsQa():entranceQa?window.runEntranceQa():textQa?window.runTextQa():groupQa?window.runGroupQa(cropQa):window.runMorphQa())?0:1);});
    else if(transitionArg>=0)QTimer::singleShot(400,&window,[&]{
        if(!window.previewIncomingTransition(transitionTarget)){
            qWarning()<<"Incoming transition preview is not supported";app.exit(1);
        }
    });
    else QTimer::singleShot(0,&window,[&window]{window.playAnimations();});
    return app.exec();
}
