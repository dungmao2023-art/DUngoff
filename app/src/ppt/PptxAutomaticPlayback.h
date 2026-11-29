// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "SlideTransitionPlayback.h"
#include <QXmlStreamReader>
#include <QHash>
#include <QSet>
#include <QVector>
#include <QStringList>
namespace slideshow {
// The native PPTX timing tree is authoritative for initial simultaneous
// entrance groups. Do not depend on names/offsets translated by Impress.
struct PptxEntrance {
    unsigned shapeId=0;
    TransitionPlan plan;
    int delayMs=0;
    bool turnAndGrow=false;
    int baseDelayMs=0;
    QString effectNodeId;
    QStringList durationNodeIds;
};
namespace native_timing {
struct Node {
    QString name,text;
    QHash<QString,QString> attrs;
    QVector<Node> children;
    QString attr(const QString& key) const {return attrs.value(key);}
    const Node* one(const QString& name) const {
        const Node* result=nullptr;
        for(const auto& c:children)if(c.name==name){if(result)return nullptr;result=&c;}
        return result;
    }
};
inline bool parse(QXmlStreamReader& r,Node* out,int depth,int& count){
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    if(depth>32||++count>4096||r.namespaceUri()!=p)return false;
    out->name=r.name().toString();
    for(const auto& a:r.attributes())if(a.namespaceUri().isEmpty())out->attrs.insert(a.name().toString(),a.value().toString());
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return false;
        if(r.isStartElement()){
            Node child;
            if(!parse(r,&child,depth+1,count))return false;
            out->children.append(std::move(child));
        }else if(r.isCharacters()){
            if(out->text.size()+r.text().size()>8192)return false;
            out->text+=r.text().toString();
        }else if(r.isEndElement())return true;
    }
    return false;
}
inline const Node* tn(const Node& par,const QString& name){
    if(par.name!=name)return nullptr;
    return par.one("cTn");
}
inline bool number(const QString& value,int* result,int min,int max){
    bool ok=false;const int n=value.toInt(&ok);
    if(!ok||n<min||n>max)return false;
    *result=n;return true;
}
inline bool delay(const Node& node,int* ms,bool required=true){
    const auto* list=node.one("stCondLst");
    if(!list){*ms=0;return !required;}
    const auto* c=list->one("cond");
    return c&&list->children.size()==1&&c->attr("evt").isEmpty()&&
        c->children.isEmpty()&&number(c->attr("delay"),ms,0,30000);
}
inline bool groupAutomatic(const Node& node,const QString& mainId){
    const auto* list=node.one("stCondLst");
    if(!list||list->children.size()!=2)return false;
    bool indefinite=false,onBegin=false;
    for(const auto& c:list->children){
        if(c.name!="cond")return false;
        if(c.attr("evt").isEmpty()&&c.attr("delay")=="indefinite"&&c.children.isEmpty())indefinite=true;
        else if(c.attr("evt")=="onBegin"&&c.attr("delay")=="0"){
            // PowerPoint ties the first group to the beginning of mainSeq
            // using <p:tn val="2"/>. Do not mistake a different timing
            // reference (or a user click) for an automatic slide entrance.
            const auto* trigger=c.one("tn");
            if(!c.children.isEmpty()&&(!trigger||c.children.size()!=1||
               !trigger->children.isEmpty()||mainId.isEmpty()||trigger->attr("val")!=mainId))return false;
            onBegin=true;
        }else return false;
    }
    return indefinite&&onBegin;
}
inline bool basicTiming(const Node& node){
    for(const auto* k:{"repeatCount","repeatDur","autoRev","accel","decel"})
        if(node.attrs.contains(QLatin1String(k)))return false;
    return true;
}
inline bool behavior(const Node& leaf,unsigned* target,int* duration){
    const auto* b=leaf.one("cBhvr");
    if(!b)return false;
    const auto* t=b->one("tgtEl");
    const auto* s=t?t->one("spTgt"):nullptr;
    const auto* n=b->one("cTn");
    bool ok=false;
    const unsigned id=s?s->attr("spid").toUInt(&ok):0;
    int d=0,offset=0;
    if(!ok||!id||!s->children.isEmpty()||!n||!basicTiming(*n)||
       !number(n->attr("dur"),&d,1,10000)||!delay(*n,&offset,false)||offset!=0)return false;
    if(*target&&*target!=id)return false;
    *target=id;*duration=d;return true;
}
inline QString property(const Node& leaf){
    const auto* b=leaf.one("cBhvr");
    const auto* attrs=b?b->one("attrNameLst"):nullptr;
    const auto* attr=attrs?attrs->one("attrName"):nullptr;
    return attr?attr->text.trimmed():QString();
}
inline bool growChannel(const Node& leaf,QString* name){
    if(leaf.attr("calcmode")!="lin"||leaf.attr("valueType")!="num")return false;
    *name=property(leaf);
    const auto* list=leaf.one("tavLst");
    if(!list||list->children.size()!=2)return false;
    const auto& first=list->children[0];const auto& last=list->children[1];
    if(first.name!="tav"||last.name!="tav"||first.attr("tm")!="0"||last.attr("tm")!="100000")return false;
    const auto* a=first.one("val");const auto* b=last.one("val");
    if(!a||!b||a->children.size()!=1||b->children.size()!=1)return false;
    const auto& x=a->children[0];const auto& y=b->children[0];
    if(*name=="ppt_w"||*name=="ppt_h")
        return x.name=="fltVal"&&x.attr("val")=="0"&&y.name=="strVal"&&y.attr("val")=="#"+*name;
    return *name=="style.rotation"&&x.name=="fltVal"&&x.attr("val")=="90"&&y.name=="fltVal"&&y.attr("val")=="0";
}
}
inline bool pptxAutomaticEntrances(const QByteArray& slide,QVector<PptxEntrance>* output){
    using namespace native_timing;
    if(!output)return false;
    output->clear();
    QXmlStreamReader r(slide);Node timing;
    int depth=0,count=0;bool found=false;
    const QString p=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return false;
        if(r.isStartElement()){
            ++depth;
            if(depth==2&&r.namespaceUri()==p&&r.name()==QLatin1String("timing")){
                if(found||!parse(r,&timing,0,count))return false;
                found=true;--depth;
            }
        }else if(r.isEndElement())--depth;
    }
    if(r.hasError()||!found)return false;
    const auto* list=timing.one("tnLst");
    const auto* rootPar=list?list->one("par"):nullptr;
    const auto* root=rootPar?tn(*rootPar,"par"):nullptr;
    const auto* rootChildren=root?root->one("childTnLst"):nullptr;
    const auto* seq=rootChildren?rootChildren->one("seq"):nullptr;
    const auto* main=seq?tn(*seq,"seq"):nullptr;
    const auto* mainChildren=main?main->one("childTnLst"):nullptr;
    if(!root||!main||root->attr("nodeType")!="tmRoot"||main->attr("nodeType")!="mainSeq"||
       !basicTiming(*root)||!basicTiming(*main)||!mainChildren||mainChildren->children.size()!=1)return false;
    const auto* clickGroup=tn(mainChildren->children.first(),"par");
    if(!clickGroup||!basicTiming(*clickGroup)||!groupAutomatic(*clickGroup,main->attr("id")))return false;
    const auto* wrappers=clickGroup->one("childTnLst");
    if(!wrappers||wrappers->children.isEmpty())return false;
    QVector<PptxEntrance> plans;QSet<unsigned> used;
    for(const auto& wrapper:wrappers->children){
        const auto* group=tn(wrapper,"par");
        int base=0;
        if(!group||!basicTiming(*group)||!delay(*group,&base))return false;
        const auto* list=group->one("childTnLst");
        if(!list||list->children.isEmpty())return false;
        for(const auto& effect:list->children){
            const auto* e=tn(effect,"par");
            int extra=0;
            if(!e||!basicTiming(*e)||e->attr("nodeType")!="withEffect"||e->attr("presetClass")!="entr"||
               !delay(*e,&extra)||base+extra>30000)return false;
            const auto* leaves=e->one("childTnLst");
            if(!leaves||plans.size()>=32)return false;
            PptxEntrance plan;plan.delayMs=base+extra;plan.baseDelayMs=base;plan.effectNodeId=e->attr("id");
            bool set=false,filter=false;
            QHash<QString,int> channels;
            for(const auto& leaf:leaves->children){
                int duration=0;
                if(!behavior(leaf,&plan.shapeId,&duration))return false;
                if(leaf.name=="set"){
                    const auto* to=leaf.one("to");const auto* value=to?to->one("strVal"):nullptr;
                    if(set||duration!=1||property(leaf)!="style.visibility"||!value||value->attr("val")!="visible")return false;
                    set=true;
                }else if(leaf.name=="animEffect"){
                    plan.durationNodeIds.append(leaf.one("cBhvr")->one("cTn")->attr("id"));
                    if(filter||leaf.attr("transition")!="in"||duration<100)return false;
                    const auto kind=leaf.attr("filter");
                    if(kind=="fade")plan.plan={TransitionKind::Fade,duration,0,0};
                    else if(kind=="wipe(left)")plan.plan={TransitionKind::Wipe,duration,-1,0};
                    else if(kind=="wipe(right)")plan.plan={TransitionKind::Wipe,duration,1,0};
                    else if(kind=="wipe(up)")plan.plan={TransitionKind::Wipe,duration,0,-1};
                    else if(kind=="wipe(down)")plan.plan={TransitionKind::Wipe,duration,0,1};
                    else return false;
                    filter=true;
                }else if(leaf.name=="anim"){
                    plan.durationNodeIds.append(leaf.one("cBhvr")->one("cTn")->attr("id"));
                    QString property;
                    if(!growChannel(leaf,&property)||channels.contains(property))return false;
                    channels.insert(property,duration);
                }else return false;
            }
            if(!set||!filter||used.contains(plan.shapeId))return false;
            if(!channels.isEmpty()){
                if(e->attr("presetID")!="31"||plan.plan.kind!=TransitionKind::Fade||
                   channels.size()!=3||!channels.contains("ppt_w")||!channels.contains("ppt_h")||
                   !channels.contains("style.rotation"))return false;
                for(auto ms:channels)if(ms!=plan.plan.durationMs)return false;
                plan.turnAndGrow=true;
            }
            used.insert(plan.shapeId);plans.append(plan);
        }
    }
    if(plans.isEmpty())return false;
    *output=std::move(plans);return true;
}
}
