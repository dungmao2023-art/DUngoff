// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QPainterPath>
#include <QTransform>
#include <QSizeF>
#include <QRegularExpression>
#include <QStringList>
#include <cmath>
#include <QVector>
#include <algorithm>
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
// Cache cumulative lengths for straight segments. Curved paths retain Qt's
// arc-length solver, avoiding a lossy approximation of authored Beziers.
struct PreparedMotionPath {
    QPainterPath path;
    qreal length=0;
    QVector<QPointF> vertices;
    QVector<qreal> distances;
    void prepare(const QPainterPath& source,QSizeF page){
        QTransform transform;transform.scale(page.width(),page.height());
        path=transform.map(source);length=path.length();
        vertices.clear();distances.clear();
        for(int i=0;i<path.elementCount();++i){
            const auto e=path.elementAt(i);
            if((i==0&&!e.isMoveTo())||(i>0&&!e.isLineTo())){
                vertices.clear();distances.clear();return;
            }
            const QPointF p(e.x,e.y);
            if(vertices.isEmpty()){vertices.append(p);distances.append(0);continue;}
            const auto delta=p-vertices.constLast();
            const qreal segment=std::hypot(delta.x(),delta.y());
            if(segment<=0)continue;
            vertices.append(p);distances.append(distances.constLast()+segment);
        }
    }
    QPointF sample(qreal progress)const{
        const qreal t=qBound(qreal(0),progress,qreal(1));
        if(vertices.size()>1){
            const qreal target=distances.constLast()*t;
            if(t<=0)return vertices.constFirst();
            if(t>=1)return vertices.constLast();
            const auto it=std::lower_bound(distances.cbegin()+1,distances.cend(),target);
            const auto i=it-distances.cbegin();
            const qreal f=(target-distances[i-1])/(distances[i]-distances[i-1]);
            return vertices[i-1]+(vertices[i]-vertices[i-1])*f;
        }
        return path.pointAtPercent(length>0?path.percentAtLength(length*t):0);
    }
};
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
