// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QVector>
#include <QString>
#include <QHash>
#include <QtGlobal>
#include <cmath>
#include "PptxAutomaticPlayback.h"
#include "PptTransition.h"
namespace pptpane {
struct Effect {QString preset,category,trigger,target;int targetNumber=0;int durationMs=-1;int clickGroup=0,startMs=-1,endMs=-1,baseDelayMs=0;int authorDelayMs=-1,authorDurationMs=-1;bool authorTimed=false;int authorRepeat=1;bool authorReverse=false;int authorSpin=0,authorScale=0,authorSmoothStart=0,authorSmoothEnd=0;bool authorEmphasis=false,authorHold=true;int authorTrigger=0;QString authorPath;int authorFilter=0;bool authorFade=false,authorExit=false;};
inline int secondsMs(const QString& value){
    if(!value.endsWith(QLatin1Char('s')))return -1;
    bool ok=false;const double seconds=value.chopped(1).toDouble(&ok);
    if(!ok||!std::isfinite(seconds)||seconds<0||seconds>600)return -1;
    return qRound(seconds*1000);
}
struct Inspection {bool available=false,truncated=false;QVector<Effect> effects;};
 // Read only the automatic timing trees accepted by the actual native player.
 // A click-group of zero means slide-start, not click number zero.
inline Inspection inspectAutomaticXml(const QByteArray& xml){
    Inspection result;
    QVector<slideshow::PptxEntrance> plans;
    if(!slideshow::pptxAutomaticEntrances(xml,&plans))return result;
    QHash<unsigned,QString> names;
    QSet<unsigned> duplicate;
    QXmlStreamReader r(xml);
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(!r.isStartElement()||r.namespaceUri()!=p||r.name()!=QLatin1String("cNvPr"))continue;
        bool ok=false;const auto id=r.attributes().value(QLatin1String("id")).toUInt(&ok);
        if(!ok||!id)continue;
        if(names.contains(id))duplicate.insert(id);
        names.insert(id,r.attributes().value(QLatin1String("name")).toString());
    }
    if(r.hasError())return {};
    result.available=true;
    for(const auto& plan:plans){
        Effect e;
        e.preset=plan.turnAndGrow?QStringLiteral("native-turn-and-grow"):
            plan.plan.kind==slideshow::TransitionKind::Wipe?QStringLiteral("native-wipe"):QStringLiteral("native-fade");
        e.category=QStringLiteral("Entrance");e.trigger=QStringLiteral("SlideStart");
        if(!duplicate.contains(plan.shapeId))e.target=names.value(plan.shapeId);
        e.targetNumber=int(plan.shapeId<=2147483647U?plan.shapeId:0U);
        e.baseDelayMs=plan.baseDelayMs;e.durationMs=plan.plan.durationMs;e.startMs=plan.delayMs;e.endMs=plan.delayMs+plan.plan.durationMs;
        result.effects.append(e);
    }
    return result;
}

// Source-authorable timing uses the exact writer order, including repeat
// cycles. The native player may sort compositing channels internally.
inline Inspection inspectAuthorableXml(const QByteArray& xml){
    using namespace ppttransition;
    QList<AnimationOptions> options;QList<AnimationTiming> plan;
    if(!readAnimationSequenceXml(xml,&options).ok||!planAnimation(options,&plan).ok)return {};
    QHash<unsigned,QString> names;
    QSet<unsigned> duplicate;
    QXmlStreamReader r(xml);
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(!r.isStartElement()||r.namespaceUri()!=p||r.name()!=QLatin1String("cNvPr"))continue;
        bool ok=false;const auto id=r.attributes().value(QStringLiteral("id")).toUInt(&ok);
        if(!ok||!id)continue;
        if(names.contains(id))duplicate.insert(id);
        names.insert(id,r.attributes().value(QStringLiteral("name")).toString());
    }
    if(r.hasError())return {};
    Inspection result;result.available=true;
    const bool automatic=options.first().trigger==AnimationTrigger::SlideStart;
    const QStringList filterNames{"appear","wipe","blinds","circle","diamond","dissolve","wheel","checkerboard","split","fly-left","fly-right","fly-top","fly-bottom","zoom","turn-and-grow"};
    for(int i=0;i<options.size();++i){
        const auto& o=options[i];const auto& t=plan[i];Effect e;
        e.preset=QStringLiteral("native-")+(o.spinDegrees?QStringLiteral("spin"):o.scalePercent?QStringLiteral("grow-shrink"):
            !o.motionPath.isEmpty()?QStringLiteral("motion-path"):o.fade?QStringLiteral("fade"):filterNames.value(int(o.filter)));
        e.category=emphasisEffect(o)?QStringLiteral("Emphasis"):o.exit?QStringLiteral("Exit"):QStringLiteral("Entrance");
        e.trigger=o.trigger==AnimationTrigger::SlideStart?QStringLiteral("SlideStart"):o.trigger==AnimationTrigger::Click?QStringLiteral("OnClick"):
            o.trigger==AnimationTrigger::WithPrevious?QStringLiteral("WithPrevious"):QStringLiteral("AfterPrevious");
        if(!duplicate.contains(o.shapeId))e.target=names.value(o.shapeId);
        e.targetNumber=int(o.shapeId<=2147483647U?o.shapeId:0U);
        e.clickGroup=automatic?0:t.click;e.startMs=t.startMs;e.endMs=t.endMs;e.durationMs=t.endMs-t.startMs;
        e.authorDelayMs=o.delayMs;e.authorDurationMs=o.durationMs;e.authorTimed=timedEffect(o);e.authorRepeat=o.repeatCount;e.authorReverse=o.autoReverse;
        e.authorSpin=o.spinDegrees;e.authorScale=o.scalePercent;e.authorSmoothStart=o.smoothStart;e.authorSmoothEnd=o.smoothEnd;
        e.authorEmphasis=emphasisEffect(o);e.authorHold=o.holdFinal;e.authorTrigger=int(o.trigger);e.authorPath=o.motionPath;e.authorFilter=int(o.filter);e.authorFade=o.fade;e.authorExit=o.exit;
        result.effects.append(e);
    }
    return result;
}

