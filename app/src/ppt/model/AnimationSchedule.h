// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "TimingModel.h"
#include "MotionPath.h"
#include <cmath>
#include <QHash>
#include <algorithm>
#include "../PptxAutomaticPlayback.h"
namespace dung::pptmodel {
struct ScheduledEffect {
    unsigned shapeId=0;
    int startMs=0,durationMs=1,repeatCount=1,cycleMs=0;
    int accel=0,decel=0;
    bool exit=false,turnAndGrow=false,emphasis=false,hold=true,autoReverse=false;
    qreal rotationBy=0,scaleX=1,scaleY=1;
    QPainterPath motionPath;
    bool motion=false;
    slideshow::TransitionKind kind=slideshow::TransitionKind::Cut;
    int dx=0,dy=0,spokes=4;
};
struct AnimationGroup {bool automatic=false;int span=0;QVector<ScheduledEffect> effects;};
// Repeats restart the effect from its original pose, not an accumulated pose.
// At the exact end, preserve the last cycle's endpoint rather than wrapping.
inline qreal emphasisProgress(const ScheduledEffect& effect,int elapsed){
    const int span=qMax(1,effect.durationMs);
    const int cycle=qMax(1,effect.cycleMs>0?effect.cycleMs:span/qMax(1,effect.repeatCount));
    const int local=qBound(0,elapsed-effect.startMs,span);
    if(local>=span&&!effect.hold)return 0;
    const int phase=local%cycle;
    // A fractional repeat holds its actual last pose, not a full cycle.
    const qreal progress=local>=span&&phase==0?1.:qreal(phase)/cycle;
    const qreal t=effect.autoReverse?1-qAbs(2*progress-1):progress;
    const qreal a=effect.accel/100000.0,b=effect.decel/100000.0;
    const qreal speed=1/(1-(a+b)/2);
    if(a>0&&t<a)return speed*t*t/(2*a);
    if(b>0&&t>1-b){const qreal remaining=1-t;return 1-speed*remaining*remaining/(2*b);}
    return qBound(qreal(0),speed*(t-a/2),qreal(1));
}
inline bool simpleDelay(const TimingNode& node,int* ms,int maximum=30000){
    *ms=0;
    const auto* list=node.first("stCondLst");if(!list)return true;
    const auto* c=list->first("cond");
    if(!c||list->children.size()!=1||!c->children.isEmpty()||!c->attr("evt").isEmpty())return false;
    return slideshow::native_timing::number(c->attr("delay"),ms,0,maximum);
}
inline bool plainTiming(const TimingNode& n,bool allowAutoReverse=false){
    for(const auto* k:{"repeatCount","repeatDur","autoRev","accel","decel","endSync"})
        if(n.attributes.contains(k)&&!(allowAutoReverse&&(QString::fromLatin1(k)=="autoRev"||QString::fromLatin1(k)=="repeatCount"||QString::fromLatin1(k)=="repeatDur"||QString::fromLatin1(k)=="accel"||QString::fromLatin1(k)=="decel")))return false;
    return !n.first("endCondLst");
}
// OOXML time keyframes can use the legacy thousandths-of-percent integer
// or the strict percentage lexical form. Accept only the exact endpoints.
inline bool keyframeEndpoint(const QString& raw,int endpoint){
    bool ok=false;
    if(raw.endsWith('%')){
        const qreal v=raw.chopped(1).toDouble(&ok);
        return ok&&std::isfinite(v)&&v==endpoint/1000.;
    }
    const int v=raw.toInt(&ok);
    return ok&&v==endpoint;
}
inline bool decodeScheduledEffect(const TimingNode& n,int base,ScheduledEffect* out){
    if(!out||base<0||base>600000||!plainTiming(n))return false;
    const auto cls=n.attr("presetClass"),type=n.attr("nodeType");
    if((cls!="entr"&&cls!="exit"&&cls!="emph"&&cls!="path")||(type!="clickEffect"&&type!="withEffect"&&type!="afterEffect"))return false;
    ScheduledEffect e;e.exit=cls=="exit";e.emphasis=cls=="emph"||cls=="path";int extra=0;
    if(!simpleDelay(n,&extra)||base+extra>600000)return false;
    e.startMs=base+extra;
    const auto* leaves=n.first("childTnLst");if(!leaves||leaves->children.isEmpty())return false;
    bool visibility=false,filter=false;int visibilityDelay=0;
    QSet<QString> grow;QVector<int> durations;
    int flyX=0,flyY=0;bool zoomChannel=false;
    for(const auto& leaf:leaves->children){
        const auto* common=leaf.first("cBhvr");
        const auto* t=common?common->first("cTn"):nullptr;
        const auto* target=common?common->first("tgtEl"):nullptr;
        const auto* shape=target?target->first("spTgt"):nullptr;
        if(!t||!shape||!shape->children.isEmpty()||!plainTiming(*t,e.emphasis))return false;
        bool ok=false;const auto id=shape->attr("spid").toUInt(&ok);
        int duration=0,delay=0;
        if(!ok||!id||(e.shapeId&&e.shapeId!=id)||
            !slideshow::native_timing::number(t->attr("dur"),&duration,1,10000)||!simpleDelay(*t,&delay))return false;
        e.shapeId=id;
        const auto* attrs=common->first("attrNameLst");
        const auto* prop=attrs?attrs->first("attrName"):nullptr;
        const auto property=prop?prop->text.trimmed():QString();
        if(e.emphasis){
            // Bounded single relative behavior: finite repeats and easing.
            // Compound or unsupported timing must still be rejected.
            if(leaves->children.size()!=1||delay||leaf.first("from")||leaf.first("to"))return false;
            const auto fill=t->attr("fill");
            if(!fill.isEmpty()&&fill!="hold"&&fill!="freeze"&&fill!="remove")return false;
            const auto inheritedFill=n.attr("fill");
            e.hold=fill=="hold"||fill=="freeze"||(fill.isEmpty()&&(inheritedFill=="hold"||inheritedFill=="freeze"));
            const auto rev=t->attr("autoRev");
            if(!rev.isEmpty()&&rev!="0"&&rev!="1"&&rev!="true"&&rev!="false")return false;
            e.autoReverse=rev=="1"||rev=="true";
            const auto repeat=t->attr("repeatCount");
            int repeatMilli=1000;
            if(!repeat.isEmpty()){
                bool repeatOk=false;repeatMilli=repeat.toInt(&repeatOk);
                if(!repeatOk||repeatMilli<1||repeatMilli>20000)return false;
                e.repeatCount=(repeatMilli+999)/1000;
            }
            auto fraction=[&](const QString& key,int& value){
                const auto raw=t->attr(key);if(raw.isEmpty())return true;
                bool ok=false;
                if(raw.endsWith('%')){
                    // OOXML percentage lexical form: 20% == 20000.
                    const qreal scaled=raw.chopped(1).toDouble(&ok)*1000.;
                    if(!ok||!std::isfinite(scaled)||scaled<0||scaled>100000)return false;
                    value=qRound(scaled);return true;
                }
                const int n=raw.toInt(&ok);
                if(!ok||n<0||n>100000)return false;
                value=n;return true;
            };
            if(!fraction(QStringLiteral("accel"),e.accel)||!fraction(QStringLiteral("decel"),e.decel)||e.accel+e.decel>100000)return false;
            e.cycleMs=duration*(e.autoReverse?2:1);
            const int scaled=e.cycleMs*repeatMilli;
            // The native clock works in milliseconds; keep exact cycle
            // length and round only the total active time.
            e.durationMs=qMax(1,(scaled+500)/1000);
            if(t->attributes.contains("repeatDur")){
                // Finite explicit repeat duration may end mid-cycle. Keep
                // simultaneous count/duration constraints unsupported until
                // their interaction is covered by a native reference fixture.
                if(t->attributes.contains("repeatCount"))return false;
                int limit=0;
                if(!slideshow::native_timing::number(t->attr("repeatDur"),&limit,1,e.cycleMs*20))return false;
                e.durationMs=limit;
                e.repeatCount=(limit+e.cycleMs-1)/e.cycleMs;
            }
            if(cls=="path"){
                // Layout-origin paths are relative to the object center in
                // PowerPoint. Parent-origin/absolute and rotation paths wait.
                if(leaf.name!="animMotion"||leaf.attr("origin")!="layout"||
                   leaf.attr("pathEditMode")!="relative"||
                   (!leaf.attr("rAng").isEmpty()&&leaf.attr("rAng")!="0")||
                   !parseMotionPath(leaf.attr("path"),&e.motionPath))return false;
                e.motion=true;
            }else if(leaf.name=="animRot"){
                if(!leaf.attr("from").isEmpty()||!leaf.attr("to").isEmpty())return false;
                bool angleOk=false;const auto angle=leaf.attr("by").toLongLong(&angleOk);
                if(!angleOk||angle< -216000000LL||angle>216000000LL)return false;
                e.rotationBy=angle/60000.0;
            }else if(leaf.name=="animScale"){
                const auto* by=leaf.first("by");if(!by)return false;
                auto percent=[](QString value,qreal* factor){
                    const bool suffix=value.endsWith('%');if(suffix)value.chop(1);
                    bool ok=false;const auto v=value.toDouble(&ok)/(suffix?100.:100000.);
                    if(!ok||!std::isfinite(v)||v<0||v>10)return false;
                    *factor=v;return true;
                };
                if(!percent(by->attr("x"),&e.scaleX)||!percent(by->attr("y"),&e.scaleY))return false;
            }else return false;
        }else if(leaf.name=="set"){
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
            else if(name=="blinds(vertical)"||name=="blinds(horizontal)"){e.kind=slideshow::TransitionKind::Blinds;e.dx=name=="blinds(vertical)";}
            else if(name=="circle(out)"){e.kind=slideshow::TransitionKind::Circle;}
            else if(name=="diamond(out)"){e.kind=slideshow::TransitionKind::Diamond;}
            else if(name=="dissolve"){e.kind=slideshow::TransitionKind::Dissolve;}
            else if(name=="wheel(1)"||name=="wheel(2)"||name=="wheel(3)"||name=="wheel(4)"||name=="wheel(8)"){
                e.kind=slideshow::TransitionKind::Wheel;e.spokes=name.mid(6,1).toInt();
            }
            else if(name=="checkerboard(across)"||name=="checkerboard(down)"){e.kind=slideshow::TransitionKind::Checkerboard;e.dx=name=="checkerboard(across)";}
            else if(name=="barn(outVertical)"||name=="barn(outHorizontal)"||name=="barn(inVertical)"||name=="barn(inHorizontal)"){
                e.kind=slideshow::TransitionKind::Split;e.dx=name.endsWith("Vertical)");e.dy=name.startsWith("barn(in")?-1:0;
            }
            else return false;
        }else if(leaf.name=="anim"&&!delay){
            // Reuse verified keyframe semantics, not a preset ID.
            if(leaf.attr("calcmode")!="lin"||leaf.attr("valueType")!="num"||grow.contains(property))return false;
            const auto* list=leaf.first("tavLst");
            if(!list||list->children.size()!=2)return false;
            const auto& first=list->children[0];const auto& last=list->children[1];
            const auto* a=first.first("val");const auto* b=last.first("val");
            if(!keyframeEndpoint(first.attr("tm"),0)||!keyframeEndpoint(last.attr("tm"),100000)||!a||!b||a->children.size()!=1||b->children.size()!=1)return false;
            const auto& x=a->children[0];const auto& y=b->children[0];
            const auto& start=e.exit?y:x;const auto& end=e.exit?x:y;
            if(start.name=="strVal"&&end.name=="strVal"&&end.attr("val")=="#"+property){
                const auto value=start.attr("val");
                if(property=="ppt_x"&&(value=="0-#ppt_w/2"||value=="1+#ppt_w/2"))flyX=value.startsWith("0")?-1:1;
                else if(property=="ppt_y"&&(value=="0-#ppt_h/2"||value=="1+#ppt_h/2"))flyY=value.startsWith("0")?-1:1;
                else if((property=="ppt_w"||property=="ppt_h")&&value=="0")zoomChannel=true;
                else return false;
                grow.insert(property);durations.append(duration);continue;
            }
            // PowerPoint may encode the zero size as a numeric keyframe
            // rather than a formula string. Both represent the same Zoom.
            bool numericOk=false;
            const auto numericStart=start.attr("val").toDouble(&numericOk);
            if((property=="ppt_w"||property=="ppt_h")&&start.name=="fltVal"&&numericOk&&numericStart==0&&end.name=="strVal"&&end.attr("val")=="#"+property){
                grow.insert(property);durations.append(duration);continue;
            }
            if(e.exit)return false;
            bool fromOk=false,toOk=false;
            const auto from=x.attr("val").toDouble(&fromOk),to=y.attr("val").toDouble(&toOk);
            const bool rotation=property=="style.rotation"&&x.name=="fltVal"&&y.name=="fltVal"&&fromOk&&toOk&&from==90&&to==0;
            if(!rotation)return false;
            grow.insert(property);durations.append(duration);
        }else return false;
    }
    if(e.emphasis){*out=e;return true;}
    if(!grow.isEmpty()&&!filter){
        e.durationMs=durations.first();
        for(int d:durations)if(d!=e.durationMs)return false;
        if(grow.size()==2&&grow.contains("ppt_w")&&grow.contains("ppt_h")&&!flyX&&!flyY)e.kind=slideshow::TransitionKind::Zoom;
        else if(!zoomChannel&&(flyX||flyY)&&grow.size()==int(flyX!=0)+int(flyY!=0)){e.kind=slideshow::TransitionKind::Fly;e.dx=flyX;e.dy=flyY;}
        else return false;
    }
    if(!visibility||visibilityDelay!=(e.exit&&(filter||!grow.isEmpty())?e.durationMs:0))return false;
    if(!grow.isEmpty()&&filter){
        if(grow.size()!=3||!grow.contains("ppt_w")||!grow.contains("ppt_h")||!grow.contains("style.rotation")||e.kind!=slideshow::TransitionKind::Fade||flyX||flyY)return false;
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
        // Permit one entrance and one exit per shape when their time ranges
        // do not overlap. Independent emphasis may run before the exit.
        QHash<unsigned,int> shapeChannels;
        QHash<unsigned,int> entranceStart,entranceEnd,exitStart;
        for(const auto& wrapper:wrappers->children){
            const auto* w=wrapper.first("cTn");int base=0;
            if(wrapper.name!="par"||!w||!plainTiming(*w)||!simpleDelay(*w,&base,automatic?30000:600000))return false;
            const auto* effects=w->first("childTnLst");if(!effects)return false;
            for(const auto& effect:effects->children){
                const auto* e=effect.first("cTn");ScheduledEffect item;
                if(effect.name!="par"||!e||!decodeScheduledEffect(*e,base,&item)||++count>512)return false;
                const int previous=shapeChannels.value(item.shapeId,0);
                const int channel=item.emphasis?1:item.exit?4:2;
                if(channel!=1&&(previous&channel))return false;
                if(channel==2){entranceStart.insert(item.shapeId,item.startMs);entranceEnd.insert(item.shapeId,item.startMs+item.durationMs);}
                if(channel==4)exitStart.insert(item.shapeId,item.startMs);
                shapeChannels.insert(item.shapeId,previous|channel);
                if(item.startMs+item.durationMs>600000)return false;
                ag.span=qMax(ag.span,item.startMs+item.durationMs);ag.effects.append(item);
            }
        }
        if(ag.effects.isEmpty())return false;
        auto paired=[&](unsigned id){return (shapeChannels.value(id)&6)==6;};
        for(auto it=exitStart.cbegin();it!=exitStart.cend();++it)
            if(paired(it.key())&&entranceEnd.value(it.key())>it.value())return false;
        for(const auto& e:ag.effects)
            if(e.emphasis&&paired(e.shapeId)&&
                (e.startMs<entranceStart.value(e.shapeId)||e.startMs+e.durationMs>exitStart.value(e.shapeId)))return false;
        // A paired exit must see the held pose produced by its entrance and
        // emphasis channels. Other shapes keep the existing composition order.
        auto rank=[&](const ScheduledEffect& e){
            return e.emphasis?1:(e.exit&&paired(e.shapeId)?2:0);
        };
        std::stable_sort(ag.effects.begin(),ag.effects.end(),
                         [&](const ScheduledEffect& a,const ScheduledEffect& b){return rank(a)<rank(b);});
        result.append(std::move(ag));
    }
    *out=std::move(result);return !out->isEmpty();
}
}
