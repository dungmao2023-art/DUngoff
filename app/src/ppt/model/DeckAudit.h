// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "SceneMorph.h"
#include "AnimationSchedule.h"
#include "NativeTransition.h"
#include "../SlideNavigation.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QElapsedTimer>
namespace dung::pptmodel {
// Structural coverage report only. A decoded effect is not a rendered
// effect, and a matched Morph pair is not proof of PowerPoint fidelity.
inline QJsonObject auditDeck(const PresentationModel& model){
    QJsonArray slides;
    QVector<slideshow::MorphObject> previous;
    int morphCount=0,morphCandidates=0,effectCount=0,scheduledCount=0,failedSlides=0;
    QElapsedTimer total;total.start();
    for(int index=0;index<model.slideCount();++index){
        QElapsedTimer clock;clock.start();
        QByteArray xml;SlideScene scene;TimingTree timing;QString error;
        QJsonObject row{{"slide",index+1},{"part",model.slidePart(index)}};
        if(!model.slideXml(index,&xml,&error)||!readScene(model,index,&scene,&error)){
            row.insert("error",error);++failedSlides;previous.clear();slides.append(row);continue;
        }
        QSet<unsigned> drawable;
        int missingGeometry=0,complex=0;
        for(const auto& node:scene.nodes){
            if(node.hidden)continue;
            if(!node.hasTransform||node.bounds.isEmpty()){++missingGeometry;continue;}
            if(node.kind=="grpSp"||node.kind=="graphicFrame"||node.kind=="cxnSp")++complex;
            drawable.insert(node.id);
        }
        int groupNodes=0,nestedNodes=0,unresolvedGroups=0;
        auto inspect=[&](auto&& self,const SceneNode& node,int depth)->void{
            if(depth>0)++nestedNodes;
            if(node.kind=="grpSp"){
                ++groupNodes;
                if(node.groupChildBounds.isEmpty()||node.children.isEmpty())++unresolvedGroups;
            }
            for(const auto& child:node.children)self(self,child,depth+1);
        };
        for(const auto& node:scene.nodes)inspect(inspect,node,0);
        row.insert("groups",groupNodes);row.insert("nestedObjects",nestedNodes);
        row.insert("unresolvedGroups",unresolvedGroups);
        row.insert("objects",int(scene.nodes.size()));row.insert("missingGeometry",missingGeometry);
        row.insert("complexObjects",complex);row.insert("sceneWarnings",QJsonArray::fromStringList(scene.warnings));
        const auto transition=slideshow::nativeSlideTiming(xml);
        const auto legacy=readNativeTransition(xml);
        const auto current=morphSceneObjects(scene);
        row.insert("morphDurationMs",transition.morphMs);
        row.insert("fallbackTransition",legacy.name);
        row.insert("fallbackSupported",legacy.supported);
        if(transition.morphMs>0){
            ++morphCount;
            const auto pairs=slideshow::matchMorphObjects(previous,current);
            int matched=0,moving=0;
            for(const auto& pair:pairs){
                if(pair.from<0||pair.to<0)continue;
                ++matched;const auto& a=previous[pair.from];const auto& b=current[pair.to];
                if(a.bounds!=b.bounds||a.rotation!=b.rotation)++moving;
            }
            if(matched>0)++morphCandidates;
            row.insert("morphMatchedPairs",matched);row.insert("morphMovingPairs",moving);
        }
        previous=current;
        if(readTimingTree(xml,&timing,&error)){
            int count=0;QStringList classes;
            for(const auto& effect:timing.effects){
                if(effect.behaviours.isEmpty())continue;
                ++count;if(!classes.contains(effect.presetClass))classes.append(effect.presetClass);
            }
            effectCount+=count;
            QVector<AnimationGroup> groups;
            bool compiled=compileAnimationGroups(timing,&groups);
            int executable=0;
            for(const auto& group:groups)for(const auto& effect:group.effects){
                if(!drawable.contains(effect.shapeId))compiled=false;
                ++executable;
            }
            if(!compiled){
                QVector<slideshow::PptxEntrance> entrances;
                compiled=slideshow::pptxAutomaticEntrances(xml,&entrances);
                for(const auto& entrance:entrances)if(!drawable.contains(entrance.shapeId))compiled=false;
                executable=compiled?int(entrances.size()):0;
            }
            if(!compiled)executable=0;
            scheduledCount+=executable;
            row.insert("effects",count);row.insert("scheduledEffects",executable);
            row.insert("timingPresent",timing.present);row.insert("timingCompiled",compiled);
            row.insert("effectClasses",QJsonArray::fromStringList(classes));
        }else{row.insert("timingError",error);++failedSlides;}
        row.insert("parseMs",double(clock.elapsed()));slides.append(row);
    }
    return {{"mode","structural-only"},{"slideCount",model.slideCount()},{"morphSlides",morphCount},
        {"morphSlidesWithPairs",morphCandidates},{"effects",effectCount},{"scheduledEffects",scheduledCount},
        {"failedSlides",failedSlides},{"totalParseMs",double(total.elapsed())},{"slides",slides}};
}
}
