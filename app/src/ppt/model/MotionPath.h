// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QPainterPath>
#include <QTransform>
#include <QSizeF>
#include <QRegularExpression>
#include <QStringList>
#include <cmath>
namespace dung::pptmodel {
// OOXML motion path coordinates are fractions of slide dimensions.
// Parse a single continuous M/L/C/Z/E path, including relative commands.
// Unknown primitives and disconnected paths are explicitly rejected.
inline bool parseMotionPath(const QString& source,QPainterPath* output){
    if(!output||source.size()>65536)return false;
    const auto tokens=source.split(QRegularExpression("[,\\s]+"),Qt::SkipEmptyParts);
    if(tokens.size()<4||tokens.size()>8192)return false;
    QPainterPath path;QPointF current,start;bool started=false,ended=false,moved=false;
    qsizetype i=0;
    auto point=[&](QPointF* p){
        if(i+1>=tokens.size())return false;
        bool xok=false,yok=false;const auto x=tokens[i++].toDouble(&xok),y=tokens[i++].toDouble(&yok);
        if(!xok||!yok||!std::isfinite(x)||!std::isfinite(y)||qAbs(x)>16||qAbs(y)>16)return false;
        *p=QPointF(x,y);return true;
    };
    while(i<tokens.size()){
        const auto token=tokens[i++];
        if(token.size()!=1||ended)return false;
        const auto cmd=token[0].toUpper();const bool relative=token[0].isLower();
        if(cmd=='M'){
            if(started||!point(&current))return false;
            start=current;path.moveTo(start);started=true;
        }else if(!started)return false;
        else if(cmd=='L'){
            QPointF p;if(!point(&p))return false;if(relative)p+=current;
            path.lineTo(p);current=p;moved=true;
        }else if(cmd=='C'){
            QPointF a,b,c;if(!point(&a)||!point(&b)||!point(&c))return false;
            if(relative){a+=current;b+=current;c+=current;}
            path.cubicTo(a,b,c);current=c;moved=true;
        }else if(cmd=='Z'){path.closeSubpath();current=start;}
        else if(cmd=='E'){ended=true;}
        else return false;
        if(qAbs(current.x())>32||qAbs(current.y())>32)return false;
    }
    if(!ended||!moved||path.length()<=0)return false;
    *output=path;return true;
}
// Convert to slide pixel coordinates before calculating distance: fractions
// on a widescreen page have different horizontal/vertical physical lengths.
inline QPointF sampleMotionPath(const QPainterPath& path,QSizeF page,qreal progress){
    QTransform transform;transform.scale(page.width(),page.height());
    const auto scaled=transform.map(path);
    const auto length=scaled.length();
    const qreal t=qBound(qreal(0),progress,qreal(1));
    return scaled.pointAtPercent(length>0?scaled.percentAtLength(length*t):0);
}
}
