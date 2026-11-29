// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QVector>
#include <QString>
#include <QHash>
#include <QtGlobal>
#include <cmath>
namespace pptpane {
struct Effect {QString preset,category,trigger,target;int targetNumber=0;int durationMs=-1;int clickGroup=0,startMs=-1,endMs=-1;};
inline int secondsMs(const QString& value){
    if(!value.endsWith(QLatin1Char('s')))return -1;
    bool ok=false;const double seconds=value.chopped(1).toDouble(&ok);
    if(!ok||!std::isfinite(seconds)||seconds<0||seconds>600)return -1;
    return qRound(seconds*1000);
}
struct Inspection {bool available=false,truncated=false;QVector<Effect> effects;};
// Recover a relative delay only from known timing within the same click group.
inline int relativeDelay(const QVector<Effect>& effects,int row){
    if(row<0||row>=effects.size())return -1;
    const auto& e=effects[row];
    if(e.clickGroup<1||e.startMs<0)return -1;
    if(e.trigger=="OnClick")return e.startMs<=30000?e.startMs:-1;
    if(row==0||effects[row-1].clickGroup!=e.clickGroup)return -1;
    const auto& previous=effects[row-1];
    const int base=e.trigger=="WithPrevious"?previous.startMs:e.trigger=="AfterPrevious"?previous.endMs:-1;
    if(base<0||e.startMs<base||e.startMs-base>30000)return -1;
    return e.startMs-base;
}
// Pointer drags alter a draft only, bounded by the same limits as planAnimation.
struct TimingDraft {int durationMs,delayMs;};
inline TimingDraft dragTiming(int duration,int delay,int deltaMs,bool resize){
    return {int(qBound<qint64>(100,qint64(duration)+(resize?deltaMs:0),10000)),
            int(qBound<qint64>(0,qint64(delay)+(resize?0:deltaMs),30000))};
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
