// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QXmlStreamReader>
#include <QHash>
#include <QVector>
#include <QStringList>
#include <QSet>

namespace dung::pptmodel {
// Preserve timing topology, namespace and all attributes for future
// behaviour scheduling; inventory is not evidence of supported playback.
struct TimingNode {
    QString ns,name,text;
    QHash<QString,QString> attributes;
    QVector<TimingNode> children;
    QString attr(const QString& key)const{return attributes.value(key);}
    const TimingNode* first(const QString& key)const{
        for(const auto& c:children)if(c.name==key&&c.ns=="http://schemas.openxmlformats.org/presentationml/2006/main")return &c;
        return nullptr;
    }
};
struct BehaviourInfo {
    QString kind,filter,transition,path,property,nodeId,duration,from,to,by;
    unsigned shapeId=0;
};
struct EffectInfo {
    QString id,presetClass,presetId,nodeType;
    QVector<BehaviourInfo> behaviours;
};
struct TimingTree {
    bool present=false;
    TimingNode root;
    QVector<EffectInfo> effects;
    QStringList warnings;
};
inline bool parseTimingNode(QXmlStreamReader& r,TimingNode* out,int depth,int& count){
    if(depth>64||++count>20000)return false;
    out->ns=r.namespaceUri().toString();out->name=r.name().toString();
    for(const auto& a:r.attributes()){
        const auto ns=a.namespaceUri().toString(),name=a.name().toString();
        out->attributes.insert(ns.isEmpty()?name:ns+"#"+name,a.value().toString());
    }
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return false;
        if(r.isStartElement()){
            TimingNode child;
            if(!parseTimingNode(r,&child,depth+1,count))return false;
            out->children.append(std::move(child));
        }else if(r.isCharacters()){
            if(out->text.size()+r.text().size()>65536)return false;
            out->text+=r.text().toString();
        }else if(r.isEndElement())return true;
    }
    return false;
}
inline void collectBehaviours(const TimingNode& n,TimingTree& tree,int current=-1){
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main";
    if(n.ns==p&&n.name=="cTn"&&n.attributes.contains("presetClass")){
        EffectInfo e;e.id=n.attr("id");e.presetClass=n.attr("presetClass");e.presetId=n.attr("presetID");e.nodeType=n.attr("nodeType");
        current=int(tree.effects.size());tree.effects.append(std::move(e));
    }
    const QSet<QString> known{"anim","animEffect","animMotion","animRot","animScale","animClr","set","cmd"};
    if(n.ns==p&&known.contains(n.name)){
        BehaviourInfo b;b.kind=n.name;b.filter=n.attr("filter");b.transition=n.attr("transition");b.path=n.attr("path");
        b.from=n.attr("from");b.to=n.attr("to");b.by=n.attr("by");
        if(const auto* common=n.first("cBhvr")){
            if(const auto* timing=common->first("cTn")){b.duration=timing->attr("dur");b.nodeId=timing->attr("id");}
            if(const auto* target=common->first("tgtEl"))if(const auto* shape=target->first("spTgt")){
                bool ok=false;b.shapeId=shape->attr("spid").toUInt(&ok);if(!ok)b.shapeId=0;
                if(!shape->children.isEmpty()&&!tree.warnings.contains("Subshape or paragraph target"))tree.warnings.append("Subshape or paragraph target");
            }
            if(const auto* properties=common->first("attrNameLst"))if(const auto* property=properties->first("attrName"))b.property=property->text.trimmed();
        }
        if(current<0){current=int(tree.effects.size());tree.effects.append(EffectInfo{});}
        tree.effects[current].behaviours.append(std::move(b));
    }
    for(const auto& c:n.children)collectBehaviours(c,tree,current);
}
inline bool readTimingTree(const QByteArray& xml,TimingTree* out,QString* error=nullptr){
    auto fail=[&](const QString& why){if(error)*error=why;return false;};
    if(!out)return fail("Missing timing output.");
    TimingTree tree;QXmlStreamReader r(xml);int depth=0,count=0;bool root=false;
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main";
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return fail("DTD is not supported.");
        if(r.isStartElement()){
            if(++depth>96)return fail("Slide XML nesting limit.");
            if(depth==1){root=r.namespaceUri()==p&&r.name()==QStringLiteral("sld");if(!root)return fail("Not a slide.");}
            if(depth==2&&r.namespaceUri()==p&&r.name()==QStringLiteral("timing")){
                if(tree.present||!parseTimingNode(r,&tree.root,0,count))return fail("Invalid or oversized timing tree.");
                tree.present=true;--depth;
            }
        }else if(r.isEndElement())--depth;
    }
    if(!root||r.hasError())return fail(r.errorString());
    if(tree.present)collectBehaviours(tree.root,tree);
    *out=std::move(tree);if(error)error->clear();return true;
}
}
