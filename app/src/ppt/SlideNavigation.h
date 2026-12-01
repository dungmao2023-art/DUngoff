// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QString>
#include <QSize>
#include <QSizeF>
#include <algorithm>
#include <limits>
#include <QVector>
#include <QXmlStreamReader>
namespace slideshow {
// Explicit PPTX timing differs from the engine's zero/default value:
// advTm="0" is an immediate advance, a missing advTm is manual.
struct NativeSlideTiming {int advanceMs=-1;int morphMs=-1;};
// The optional validity result distinguishes a valid slide with no timing
// from an incomplete/invalid XML scan. Import protection can reuse this scan.
inline NativeSlideTiming nativeSlideTiming(const QByteArray& xml,bool* valid=nullptr){
    if(valid)*valid=false;
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    const QString mc=QStringLiteral("http://schemas.openxmlformats.org/markup-compatibility/2006");
    const QString p14=QStringLiteral("http://schemas.microsoft.com/office/powerpoint/2010/main");
    const QString p159=QStringLiteral("http://schemas.microsoft.com/office/powerpoint/2015/09/main");
    QXmlStreamReader r(xml);
    int depth=0,alternate=0,choice=0,fallback=0,transition=0;
    NativeSlideTiming direct,preferred,legacy,current;
    int which=0;bool root=false;
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return {};
        if(r.isStartElement()){
            ++depth;const auto ns=r.namespaceUri(),name=r.name();
            if(depth==1){root=ns==p&&name==QLatin1String("sld");if(!root)return {};}
            if(depth==2&&ns==mc&&name==QLatin1String("AlternateContent"))alternate=depth;
            if(alternate&&depth==3&&ns==mc){
                if(name==QLatin1String("Choice"))choice=depth;
                if(name==QLatin1String("Fallback"))fallback=depth;
            }
            if(ns==p&&name==QLatin1String("transition")&&
               (depth==2||(depth==4&&(choice||fallback)))){
                transition=depth;which=depth==2?1:choice?2:3;current={};
                const auto a=r.attributes();
                bool ok=false;
                const auto value=a.value(QLatin1String("advTm"));
                const int ms=value.toInt(&ok);
                if(ok&&ms>=0&&ms<=600000)current.advanceMs=ms;
                const int duration=a.value(p14,QStringLiteral("dur")).toInt(&ok);
                current.morphMs=ok&&duration>0&&duration<=10000?duration:2000;
            }else if(transition&&depth==transition+1&&ns==p159&&name==QLatin1String("morph")&&
                    r.attributes().value(QLatin1String("option"))==QLatin1String("byObject")){
                // A negative sentinel is replaced only for a real Morph child.
                current.morphMs=-current.morphMs-2;
            }
        }else if(r.isEndElement()){
            if(depth==transition){
                current.morphMs=current.morphMs<=-3?-current.morphMs-2:-1;
                if(which==1)direct=current;else if(which==2)preferred=current;else legacy=current;
                transition=0;which=0;
            }
            if(depth==choice)choice=0;
            if(depth==fallback)fallback=0;
            if(depth==alternate)alternate=0;
            --depth;
        }
    }
    if(r.hasError()||!root||depth!=0)return {};
    if(valid)*valid=true;
    if(preferred.morphMs>=0||preferred.advanceMs>=0)return preferred;
    if(direct.advanceMs>=0||direct.morphMs>=0)return direct;
    return legacy;
}
// The slide-level OOXML show attribute is independent of shape visibility.
inline bool nativeSlideHidden(const QByteArray& xml){
    QXmlStreamReader r(xml);
    if(!r.readNextStartElement()||r.namespaceUri()!=QLatin1String("http://schemas.openxmlformats.org/presentationml/2006/main")||
       r.name()!=QLatin1String("sld"))return false;
    const auto show=r.attributes().value(QLatin1String("show"));
    return show==QLatin1String("0")||show==QLatin1String("false");
}
inline QSizeF nativePageEmu(const QByteArray& xml){
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    QXmlStreamReader r(xml);int depth=0,found=0;QSizeF page;bool root=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(r.isStartElement()){
            ++depth;
            if(depth==1){root=r.namespaceUri()==p&&r.name()==QLatin1String("presentation");if(!root)return {};}
            if(depth==2&&r.namespaceUri()==p&&r.name()==QLatin1String("sldSz")){
                if(++found!=1)return {};
                bool x=false,y=false;
                const auto w=r.attributes().value(QLatin1String("cx")).toLongLong(&x);
                const auto h=r.attributes().value(QLatin1String("cy")).toLongLong(&y);
                if(!x||!y||w<1||h<1||w>51206400||h>51206400)return {};
                page=QSizeF(w,h);
            }
        }else if(r.isEndElement())--depth;
    }
    return !r.hasError()&&root&&found==1?page:QSizeF();
}
inline int nativeAdvanceDelay(int explicitMs,bool pendingEffects){
    return explicitMs>=0&&!pendingEffects?qMax(1,explicitMs):0;
}
// Monotonic elapsed-time accounting shared by playback and deterministic QA.
// Values are milliseconds since the current effect began.
struct PlaybackHold {
    qint64 heldAt=-1,heldTotal=0;
    void reset(){heldAt=-1;heldTotal=0;}
    void hold(qint64 now){if(heldAt<0)heldAt=now;}
    void resume(qint64 now){if(heldAt>=0){heldTotal+=qMax<qint64>(0,now-heldAt);heldAt=-1;}}
    qint64 elapsed(qint64 now)const{return qMax<qint64>(0,(heldAt>=0?heldAt:now)-heldTotal);}
};
// Shared scheduling policy for the retained OOXML scene player.
inline int nativePlaybackAdvanceDelay(int intervalMs,int authoredMs,bool useAuthored,
                                      bool pendingEffects,bool hasNext,bool blocked){
    if(blocked)return 0;
    if(intervalMs>=1000&&intervalMs<=600000)return pendingEffects||hasNext?intervalMs:0;
    if(intervalMs==0&&useAuthored&&hasNext)return nativeAdvanceDelay(authoredMs,pendingEffects);
    return 0;
}
inline QSize thumbnailSize(long w,long h) {
    if(w<=0 || h<=0 || w>std::numeric_limits<int>::max() || h>std::numeric_limits<int>::max()) return {};
    const double scale=std::min(128.0/w,96.0/h);
    return QSize(std::max(1,int(w*scale)),std::max(1,int(h*scale)));
}
inline int firstVisible(const QVector<bool>& visible,int start) {
    if (visible.isEmpty()) return -1;
    if (start<0 || start>=visible.size()) start=0;
    for(int i=start;i<visible.size();++i) if(visible[i]) return i;
    for(int i=start-1;i>=0;--i) if(visible[i]) return i;
    return -1;
}
// Find the adjacent visible slide. No wrap, no hidden slides, invalid inputs rejected.
inline int adjacentVisible(const QVector<bool>& visible,int current,int direction) {
    if(current<0||current>=visible.size()||(direction!=-1&&direction!=1))return -1;
    for(int i=current+direction;i>=0&&i<visible.size();i+=direction)
        if(visible[i])return i;
    return -1;
}
// Session-only autoplay: finish pending effects even on the final slide,
// then stop without closing or wrapping.
inline int autoAdvanceDelay(const QVector<bool>& visible,int current,int intervalMs,
                            bool paused,bool blank,bool enteringNumber,bool rendered,bool pendingEffects=false) {
    return current>=0&&current<visible.size()&&visible[current]&&
           intervalMs>=1000 && intervalMs<=600000 && !paused && !blank &&
           !enteringNumber && rendered && (pendingEffects||adjacentVisible(visible,current,1)>=0) ? intervalMs : 0;
}
inline QVector<int> visibleSlideIndices(const QVector<bool>& visible) {
    QVector<int> result;
    for(int k=0;k<visible.size();++k)if(visible[k])result.append(k);
    return result;
}
inline int jumpTo(const QVector<bool>& visible,const QString& digits) {
    bool ok=false;
    const int n=digits.toInt(&ok);
    return ok && n>=1 && n<=visible.size() && visible[n-1] ? n-1 : -1;
}
}
