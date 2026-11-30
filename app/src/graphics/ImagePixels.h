// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QImage>
#include <QtMath>
namespace dung::graphics {
inline int luminance(int r,int g,int b){return qBound(0,(299*r+587*g+114*b+500)/1000,255);}
struct Adjustments {
    int brightness=0,contrast=0,saturation=0,opacity=100;
    bool gray=false,flipH=false,flipV=false;
    bool valid()const{return qAbs(qint64(brightness))<=100&&qAbs(qint64(contrast))<=100&&qAbs(qint64(saturation))<=100&&opacity>=0&&opacity<=100;}
    bool neutral()const{return !brightness&&!contrast&&!saturation&&opacity==100&&!gray&&!flipH&&!flipV;}
    QString key()const{return QStringLiteral("%1:%2:%3:%4:%5:%6:%7").arg(brightness).arg(contrast).arg(saturation).arg(opacity).arg(gray?1:0).arg(flipH?1:0).arg(flipV?1:0);}
};
inline QImage adjustImage(QImage image,const Adjustments& a){
    if(image.isNull()||!a.valid())return {};
    if(a.neutral())return image;
    if(a.flipH||a.flipV)image=image.mirrored(a.flipH,a.flipV);
    image=image.convertToFormat(QImage::Format_ARGB32);
    const qreal contrast=1.+a.contrast/100.,sat=a.gray?0.:1.+a.saturation/100.;
    for(int y=0;y<image.height();++y){
        auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));
        for(int x=0;x<image.width();++x){
            const auto v=row[x];const int lum=luminance(qRed(v),qGreen(v),qBlue(v));
            auto channel=[&](int value){return qBound(0,qRound((lum+(value-lum)*sat-127.5)*contrast+127.5+a.brightness*2.55),255);};
            row[x]=qRgba(channel(qRed(v)),channel(qGreen(v)),channel(qBlue(v)),(qAlpha(v)*a.opacity+50)/100);
        }
    }
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}
}