// A read-only inventory of native timing nodes. Do not guess object names,
// durations, or trigger order when the engine does not report them.
inline Inspection inspect(const QJsonObject& slide){
    Inspection result;
    if(slide.isEmpty())return result;
    result.available=true;
    const auto root=slide.value("animations").toObject().value("root").toObject();
    int visited=0;
    QHash<QString,int> targets;
    // Only interpret offsets from a verified native MainSequence / OnNext
    // parallel group. Unknown trigger trees stay visible without invented bars.
    int nextClick=0;
    auto visit=[&](auto&& self,const QJsonObject& node,int depth,int click,int start)->void{
        if(depth>64||++visited>4096||result.effects.size()>=200){result.truncated=true;return;}
        if(node.value("nodeType").toString()=="MainSequence"&&node.value("nodeName").toString()=="Seq"){
            const auto children=node.value("children").toArray();
            bool known=!children.isEmpty();
            for(const auto& child:children)if(child.toObject().value("begin").toString()!="OnNext"||child.toObject().value("nodeName").toString()!="Par")known=false;
            for(const auto& child:children){
                if(visited>=4096||result.effects.size()>=200){result.truncated=true;break;}
                self(self,child.toObject(),depth+1,known?++nextClick:0,known?0:-1);
            }
            return;
        }
        if(click>0&&start>=0){
            const auto begin=node.value("begin").toString();
            if(begin!="OnNext"){
                const int offset=secondsMs(begin);
                if(offset<0||start>600000-offset||node.value("nodeName").toString()!="Par")start=-1;
                else start+=offset;
            }
        }
        const auto preset=node.value("presetId").toString();
        if(!preset.isEmpty()){
            Effect e{preset,node.value("presetClass").toString(),node.value("nodeType").toString(),node.value("title").toString()};
            // Leaf metadata can name the target and describe concrete behavior
            // duration. The pointer is only useful within this snapshot.
            QString id;bool multipleTargets=false,unknownDuration=false;int scanned=0;
            auto scan=[&](auto&& self,const QJsonObject& n,int level)->void{
                if(level>16||++scanned>512){unknownDuration=true;return;}
                const auto target=n.value("targetElement").toString();
                if(!target.isEmpty()){
                    if(!id.isEmpty()&&id!=target)multipleTargets=true;
                    else id=target;
                    if(e.target.isEmpty())e.target=n.value("title").toString();
                    const auto kind=n.value("nodeName").toString();
                    const int ms=secondsMs(n.value("dur").toString());
                    if(ms>=0)e.durationMs=qMax(e.durationMs,ms);
                    else if(kind!="Set")unknownDuration=true;
                }
                for(const auto& child:n.value("children").toArray()){
                    if(scanned>=512){unknownDuration=true;break;}
                    self(self,child.toObject(),level+1);
                }
            };
            scan(scan,node,0);
            if(unknownDuration)e.durationMs=-1;
            if(multipleTargets)e.target.clear();
            else if(!id.isEmpty()){
                if(!targets.contains(id))targets.insert(id,targets.size()+1);
                e.targetNumber=targets.value(id);
            }
            e.clickGroup=click;
            // A simple preset with explicitly timed direct target behaviors
            // can be positioned precisely. Nested/indefinite behaviors cannot.
            if(click>0&&start>=0&&!multipleTargets&&!id.isEmpty()){
                bool exact=true;int span=0;int leaves=0;
                for(const auto& child:node.value("children").toArray()){
                    const auto leaf=child.toObject();
                    const int begin=secondsMs(leaf.value("begin").toString());
                    const int dur=secondsMs(leaf.value("dur").toString());
                    if(!leaf.value("children").toArray().isEmpty()||leaf.value("targetElement").toString()!=id||
                       begin<0||dur<0||begin>600000-dur){exact=false;break;}
                    ++leaves;span=qMax(span,begin+dur);
                }
                if(exact&&leaves>0&&start<=600000-span){e.startMs=start;e.endMs=start+span;}
            }
            result.effects.append(e);
            return; // do not count behaviors inside one effect as additional effects
        }
        for(const auto& child:node.value("children").toArray()){
            if(visited>=4096||result.effects.size()>=200){result.truncated=true;break;}
            self(self,child.toObject(),depth+1,click,start);
        }
    };
    if(!root.isEmpty())visit(visit,root,0,0,-1);
    return result;
}
}
