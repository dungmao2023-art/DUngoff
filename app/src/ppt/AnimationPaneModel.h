// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QVector>
#include <QString>
namespace pptpane {
struct Effect {QString preset,category,trigger,target;};
struct Inspection {bool available=false,truncated=false;QVector<Effect> effects;};
// A read-only inventory of native timing nodes. Do not guess object names,
// durations, or trigger order when the engine does not report them.
inline Inspection inspect(const QJsonObject& slide){
    Inspection result;
    if(slide.isEmpty())return result;
    result.available=true;
    const auto root=slide.value("animations").toObject().value("root").toObject();
    int visited=0;
    auto visit=[&](auto&& self,const QJsonObject& node,int depth)->void{
        if(depth>64||++visited>4096||result.effects.size()>=200){result.truncated=true;return;}
        const auto preset=node.value("presetId").toString();
        if(!preset.isEmpty()){
            Effect e{preset,node.value("presetClass").toString(),node.value("nodeType").toString(),node.value("title").toString()};
            // A title may live on a concrete child behavior, not its group.
            auto findTitle=[](auto&& scan,const QJsonObject& n,int level)->QString{
                if(level>8)return {};
                const auto title=n.value("title").toString();
                if(!title.isEmpty())return title;
                for(const auto& child:n.value("children").toArray()){
                    const auto found=scan(scan,child.toObject(),level+1);if(!found.isEmpty())return found;
                }
                return {};
            };
            if(e.target.isEmpty())e.target=findTitle(findTitle,node,0);
            result.effects.append(e);
            return; // do not count behaviors inside one effect as additional effects
        }
        for(const auto& child:node.value("children").toArray())self(self,child.toObject(),depth+1);
    };
    if(!root.isEmpty())visit(visit,root,0);
    return result;
}
}
