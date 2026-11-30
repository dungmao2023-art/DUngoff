// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QXmlStreamReader>
#include <QRectF>
#include <QHash>
#include <QSet>
#include <QVector>
#include <QString>
#include <QImage>
#include <QSize>
#include <QStringList>
#include <QCryptographicHash>
#include <algorithm>
#include <cmath>
namespace slideshow {
// Metadata from the original OOXML, not the engine's process-local pointers.
// Coordinates include objects beyond the slide edge: do not clamp them.
struct MorphMediaPreview {
    QSize sourceSize;
    QImage thumbnail; // 64x64 premultiplied RGBA, normalized for comparison
};
struct MorphObject {
    QString kind,creationId,name,text,mediaKey,originalMediaKey;
    QRectF bounds;
    qreal rotation=0;
    bool flipH=false,flipV=false;
    unsigned shapeId=0;
    bool hidden=false;
    MorphMediaPreview mediaPreview;
    QString shapeStyleKey;
};
struct MorphPair {int from=-1,to=-1;};
inline bool morphObjects(const QByteArray& xml,QVector<MorphObject>* result,
                         const QHash<QString,QString>& mediaKeys={},
                         const QHash<QString,MorphMediaPreview>& previews={}){
    if(!result)return false;
    result->clear();
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    const QString a=QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main");
    const QString a16=QStringLiteral("http://schemas.microsoft.com/office/drawing/2014/main");
    const QString rel=QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships");
    QXmlStreamReader r(xml);
    QVector<MorphObject> items;
    int depth=0,tree=0,object=0,props=0,xfrm=0,nv=0,textDepth=0;
    bool root=false,offset=false,extent=false;
    MorphObject current;
    int styleDepth=0;
    bool styleSafe=true,styleGeometry=false;
    QByteArray styleBytes;
    auto styleToken=[&](const QString& v){
        const auto b=v.toUtf8();styleBytes+=QByteArray::number(b.size())+':'+b;
        if(styleBytes.size()>65536)styleSafe=false;
    };
    auto number=[](const QXmlStreamAttributes& attr,const QString& key,qreal* value){
        bool ok=false;const qreal n=attr.value(key).toDouble(&ok);
        if(!ok||!std::isfinite(n)||qAbs(n)>1e9)return false;
        *value=n;return true;
    };
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return false;
        if(r.isStartElement()){
            if(++depth>64)return false;
            const auto ns=r.namespaceUri(),name=r.name();
            const auto attr=r.attributes();
            if(depth==1){root=ns==p&&name==QLatin1String("sld");if(!root)return false;}
            if(depth==3&&ns==p&&name==QLatin1String("spTree"))tree=depth;
            if(tree&&depth==tree+1&&ns==p&&
               (name==QLatin1String("sp")||name==QLatin1String("pic")||name==QLatin1String("grpSp")||
                name==QLatin1String("cxnSp")||name==QLatin1String("graphicFrame"))){
                if(items.size()>=256)return false;
                object=depth;current={};current.kind=name.toString();offset=false;extent=false;
                styleDepth=0;styleSafe=true;styleGeometry=false;styleBytes.clear();
            }
            if(!object)continue;
            if(depth==object+1&&ns==p&&(name==QLatin1String("spPr")||name==QLatin1String("grpSpPr")))props=depth;
            if(depth==object+2&&ns==p&&name==QLatin1String("cNvPr")){
                nv=depth;current.name=attr.value(QLatin1String("name")).toString();
                bool ok=false;current.shapeId=attr.value(QLatin1String("id")).toUInt(&ok);
                if(!ok||!current.shapeId)return false;
                current.hidden=attr.value(QLatin1String("hidden"))==QLatin1String("1")||attr.value(QLatin1String("hidden"))==QLatin1String("true");
            }
            if(nv&&ns==a16&&name==QLatin1String("creationId"))
                current.creationId=attr.value(QLatin1String("id")).toString().toUpper();
            if((props&&depth==props+1&&ns==a&&name==QLatin1String("xfrm"))||
               (depth==object+1&&ns==p&&name==QLatin1String("xfrm"))){
                xfrm=depth;
                if(attr.hasAttribute(QLatin1String("rot"))){
                    qreal rot=0;if(!number(attr,QStringLiteral("rot"),&rot))return false;
                    current.rotation=rot/60000.0;
                }
                current.flipH=attr.value(QLatin1String("flipH"))==QLatin1String("1")||
                              attr.value(QLatin1String("flipH"))==QLatin1String("true");
                current.flipV=attr.value(QLatin1String("flipV"))==QLatin1String("1")||
                              attr.value(QLatin1String("flipV"))==QLatin1String("true");
            }
            if(xfrm&&depth==xfrm+1&&ns==a){
                if(name==QLatin1String("off")){
                    qreal x,y;if(!number(attr,QStringLiteral("x"),&x)||!number(attr,QStringLiteral("y"),&y))return false;
                    current.bounds.moveTopLeft(QPointF(x,y));offset=true;
                }else if(name==QLatin1String("ext")){
                    qreal w,h;if(!number(attr,QStringLiteral("cx"),&w)||!number(attr,QStringLiteral("cy"),&h)||w<0||h<0)return false;
                    current.bounds.setSize(QSizeF(w,h));extent=true;
                }
            }
            // A recreated simple shape can have a new ID and name. Record
            // the exact non-transform visual properties, not its position.
            if(current.kind=="sp"&&depth==object+1&&ns==p&&
               (name==QLatin1String("spPr")||name==QLatin1String("style")))styleDepth=depth;
            if(styleDepth&&!xfrm&&styleSafe){
                if(ns!=a&&ns!=p)styleSafe=false;
                if(ns==a&&name==QLatin1String("prstGeom"))styleGeometry=true;
                if(name==QLatin1String("blipFill")||name==QLatin1String("extLst")||
                   name==QLatin1String("custGeom"))styleSafe=false;
                if(styleSafe){
                    styleToken("+");styleToken(ns.toString());styleToken(name.toString());
                    QStringList keys;
                    for(const auto& at:attr){
                        if(!at.namespaceUri().isEmpty()){styleSafe=false;break;}
                        keys.append(at.name().toString());
                    }
                    keys.sort();
                    for(const auto& k:keys){styleToken(k);styleToken(attr.value(k).toString());}
                    styleToken(";");
                }
            }
            if(ns==a&&name==QLatin1String("t"))textDepth=depth;
            // Office picture adjustments can re-encode a different PNG while
            // retaining the same immutable JPEG XR original in imgLayer.
            if(current.kind==QLatin1String("pic")&&
               ns==QLatin1String("http://schemas.microsoft.com/office/drawing/2010/main")&&name==QLatin1String("imgLayer")){
                const auto key=mediaKeys.value(attr.value(rel,QStringLiteral("embed")).toString());
                if(!key.isEmpty())current.originalMediaKey=key;
            }
            if(ns==a&&name==QLatin1String("blip")&&current.kind==QLatin1String("pic")){
                const auto id=attr.value(rel,QStringLiteral("embed")).toString();
                current.mediaKey=mediaKeys.value(id);
                current.mediaPreview=previews.value(id);
            }
        }else if(r.isCharacters()&&object){
            if(styleDepth&&!xfrm&&!r.isWhitespace()&&styleSafe){styleToken("text");styleToken(r.text().toString());}
            if(textDepth){if(current.text.size()+r.text().size()>65536)return false;current.text+=r.text().toString();}
        }else if(r.isEndElement()){
            if(depth==textDepth){textDepth=0;current.text+=QLatin1Char(' ');}
            if(depth==nv)nv=0;
            if(styleDepth&&!xfrm&&styleSafe){styleToken("-");styleToken(r.name().toString());}
            if(depth==styleDepth)styleDepth=0;
            if(depth==xfrm)xfrm=0;
            if(depth==props)props=0;
            if(depth==object){
                if(!offset||!extent||!current.shapeId)return false;
                // Connectors can have zero geometric width/height. Keep a
                // nonzero local reference without changing their source XML.
                current.bounds.setWidth(qMax(qreal(1),current.bounds.width()));
                current.bounds.setHeight(qMax(qreal(1),current.bounds.height()));
                current.text=current.text.simplified();
                if(styleSafe&&styleGeometry&&!styleBytes.isEmpty()&&current.text.isEmpty()){
                    styleToken(QString::number(current.bounds.width(),'g',17));
                    styleToken(QString::number(current.bounds.height(),'g',17));
                    if(styleSafe)current.shapeStyleKey=QString::fromLatin1(QCryptographicHash::hash(styleBytes,QCryptographicHash::Sha256).toHex());
                }
                items.append(current);object=0;
            }
            if(depth==tree)tree=0;
            --depth;
        }
    }
    if(r.hasError()||!root||items.isEmpty())return false;
    *result=items;return true;
}
// Re-encoded or slightly resized images can have different package hashes.
// Compare normalized premultiplied color and alpha, not a filename or a
// description. Keep the threshold deliberately narrow.
inline bool nearMorphMedia(const MorphMediaPreview& a,const MorphMediaPreview& b){
    if(a.sourceSize.isEmpty()||b.sourceSize.isEmpty()||a.thumbnail.size()!=QSize(64,64)||
       b.thumbnail.size()!=QSize(64,64)||a.thumbnail.format()!=QImage::Format_RGBA8888_Premultiplied||
       b.thumbnail.format()!=QImage::Format_RGBA8888_Premultiplied)return false;
    const double ar=double(a.sourceSize.width())/a.sourceSize.height(),
                 br=double(b.sourceSize.width())/b.sourceSize.height();
    if(qAbs(ar/br-1.0)>.015)return false;
    int severe=0,total=0,nonempty=0,transparent=0,alphaTotal=0,alphaSevere=0;
    for(int y=0;y<64;++y){
        const auto* x=a.thumbnail.constScanLine(y);const auto* z=b.thumbnail.constScanLine(y);
        for(int i=0;i<64;++i){
            const int offset=4*i;
            if(qMax(x[offset+3],z[offset+3])>16)++nonempty;
            else ++transparent;
            const int alpha=qAbs(int(x[offset+3])-int(z[offset+3]));
            alphaTotal+=alpha;if(alpha>8)++alphaSevere;
            int d=0;for(int k=0;k<4;++k)d=qMax(d,qAbs(int(x[offset+k])-int(z[offset+k])));
            total+=d;if(d>32)++severe;
        }
    }
    if(nonempty<128)return false;
    if(total<=4096*2&&severe<=40)return true;
    // Two versions of the same cutout may have slightly different brightness
    // or compression. Require an almost exact, nontrivial transparent mask
    // and close colors; never use this relaxation for opaque rectangles.
    return transparent>=256&&alphaTotal<=4096&&alphaSevere<=12&&total<=4096*6&&severe<=160;
}
// Explicit !! names override automatic matching. Every key must be unique
// on BOTH slides. Ordinary names and transient shape IDs are never enough.
inline QVector<MorphPair> matchMorphObjects(const QVector<MorphObject>& from,const QVector<MorphObject>& to){
    QVector<MorphPair> pairs;
    QSet<int> usedFrom,usedTo;
    auto match=[&](auto key){
        QHash<QString,QVector<int>> a,b;
        for(int i=0;i<from.size();++i){const auto k=key(from[i]);if(!k.isEmpty())a[k].append(i);}
        for(int i=0;i<to.size();++i){const auto k=key(to[i]);if(!k.isEmpty())b[k].append(i);}
        for(int j=0;j<to.size();++j){
            const auto k=key(to[j]);
            if(k.isEmpty()||usedTo.contains(j)||a.value(k).size()!=1||b.value(k).size()!=1)continue;
            const int i=a.value(k).first();
            if(usedFrom.contains(i)||from[i].kind!=to[j].kind)continue;
            // Explicitly named Morph objects do not participate in implicit matches.
            if((from[i].name.startsWith("!!")||to[j].name.startsWith("!!"))&&from[i].name!=to[j].name)continue;
            pairs.append({i,j});usedFrom.insert(i);usedTo.insert(j);
        }
    };
    match([](const MorphObject& o){return o.name.startsWith("!!")?o.name:QString();});
    match([](const MorphObject& o){return o.creationId;});
    match([](const MorphObject& o){return o.mediaKey.isEmpty()?QString():o.kind+":"+o.mediaKey;});
    match([](const MorphObject& o){return o.originalMediaKey.isEmpty()?QString():o.kind+":"+o.originalMediaKey;});
    match([](const MorphObject& o){return o.text.isEmpty()?QString():o.kind+":"+o.text;});
    // Only match a unique, same-size empty preset shape with an identical
    // style. Explicit names, creation IDs and text/media identity win first.
    match([](const MorphObject& o){return o.shapeStyleKey;});
    // Last resort: exactly one reciprocal candidate among unmatched pictures.
    // Never override a stable ID or an explicit !! name.
    QHash<int,QVector<int>> nearFrom,nearTo;
    for(int i=0;i<from.size();++i){
        if(usedFrom.contains(i)||from[i].kind!="pic"||from[i].name.startsWith("!!"))continue;
        for(int j=0;j<to.size();++j){
            if(usedTo.contains(j)||to[j].kind!="pic"||to[j].name.startsWith("!!"))continue;
            if(nearMorphMedia(from[i].mediaPreview,to[j].mediaPreview)){
                nearFrom[i].append(j);nearTo[j].append(i);
            }
        }
    }
    for(int j=0;j<to.size();++j){
        if(nearTo.value(j).size()!=1)continue;
        const int i=nearTo.value(j).first();
        if(nearFrom.value(i).size()!=1)continue;
        pairs.append({i,j});usedFrom.insert(i);usedTo.insert(j);
    }
    for(int i=0;i<from.size();++i)if(!usedFrom.contains(i))pairs.append({i,-1});
    for(int j=0;j<to.size();++j)if(!usedTo.contains(j))pairs.append({-1,j});
    return pairs;
}
struct MorphPose {QRectF bounds;qreal rotation=0,opacity=1;};
inline MorphPose morphPose(const MorphObject* from,const MorphObject* to,qreal progress){
    const qreal t=qBound(qreal(0),progress,qreal(1));
    if(!from&&!to)return {{},0,0};
    if(!from)return {to->bounds,to->rotation,t};
    if(!to)return {from->bounds,from->rotation,1-t};
    const auto a=from->bounds,b=to->bounds;
    qreal delta=std::fmod(to->rotation-from->rotation,360.0);
    if(delta>180)delta-=360;else if(delta< -180)delta+=360;
    return {QRectF(a.x()+(b.x()-a.x())*t,a.y()+(b.y()-a.y())*t,
                  a.width()+(b.width()-a.width())*t,a.height()+(b.height()-a.height())*t),
            from->rotation+delta*t,1};
}
}
