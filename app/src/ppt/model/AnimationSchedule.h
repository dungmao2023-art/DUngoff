// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "TimingModel.h"
#include "../PptxAutomaticPlayback.h"
namespace dung::pptmodel {
struct ScheduledEffect {
    unsigned shapeId=0;
    int startMs=0,durationMs=1;
    bool exit=false,turnAndGrow=false;
    slideshow::TransitionKind kind=slideshow::TransitionKind::Cut;
    int dx=0,dy=0;
};
struct AnimationGroup {bool automatic=false;int span=0;QVector<ScheduledEffect> effects;};
inline bool simpleDelay(const TimingNode& node,int* ms){
    *ms=0;
    const auto* list=node.first("stCondLst");if(!list)return true;
    const auto* c=list->first("cond");
    if(!c||list->children.size()!=1||!c->children.isEmpty()||!c->attr("evt").isEmpty())return false;
    return slideshow::native_timing::number(c->attr("delay"),ms,0,30000);
}
inline bool plainTiming(const TimingNode& n){
    for(const auto* k:{"repeatCount","repeatDur","autoRev","accel","decel","endSync"})
        if(n.attributes.contains(k))return false;
    return !n.first("endCondLst");
}
inline bool decodeScheduledEffect(const TimingNode& n,int base,ScheduledEffect* out){
    if(!plainTiming(n))return false;
    const auto cls=n.attr("presetClass"),type=n.attr("nodeType");
    if((cls!="entr"&&cls!="exit")||(type!="clickEffect"&&type!="withEffect"&&type!="afterEffect"))return false;
    ScheduledEffect e;e.exit=cls=="exit";int extra=0;
    if(!simpleDelay(n,&extra)||base+extra>30000)return false;
    e.startMs=base+extra;
    const auto* leaves=n.first("childTnLst");if(!leaves||leaves->children.isEmpty())return false;
    bool visibility=false,filter=false;int visibilityDelay=0;
    QSet<QString> grow;QVector<int> durations;
    for(const auto& leaf:leaves->children){
        const auto* common=leaf.first("cBhvr");
        const auto* t=common?common->first("cTn"):nullptr;
        const auto* target=common?common->first("tgtEl"):nullptr;
        const auto* shape=target?target->first("spTgt"):nullptr;
        if(!t||!shape||!shape->children.isEmpty()||!plainTiming(*t))return false;
        bool ok=false;const auto id=shape->attr("spid").toUInt(&ok);
        int duration=0,delay=0;
        if(!ok||!id||(e.shapeId&&e.shapeId!=id)||
            !slideshow::native_timing::number(t->attr("dur"),&duration,1,10000)||!simpleDelay(*t,&delay))return false;
        e.shapeId=id;
        const auto* attrs=common->first("attrNameLst");
        const auto* prop=attrs?attrs->first("attrName"):nullptr;
        const auto property=prop?prop->text.trimmed():QString();
        if(leaf.name=="set"){
            const auto* to=leaf.first("to");const auto* val=to?to->first("strVal"):nullptr;
            if(visibility||duration!=1||property!="style.visibility"||!val||
                val->attr("val")!=(e.exit?"hidden":"visible"))return false;
            visibility=true;visibilityDelay=delay;
        }else if(leaf.name=="animEffect"){
            if(filter||delay||leaf.attr("transition")!=(e.exit?"out":"in"))return false;
            filter=true;e.durationMs=duration;
            const auto name=leaf.attr("filter");
            if(name=="fade")e.kind=slideshow::TransitionKind::Fade;
            else if(name=="wipe(left)") {e.kind=slideshow::TransitionKind::Wipe;e.dx=-1;}
            else if(name=="wipe(right)") {e.kind=slideshow::TransitionKind::Wipe;e.dx=1;}
            else if(name=="wipe(up)") {e.kind=slideshow::TransitionKind::Wipe;e.dy=-1;}
            else if(name=="wipe(down)") {e.kind=slideshow::TransitionKind::Wipe;e.dy=1;}
            else return false;
        }else if(leaf.name=="anim"&&!e.exit&&!delay){
            // Reuse verified keyframe semantics, not a preset ID.
            if(leaf.attr("calcmode")!="lin"||leaf.attr("valueType")!="num"||grow.contains(property))return false;
            const auto* list=leaf.first("tavLst");
            if(!list||list->children.size()!=2)return false;
            const auto& first=list->children[0];const auto& last=list->children[1];
            const auto* a=first.first("val");const auto* b=last.first("val");
            if(first.attr("tm")!="0"||last.attr("tm")!="100000"||!a||!b||a->children.size()!=1||b->children.size()!=1)return false;
            const auto& x=a->children[0];const auto& y=b->children[0];
            const bool size=(property=="ppt_w"||property=="ppt_h")&&x.name=="fltVal"&&x.attr("val")=="0"&&y.name=="strVal"&&y.attr("val")=="#"+property;
            const bool rotation=property=="style.rotation"&&x.name=="fltVal"&&x.attr("val")=="90"&&y.name=="fltVal"&&y.attr("val")=="0";
            if(!size&&!rotation)return false;
            grow.insert(property);durations.append(duration);
        }else return false;
    }
    if(!visibility||visibilityDelay!=(e.exit&&filter?e.durationMs:0))return false;
    if(!grow.isEmpty()){
        if(grow.size()!=3||e.kind!=slideshow::TransitionKind::Fade)return false;
        for(int d:durations)if(d!=e.durationMs)return false;
        e.turnAndGrow=true;
    }
    *out=e;return true;
}
inline bool compileAnimationGroups(const TimingTree& tree,QVector<AnimationGroup>* out){
    if(!out)return false;
    out->clear();if(!tree.present)return true;
    const auto* list=tree.root.first("tnLst");const auto* par=list?list->first("par"):nullptr;
    const auto* root=par?par->first("cTn"):nullptr;const auto* children=root?root->first("childTnLst"):nullptr;
    const auto* seq=children?children->first("seq"):nullptr;const auto* main=seq?seq->first("cTn"):nullptr;
    const auto* groups=main?main->first("childTnLst"):nullptr;
    if(!root||!main||!groups||children->children.size()!=1||root->attr("nodeType")!="tmRoot"||main->attr("nodeType")!="mainSeq"||
       !plainTiming(*root)||!plainTiming(*main)||groups->children.size()>128)return false;
    QVector<AnimationGroup> result;int count=0;
    for(const auto& group:groups->children){
        const auto* g=group.first("cTn");if(group.name!="par"||!g||!plainTiming(*g))return false;
        const auto* cond=g->first("stCondLst");if(!cond)return false;
        bool indefinite=false,automatic=false;
        for(const auto& c:cond->children){
            if(c.name!="cond")return false;
            if(c.attr("delay")=="indefinite"&&c.attr("evt").isEmpty()&&c.children.isEmpty()&&!indefinite)indefinite=true;
            else if(result.isEmpty()&&!automatic&&c.attr("evt")=="onBegin"&&c.attr("delay")=="0"){
                const auto* ref=c.first("tn");
                if(!ref||c.children.size()!=1||ref->attr("val")!=main->attr("id"))return false;
                automatic=true;
            }else return false;
        }
        if(!indefinite)return false;
        AnimationGroup ag;ag.automatic=automatic;
        const auto* wrappers=g->first("childTnLst");if(!wrappers)return false;
        QSet<unsigned> used;
        for(const auto& wrapper:wrappers->children){
            const auto* w=wrapper.first("cTn");int base=0;
            if(wrapper.name!="par"||!w||!plainTiming(*w)||!simpleDelay(*w,&base))return false;
            const auto* effects=w->first("childTnLst");if(!effects)return false;
            for(const auto& effect:effects->children){
                const auto* e=effect.first("cTn");ScheduledEffect item;
                if(effect.name!="par"||!e||!decodeScheduledEffect(*e,base,&item)||used.contains(item.shapeId)||++count>512)return false;
                used.insert(item.shapeId);ag.span=qMax(ag.span,item.startMs+item.durationMs);ag.effects.append(item);
            }
        }
        if(ag.effects.isEmpty())return false;
        result.append(std::move(ag));
    }
    *out=std::move(result);return !out->isEmpty();
}
}
