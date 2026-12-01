// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "../SlideTransitionPlayback.h"
#include <QXmlStreamReader>
namespace dung::pptmodel {
struct NativeTransition {
    slideshow::TransitionPlan plan;
    bool present=false,supported=false;
    QString name;
};
inline NativeTransition readNativeTransition(const QByteArray& xml){
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main",
        mc="http://schemas.openxmlformats.org/markup-compatibility/2006",
        p14="http://schemas.microsoft.com/office/powerpoint/2010/main";
    QXmlStreamReader r(xml);int depth=0,alternate=0,fallback=0,transition=0;
    NativeTransition direct,legacy,current;bool root=false;int count=0;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(r.isStartElement()){
            if(++depth>96)return {};
            const auto ns=r.namespaceUri(),name=r.name();const auto at=r.attributes();
            if(depth==1){root=ns==p&&name==QStringLiteral("sld");if(!root)return {};}
            if(depth==2&&ns==mc&&name==QStringLiteral("AlternateContent"))alternate=depth;
            if(alternate&&depth==3&&ns==mc&&name==QStringLiteral("Fallback"))fallback=depth;
            if(ns==p&&name==QStringLiteral("transition")&&(depth==2||(fallback&&depth==4))){
                transition=depth;current={};current.present=true;count=0;
                const auto speed=at.value("spd");
                current.plan.durationMs=speed==QStringLiteral("slow")?1000:speed==QStringLiteral("fast")?250:500;
                bool ok=false;const auto duration=at.value(p14,"dur").toInt(&ok);
                if(ok&&duration>=0&&duration<=10000)current.plan.durationMs=duration;
            }else if(transition&&depth==transition+1){
                if(ns==p&&name==QStringLiteral("sndAc"))continue;
                if(++count>1){current.supported=false;continue;}
                current.name=name.toString();const auto dir=at.value("dir");
                using K=slideshow::TransitionKind;
                if(ns==p&&name==QStringLiteral("cut")){current.plan.kind=K::Cut;current.supported=at.value("thruBlk").isEmpty()||at.value("thruBlk")==QStringLiteral("0");}
                else if(ns==p&&name==QStringLiteral("dissolve")){current.plan.kind=K::Dissolve;current.supported=true;}
                else if(ns==p&&(name==QStringLiteral("circle")||name==QStringLiteral("diamond"))){
                    current.plan.kind=name==QStringLiteral("circle")?K::Circle:K::Diamond;
                    current.supported=true;
                }else if(ns==p&&(name==QStringLiteral("blinds")||name==QStringLiteral("checker"))){
                    const bool blinds=name==QStringLiteral("blinds");
                    current.plan.kind=blinds?K::Blinds:K::Checkerboard;
                    current.supported=dir.isEmpty()||dir==QStringLiteral("horz")||dir==QStringLiteral("vert");
                    current.plan.dx=blinds?(dir==QStringLiteral("vert")):(dir!=QStringLiteral("vert"));
                }else if(ns==p&&name==QStringLiteral("split")){
                    current.plan.kind=K::Split;
                    const auto orient=at.value("orient");
                    current.supported=(orient.isEmpty()||orient==QStringLiteral("horz")||orient==QStringLiteral("vert"))&&
                        (dir.isEmpty()||dir==QStringLiteral("out")||dir==QStringLiteral("in"));
                    current.plan.dx=orient==QStringLiteral("vert");
                    current.plan.dy=dir==QStringLiteral("in")?-1:0;
                }else if(ns==p&&name==QStringLiteral("wheel")){
                    current.plan.kind=K::Wheel;
                    bool ok=false;const auto attr=at.value("spokes");
                    const int spokes=attr.isEmpty()?4:attr.toInt(&ok);
                    current.supported=(attr.isEmpty()||ok)&&(spokes==1||spokes==2||spokes==3||spokes==4||spokes==8);
                    current.plan.spokes=spokes;
                }
                else if(ns==p&&name==QStringLiteral("fade")){current.plan.kind=K::Fade;current.supported=at.value("thruBlk").isEmpty()||at.value("thruBlk")==QStringLiteral("0");}
                else if(ns==p&&(name==QStringLiteral("push")||name==QStringLiteral("wipe")||name==QStringLiteral("cover")||name==QStringLiteral("pull"))){
                    // Direction is movement/reveal direction, not incoming edge.
                    current.plan.kind=name==QStringLiteral("wipe")?K::Wipe:
                        name==QStringLiteral("cover")?K::Cover:
                        name==QStringLiteral("pull")?K::Pull:K::Push;
                    current.supported=true;
                    if(dir==QStringLiteral("l")||dir.isEmpty())current.plan.dx=1;
                    else if(dir==QStringLiteral("r"))current.plan.dx=-1;
                    else if(dir==QStringLiteral("u"))current.plan.dy=1;
                    else if(dir==QStringLiteral("d"))current.plan.dy=-1;
                    else if(current.plan.kind==K::Cover||current.plan.kind==K::Pull){
                        // Eight-direction transitions use the same incoming-edge
                        // convention as the four cardinal directions.
                        if(dir==QStringLiteral("lu")){current.plan.dx=1;current.plan.dy=1;}
                        else if(dir==QStringLiteral("ru")){current.plan.dx=-1;current.plan.dy=1;}
                        else if(dir==QStringLiteral("ld")){current.plan.dx=1;current.plan.dy=-1;}
                        else if(dir==QStringLiteral("rd")){current.plan.dx=-1;current.plan.dy=-1;}
                        else current.supported=false;
                    }else current.supported=false;
                }
            }
        }else if(r.isEndElement()){
            if(depth==transition){if(count==0){current.supported=true;current.plan.kind=slideshow::TransitionKind::Cut;}
                if(fallback){if(legacy.present)return {};legacy=current;}else{if(direct.present)return {};direct=current;}
                transition=0;}
            if(depth==fallback)fallback=0;if(depth==alternate)alternate=0;--depth;
        }
    }
    if(!root||r.hasError())return {};
    return direct.present?direct:legacy;
}
}
