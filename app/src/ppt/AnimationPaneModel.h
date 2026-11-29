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
struct Effect {QString preset,category,trigger,target;int targetNumber=0;int durationMs=-1;};
inline int secondsMs(const QString& value){
    if(!value.endsWith(QLatin1Char('s')))return -1;
    bool ok=false;const double seconds=value.chopped(1).toDouble(&ok);
    if(!ok||!std::isfinite(seconds)||seconds<0||seconds>600)return -1;
    return qRound(seconds*1000);
}
struct Inspection {bool available=false,truncated=false;QVector<Effect> effects;};
// A read-only inventory of native timing nodes. Do not guess object names,
// durations, or trigger order when the engine does not report them.
inline Inspection inspect(const QJsonObject& slide){
    Inspection result;
    if(slide.isEmpty())return result;
    result.available=true;
    const auto root=slide.value("animations").toObject().value("root").toObject();
    int visited=0;
    QHash<QString,int> targets;
    auto visit=[&](auto&& self,const QJsonObject& node,int depth)->void{
        if(depth>64||++visited>4096||result.effects.size()>=200){result.truncated=true;return;}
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
            result.effects.append(e);
            return; // do not count behaviors inside one effect as additional effects
        }
        for(const auto& child:node.value("children").toArray()){
            if(visited>=4096||result.effects.size()>=200){result.truncated=true;break;}
            self(self,child.toObject(),depth+1);
        }
    };
    if(!root.isEmpty())visit(visit,root,0);
    return result;
}
}
