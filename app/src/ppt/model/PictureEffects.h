// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "ThemeModel.h"
#include "../../graphics/ImagePixels.h"
#include <QImage>
#include <QColor>
#include <QVector>
#include <QtMath>
#include <cmath>

namespace dung::pptmodel {
struct PictureEffect {
    enum Kind { Gray, Duotone, Alpha, BiLevel } kind=Gray;
    QColor dark,light;
    int amount=100000;
    bool operator==(const PictureEffect& o)const{
        return kind==o.kind&&dark==o.dark&&light==o.light&&amount==o.amount;
    }
};
inline bool drawingPercent(const QString& raw,qreal* result){
    QString value=raw;const bool pct=value.endsWith('%');
    if(pct)value.chop(1);
    bool ok=false;const qreal v=value.toDouble(&ok)/(pct?100.:100000.);
    if(!ok||!std::isfinite(v)||qAbs(v)>10)return false;
    *result=v;return true;
}
inline QColor readDrawingColor(QXmlStreamReader& r,const ThemeContext& theme,bool* unsupported=nullptr){
    const QString a="http://schemas.openxmlformats.org/drawingml/2006/main";
    const auto type=r.name().toString();const auto at=r.attributes();
    QColor c;
    if(type=="srgbClr")c=QColor("#"+at.value("val").toString());
    else if(type=="schemeClr")c=theme.color(at.value("val").toString());
    else if(type=="sysClr")c=QColor("#"+at.value("lastClr").toString());
    else if(type=="prstClr")c=QColor(at.value("val").toString());
    while(r.readNextStartElement()){
        const auto op=r.name().toString();qreal v=0;
        if(r.namespaceUri()!=a||!c.isValid()||!drawingPercent(r.attributes().value("val").toString(),&v)){
            if(unsupported)*unsupported=true;r.skipCurrentElement();continue;
        }
        auto clamp=[](qreal n){return qBound(qreal(0),n,qreal(1));};
        qreal h=c.hslHueF(),s=c.hslSaturationF(),l=c.lightnessF(),alpha=c.alphaF();
        if(op=="shade"||op=="tint"){
            auto channel=[&](qreal x){return clamp(op=="shade"?x*v:x*v+1-v);};
            c.setRgbF(channel(c.redF()),channel(c.greenF()),channel(c.blueF()),alpha);
        }else if(op=="satMod"||op=="satOff"||op=="sat"||op=="lumMod"||op=="lumOff"||op=="lum"){
            if(op=="satMod")s*=v;else if(op=="satOff")s+=v;else if(op=="sat")s=v;
            else if(op=="lumMod")l*=v;else if(op=="lumOff")l+=v;else l=v;
            c.setHslF(h,clamp(s),clamp(l),alpha);
        }else if(op=="alpha"||op=="alphaMod"||op=="alphaOff"){
            c.setAlphaF(clamp(op=="alpha"?v:op=="alphaMod"?alpha*v:alpha+v));
        }else if(unsupported)*unsupported=true;
        r.skipCurrentElement();
    }
    return c;
}
// Parse only immediate DrawingML blip effects. The a14 original-image
// metadata is deliberately not substituted for the referenced rendered image.
inline QVector<PictureEffect> readPictureEffects(QXmlStreamReader& r,const ThemeContext& theme,bool* unsupported){
    QVector<PictureEffect> effects;
    const QString a="http://schemas.openxmlformats.org/drawingml/2006/main";
    while(r.readNextStartElement()){
        const auto name=r.name().toString();
        if(r.namespaceUri()!=a||name=="extLst"){r.skipCurrentElement();continue;}
        PictureEffect e;bool valid=true;
        if(name=="grayscl"){
            e.kind=PictureEffect::Gray;r.skipCurrentElement();
        }else if(name=="biLevel"){
            e.kind=PictureEffect::BiLevel;qreal threshold=0;
            const auto raw=r.attributes().value("thresh").toString();
            valid=!raw.isEmpty()&&drawingPercent(raw,&threshold)&&threshold>=0&&threshold<=1;
            if(valid)e.amount=qRound(threshold*100000);
            r.skipCurrentElement();
        }else if(name=="alphaModFix"){
            e.kind=PictureEffect::Alpha;qreal v=1;
            const auto raw=r.attributes().value("amt").toString();
            if(!raw.isEmpty()&&(!drawingPercent(raw,&v)||v<0||v>1))valid=false;
            e.amount=qRound(v*100000);r.skipCurrentElement();
        }else if(name=="duotone"){
            e.kind=PictureEffect::Duotone;QVector<QColor> colors;
            while(r.readNextStartElement()){
                if(r.namespaceUri()==a)colors.append(readDrawingColor(r,theme,unsupported));
                else r.skipCurrentElement();
            }
            valid=colors.size()==2&&colors[0].isValid()&&colors[1].isValid();
            if(valid){e.dark=colors[0];e.light=colors[1];}
        }else{valid=false;r.skipCurrentElement();}
        if(valid&&effects.size()<32)effects.append(e);
        else if(unsupported)*unsupported=true;
    }
    return effects;
}
inline QString pictureEffectsKey(const QVector<PictureEffect>& effects){
    QString key;
    for(const auto& e:effects)key+=":"+QString::number(int(e.kind))+","+e.dark.name(QColor::HexArgb)+","+e.light.name(QColor::HexArgb)+","+QString::number(e.amount);
    return key;
}
inline QImage applyPictureEffects(QImage source,const QVector<PictureEffect>& effects){
    if(source.isNull()||effects.isEmpty())return source;
    // Work once on straight-alpha decoded pixels, then cache the resulting
    // premultiplied image for Qt composition. Never reprocess per frame.
    source=source.convertToFormat(QImage::Format_ARGB32);
    for(int y=0;y<source.height();++y){
        auto* row=reinterpret_cast<QRgb*>(source.scanLine(y));
        for(int x=0;x<source.width();++x){
            int r=qRed(row[x]),g=qGreen(row[x]),b=qBlue(row[x]),alpha=qAlpha(row[x]);
            for(const auto& e:effects){
                if(e.kind==PictureEffect::Alpha){alpha=(alpha*e.amount+50000)/100000;continue;}
                // DrawingML grayscale weights; duotone uses luminance as
                // interpolation parameter between the two authored colors.
                const int lum=dung::graphics::luminance(r,g,b);
                if(e.kind==PictureEffect::Gray){r=g=b=lum;continue;}
                if(e.kind==PictureEffect::BiLevel){
                    r=g=b=(lum*100000>=255*e.amount)?255:0;
                    continue;
                }
                auto blend=[&](int low,int high){return (low*(255-lum)+high*lum+127)/255;};
                r=blend(e.dark.red(),e.light.red());g=blend(e.dark.green(),e.light.green());b=blend(e.dark.blue(),e.light.blue());
            }
            row[x]=qRgba(r,g,b,alpha);
        }
    }
    return source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}
}
