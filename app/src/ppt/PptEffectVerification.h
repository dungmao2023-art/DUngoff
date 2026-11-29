// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QList>

// PresentationInfo uses process-local pointers for animation node/shape IDs.
// Compare the timing tree, including repeated target relationships, without
// treating those addresses as persistent identifiers. This is a conservative
// metadata check, not a proof of visual fidelity or shape identity.
namespace ppteffect {
inline QJsonValue normalized(const QJsonValue& value,QHash<QString,int>& targets){
    if(value.isArray()){
        QJsonArray a;for(const auto& child:value.toArray())a.append(normalized(child,targets));return a;
    }
    if(!value.isObject())return value;
    QJsonObject out;const auto obj=value.toObject();
    for(auto it=obj.begin();it!=obj.end();++it){
        if(it.key()==QLatin1String("id"))continue;
        if(it.key()==QLatin1String("targetElement")&&it.value().isString()){
            const auto key=it.value().toString();
            if(key.isEmpty()){out.insert(it.key(),key);continue;}
            if(!targets.contains(key))targets.insert(key,targets.size()+1);
            out.insert(it.key(),targets.value(key));continue;
        }
        out.insert(it.key(),normalized(it.value(),targets));
    }
    return out;
}
inline QJsonObject slide(const QByteArray& raw,int part){
    const auto slides=QJsonDocument::fromJson(raw).object().value("slides").toArray();
    for(const auto& v:slides){const auto s=v.toObject();if(s.value("index").toInt(-1)==part)return s;}
    return {};
}
inline bool equivalent(const QByteArray& before,const QByteArray& after,int count,int insertedPart=-1){
    if(count<=0||insertedPart< -1||insertedPart>count)return false;
    if(insertedPart>=0&&slide(after,insertedPart).isEmpty())return false;
    for(int part=0;part<count;++part){
        const auto a=slide(before,part),b=slide(after,part+(insertedPart>=0&&part>=insertedPart?1:0));
        if(a.isEmpty()||b.isEmpty())return false;
        QHash<QString,int> at,bt;
        if(normalized(a.value("animations"),at)!=normalized(b.value("animations"),bt))return false;
        for(const auto* key:{"transitionType","transitionSubtype","transitionDirection","transitionDuration","advanceTime","advanceOnClick"})
            if(a.value(QLatin1String(key))!=b.value(QLatin1String(key)))return false;
    }
    return true;
}
inline bool hasAnimation(const QByteArray& info,int part){
    const auto root=slide(info,part).value("animations").toObject().value("root").toObject();
    // A TimingRoot/MainSequence with no concrete effect is not animation.
    auto hasTarget=[](auto&& self,const QJsonValue& node,int depth)->bool{
        if(depth>64)return false;
        if(node.isObject()){
            const auto obj=node.toObject();
            if(!obj.value("targetElement").toString().isEmpty())return true;
            for(auto it=obj.begin();it!=obj.end();++it)if(self(self,it.value(),depth+1))return true;
        }else if(node.isArray()){
            for(const auto& child:node.toArray())if(self(self,child,depth+1))return true;
        }
        return false;
    };
    return hasTarget(hasTarget,root,0);
}
}
