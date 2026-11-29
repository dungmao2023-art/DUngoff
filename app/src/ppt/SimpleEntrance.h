// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QStringList>
#include <QSet>
#include <QVector>
#include <cmath>
#include "SlideTransitionPlayback.h"
namespace slideshow {
struct ClickEntrance {QString target;TransitionPlan plan;};
// Accept one entire-shape entrance per click. Other timing trees are left
// intact and rendered statically; do not approximate unsupported animations.
inline bool findEntrancePlans(const QJsonObject& root,QVector<ClickEntrance>* output,int maxGroups=8){
    if(!output||maxGroups<1||maxGroups>32)return false;
    output->clear();
    struct Group {QString target,filterTarget;TransitionPlan plan;bool hasSet=false,hasFilter=false;QVector<QJsonObject> motion;};
    QVector<Group> groups;QSet<QString> seen;
    int nodes=0;bool valid=true;
    auto visit=[&](auto&& self,const QJsonObject& node,int depth,int click)->void{
        if(!valid||depth>32||++nodes>qMax(128,maxGroups*12)){valid=false;return;}
        const auto type=node.value("nodeType").toString(),kind=node.value("nodeName").toString();
        if(type=="InteractiveSequence"||type=="WithPrevious"||type=="AfterPrevious"||
           node.contains("repeatCount")||node.contains("repeatDur")||node.contains("autoreverse")){
            valid=false;return;
        }
        if(type=="OnClick"){
            if(click>=0||groups.size()>=maxGroups){valid=false;return;}
            click=int(groups.size());groups.append(Group{});
        }
        const auto begin=node.value("begin").toString();
        if(click>=0&&!begin.isEmpty()&&begin!="0s"&&begin!="0.0s"&&begin!="0"){
            valid=false;return;
        }
        const auto children=node.value("children");
        if(kind=="Par"||kind=="Seq"){
            if(!children.isArray()||children.toArray().isEmpty()){valid=false;return;}
            for(const auto& child:children.toArray()){
                if(!child.isObject()){valid=false;return;}
                self(self,child.toObject(),depth+1,click);
            }
            return;
        }
        const auto sub=node.value("subItem").toString(),target=node.value("targetElement").toString();
        if(click<0||target.isEmpty()||(!sub.isEmpty()&&sub!="AsWhole")){valid=false;return;}
        auto& g=groups[click];
        if(kind=="Set"){
            const auto name=node.value("attributeName").toString(),value=node.value("to").toString().toLower();
            if(g.hasSet||name!="Visibility"||(value!="visible"&&value!="true")||seen.contains(target)){
                valid=false;return;
            }
            g.target=target;g.hasSet=true;seen.insert(target);
        }else if(kind=="TransitionFilter"){
            if(g.hasFilter||node.value("transitionMode").toString()=="out"){valid=false;return;}
            QString seconds=node.value("dur").toString();
            if(!seconds.endsWith('s')){valid=false;return;}
            seconds.chop(1);bool ok=false;const double duration=seconds.toDouble(&ok);
            if(!ok||!std::isfinite(duration)||duration<.1||duration>10){valid=false;return;}
            const auto filterType=node.value("transitionType").toString();
            const auto filterSub=node.value("transitionSubType").toString();
            const auto direction=node.value("transitionDirection").toString();
            if(!direction.isEmpty()&&direction!="reverse"){valid=false;return;}
            const QJsonObject metadata{{"transitionType",filterType},{"transitionSubtype",filterSub},
                {"transitionDirection",direction!="reverse"},{"transitionDuration",duration*1000}};
            const auto plan=transitionPlan(metadata);
            if(plan.kind==TransitionKind::Cut||plan.kind==TransitionKind::Push){
                valid=false;return;
            }
            g.plan=plan;g.filterTarget=target;g.hasFilter=true;
        }else if(kind=="Animate"){
            if(g.motion.size()>=4||g.hasFilter||node.contains("formula")||node.contains("keySplines")||
               node.contains("accumulate")||node.contains("accelerate")||node.contains("decelerate")){
                valid=false;return;
            }
            const auto mode=node.value("calcMode").toString(),additive=node.value("additive").toString();
            if((!mode.isEmpty()&&mode!="Linear")||(!additive.isEmpty()&&additive!="Replace")){
                valid=false;return;
            }
            g.motion.append(node);
        }else valid=false;
    };
    visit(visit,root,0,-1);
    if(!valid||groups.isEmpty())return false;
    QVector<ClickEntrance> candidate;
    for(const auto& g:groups){
        if(!g.hasSet||(g.hasFilter&&g.filterTarget!=g.target)||(!g.motion.isEmpty()&&g.hasFilter))return false;
        auto plan=g.plan;
        if(!g.motion.isEmpty()){
            QSet<QString> properties;int durationMs=0;bool width=false,height=false;int dx=0,dy=0;
            for(const auto& node:g.motion){
                if(node.value("targetElement").toString()!=g.target)return false;
                const auto attr=node.value("attributeName").toString().toLower();
                if(properties.contains(attr))return false;
                properties.insert(attr);
                QString values=node.value("values").toString().toLower();
                values.remove(' ');values.remove('#');
                QString times=node.value("keyTimes").toString();times.remove(' ');
                if(!times.isEmpty()&&times!="0;1")return false;
                QString seconds=node.value("dur").toString();if(!seconds.endsWith('s'))return false;
                seconds.chop(1);bool ok=false;const auto d=seconds.toDouble(&ok);
                if(!ok||!std::isfinite(d)||d<.1||d>10)return false;
                const int ms=qRound(d*1000);if(durationMs&&ms!=durationMs)return false;durationMs=ms;
                if(attr=="x"){
                    if(values=="0-width/2;x")dx=-1;else if(values=="1+width/2;x")dx=1;
                    else if(values!="x;x")return false;
                }else if(attr=="y"){
                    if(values=="0-height/2;y")dy=-1;else if(values=="1+height/2;y")dy=1;
                    else if(values!="y;y")return false;
                }else if(attr=="width"&&values=="0;width")width=true;
                else if(attr=="height"&&values=="0;height")height=true;
                else return false;
            }
            if(width&&height&&properties.size()==2)plan={TransitionKind::Zoom,durationMs,0,0};
            else if(!width&&!height&&(dx||dy))plan={TransitionKind::Fly,durationMs,dx,dy};
            else return false;
        }
        candidate.append(ClickEntrance{g.target,plan});
    }
    *output=candidate;return true;
}
// Automatic initial group: preserve the exact offsets of simultaneous
// native WithPrevious effects. Refuse multiple groups, manual clicks or
// unknown trees instead of inventing an automatic trigger.
struct AutomaticEntrance {QString target;TransitionPlan plan;int delayMs=0;bool turnAndGrow=false;};
inline bool findAutomaticEntrances(const QJsonObject& root,QVector<AutomaticEntrance>* output){
    if(!output)return false;
    output->clear();
    QVector<AutomaticEntrance> candidate;
    QSet<QString> targets;
    int visited=0,mainSequences=0;
    auto readDelay=[](const QString& value,int* ms){
        if(value.isEmpty()||value=="0"){*ms=0;return true;}
        if(!value.endsWith('s'))return false;
        bool ok=false;const double sec=value.chopped(1).toDouble(&ok);
        if(!ok||!std::isfinite(sec)||sec<0||sec>30)return false;
        *ms=qRound(sec*1000);return true;
    };
    auto visit=[&](auto&& self,const QJsonObject& node,int depth,int offset)->bool{
        if(depth>24||++visited>128||node.contains("repeatCount")||
           node.contains("repeatDur")||node.contains("autoreverse"))return false;
        const auto type=node.value("nodeType").toString();
        const auto kind=node.value("nodeName").toString();
        if(type=="OnClick"||type=="AfterPrevious"||type=="InteractiveSequence")return false;
        if(type=="MainSequence"){
            if(++mainSequences!=1||node.value("children").toArray().size()!=1)return false;
        }
        const auto begin=node.value("begin").toString();
        int delay=0;
        if(begin!="OnNext"&&begin!="OnBegin"){
            if(!readDelay(begin,&delay))return false;
        }else if(type=="WithPrevious")return false;
        if(offset+delay>30000)return false;
        offset+=delay;
        if(type=="WithPrevious"){
            // Reuse the verified entire-shape effect decoder; the wrapper's
            // delay belongs to this automatic group, not its leaf effect.
            auto effect=node;
            effect.insert("nodeType","OnClick");
            effect.insert("begin","0s");
            // PowerPoint Turn and Grow is exported as size + rotation + fade.
            // Validate all three keyframe channels rather than dropping them.
            const bool turnAndGrow=node.value("presetId").toString()=="ooo-entrance-turn-and-grow";
            QVector<QJsonObject> channels;
            if(turnAndGrow){
                QJsonArray leaves;
                for(const auto& child:effect.value("children").toArray()){
                    const auto leaf=child.toObject();
                    if(leaf.value("nodeName").toString()=="Animate")channels.append(leaf);
                    else leaves.append(child);
                }
                effect.insert("children",leaves);
            }
            QVector<ClickEntrance> decoded;
            if(!findEntrancePlans(effect,&decoded)||decoded.size()!=1||candidate.size()>=16)return false;
            const auto& e=decoded.first();
            if(turnAndGrow){
                if(channels.size()!=3||e.plan.kind!=TransitionKind::Fade)return false;
                QSet<QString> props;
                for(const auto& channel:channels){
                    if(channel.value("targetElement").toString()!=e.target)return false;
                    if(channel.contains("formula")||channel.contains("keySplines")||channel.contains("accumulate")||
                       channel.contains("accelerate")||channel.contains("decelerate"))return false;
                    const auto mode=channel.value("calcMode").toString();
                    if(!mode.isEmpty()&&mode!="Linear")return false;
                    const auto sub=channel.value("subItem").toString();
                    if(!sub.isEmpty()&&sub!="AsWhole")return false;
                    int beginMs=0,durationMs=0;
                    if(!readDelay(channel.value("begin").toString(),&beginMs)||beginMs!=0||
                       !readDelay(channel.value("dur").toString(),&durationMs)||durationMs!=e.plan.durationMs)return false;
                    QString times=channel.value("keyTimes").toString();times.remove(' ');
                    if(!times.isEmpty()&&times!="0;1")return false;
                    const auto attr=channel.value("attributeName").toString().toLower();
                    QString values=channel.value("values").toString().toLower();values.remove(' ');values.remove('#');
                    const auto parts=values.split(';');
                    if(parts.size()!=2||props.contains(attr))return false;
                    bool firstOk=false,lastOk=false;
                    const double first=parts[0].toDouble(&firstOk),last=parts[1].toDouble(&lastOk);
                    if(!firstOk)return false;
                    if(attr=="width"||attr=="height"){
                        if(first!=0||parts[1]!=attr)return false;
                    }else if(attr=="rotate"||attr=="rotation"){
                        if(first!=90||!lastOk||last!=0||props.contains("rotate")||props.contains("rotation"))return false;
                    }else return false;
                    props.insert(attr);
                }
                if(!props.contains("width")||!props.contains("height")||
                   (!props.contains("rotate")&&!props.contains("rotation")))return false;
            }
            if(targets.contains(e.target))return false;
            targets.insert(e.target);
            candidate.append(AutomaticEntrance{e.target,e.plan,offset,turnAndGrow});
            return true;
        }
        if(kind!="Par"&&kind!="Seq")return false;
        const auto children=node.value("children").toArray();
        if(children.isEmpty())return false;
        for(const auto& child:children)if(!child.isObject()||!self(self,child.toObject(),depth+1,offset))return false;
        return true;
    };
    if(!visit(visit,root,0,0)||mainSequences!=1||candidate.isEmpty())return false;
    *output=candidate;return true;
}
inline bool findClickEntrances(const QJsonObject& root,QStringList* targets){
    if(!targets)return false;
    targets->clear();QVector<ClickEntrance> plans;
    if(!findEntrancePlans(root,&plans))return false;
    QStringList candidate;
    for(const auto& plan:plans){if(plan.plan.kind!=TransitionKind::Cut)return false;candidate.append(plan.target);}
    *targets=candidate;return true;
}
inline bool findSimpleEntrance(const QJsonObject& root,QString* target){
    if(!target)return false;
    target->clear();QStringList targets;
    if(!findClickEntrances(root,&targets)||targets.size()!=1)return false;
    *target=targets.first();return true;
}
// The frames are fully composited in native z-order. Restrict spatial masks
// to the pixels actually changed by the entrance, not the whole slide.
inline QRect changedBounds(const QImage& a,const QImage& b){
    if(a.size()!=b.size()||a.isNull()||a.format()!=QImage::Format_ARGB32_Premultiplied||a.format()!=b.format())return {};
    int left=a.width(),right=-1,top=a.height(),bottom=-1;
    for(int y=0;y<a.height();++y){
        const auto* aa=reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const auto* bb=reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for(int x=0;x<a.width();++x)if(aa[x]!=bb[x]){
            left=qMin(left,x);right=qMax(right,x);top=qMin(top,y);bottom=qMax(bottom,y);
        }
    }
    return right>=left?QRect(QPoint(left,top),QPoint(right,bottom)):QRect();
}
}
